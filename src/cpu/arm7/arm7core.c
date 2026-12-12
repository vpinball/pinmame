/*****************************************************************************
 *
 *	 arm7core.c
 *	 Portable ARM7TDMI Core Emulator
 *
 *	 Copyright (c) 2004 Steve Ellenoff, all rights reserved.
 *
 *	 - This source code is released as freeware for non-commercial purposes.
 *	 - You are free to use and redistribute this code in modified or
 *	   unmodified form, provided you list me in the credits.
 *	 - If you modify this source code, you must add a notice to each modified
 *	   source file that it has been changed.  If you're a nice person, you
 *	   will clearly mark each change too.  :)
 *	 - If you wish to use this for commercial purposes, please contact me at
 *	   sellenoff@hotmail.com
 *	 - The author of this copywritten work reserves the right to change the
 *	   terms of its usage and license at any time, including retroactively
 *	 - This entire notice must remain in the source code.
 *
 *	This work is based on:
 *  #1) 'Atmel Corporation ARM7TDMI (Thumb) Datasheet - January 1999'
 *  #2) Arm 2/3/6 emulator By Bryan McPhail (bmcphail@tendril.co.uk) and Phil Stroffolino (MAME CORE 0.76)
 *
 *****************************************************************************/

/******************************************************************************
 *  Notes:

	**This core comes from my AT91 cpu core contributed to PinMAME,
	  but with all the AT91 specific junk removed,
	  which leaves just the ARM7TDMI core itself. I further removed the CPU specific MAME stuff
	  so you just have the actual ARM7 core itself, since many cpu's incorporate an ARM7 core, but add on
	  many cpu specific functionality.

	  Therefore, to use the core, you simpy include this file along with the .h file into your own cpu specific
	  implementation, and therefore, this file shouldn't be compiled as part of your project directly.
	  Additionally, you will need to include arm7exec.c in your cpu's execute routine.

	  For better or for worse, the code itself is very much intact from it's arm 2/3/6 origins from
	  Bryan & Phil's work. I contemplated merging it in, but thought the fact that the CPSR is
	  no longer part of the PC was enough of a change to make it annoying to merge.
	**

	Coprocessor functions are heavily implementation specific, so callback handlers are used to allow the
	implementation to handle the functionality. Custom DASM handlers are included as well to allow the DASM
	output to be tailored to the co-proc implementation details.

	Cycle counting: the per-instruction counts implement the ARM7TDMI datasheet's S/N/I cycle formulas (quoted at each handler) with S = N = I = 1
	i.e. every sequential/non-sequential/internal cycle is charged as one clock. Bus reality (wait states per chip select, 16- vs 32-bit bus width, DRAM refresh)
	is NOT modeled; absolute speed is calibrated by the machine's configured CPU clock instead.
	The asmjit JIT charges the identical model (see arm_insn_cycles in jit_asmjit.cpp), so both execution paths stay cycle-identical.

	Todo:
	Thumb mode support not yet implemented. 26 bit compatibility mode not implemented.
	Data Processing opcodes need cycle count adjustments (see page 194 of ARM7TDMI manual for instruction timing summary)
	Multi-emulated cpu support untested, but probably will not work too well, as no effort was made to code for more than 1.
	Could not find info on what the TEQP opcode is from page 44..
	I have no idea if user bank switching is right, as I don't fully understand it's use.
	Search for Todo: tags for remaining items not done.


	Differences from Arm 2/3 (6 also?)
	-Full 32 bit address support
	-PC no longer contains CPSR information, CPSR is own register now
	-New register SPSR to store previous contents of CPSR (this register is banked in many modes)
	-New opcodes for CPSR transfer, Long Multiplication, Co-Processor support, and some others
	-User Bank Mode transfer using certain flags which were previously unallowed (LDM/STM with S Bit & R15)
	-New operation modes? (unconfirmed)

	Based heavily on arm core from MAME 0.76:
	*****************************************
	ARM 2/3/6 Emulation

	Todo:
	Software interrupts unverified (nothing uses them so far, but they should be ok)
	Timing - Currently very approximated, nothing relies on proper timing so far.
	IRQ timing not yet correct (again, nothing is affected by this so far).

	By Bryan McPhail (bmcphail@tendril.co.uk) and Phil Stroffolino
*****************************************************************************/
#define ARM7_DEBUG_CORE 0

#if 0
#define LOG(x) printf x
#else
#define LOG(x) logerror x
#endif

/* Prototypes */

//SJE: should these be inline? or are they too big to see any benefit?

static void HandleCoProcDO(data32_t insn);
static void HandleCoProcRT(data32_t insn);
static void HandleCoProcDT(data32_t insn);
static void HandleHalfWordDT(data32_t insn);
static void HandleSwap(data32_t insn);
static void HandlePSRTransfer( data32_t insn );
static void HandleALU( data32_t insn);
static void HandleMul( data32_t insn);
static void HandleUMulLong( data32_t insn);
static void HandleSMulLong( data32_t insn);
//static void HandleBranch( data32_t insn, data8_t h_bit);
INLINE void HandleBranch( data32_t insn, data8_t h_bit);		//pretty short, so inline should be ok
static void HandleMemSingle( data32_t insn);
static void HandleMemBlock( data32_t insn);
INLINE data32_t decodeShift( data32_t insn, data32_t *pCarry);
INLINE void SwitchMode( int );
static void arm7_check_irq_state(void);

INLINE void arm7_cpu_write32( int addr, data32_t data );
INLINE void arm7_cpu_write16( int addr, data16_t data );
INLINE void arm7_cpu_write8( int addr, data8_t data );
INLINE data32_t arm7_cpu_read32( int addr );
INLINE data16_t arm7_cpu_read16( int addr );
INLINE data8_t arm7_cpu_read8( int addr );

/***************************************************************************
 * Default Memory Handlers
 ***************************************************************************/
INLINE void arm7_cpu_write32( int addr, data32_t data )
{
	//Call normal 32 bit handler
	cpu_writemem32ledw_dword(addr,data);

	/* Unaligned writes are treated as normal writes */
	#if ARM7_DEBUG_CORE
		if(addr&3)
			LOG(("%08x: Unaligned write %08x\n",R15,addr));
	#endif
}


INLINE void arm7_cpu_write16( int addr, data16_t data )
{
	//Call normal 16 bit handler ( for 32 bit cpu )
	cpu_writemem32ledw_word(addr,data);
}

INLINE void arm7_cpu_write8( int addr, data8_t data )
{
	//Call normal 8 bit handler ( for 32 bit cpu )
	cpu_writemem32ledw(addr,data);
}

INLINE data32_t arm7_cpu_read32( int addr )
{
	data32_t result;

	//Handle through normal 32 bit handler
	result = cpu_readmem32ledw_dword(addr);

	/* Unaligned reads rotate the word, they never combine words */
	const int addr3 = addr&3;
	if (addr3) {
		#if ARM7_DEBUG_CORE
			if(addr&1)
				LOG(("%08x: Unaligned byte read %08x\n",R15,addr));
		#endif

		// right by 8 * addr[1:0] (ARM ARM v4)
		if(addr3==3)
			return rotr_32(result, 24);
		if(addr3==2)
			return rotr_32(result, 16);
		//if(addr3==1)
			return rotr_32(result, 8);
	}
	return result;
}

INLINE data16_t arm7_cpu_read16( int addr )
{
#if ARM7_DEBUG_CORE
	if (addr & 3)
	{
		int val = addr & 3;
		if(val != 2)
			LOG(("%08x: MISALIGNED half word read @ %08x:\n",R15,addr));
	}
#endif

	//Handle through normal 32 bit handler ( for 32 bit cpu )
	return cpu_readmem32ledw_word(addr);
}

INLINE data8_t arm7_cpu_read8( int addr )
{
	//Handle through normal 8 bit handler ( for 32 bit cpu )
	return cpu_readmem32ledw(addr);
}

/***************
 * helper funcs
 ***************/

/* Simplified (not using >> 31), as only used in the two Macros below, so sign bit is extracted there */
#define IsNeg(i) (i)
#define IsPos(i) ((i)^SIGN_BIT)
#define SIGN_BITS_DIFFER(a,b) ((a)^(b))
#define SIGN_BITS_DO_NOT_DIFFER(a,b) ((a)^(b)^SIGN_BIT)

/* Set NZCV flags for ADDS / SUBS */
#define HandleALUAddFlags(rd, rn, op2)                                                                           \
	if (insn & INSN_S)                                                                                           \
	SET_CPSR(((GET_CPSR & ~(N_MASK | Z_MASK | V_MASK | C_MASK))                                                  \
				| (((SIGN_BITS_DO_NOT_DIFFER(rn, op2) & SIGN_BITS_DIFFER(rn, rd)) & SIGN_BIT) == SIGN_BIT ? V_MASK : 0) \
				| ((((IsNeg(rn) & IsNeg(op2)) | (IsNeg(rn) & IsPos(rd)) | (IsNeg(op2) & IsPos(rd))) & SIGN_BIT) == SIGN_BIT ? C_MASK : 0) \
				| HandleALUNZFlags(rd)));                                                                        \
	R15 += 4;

#define HandleALUSubFlags(rd, rn, op2)                                                                           \
	if (insn & INSN_S)                                                                                           \
	SET_CPSR(((GET_CPSR & ~(N_MASK | Z_MASK | V_MASK | C_MASK))                                                  \
				| (((SIGN_BITS_DIFFER(rn, op2) & SIGN_BITS_DIFFER(rn, rd)) & SIGN_BIT) == SIGN_BIT ? V_MASK : 0) \
				| ((((IsNeg(rn) & IsPos(op2)) | (IsNeg(rn) & IsPos(rd)) | (IsPos(op2) & IsPos(rd))) & SIGN_BIT) == SIGN_BIT ? C_MASK : 0) \
				| HandleALUNZFlags(rd)));                                                                        \
	R15 += 4;

/* Set NZC flags for logical operations. */

//This macro (which I didn't write) - doesn't make it obvious that the SIGN BIT = 31, just as the N Bit does,
//therefore, N is set by default
#define HandleALUNZFlags(rd) \
  (((rd) & SIGN_BIT) | (((rd)==0) ? Z_MASK : 0))


//Long ALU Functions use bit 63 
#define HandleLongALUNZFlags(rd) \
  ((((rd) & (1ull<<63))>>32) | (((rd)==0) ? Z_MASK : 0))

#define HandleALULogicalFlags(rd, sc) \
  if (insn & INSN_S) \
    SET_CPSR( ((GET_CPSR &~ (N_MASK | Z_MASK | C_MASK)) \
                     | HandleALUNZFlags(rd) \
                     | (((sc) != 0) ? C_MASK : 0)));\
  R15 += 4;

//convert cpsr mode num into to text
static const char modetext[ARM7_NUM_MODES][5] = {
		 "USER","FIRQ","IRQ","SVC","ILL1","ILL2","ILL3","ABT",
		 "ILL4","ILL5","ILL6","UND","ILL7","ILL8","ILL9","SYS"
};
static const char* GetModeText( int cpsr )
{
	return modetext[cpsr & MODE_FLAG];
}

// Old register access macros: these accessed registers in the bank for the current
// mode.  For clarity, we've removed these so that all access is explicitly to the
// active set, a saved bank, or a mode-specific set.
//#define GetRegister(rIndex) ARMREG(sRegisterTable[GET_MODE][rIndex])
//#define SetRegister(rIndex,value) ARMREG(sRegisterTable[GET_MODE][rIndex]) = value

// Active register access: read/write a register in the active bank.  These registers
// are always in the same memory locations, shared among all modes.  When we switch
// modes, we copy the active registers to the outgoing mode's banked registers, and
// copy the incoming mode's banked registers to the active registers.
#define GetActiveRegister(rIndex) ARMREG(rIndex)
#define SetActiveRegister(rIndex,value) (ARMREG(rIndex) = value)

// Saved mode register access: read/write a register in the saved bank for the given
// mode.  These access the saved copies of registers for the various modes.
// Important!  These read/write the saved bank for the mode even if the mode is
// currently active.  Use Get/SetModeRegister to access the current or saved bank
// according to the active mode.
#define GetSavedRegister(mode, rIndex)  ARMREG(sRegisterTable[mode][rIndex])
#define SetSavedRegister(mode, rIndex, value) (ARMREG(sRegisterTable[mode][rIndex]) = value)

// Is register 'rIndex' of mode 'mode' the SAME PHYSICAL register that the active window
// currently holds?
//
// This is the crux of mode-register access.  While we are running in mode M, the LIVE
// values of R8-R14 sit in the active window; the saved slots sRegisterTable[M][8..14]
// hold only a stale copy, which SwitchMode() overwrites from the active window on the way
// out of M.  So writing a saved slot that is currently swapped in is silently discarded,
// and reading one returns a stale value.
//
// That is not just the mode == GET_MODE case: the banking is per register, not per mode.
// R8-R12 are shared by EVERY mode except FIQ, so while we are in SVC/IRQ/ABT/UND the
// user-bank slots eR8_User..eR12_User are exactly the slots swapped into the active window
// - a user bank transfer (LDM^/STM^) touching R8-R12 from one of those modes has to go to
// the ACTIVE window.  Comparing the two sRegisterTable entries answers this in general:
// equal entries mean the same physical register, hence "currently active".
//
// (mode) == GET_MODE is kept as a short-circuit because it is the hot path - normal LDM/STM
// passes GET_MODE, and only the rare ^ forms pass eARM7_MODE_USER.
//
// NB: macro arguments are evaluated more than once; all call sites pass simple variables.
#define ModeRegisterIsActive(mode, rIndex) \
	((mode) == GET_MODE || sRegisterTable[mode][rIndex] == sRegisterTable[GET_MODE][rIndex])

// Mode register access: read/write register 'rIndex' as seen by mode 'mode', whether that
// register currently lives in the active window or in a saved bank.
#define GetModeRegister(mode, rIndex)  \
	(ModeRegisterIsActive(mode, rIndex) ? GetActiveRegister(rIndex) : GetSavedRegister(mode, rIndex))
#define SetModeRegister(mode, rIndex, value)  \
	(ModeRegisterIsActive(mode, rIndex) ? SetActiveRegister(rIndex, value) : SetSavedRegister(mode, rIndex, value))

// The seven architecturally defined processor modes, as a bit set indexed by the 4-bit
// GET_MODE value (CPSR bit 4 is ignored here, as everywhere in this core).
#define ARM7_VALID_MODES \
	((1u << eARM7_MODE_USER) | (1u << eARM7_MODE_FIQ) | (1u << eARM7_MODE_IRQ) | (1u << eARM7_MODE_SVC) \
	 | (1u << eARM7_MODE_ABT) | (1u << eARM7_MODE_UND) | (1u << eARM7_MODE_SYS))

// Sanitize a value that is about to be written to the CPSR from GUEST-SUPPLIED data - an MSR,
// or a restore of the SPSR on exception return.
//
// Writing one of the reserved mode encodings is UNPREDICTABLE on real hardware, which simply
// ignores the mode field of such a write. Here it is not merely undefined but destructive:
// GET_MODE indexes sRegisterTable[], whose rows for the reserved modes are all-zero filler, so
// the next SwitchMode() would alias every banked register onto R0 and shred the register file.
// So keep the current mode bits and take the rest of the value (upstream MAME cd60f3a2).
//
// Only the guest-controlled CPSR writes need this. The flag-update macros and the internal
// "set/clear one bit" writes preserve the existing mode bits by construction, and the hot path
// (every S-bit ALU op) must not pay for a check it can never need.
INLINE data32_t sanitize_cpsr_mode(data32_t val)
{
	if (((ARM7_VALID_MODES >> (val & MODE_FLAG)) & 1) == 0)
	{
		#if ARM7_DEBUG_CORE
			LOG(("%08x: attempt to set invalid CPSR mode %02x (CPSR %08x), ignored\n", R15, val & 0x1fu, GET_CPSR));
		#endif
		val = (val & ~0x1fu) | (GET_CPSR & 0x1fu);
	}
	return val;
}

INLINE void SwitchMode (int cpsr_mode_val)
{
	// set the new mode
	data32_t cspr = GET_CPSR & ~MODE_FLAG;
	SET_CPSR(cspr | cpsr_mode_val);

	// swap banked registers if changing modes
	if (ARM7.prev_cpsr_mode != cpsr_mode_val)
	{
		int i;

		// swap out the banked registers (R8-R14 and SPSR)
		SetSavedRegister(ARM7.prev_cpsr_mode, SPSR, GetActiveRegister(SPSR));
		for (i = 8 ; i <= 14 ; ++i)
			SetSavedRegister(ARM7.prev_cpsr_mode, i, GetActiveRegister(i));

		// swap in the banked registers
		SetActiveRegister(SPSR, GetSavedRegister(cpsr_mode_val, SPSR));
		for (i = 8 ; i <= 14 ; ++i)
			SetActiveRegister(i, GetSavedRegister(cpsr_mode_val, i));

		// remember the new mode
		ARM7.prev_cpsr_mode = cpsr_mode_val;
	}
}


/* Decodes an Op2-style shifted-register form.  If @carry@ is non-zero the
 * shifter carry output will manifest itself as @*carry == 0@ for carry clear
 * and @*carry != 0@ for carry set.

   SJE: Rules: 
   IF RC = 256, Result = no shift.
   LSL   0   = Result = RM, Carry = Old Contents of CPSR C Bit
   LSL(0,31) = Result shifted, least significant bit is in carry out
   LSL  32   = Result of 0, Carry = Bit 0 of RM
   LSL >32   = Result of 0, Carry out 0
   LSR   0   = LSR 32 (see below)
   LSR  32   = Result of 0, Carry = Bit 31 of RM
   LSR >32   = Result of 0, Carry out 0
   ASR >=32  = ENTIRE Result = bit 31 of RM
   ROR  32   = Result = RM, Carry = Bit 31 of RM
   ROR >32   = Same result as ROR n-32 until amount in range of 1-32 then follow rules
*/

INLINE data32_t decodeShift( data32_t insn, data32_t *pCarry)
{
	data32_t k	= (insn & INSN_OP2_SHIFT) >> INSN_OP2_SHIFT_SHIFT;	//Bits 11-7
	data32_t rm	= GET_REGISTER( insn & INSN_OP2_RM );
	data32_t t	= (insn & INSN_OP2_SHIFT_TYPE) >> INSN_OP2_SHIFT_TYPE_SHIFT;

	if ((insn & INSN_OP2_RM)==0xf) {
		// "If a register is used to specify the shift amount the PC will be 12 bytes ahead." (instead of 8)
		rm += (t & 1) ? 12 : 8;
	}

	/* All shift types ending in 1 are Rk, not #k */
	if( t & 1 )
	{
//		LOG(("%08x:  RegShift %02x %02x\n",R15, k>>1,GET_REGISTER(k >> 1)));
		#if ARM7_DEBUG_CORE
			if((insn&0x80)==0x80)
				LOG(("%08x:  RegShift ERROR (p36)\n",R15));
		#endif

		//Keep only the bottom 8 bits for a Register Shift
		k = GET_REGISTER(k >> 1)&0xff;

		if( k == 0 ) /* Register shift by 0 is a no-op */
		{
//			LOG(("%08x:  NO-OP Regshift\n",R15));
			if (pCarry) *pCarry = GET_CPSR & C_MASK;
			return rm;
		}
	}
	/* Decode the shift type and perform the shift */
	switch (t >> 1)
	{
	case 0:						/* LSL */
		//LSL  32   = Result of 0, Carry = Bit 0 of RM
		//LSL >32   = Result of 0, Carry out 0
		if(k>=32) 
		{
			if(pCarry)	*pCarry = (k==32)?rm&1:0;
			return 0;
		}
		else
		{
			if (pCarry)
			{
			//LSL      0   = Result = RM, Carry = Old Contents of CPSR C Bit
			//LSL (0,31)   = Result shifted, least significant bit is in carry out
			*pCarry = k ? (rm & (1u << (32 - k))) : (GET_CPSR & C_MASK);
			}
			return k ? LSL(rm, k) : rm;
		}
		break;

	case 1:						/* LSR */
		if (k == 0 || k == 32)
		{
			if (pCarry) *pCarry = rm & SIGN_BIT;
			return 0;
		}
		else if (k > 32)
		{
			if (pCarry) *pCarry = 0;
			return 0;
		}
		else
		{
			if (pCarry) *pCarry = (rm & (1u << (k - 1)));
			return LSR(rm, k);
		}
		break;

	case 2:						/* ASR */
		if (k == 0 || k > 32)
			k = 32;

		if (pCarry) *pCarry = (rm & (1u << (k - 1)));
		if (k >= 32)
			return (rm & SIGN_BIT) ? 0xffffffffu : 0;
		else
		{
			if (rm & SIGN_BIT)
				return LSR(rm, k) | (0xffffffffu << (32 - k));
			else
				return LSR(rm, k);
		}
		break;

	case 3:						/* ROR and RRX */
		if (k)
		{
			k &= 31;
			if (k)
			{
				if (pCarry)
					*pCarry = rm & (1u << (k - 1));
				return ROR(rm, k);
			}
			else
			{
				if (pCarry)
					*pCarry = rm & SIGN_BIT;
				return rm;
			}
		}
		else
		{
			/* RRX */
			if (pCarry)
				*pCarry = (rm & 1);
			return LSR(rm, 1) | ((GET_CPSR & C_MASK) << 2);
		}
		break;
	}

#if ARM7_DEBUG_CORE
	LOG(("%08x: Decodeshift error\n", R15));
#endif
	return 0;
} /* decodeShift */


static int loadInc ( data32_t pat, data32_t rbv, data32_t s)
{
	int i, result;

	result = 0;
	rbv &= ~3;
	for (i = 0; i < 16; i++)
	{
		if ((pat >> i) & 1)
		{
			if (ARM7.pendingAbtD == 0) {
				UINT32 data = READ32(rbv += 4);
				if (i == 15) {
					//if (s) /* Pull full contents from stack */
						SET_REGISTER( 15, data & ~3 ); /* PC bits 1:0 ignored in ARM state */
					//else /* Pull only address, preserve mode & status flags */
					//	SET_REGISTER( 15, data );
				} else
					SET_REGISTER( i, data );
			}

			result++;
		}
	}
	return result;
}

static int loadIncMode(data32_t pat, data32_t rbv, data32_t s, int mode)
{
	int i, result;

	result = 0;
	rbv &= ~3;
	for (i = 0; i < 16; i++)
	{
		if ((pat >> i) & 1)
		{
			if (ARM7.pendingAbtD == 0) // "Overwriting of registers stops when the abort happens."
			{
			UINT32 data = READ32(rbv += 4);
			if (i == 15) {
				//if (s) /* Pull full contents from stack */
					SET_MODE_REGISTER(mode, 15, data & ~3); /* PC bits 1:0 ignored in ARM state */
				//else /* Pull only address, preserve mode & status flags */
				//	SET_MODE_REGISTER(mode, 15, data);
			} else
				SET_MODE_REGISTER(mode, i, data);
			}
			result++;
		}
	}
	return result;
}

/* # of set bits in the low 16 bits (an LDM/STM register list): used to derive the lowest address of a "decrementing" block transfer */
INLINE int popcount16(data32_t pat)
{
#if (defined(__GNUC__) || defined(__clang__)) && (defined(__POPCNT__) || defined(__aarch64__))
	return __builtin_popcount(pat & 0xffff);
#elif defined(_MSC_VER) && defined(_M_ARM64)
	return (int)_CountOneBits(pat & 0xffff);
#else
	pat &= 0xffff;
	pat -= (pat >> 1) & 0x5555;
	pat = (pat & 0x3333) + ((pat >> 2) & 0x3333);
	pat = (pat + (pat >> 4)) & 0x0f0f;
	return (int)((pat + (pat >> 8)) & 0x1f);
#endif
}

static int loadDec( data32_t pat, data32_t rbv, data32_t s)
{
	int i, result;

	// A "decrementing" LDM still READS memory in ASCENDING address order on real
	// hardware (lowest register from the lowest address); only the address range
	// lies below the base. The order is visible to memory-mapped IO, and matches
	// the JIT's block-transfer emitter. So derive the start address first
	result = 0;
	rbv &= ~3;
	rbv -= popcount16(pat) << 2;

	for (i = 0; i < 16; i++)
	{
		if ((pat >> i) & 1)
		{
			if (ARM7.pendingAbtD == 0) {
				UINT32 data = READ32(rbv + result * 4);
				if (i == 15) {
					//if (s) /* Pull full contents from stack */
						SET_REGISTER( 15, data & ~3 ); /* PC bits 1:0 ignored in ARM state */
					//else /* Pull only address, preserve mode & status flags */
					//	SET_REGISTER( 15, data );
				}
				else
					SET_REGISTER( i, data );
			}
			result++;
		}
	}
	return result;
}

static int loadDecMode(data32_t pat, data32_t rbv, data32_t s, int mode)
{
	int i, result;

	// ascending read order, like loadDec above
	result = 0;
	rbv &= ~3;
	rbv -= popcount16(pat) << 2;

	for (i = 0; i < 16; i++)
	{
		if ((pat >> i) & 1)
		{
			if (ARM7.pendingAbtD == 0) // "Overwriting of registers stops when the abort happens."
			{
			UINT32 data = READ32(rbv + result * 4);
			if (i == 15) {
				//if (s) /* Pull full contents from stack */
					SET_MODE_REGISTER(mode, 15, data & ~3); /* PC bits 1:0 ignored in ARM state */
				//else /* Pull only address, preserve mode & status flags */
				//	SET_MODE_REGISTER(mode, 15, data);
			}
			else
				SET_MODE_REGISTER(mode, i, data);
			}
			result++;
		}
	}
	return result;
}

static int storeInc( data32_t pat, data32_t rbv)
{
	int i,result;

	result = 0;
	for( i=0; i<16; i++ )
	{
		if( (pat>>i)&1 )
		{
			#if ARM7_DEBUG_CORE
				if(i==15) /* R15 is plus 12 from address of STM */
					LOG(("%08x: StoreInc on R15\n",R15));
			#endif
			WRITE32( rbv += 4, GET_REGISTER(i) );
			result++;
		}
	}
	return result;
} /* storeInc */

static int storeIncMode(data32_t pat, data32_t rbv, int mode)
{
	int i, result;

	result = 0;
	for (i = 0; i < 16; i++)
	{
		if ((pat >> i) & 1)
		{
#if ARM7_DEBUG_CORE
			if (i == 15) /* R15 is plus 12 from address of STM */
				LOG(("%08x: StoreInc on R15\n", R15));
#endif
			WRITE32(rbv += 4, GET_MODE_REGISTER(mode, i));
			result++;
		}
	}
	return result;
} /* storeInc */

// classic CV: 3005aa0 does the DMA thing
static int storeDec( data32_t pat, data32_t rbv)
{
	int i, result, cnt;

	// pre-count the # of registers doing DMA, then derive the starting address
	result = popcount16(pat);
	rbv -= result << 2;

	cnt = 0;
	for (i = 0; i <= 15; i++)
	{
		if ((pat >> i) & 1)
		{
#if ARM7_DEBUG_CORE
			if (i == 15) /* R15 is plus 12 from address of STM */
				LOG(("%08x: StoreDec on R15\n", R15));
#endif
			WRITE32(rbv + (cnt * 4), GET_REGISTER(i));
			cnt++;
		}
	}
	return result;
} /* storeDec */

static int storeDecMode(data32_t pat, data32_t rbv, int mode)
{
	int i, result;

	// A "decrementing" STM still WRITES memory in ASCENDING address order on
	// real hardware (lowest register at the lowest address, like storeDec
	// above); the order is visible to memory-mapped IO, and matches the JIT's
	// block-transfer emitter. So derive the start address first
	result = 0;
	rbv -= popcount16(pat) << 2;

	for (i = 0; i <= 15; i++)
	{
		if ((pat >> i) & 1)
		{
#if ARM7_DEBUG_CORE
			if (i == 15) /* R15 is plus 12 from address of STM */
				LOG(("%08x: StoreDec on R15\n", R15));
#endif
			WRITE32(rbv + result * 4, GET_MODE_REGISTER(mode, i));
			result++;
		}
	}
	return result;
} /* storeDecMode */

/***************************************************************************
 *                            Main CPU Funcs
 ***************************************************************************/

#include "windows/jit_asmjit.h" // asmjit JIT controller C API (no-op unless PINMAME_JIT_ASMJIT)
#ifdef PINMAME_JIT_ASMJIT
// Instruction fetch used by the asmjit translator
static uint32_t arm7_aj_fetch(uint32_t pc) { return cpu_readop32(pc); }
// Real memory read/write thunks the asmjit JIT calls from translated blocks. They MUST
// go through the interpreter's READ*/WRITE* macros, NOT arm7_cpu_* directly: an AT91
// build (at91.c) #defines those macros to at91_cpu_*, which route the on-chip peripheral
// region (addr >= 0xFFC00000) to internal_read/internal_write (AIC, timers, USART, remap).
// Calling arm7_cpu_* directly would bypass that, so a JIT peripheral access (e.g. the AIC
// EOICR store that ends an IRQ) would never reach the device. Via the macros the JIT and
// interpreter share one memory path per TU (arm7_cpu_* for plain ARM7, at91_cpu_* for AT91).
// Uniform uint32_t signatures keep the call ABI uniform; static (arm7core.c is #included
// into multiple CPU TUs); wired via arm7_aj_set_mem_callbacks
static uint32_t arm7_aj_r8 (uint32_t addr) { return READ8((int)addr); }
static uint32_t arm7_aj_r16(uint32_t addr) { const uint32_t v = (data16_t)READ16((int)(addr & ~1u)); return (addr & 1) ? rotr_32(v, 8) : v; } // odd: as HandleHalfWordDT's LDRH
static uint32_t arm7_aj_r32(uint32_t addr) { return READ32((int)addr); }
// Each store also invalidates any translated block covering the written address
// (self-modifying code). The interpreter does this in HandleMemSingle for STR; the
// JIT executes stores through these thunks instead, so the invalidation must happen
// here too -- otherwise a store into already-translated code leaves a stale block
static void     arm7_aj_w8 (uint32_t addr, uint32_t data) { WRITE8 ((int)addr, (data8_t)data);  arm7_aj_untranslate((ArmAsmjitCtl *)ARM7.ajit, addr); }
static void     arm7_aj_w16(uint32_t addr, uint32_t data) { WRITE16((int)addr, (data16_t)data); arm7_aj_untranslate((ArmAsmjitCtl *)ARM7.ajit, addr); }
static void     arm7_aj_w32(uint32_t addr, uint32_t data) { WRITE32((int)addr, (data32_t)data); arm7_aj_untranslate((ArmAsmjitCtl *)ARM7.ajit, addr); }

// Exception return (MOVS PC / SUBS PC,LR,...), called by translated blocks:
// restore CPSR from the current mode's SPSR, switch banks, set the new PC
// (bits 1:0 ignored), and run the IRQ check -- exactly the interpreter's
// HandleALU S=1/Rd=R15 sequence. Returns the FINAL PC (ARM7_CHECKIRQ may have
// vectored), which the block returns to the exec loop as the resume address
static uint32_t arm7_aj_exc_return(uint32_t newpc)
{
	// no SPSR in User or System mode: leave the CPSR alone (see HandleALU / HandleLDMS_ModeChange)
	if (GET_MODE != eARM7_MODE_USER && GET_MODE != eARM7_MODE_SYS)
	{
		SET_CPSR(sanitize_cpsr_mode(GET_REGISTER(SPSR)));
		SwitchMode(GET_MODE);
	}
	R15 = newpc & ~3;
	ARM7_CHECKIRQ;
	return R15;
}

// Set to 1 by a translated block when it exits after a memory access or an MSR that
// made an abort/IRQ/FIQ due; it ends a chain, so the exec loop's exception check
// vectors before the next block. Transient: set by the block, cleared by the exec loop
static data8_t arm7_aj_irq_flag = 0;
// Install the thunks into a controller. Defined here (where the thunks live) and
// called from the CPU-specific init (e.g. at91_init_jit). Its address is taken in
// arm7_core_init so this wrapper -- and hence all six thunks -- count as "used" in
// every TU that #includes arm7core.c (arm7.c as well as at91.c), avoiding
// unused-static warnings in cores that don't create a JIT controller
static void arm7_aj_wire_mem(void *ctl)
{
	arm7_aj_set_mem_callbacks((ArmAsmjitCtl *)ctl, arm7_aj_r8, arm7_aj_r16, arm7_aj_r32, arm7_aj_w8, arm7_aj_w16, arm7_aj_w32);
	// Abort/IRQ hooks (legacy gen_test_abort/gen_test_irq parity): after a memory access or
	// an MSR a translated block exits to the emulator when an abort/IRQ/FIQ is due, so it
	// vectors at the same instruction boundary as in the interpreter
	arm7_aj_set_irq_hooks((ArmAsmjitCtl *)ctl, (const void *)&arm7_check_irq_state,
		(const void *)&ARM7.pendingAbtD, (const void *)&ARM7.pendingIrq, (const void *)&ARM7.pendingFiq, (const void *)&arm7_aj_irq_flag);
	// MRS/MSR support: translated blocks call the interpreter's own PSR-transfer
	// handler with the raw instruction word, so semantics (SPSR banking, field
	// masks, SwitchMode) are identical to interpreted execution by construction
	arm7_aj_set_psr_transfer((ArmAsmjitCtl *)ctl, (const void *)&HandlePSRTransfer);
	// MOVS PC / SUBS PC (exception return) support: SPSR restore + bank switch +
	// IRQ check, mirroring the interpreter's HandleALU S=1/Rd=R15 path
	arm7_aj_set_exc_return((ArmAsmjitCtl *)ctl, (const void *)&arm7_aj_exc_return);
	// Cycle counter for arm7_aj_run, which charges ARM7_ICOUNT internally --
	// the exec loop no longer subtracts -- enabling block chaining (see
	// dispatcher in jit_asmjit.cpp)
	arm7_aj_set_icount((ArmAsmjitCtl *)ctl, &ARM7_ICOUNT);
#if defined(MAME_DEBUG) || (defined(USE_MAME_TIMERS) && !USE_MAME_TIMERS)
	// Per-instruction debug / accuracy-hook builds must regain control between
	// blocks: no chaining (each arm7_aj_run call executes a single block)
	arm7_aj_set_chaining((ArmAsmjitCtl *)ctl, 0);
#endif
}
#endif

//CPU INIT
static void arm7_core_init(const char *cpuname)
{
	int cpu = cpu_getactivecpu(),i;
	char buf[8];
	for (i=0; i<kNumRegisters; i++) {
		sprintf(buf,"R%d",i);
		state_save_register_UINT32(cpuname, cpu, buf, &ARMREG(i), 4);
	}
	state_save_register_UINT8(cpuname, cpu, "IRQ", &ARM7.pendingIrq, 1);
	state_save_register_UINT8(cpuname, cpu, "FIQ", &ARM7.pendingFiq, 1);
	state_save_register_UINT8(cpuname, cpu, "ABTD", &ARM7.pendingAbtD, 1);
	state_save_register_UINT8(cpuname, cpu, "ABTP", &ARM7.pendingAbtP, 1);
	state_save_register_UINT8(cpuname, cpu, "UND", &ARM7.pendingUnd, 1);
	state_save_register_UINT8(cpuname, cpu, "SWI", &ARM7.pendingSwi, 1);
	// bank-swap anchor must travel with the register file: it says which mode's
	// banked registers currently occupy the active window (see SwitchMode)
	state_save_register_INT32(cpuname, cpu, "PREVMODE", &ARM7.prev_cpsr_mode, 1);

	// create the JIT translator
	ARM7.jit = jit_create(&ARM7_ICOUNT);
	jit_set_mem_callbacks(
		ARM7.jit,
		PTR_READ8, PTR_READ16, PTR_READ32,
		PTR_WRITE8, PTR_WRITE16, PTR_WRITE32);

	// asmjit JIT controller: create the POINTER here (empty range), so it is captured
	// in the post-reset CPU-context snapshot and survives set_context (which
	// memcpy's the whole register struct). The opcode RANGE is configured later by
	// the CPU-specific init (e.g. at91_init_jit) via arm7_aj_set_range, which mutates
	// this object WITHOUT changing the pointer
#ifdef PINMAME_JIT_ASMJIT
	ARM7.ajit = arm7_aj_create(0, 0);
	(void)&arm7_aj_wire_mem; // keep the JIT mem thunks "used" in every TU including this file
#else
	ARM7.ajit = 0;
#endif
}

//CPU EXIT
static void arm7_core_exit(void)
{
	jit_delete(&ARM7.jit);
#ifdef PINMAME_JIT_ASMJIT
	arm7_aj_delete((ArmAsmjitCtl *)ARM7.ajit);
	ARM7.ajit = 0;
#endif
}

//CPU RESET
static void arm7_core_reset(void *param)
{
	/* save the JIT objects, so that we don't lose them when clearing the registers */
	struct jit_ctl *jit = ARM7.jit;
	void *ajit = ARM7.ajit;

	/* reset the machine registers */
	memset(&ARM7, 0, sizeof(ARM7));

	/*
	 *   Reset the JIT and restore our context pointer to it.  We have to
	 *   reset the JIT because resetting the ARM emulation restores the boot
	 *   RAM, which invalidates any translated code.
	 */
	jit_reset(jit);
	ARM7.jit = jit;
	ARM7.ajit = ajit;
#ifdef PINMAME_JIT_ASMJIT
	arm7_aj_reset((ArmAsmjitCtl *)ajit);
	// Reset restores the boot RAM (un-remaps page 0), so disable the JIT again until
	// the next RAM->page-0 remap re-enables it -- never translate pre-remap boot code
	arm7_aj_set_enabled((ArmAsmjitCtl *)ajit, 0);
#endif

	/* start up in SVC mode with interrupts disabled. */
	SwitchMode(eARM7_MODE_SVC);
	SET_CPSR(GET_CPSR | I_MASK | F_MASK);
	R15 = 0;
	//change_pc(R15);
}

//Execute used to be here.. moved to separate file (arm7exec.c) to be included by cpu cores separately

//CPU CHECK IRQ STATE
//Note: couldn't find any exact cycle counts for most of these exceptions
static void arm7_check_irq_state(void)
{
	data32_t cpsr = GET_CPSR;	/* save current CPSR */
	data32_t pc = R15+4;		/* save old pc (already incremented in pipeline) */;

	/* Exception priorities:

		Reset
		Data abort
		FIRQ
		IRQ
		Prefetch abort
		Undefined instruction
		Software Interrupt
	*/

	//Data Abort
	if (ARM7.pendingAbtD) {
		SwitchMode(eARM7_MODE_ABT);				/* Set ABT mode so PC is saved to correct R14 bank */
		SET_REGISTER( 14, pc - 8 + 8);			/* save PC to R14 */
		SET_REGISTER( SPSR, cpsr );				/* Save current CPSR */
		SET_CPSR(GET_CPSR | I_MASK);			/* Mask IRQ */
		SET_CPSR(GET_CPSR & ~T_MASK);
		R15 = 0x10;								/* IRQ Vector address */
		ARM7.pendingAbtD = 0;
		/* Exception entry takes 2S + 1N cycles (pipeline refill from the vector).
		   Charged here (single vectoring point) so the interpreter and the
		   JIT path account identically. Only the ASYNCHRONOUS exceptions (aborts, FIQ, IRQ)
		   are charged: SWI and undefined below are charged as instructions by the dispatch loop (3 resp. 4 cycles),
		   which per the datasheet IS their exception-entry cost */
		ARM7_ICOUNT -= 3;
		return;
	}

	//FIRQ
	if (ARM7.pendingFiq && (cpsr & F_MASK)==0) {
		//ARM7.pendingFiq = 0;
		SwitchMode(eARM7_MODE_FIQ);				/* Set FIQ mode so PC is saved to correct R14 bank */
		SET_REGISTER( 14, pc - 4 + 4);			/* save PC to R14 */
		SET_REGISTER( SPSR, cpsr );				/* Save current CPSR */
		SET_CPSR(GET_CPSR | I_MASK | F_MASK);	/* Mask both IRQ & FIRQ*/
		SET_CPSR(GET_CPSR & ~T_MASK);
		R15 = 0x1c;								/* IRQ Vector address */
		ARM7_ICOUNT -= 3;						/* exception entry: 2S + 1N (see data abort above) */
		return;
	}

	//IRQ
	if (ARM7.pendingIrq && (cpsr & I_MASK)==0) {
		//ARM7.pendingIrq = 0;
		SwitchMode(eARM7_MODE_IRQ);				/* Set IRQ mode so PC is saved to correct R14 bank */
		SET_REGISTER( 14, pc - 4 + 4);			/* save PC to R14 */
		SET_REGISTER( SPSR, cpsr );				/* Save current CPSR */
		SET_CPSR(GET_CPSR | I_MASK);			/* Mask IRQ */
		SET_CPSR(GET_CPSR & ~T_MASK);
		R15 = 0x18;								/* IRQ Vector address */
		ARM7_ICOUNT -= 3;						/* exception entry: 2S + 1N (see data abort above) */
		return;
	}

	//Prefetch Abort
	if (ARM7.pendingAbtP) {
		SwitchMode(eARM7_MODE_ABT);				/* Set ABT mode so PC is saved to correct R14 bank */
		SET_REGISTER( 14, pc - 4 + 4);			/* save PC to R14 */
		SET_REGISTER( SPSR, cpsr );				/* Save current CPSR */
		SET_CPSR(GET_CPSR | I_MASK);			/* Mask IRQ */
		SET_CPSR(GET_CPSR & ~T_MASK);
		R15 = 0x0c;								/* IRQ Vector address */
		ARM7.pendingAbtP = 0;
		ARM7_ICOUNT -= 3;						/* exception entry: 2S + 1N (see data abort above) */
		return;
	}

	//Undefined instruction
	if (ARM7.pendingUnd) {
		SwitchMode(eARM7_MODE_UND);				/* Set UND mode so PC is saved to correct R14 bank */
		//if (T_IS_SET(GET_CPSR))
		//{
			//SET_REGISTER( 14, pc - 4 + 2);		/* save PC to R14 */
		//}
		//else
		{
			SET_REGISTER( 14, pc - 4 + 4 - 4);	/* save PC to R14 */
		}
		SET_REGISTER( SPSR, cpsr );				/* Save current CPSR */
		SET_CPSR(GET_CPSR | I_MASK);			/* Mask IRQ */
		SET_CPSR(GET_CPSR & ~T_MASK);
		R15 = 0x04;								/* IRQ Vector address */
		ARM7.pendingUnd = 0;
		return;
	}

	//Software Interrupt
	if (ARM7.pendingSwi) {
		SwitchMode(eARM7_MODE_SVC);				/* Set SVC mode so PC is saved to correct R14 bank */
		//if (T_IS_SET(GET_CPSR))
		//{
			//SET_REGISTER( 14, pc - 4 + 2);		/* save PC to R14 */
		//}
		//else
		{
			SET_REGISTER( 14, pc - 4 + 4);       /* save PC to R14 */
		}	
		SET_REGISTER( SPSR, cpsr );				/* Save current CPSR */
		SET_CPSR(GET_CPSR | I_MASK);            /* Mask IRQ */
		SET_CPSR(GET_CPSR & ~T_MASK);           /* Go to ARM mode */
		R15 = 0x08;								/* IRQ Vector address */
		ARM7.pendingSwi = 0;
		return;
	}
}

//CPU - SET IRQ LINE
static void arm7_core_set_irq_line(int irqline, int state)
{
	switch (irqline) {

	case ARM7_IRQ_LINE: /* IRQ */
		ARM7.pendingIrq = (state & 1);
		break;

	case ARM7_FIRQ_LINE: /* FIRQ */
		ARM7.pendingFiq = (state & 1);
		break;

	case ARM7_ABORT_EXCEPTION:
		ARM7.pendingAbtD= (state & 1);
		break;
	case ARM7_ABORT_PREFETCH_EXCEPTION:
		ARM7.pendingAbtP= (state & 1);
		break;

	case ARM7_UNDEFINE_EXCEPTION:
		ARM7.pendingUnd= (state & 1);
		break;
	}

	ARM7_CHECKIRQ;
}

/***************************************************************************
 *                            OPCODE HANDLING
 ***************************************************************************/

// No co-processor answers (the AT91 has none): the ARM7TDMI then takes the undefined instruction trap.
// The caller advances R15 as usual, and the exec loop's exception check vectors (R14 = insn + 4)
static void HandleCoProcAbsent(void)
{
#if ARM7_DEBUG_CORE
	LOG(("%08x: Co-Processor instruction executed, but no callback defined!\n",R15));
#endif
	ARM7.pendingUnd = 1;
	ARM7_ICOUNT -= 1;	//undefined takes 4 cycles (page 77)
}

// Co-Processor Data Operation
static void HandleCoProcDO(data32_t insn)
{
	// This instruction simply instructs the co-processor to do something, no data is returned to ARM7 core
	if(arm7_coproc_do_callback)
		arm7_coproc_do_callback(insn,0,0);		//simply pass entire opcode to callback - since data format is actually dependent on co-proc implementation
	else
		HandleCoProcAbsent();
}

//Co-Processor Register Transfer - To/From Arm to Co-Proc
static void HandleCoProcRT(data32_t insn)
{
	/* xxxx 1110 oooL nnnn dddd cccc ppp1 mmmm */

	// Load (MRC) data from Co-Proc to ARM7 register
	if( insn&0x00100000 )		//Bit 20 = Load or Store
		{
			if(arm7_coproc_rt_r_callback)
			{
				data32_t res = arm7_coproc_rt_r_callback(insn,0);	//RT Read handler must parse opcode & return appropriate result
				data32_t rd = (insn>>12)&0xf;
				// MRC with R15 as the destination writes the flags, NOT the PC (upstream MAME cd60f3a2)
				if (rd == eR15)
					SET_CPSR((GET_CPSR & ~(N_MASK|Z_MASK|C_MASK|V_MASK)) | (res & (N_MASK|Z_MASK|C_MASK|V_MASK)));
				else
					SET_REGISTER(rd,res);
			}
			else
				HandleCoProcAbsent();
		}
	// Store (MCR) data from ARM7 to Co-Proc register
	else
		{
		if(arm7_coproc_rt_w_callback)
			arm7_coproc_rt_w_callback(insn,GET_REGISTER((insn>>12)&0xf),0);
		else
			HandleCoProcAbsent();
		}
}

/*Data Transfer - To/From Arm to Co-Proc
   Loading or Storing, the co-proc function is responsible to read/write from the base register supplied + offset
   8 bit immediate value Base Offset address is << 2 to get the actual #
 
  issues - #1 - the co-proc function, needs direct access to memory reads or writes (ie, so we must send a pointer to a func)
         - #2 - the co-proc may adjust the base address (especially if it reads more than 1 word), so a pointer to the register must be used
                but the old value of the register must be restored if write back is not set..
		 - #3 - when post incrementing is used, it's up to the co-proc func. to add the offset, since the transfer
		        address supplied in that case, is simply the base. I suppose this is irrelevant if write back not set
				but if co-proc reads multiple address, it must handle the offset adjustment itself.
*/
//todo: test with valid instructions
static void HandleCoProcDT(data32_t insn)
{
	data32_t rn = (insn>>16)&0xf;
	data32_t rnv = GET_REGISTER(rn);	// Get Address Value stored from Rn 
	data32_t ornv = rnv;				// Keep value of Rn 
	data32_t off = (insn&0xff)<<2;		// Offset is << 2 according to manual
	data32_t* prn = &ARMREG(rn);		// Pointer to our register, so it can be changed in the callback

	//Pointers to read32/write32 functions
	void (*write32)(int addr, data32_t data);
	data32_t (*read32)(int addr);
	write32 = PTR_WRITE32;
	read32 = PTR_READ32;

	#if ARM7_DEBUG_CORE
		if(((insn>>16)&0xf)==15 && (insn & 0x200000))
			LOG(("%08x: Illegal use of R15 as base for write back value!\n",R15));
	#endif

	//Pre-Increment base address (IF POST INCREMENT - CALL BACK FUNCTION MUST DO IT)
	if(insn&0x1000000 && off)
	{
		//Up - Down bit
		if(insn&0x800000)
			rnv+=off; //!! rnv never used again??!
		else
			rnv-=off;
	}

	// Load (LDC) data from ARM7 memory to Co-Proc memory
	if( insn&0x00100000 )
		{
			if(arm7_coproc_dt_r_callback)
				arm7_coproc_dt_r_callback(insn,prn,read32);
			else
				HandleCoProcAbsent();
		}
	// Store (STC) data from Co-Proc to ARM7 memory
	else
		{
			if(arm7_coproc_dt_w_callback)
				arm7_coproc_dt_w_callback(insn,prn,write32);
			else
				HandleCoProcAbsent();
		}
		
	if (ARM7.pendingUnd != 0) return;

	//If writeback not used - ensure the original value of RN is restored in case co-proc callback changed value
	if((insn & 0x200000)==0)
		SET_REGISTER(rn,ornv);
}

static void HandleBranch(  data32_t insn, data8_t h_bit )
{
	data32_t off = (insn & INSN_BRANCH) << 2;
	if (h_bit)
	{
		// H goes to bit1
		off |= (insn & 0x01000000) >> 23;
	}

	/* Save PC into LR if this is a branch with link */
	if (insn & INSN_BL)
	{
		SET_REGISTER(14,R15 + 4);
	}

	/* Sign-extend the 24-bit offset in our calculations */
	if (off & 0x2000000u)
	{
		R15 -= ((~(off | 0xfc000000u)) + 1) - 8;
	}
	else
	{
		R15 += off + 8;
	}
}

static void HandleMemSingle( data32_t insn )
{
	data32_t rn, rnv, off, rd, rnv_old = 0;
	data32_t store_value;
	int is_load;

	/* Fetch the offset */
	if (insn & INSN_I)
	{
		/* Register Shift */
		off = decodeShift(insn, NULL);
	}
	else
	{
		/* Immediate Value */
		off = insn & INSN_SDT_IMM;
	}

	/* Calculate Rn, accounting for PC */
	rn = (insn & INSN_RN) >> INSN_RN_SHIFT;
	rd = (insn & INSN_RD) >> INSN_RD_SHIFT;
	is_load = (insn & INSN_SDT_L) != 0;

	// A store reads its data BEFORE the base write-back, so e.g. "STR Rn,[Rn,#off]!"
	// stores the ORIGINAL Rn (upstream MAME 1065e0e5). The manual says STR of R15
	// stores the instruction address + 12
	store_value = is_load ? 0 : ((rd == eR15) ? (R15 + 8 + 4) : GET_REGISTER(rd));

	if (insn & INSN_SDT_P)
	{
		/* Pre-indexed addressing */
		if (insn & INSN_SDT_U)
		{
			rnv = (GET_REGISTER(rn) + off);
		}
		else
		{
			rnv = (GET_REGISTER(rn) - off);
		}

		if (insn & INSN_SDT_W)
		{
		    rnv_old = GET_REGISTER(rn);
			SET_REGISTER(rn,rnv);
			//check writeback???
		}
		else if (rn == eR15)
		{
			rnv = rnv + 8;
		}
	}
	else
	{
		/* Post-indexed addressing */
		if (rn == eR15)
		{
			rnv = R15 + 8;
		}
		else
		{
			rnv = GET_REGISTER(rn);
		}
	}

	// TODO: Post-Index + Write-Back (P=0 + W=1) mode is special: it means that
	// the memory access is non-privileged regardless of processor mode.  This
	// tells the external memory manager hardware to use a user-mode address
	// even if the processor is in a privileged mode.  This isn't currently
	// implemented, and no physical hardware that MAME currently emulates uses
	// this capability of the CPU.  This would only be needed to emulate a
	// system that has a hardware memory manager that distinguishes user-mode
	// and privileged memory accesses.

	/* Do the transfer */
	if (is_load)
	{
		/* Load */
		if (insn & INSN_SDT_B)
		{
			data32_t data = READ8(rnv);
			if (ARM7.pendingAbtD == 0)
			{
				SET_REGISTER(rd, data);
			}
		}
		else
		{
			data32_t data = READ32(rnv);
			if (ARM7.pendingAbtD == 0)
			{
				if (rd == eR15)
				{
					// ARM7TDMI ignores bits 1:0 of a value loaded into the PC in ARM state (no Thumb here)
					R15 = (data & ~3) - 4;
					//LDR, PC takes 2S + 2N + 1I (5 total cycles)
					ARM7_ICOUNT -= 2;
				}
				else
				{
					SET_REGISTER(rd,data);
				}
			}
		}
	}
	else
	{
		/* Store */
		if (insn & INSN_SDT_B)
		{
			#if ARM7_DEBUG_CORE
				if(rd==eR15)
					LOG(("Wrote R15 in byte mode\n"));
			#endif

			WRITE8(rnv, (data8_t)(store_value & 0xffu));
		}
		else
		{
			#if ARM7_DEBUG_CORE
				if(rd==eR15)
					LOG(("Wrote R15 in 32bit mode\n"));
			#endif

			WRITE32(rnv, store_value); //manual says STR rd = PC, +12 (folded into store_value above)
#if JIT_ENABLED
			// This is to handle code in self-modifying color patches.
			jit_untranslate(ARM7.jit, rnv);
#endif
#ifdef PINMAME_JIT_ASMJIT
			arm7_aj_untranslate((ArmAsmjitCtl *)ARM7.ajit, rnv);
#endif
		}
		//Store takes only 2 N Cycles, so add + 1
		ARM7_ICOUNT += 1;
	}

	// If ABORT is asserted, undo the index register write-back that we did earlier - the index
	// write-back doesn't happen in the hardware version if the memory access triggers an ABORT.
	// (The write-back we're undoing only happened if in pre-indexing mode (P flag set) and
	// write-back mode (W flag set).
	//
	// If ABORT isn't asserted, and we're in post-indexing mode, write back the register.  Note
	// that write-back occurs in post-indexing mode whether or not the W flag is set.  (W+P has
	// the special meaning of "non-privileged address mode", which signals the external memory
	// manager hardware that a user-mode address should be used when the processor is in a
	// privileged mode.)
	if (ARM7.pendingAbtD != 0)
	{
		// ABORT asserted - undo the pre-indexing write-back we did earlier, if we did it at all
		if ((insn & INSN_SDT_P) && (insn & INSN_SDT_W))
		{
			SET_REGISTER(rn, rnv_old);
		}
	}
	else if (!(insn & INSN_SDT_P))
	{
		// No ABORT, and post-indexing mode - write back the index register.  Note that write-back
		// is implied by post-index mode whether or not the W flag is set.
		if (insn & INSN_SDT_U)
		{
			/* On a LOAD the write-back is applied in the pipeline, before the value is
			   read from memory, so the loaded value wins and the write-back is
			   effectively ignored. On a STORE there is no such conflict, so the base
			   is written back normally (upstream MAME cd60f3a2) */
			if (rd==rn && is_load) {
				SET_REGISTER(rn,GET_REGISTER(rd));
				//todo: check for offs... ?
			}
			else {

			#if ARM7_DEBUG_CORE
				if ((insn&INSN_SDT_W) != 0)
					LOG(("%08x:  RegisterWritebackIncrement %d %d %d\n",R15,(insn & INSN_SDT_P)!=0,(insn&INSN_SDT_W)!=0,(insn & INSN_SDT_U)!=0));
			#endif

				SET_REGISTER(rn,(rnv + off));
			}
		}
		else
		{
			/* see the LOAD/STORE note above */
			if (rd==rn && is_load) {
				SET_REGISTER(rn,GET_REGISTER(rd));
			}
			else {
				SET_REGISTER(rn,(rnv - off));

			#if ARM7_DEBUG_CORE
				if ((insn&INSN_SDT_W) != 0)
					LOG(("%08x:  RegisterWritebackDecrement %d %d %d\n",R15,(insn & INSN_SDT_P)!=0,(insn&INSN_SDT_W)!=0,(insn & INSN_SDT_U)!=0));
			#endif
			}
		}
	}
	// Can't do this here, R15 gets incremented after.
	//ARM7_CHECKIRQ;

} /* HandleMemSingle */

static void HandleHalfWordDT(data32_t insn)
{
	data32_t rn, rnv, off, rd, rnv_old = 0;
	data32_t store_value;
	int is_load;

	//Immediate or Register Offset?
	if(insn & 0x400000) {				//Bit 22 - 1 = immediate, 0 = register
		//imm. value in high nibble (bits 8-11) and lo nibble (bit 0-3)
		off = (((insn>>8)&0x0f)<<4) | (insn&0x0f);
	}
    else {
		//register
		off = GET_REGISTER(insn & 0x0f);
	}

	/* Calculate Rn, accounting for PC */
	rn = (insn & INSN_RN) >> INSN_RN_SHIFT;
	rd = (insn & INSN_RD) >> INSN_RD_SHIFT;
	is_load = (insn & INSN_SDT_L) != 0;

	// As in HandleMemSingle: a store reads its data BEFORE the base write-back
	// (upstream MAME 1065e0e5). STRH of R15 stores the instruction address + 12
	store_value = is_load ? 0 : ((rd == eR15) ? (R15 + 8 + 4) : GET_REGISTER(rd));

	if (insn & INSN_SDT_P)
	{
		/* Pre-indexed addressing */
		if (insn & INSN_SDT_U)
		{
			rnv = (GET_REGISTER(rn) + off);
		}
		else
		{
			rnv = (GET_REGISTER(rn) - off);
		}

		if (insn & INSN_SDT_W)
		{
			rnv_old = GET_REGISTER(rn);
			SET_REGISTER(rn,rnv);

		//check writeback???
		}
		else if (rn == eR15)
		{
			rnv = (rnv) + 8;
		}
	}
	else
	{
		/* Post-indexed addressing */
		if (rn == eR15)
		{
			rnv = R15 + 8;
		}
		else
		{
			rnv = GET_REGISTER(rn);
		}
	}

	/* Do the transfer */

	// TODO: Determine if post-index + write-back (P=0 + W=1) mode triggers the
	// same special user-mode memory access as in LDR/STR.  In LDR/STR, P=0 W=1
	// tells the external hardware memory manager to use user-mode addressing
	// even if the process is in privileged mode.  This isn't currently implemented
	// for ANY instructions, as we don't have any notion of user vs privileged
	// access modes for memory.  If we ever add such a feature, we *might* have
	// to include it here.  It's not clear from the ARM7 docs if this function
	// applies to the half-word instructions, but it seems possible because
	// they have the same special rule as LDR/STR that P=0 implies write-back
	// mode even if W=0.

	/* Load */
	if (insn & INSN_SDT_L)
	{
		//Signed?
		if(insn & 0x40)
		{
			data32_t newval;

			//Signed Half Word?
			if(insn & 0x20) {
				// LDRSH from an unaligned address is UNPREDICTABLE in the architecture.
				// A real ARM7TDMI reads the halfword at (rnv & ~1) and, for an ODD
				// address, shifts the sign-extended result down by 8 - so what lands in
				// Rd is the sign-extended HIGH byte of that halfword, i.e. exactly the
				// signed byte AT rnv (upstream MAME: READ16(rnv & ~1) then >>= 8)
				INT32 data = (INT32)(INT16)(data16_t)READ16(rnv & ~1);
				if (rnv & 1)
					data >>= 8;
				newval = (data32_t)data;
			}
			//Signed Byte
			else {
				data8_t databyte;
				data32_t signbyte;
				databyte = READ8(rnv) & 0xff;
				signbyte = (databyte & 0x80) ? 0xffffff : 0;
				newval = (data32_t)(signbyte<<8)|databyte;
			}

			if (ARM7.pendingAbtD == 0)
			{
			//PC?
			if(rd == eR15)
			{
				// MJR - this was newval+8, but I think that was a bug.  R15 is 8 bytes ahead
				// when used as the source register in a STORE (actually +12 with a halfword
				// store, so this was apprently doubly buggy), but this doesn't apply when it's
				// the destination of a LOAD.
				R15 = newval;
				
				//LDR(H,SH,SB) PC takes 2S + 2N + 1I (5 total cycles)
				ARM7_ICOUNT -= 2;

			}
			else
			{
				SET_REGISTER(rd,newval);
				R15 += 4;
			}
			
			}
			else
			{
				R15 += 4;
			}
		}
		//Unsigned Half Word
		else
		{
			// LDRH from an odd address is UNPREDICTABLE in the architecture; a real ARM7TDMI reads
			// the halfword at (addr & ~1) and rotates the word right by 8 (as MAME's arm7 core does)
			data32_t newval = (data16_t)READ16(rnv & ~1);
			if (rnv & 1)
				newval = rotr_32(newval, 8);
			
			if (ARM7.pendingAbtD == 0)
			{
			if (rd == eR15)
			{
				// MJR - this was newval+8, but I think that was a bug.  R15 is 8 bytes ahead
				// when used as the source register in a STORE (actually +12 with a halfword
				// store, so this was apprently doubly buggy), but this doesn't apply when it's
				// the destination of a LOAD.
				R15 = newval;
				
				// extra cycles for LDR(H,SH,SB) PC (5 total cycles)
				ARM7_ICOUNT -= 2;
			}
			else
			{
				SET_REGISTER(rd,newval);
				R15 += 4;
			}
			
			}
			else
			{
				R15 += 4;
			}
		}
	}
	/* Store, or (on ARMv5TE) the dword insns - which this ARM7TDMI core does not have */
	else
	{
		if ((insn & 0x60) == 0x40 || (insn & 0x60) == 0x60)  // LDRD / STRD
		{
			// LDRD/STRD need the DSP (E) extensions; on an ARM7TDMI these encodings are
			// UNDEFINED and must take the undefined instruction trap rather than being
			// executed as a double-word transfer (upstream MAME cd60f3a2)
			#if ARM7_DEBUG_CORE
				LOG(("%08x: LDRD/STRD on a core without the DSP extensions\n", R15));
			#endif
			if ((insn & INSN_SDT_P) && (insn & INSN_SDT_W))
			{
				SET_REGISTER(rn, rnv_old);
			}
			R15 += 4;
			ARM7.pendingUnd = 1;
			ARM7_ICOUNT -= 1;	//undefined takes 4 cycles (page 77)
			ARM7_CHECKIRQ;
			return;
		}
		/* Store */
		else
		{
			WRITE16(rnv, store_value); //manual says STR RD=PC, +12 of address (folded into store_value above)

			// if R15 is not increased then e.g. "STRH R10, [R15,#$10]" will be executed over and over again
			R15 += 4;
			//STRH takes 2 cycles, so we add + 1
			ARM7_ICOUNT += 1;
		}
	}

	// If the ABORT flag is set, UNDO any previous write-back we did to the index register.
	//
	// If the ABORT flag isn't set, and we're in post-indexing mode, do the write-back to
	// the index register.  NB: Write-back is implied by post-indexing mode, regardless
	// of the W bit setting.
	if (ARM7.pendingAbtD != 0)
	{
		if ((insn & INSN_SDT_P) && (insn & INSN_SDT_W))
		{
			SET_REGISTER(rn, rnv_old);
		}
	}
	else if (!(insn & INSN_SDT_P))
	{
		// Post-indexing mode and no ABORT - write back the updated index register.
		// This always happens in post-index mode regardless of the W flag.
		if (insn & INSN_SDT_U)
		{
			/* On a LOAD the write-back is applied in the pipeline, before the value is
			   read from memory, so the loaded value wins. On a STORE the base is
			   written back normally (upstream MAME cd60f3a2) */
			if (rd==rn && is_load) {
				SET_REGISTER(rn,GET_REGISTER(rd));
				//todo: check for offs... ?
			}
			else {

			#if ARM7_DEBUG_CORE
				if ((insn&INSN_SDT_W) != 0)
					LOG(("%08x:  RegisterWritebackIncrement %d %d %d\n",R15,(insn & INSN_SDT_P)!=0,(insn&INSN_SDT_W)!=0,(insn & INSN_SDT_U)!=0));
			#endif

				SET_REGISTER(rn,(rnv + off));
			}
		}
		else
		{
			/* see the LOAD/STORE note above */
			if (rd==rn && is_load) {
				SET_REGISTER(rn,GET_REGISTER(rd));
			}
			else {
				SET_REGISTER(rn,(rnv - off));

			#if ARM7_DEBUG_CORE
				if ((insn&INSN_SDT_W) != 0)
					LOG(("%08x:  RegisterWritebackDecrement %d %d %d\n",R15,(insn & INSN_SDT_P)!=0,(insn&INSN_SDT_W)!=0,(insn & INSN_SDT_U)!=0));
			#endif
			}
		}
	}
}

static void HandleSwap(data32_t insn)
{
	//According to manual - swap is an LDR followed by an STR and all endian rules apply
	//Process: Read original data from address pointed by Rn then store data from address
	//         pointed by Rm to Rn address, and store original data from Rn to Rd.
	// Todo: I have no valid source to verify this function works.. so it needs to be tested
	data32_t rn,rm,rd,tmp;

#if ARM7_DEBUG_CORE
	LOG(("%08x: HandleSwap called!\n", R15));
#endif

	rn = GET_REGISTER((insn>>16)&0xf);
	rm = GET_REGISTER(insn&0xf);
	rd = (insn >> 12) & 0xf;//GET_REGISTER((insn>>12)&0xf);

	#if ARM7_DEBUG_CORE
	if(rn == 15 || rm == 15 || rd == 15)
		LOG(("%08x: Illegal use of R15 in Swap Instruction\n",R15));
	#endif

	//Byte Swap?
	if(insn & 0x400000)
	{
		tmp = READ8(rn);
		WRITE8(rn, rm);
		SET_REGISTER(rd, tmp);
	}
	else
	{
		tmp = READ32(rn);
		WRITE32(rn, rm);
		SET_REGISTER(rd, tmp);
	}

	R15 += 4;
	//Instruction takes 1S+2N+1I cycles - so we subtract one more..
	ARM7_ICOUNT -=1;
}

// MSR: store val in CPSR or SPSR, masking bits according to privileges for current CPU mode.
// 'fields' is the bit mask from bits 16-19 of the instruction, specifying which bits of
// the register to set.  It's okay to just pass the whole instruction dword for this.
static void HandleMSR(int spsr, data32_t val, data32_t fields)
{
	int oldmode = GET_CPSR & MODE_FLAG;
	int reg = spsr ? SPSR : eCPSR;        //Either CPSR or SPSR
	data32_t newval;

	// User and System mode have no SPSR: an MSR to it does nothing (it wrote the CPSR before)
	if (spsr && (oldmode == eARM7_MODE_USER || oldmode == eARM7_MODE_SYS))
		return;

	// get current value of CPSR/SPSR - we'll use this as the basis for
	// any bits not affected by the MSR
	newval = GET_REGISTER(reg);
	
	// apply field code bits
	if (reg == eCPSR)
	{
		if (oldmode != eARM7_MODE_USER)
		{
			if (fields & 0x00010000)
			{
				newval = (newval & 0xffffff00) | (val & 0x000000ff);
			}
			if (fields & 0x00020000)
			{
				newval = (newval & 0xffff00ff) | (val & 0x0000ff00);
			}
			if (fields & 0x00040000)
			{
				newval = (newval & 0xff00ffff) | (val & 0x00ff0000);
			}
		}
		// status flags can be modified regardless of mode
		if (fields & 0x00080000)
		{
			// N, Z, C, V only: the ARM7TDMI (ARMv4T) has no Q bit (bit 27, ARMv5TE)
			newval = (newval & 0x00ffffff) | (val & 0xf0000000);
		}
	}
	else    // SPSR has stricter requirements
	{
		if (((GET_CPSR & 0x1f) > 0x10) && ((GET_CPSR & 0x1f) < 0x1f))
		{
			if (fields & 0x00010000)
			{
				newval = (newval & 0xffffff00) | (val & 0xff);
			}
			if (fields & 0x00020000)
			{
				newval = (newval & 0xffff00ff) | (val & 0xff00);
			}
			if (fields & 0x00040000)
			{
				newval = (newval & 0xff00ffff) | (val & 0xff0000);
			}
			if (fields & 0x00080000)
			{
				// N, Z, C, V only: no Q bit on ARMv4T
				newval = (newval & 0x00ffffff) | (val & 0xf0000000);
			}
		}
	}

#if 0
	// force valid mode
	newval |= 0x10;
#endif
	// Update the Register. An MSR to the CPSR is guest-supplied data, so a reserved mode
	// encoding has to be rejected before it reaches SwitchMode() below (the SPSR can hold
	// anything - it is sanitized on the exception return that restores it)
	if (reg == eCPSR)
	{
		newval = sanitize_cpsr_mode(newval);
		SET_CPSR(newval);
	}
	else
		SET_REGISTER(reg, newval);
	
	// Switch to new mode if changed
	if ((newval & MODE_FLAG) != oldmode)
		SwitchMode(GET_MODE);
}

// MRS: store current CPSR or SPSR value in register Rd
static void HandleMRS(int rd, int spsr)
{
	int reg = (spsr && GET_MODE != eARM7_MODE_USER) ? SPSR : eCPSR;        //Either CPSR or SPSR
	SET_REGISTER(rd, GET_REGISTER(reg));
}

static void HandlePSRTransfer( data32_t insn )
{
	int spsr = (insn & 0x400000);

	//MSR ( bit 21 set ) - Copy value to CPSR/SPSR
	if( (insn & 0x00200000) )
	{
		data32_t val;

		//Immediate Value?
		if(insn & INSN_I) {
			//Value can be specified for a Right Rotate, 2x the value specified.
			int by = (insn & INSN_OP2_ROTATE) >> INSN_OP2_ROTATE_SHIFT;
			if (by)
				val = ROR(insn & INSN_OP2_IMM, by << 1);
			else
				val = insn & INSN_OP2_IMM;
		}
		//Value from Register
		else {
			val = GET_REGISTER(insn & 0x0f);
		}
		
		// apply the update
		HandleMSR(spsr, val, insn);
	}
	//MRS ( bit 21 clear ) - Copy CPSR or SPSR to specified Register
	else
	{
		HandleMRS((insn>>12)& 0x0f, spsr);
	}
}

static void HandleALU( data32_t insn )
{
	data32_t op2, sc=0, rd, rn, opcode;
	data32_t rdn;

	// Normal Data Processing : 1S
	// Data Processing with register specified shift : 1S + 1I
	// Data Processing with PC written : 2S + 1N
	// Data Processing with register specified shift and PC written : 2S + 1N + 1I

	opcode = (insn & INSN_OPCODE) >> INSN_OPCODE_SHIFT;

	rd = 0;
	rn = 0;

	/* --------------*/
	/* Construct Op2 */
	/* --------------*/

	/* Immediate constant */
	if (insn & INSN_I)
	{
		data32_t by = (insn & INSN_OP2_ROTATE) >> INSN_OP2_ROTATE_SHIFT;
		if (by)
		{
			op2 = ROR(insn & INSN_OP2_IMM, by << 1);
			sc = op2 & SIGN_BIT;
		}
		else
		{
			op2 = insn & INSN_OP2_IMM;
			sc = GET_CPSR & C_MASK;
		}
	}
	/* Op2 = Register Value */
	else
	{
		op2 = decodeShift(insn, (insn & INSN_S) ? &sc : NULL);

		// LD TODO sc will always be 0 if this applies
		if (!(insn & INSN_S))
			sc = 0;

		// extra cycle ONLY for a register-specified shift amount (bit4=1), per the
		// 1S+1I model above - a register op2 with an immediate shift is still 1S
		if (insn & (1u << 4))
			ARM7_ICOUNT -= 1;
	}

	// LD TODO this comment is wrong
	/* Calculate Rn to account for pipelining */
	if ((opcode & 0xd) != 0xd) /* No Rn in MOV */
	{
		if ((rn = (insn & INSN_RN) >> INSN_RN_SHIFT) == eR15)
		{
			int addpc = ((insn&INSN_I)?8:(insn&0x10u)?12:8);
			#if ARM7_DEBUG_CORE
				LOG(("%08x:  Pipelined R15 (Shift %d)\n",R15,addpc));
			#endif
			//rn=R15+8;
			rn=R15+addpc;
		}
		else
		{
			rn = GET_REGISTER(rn);
		}
	}

	/* Perform the operation */
			
	switch (opcode)
	{
	/* Arithmetic operations */
	case OPCODE_SBC:
		rd = (rn - op2 - ((GET_CPSR & C_MASK) ? 0 : 1));
		HandleALUSubFlags(rd, rn, op2);
		break;
	case OPCODE_CMP:
	case OPCODE_SUB:
		rd = (rn - op2);
		HandleALUSubFlags(rd, rn, op2);
		break;
	case OPCODE_RSC:
		rd = (op2 - rn - ((GET_CPSR & C_MASK) ? 0 : 1));
		HandleALUSubFlags(rd, op2, rn);
		break;
	case OPCODE_RSB:
		rd = (op2 - rn);
		HandleALUSubFlags(rd, op2, rn);
		break;
	case OPCODE_ADC:
		rd = (rn + op2 + ((GET_CPSR & C_MASK) >> C_BIT));
		HandleALUAddFlags(rd, rn, op2);
		break;
	case OPCODE_CMN:
	case OPCODE_ADD:
		rd = (rn + op2);
		HandleALUAddFlags(rd, rn, op2);
		break;

	/* Logical operations */
	case OPCODE_AND:
	case OPCODE_TST:
		rd = rn & op2;
		HandleALULogicalFlags(rd, sc);
		break;
	case OPCODE_BIC:
		rd = rn & ~op2;
		HandleALULogicalFlags(rd, sc);
		break;
	case OPCODE_TEQ:
	case OPCODE_EOR:
		rd = rn ^ op2;
		HandleALULogicalFlags(rd, sc);
		break;
	case OPCODE_ORR:
		rd = rn | op2;
		HandleALULogicalFlags(rd, sc);
		break;
	case OPCODE_MOV:
		rd = op2;
		HandleALULogicalFlags(rd, sc);
		break;
	case OPCODE_MVN:
		rd = (~op2);
		HandleALULogicalFlags(rd, sc);
		break;
	}

	/* Put the result in its register if not one of the test only opcodes (TST,TEQ,CMP,CMN) */
	rdn = (insn & INSN_RD) >> INSN_RD_SHIFT;
	if ((opcode & 0xc) != 0x8)
	{
		//If Rd = R15, but S Flag not set, Result is placed in R15, but CPSR is not affected (page 44)
		if (rdn == eR15 && !(insn & INSN_S))
		{
			// ARM7TDMI ignores bits 1:0 of a result written to the PC in ARM state (no Thumb here)
			R15 = rd & ~3;

			// extra cycles (PC written)
			ARM7_ICOUNT -= 2;
		}
		else
		{
			//Rd = 15 and S Flag IS set, Result is placed in R15, and current mode SPSR moved to CPSR
			if (rdn==eR15) {

				// When Rd is R15 and the S flag is set the result of the operation is placed in R15 and the SPSR corresponding to
				// the current mode is moved to the CPSR. This allows state changes which automatically restore both PC and
				// CPSR. --> This form of instruction should not be used in User mode. <--

				// User and System mode have no SPSR: the S-bit write to R15 is
				// UNPREDICTABLE there, so leave the CPSR alone (upstream MAME cd60f3a2)
				if (GET_MODE != eARM7_MODE_USER && GET_MODE != eARM7_MODE_SYS)
				{
					// Update CPSR from SPSR
					SET_CPSR(sanitize_cpsr_mode(GET_REGISTER(SPSR)));
					SwitchMode(GET_MODE);
				}

				// PC bits 1:0 ignored in ARM state, as above (the restored CPSR can't set the T bit - Thumb is not implemented in this core)
				R15 = rd & ~3;

				// extra cycles (PC written)
				ARM7_ICOUNT -= 2;

				/* IRQ masks may have changed in this instruction */
				ARM7_CHECKIRQ;
			}
			else
				/* S Flag is set - Write results to register & update CPSR (which was already handled using HandleALU flag macros) */
				SET_REGISTER(rdn,rd);
		}
	} 
	//SJE: Don't think this applies any more.. (see page 44 at bottom)
	/* TST & TEQ can affect R15 (the condition code register) with the S bit set */
	else if (rdn==eR15)
	{
		if (insn & INSN_S) {
			#if ARM7_DEBUG_CORE
				LOG(("%08x: TST class on R15 s bit set\n",R15));
			#endif
			// Rd is SBZ for the compare instructions in the 32-bit architectures
			// (UNPREDICTABLE otherwise): the flags were set normally above and R15
			// is left alone - it must NOT be loaded with the discarded ALU result
			// (upstream MAME cd60f3a2)

			/* IRQ masks may have changed in this instruction */
			ARM7_CHECKIRQ;
		}
		else
		{
			#if	ARM7_DEBUG_CORE
				LOG(("%08x: TST class on R15 no s bit set\n",R15));
			#endif
		}
		
		// extra cycles (PC written)
		ARM7_ICOUNT -= 2;
	}
	
	// compensate for the -3 at the end
	ARM7_ICOUNT += 2;
}

static void HandleMul( data32_t insn)
{
	UINT32 r, rm, rs;

	// MUL takes 1S + mI and MLA 1S + (m+1)I cycles to execute, where S and I are as
	// defined in 6.2 Cycle Types on page 6-2.
	// m is the number of 8 bit multiplier array cycles required to complete the
	// multiply, which is controlled by the value of the multiplier operand
	// specified by Rs.

	rm = GET_REGISTER(insn & INSN_MUL_RM);
	rs = GET_REGISTER((insn & INSN_MUL_RS) >> INSN_MUL_RS_SHIFT);

	/* Do the basic multiply of Rm and Rs */
	r = rm * rs;

	#if ARM7_DEBUG_CORE
	if( 
	    ((insn&INSN_MUL_RM)==0xf) || 
		(((insn&INSN_MUL_RS)>>INSN_MUL_RS_SHIFT )==0xf) ||
		(((insn&INSN_MUL_RN)>>INSN_MUL_RN_SHIFT)==0xf)
	   )
		LOG(("%08x:  R15 used in mult\n",R15));
	#endif

	/* Add on Rn if this is a MLA */
	if (insn & INSN_MUL_A)
	{
		r += GET_REGISTER((insn & INSN_MUL_RN) >> INSN_MUL_RN_SHIFT);
		// extra cycle for MLA
		ARM7_ICOUNT -= 1;
	}

	/* Write the result */
	SET_REGISTER((insn&INSN_MUL_RD)>>INSN_MUL_RD_SHIFT,r);

	/* Set N and Z if asked */
	if( insn & INSN_S )
	{
		SET_CPSR ( (GET_CPSR &~ (N_MASK | Z_MASK)) | HandleALUNZFlags(r));
	}

	// m = 1 when bits 31-8 of the multiplier are all 0 or all 1, 2 for bits 31-16, 3 for bits
	// 31-24, else 4: complementing a negative value turns "all 1" into "all 0"
	if (rs & SIGN_BIT) rs = ~rs;
	if (rs < 0x00000100) ARM7_ICOUNT -= 1 + 1;
	else if (rs < 0x00010000) ARM7_ICOUNT -= 1 + 2;
	else if (rs < 0x01000000) ARM7_ICOUNT -= 1 + 3;
	else ARM7_ICOUNT -= 1 + 4;

	ARM7_ICOUNT += 3;
}

//todo: add proper cycle counts
static void HandleSMulLong( data32_t insn)
{
	INT32 rm, rs;
	data32_t rhi,rlo;
	INT64 res;

	// MULL takes 1S + (m+1)I and MLAL 1S + (m+2)I cycles to execute, where m is the
	// number of 8 bit multiplier array cycles required to complete the multiply, which is
	// controlled by the value of the multiplier operand specified by Rs.

	rm  = (INT32)GET_REGISTER(insn&0xf);
	rs  = (INT32)GET_REGISTER(((insn>>8)&0xf));
	rhi = (insn>>16)&0xf;
	rlo = (insn>>12)&0xf;

	#if ARM7_DEBUG_CORE
		if( ((insn&0xf) == 15) || (((insn>>8)&0xf) == 15) || (((insn>>16)&0xf) == 15) || (((insn>>12)&0xf) == 15) )
			LOG(("%08x: Illegal use of PC as a register in SMULL opcode\n",R15));
	#endif

	/* Perform the multiplication */
	res = (INT64)rm * rs;

	/* Add on Rn if this is a MLA */
	if (insn & INSN_MUL_A)
	{
		INT64 acum = (INT64)((((INT64)(GET_REGISTER(rhi)))<<32) | GET_REGISTER(rlo));
		res += acum;
		// extra cycle for MLA
		ARM7_ICOUNT -= 1;
	}

	/* Write the result (upper dword goes to RHi, lower to RLo) */
	SET_REGISTER(rhi, res>>32);
	SET_REGISTER(rlo, res & 0xFFFFFFFF);
	
	/* Set N and Z if asked */
	if( insn & INSN_S )
	{
		SET_CPSR ( (GET_CPSR &~ (N_MASK | Z_MASK)) | HandleLongALUNZFlags(res));
	}

	if (rs < 0) rs = ~rs;	// m as in HandleMul
	if ((UINT32)rs < 0x00000100u) ARM7_ICOUNT -= 1 + 1 + 1;
	else if ((UINT32)rs < 0x00010000u) ARM7_ICOUNT -= 1 + 2 + 1;
	else if ((UINT32)rs < 0x01000000u) ARM7_ICOUNT -= 1 + 3 + 1;
	else ARM7_ICOUNT -= 1 + 4 + 1;

	ARM7_ICOUNT += 3;
}

//todo: add proper cycle counts
static void HandleUMulLong( data32_t insn)
{
	UINT32 rm, rs;
	data32_t rhi,rlo;
	UINT64 res;

	// MULL takes 1S + (m+1)I and MLAL 1S + (m+2)I cycles to execute, where m is the
	// number of 8 bit multiplier array cycles required to complete the multiply, which is
	// controlled by the value of the multiplier operand specified by Rs.

	rm  = (UINT32)GET_REGISTER(insn&0xf);
	rs  = (UINT32)GET_REGISTER(((insn>>8)&0xf));
	rhi = (insn>>16)&0xf;
	rlo = (insn>>12)&0xf;

	#if ARM7_DEBUG_CORE
		if( ((insn&0xf) == 15) || (((insn>>8)&0xf) == 15) || (((insn>>16)&0xf) == 15) || (((insn>>12)&0xf) == 15) )
			LOG(("%08x: Illegal use of PC as a register in SMULL opcode\n",R15));
	#endif

	/* Perform the multiplication */
	res = (UINT64)rm * rs;

	/* Add on Rn if this is a MLA */
	if (insn & INSN_MUL_A)
	{
		UINT64 acum = (UINT64)((((UINT64)(GET_REGISTER(rhi)))<<32) | GET_REGISTER(rlo));
		res += acum;
		// extra cycle for MLA
		ARM7_ICOUNT -= 1;
	}

	/* Write the result (upper dword goes to RHi, lower to RLo) */
	SET_REGISTER(rhi, res>>32);
	SET_REGISTER(rlo, res & 0xFFFFFFFF);
	
	/* Set N and Z if asked */
	if( insn & INSN_S )
	{
		SET_CPSR ( (GET_CPSR &~ (N_MASK | Z_MASK)) | HandleLongALUNZFlags(res));
	}

	if (rs < 0x00000100) ARM7_ICOUNT -= 1 + 1 + 1;
	else if (rs < 0x00010000) ARM7_ICOUNT -= 1 + 2 + 1;
	else if (rs < 0x01000000) ARM7_ICOUNT -= 1 + 3 + 1;
	else ARM7_ICOUNT -= 1 + 4 + 1;

	ARM7_ICOUNT += 3;
}

// LDMS Mode Change.  An LDM instruction with the S bit set and R15 in the
// transfer list triggers a mode change by loading SPSR_<mode> into CPSR at
// the same time that R15 is loaded.  This handles the operation.  Note
// that we ignore this if in user mode.  This isn't allowed by privilege
// rules, and it's non-sensical in that no SPSR exists in user mode.
static void HandleLDMS_ModeChange(void)
{
	// User and System mode have no SPSR: an LDM with PC and the S bit is
	// UNPREDICTABLE there, so leave the CPSR alone (upstream MAME cd60f3a2)
	if (GET_MODE != eARM7_MODE_USER && GET_MODE != eARM7_MODE_SYS)
	{
		SET_CPSR(sanitize_cpsr_mode(GET_REGISTER(SPSR)));
		SwitchMode(GET_MODE);
	}
}

// "A LDM will always overwrite the updated base if the base is in the list" - but that only
// holds when the list really loads the SAME PHYSICAL register as the base.
//
// In a user bank transfer (LDM ^ with the S bit and R15 NOT in the list) executed from a
// privileged mode, the list loads the USER copies of the registers. If the base is one of the
// registers banked by the current mode (R13/R14, or R8-R14 in FIQ) it is then a different
// physical register: the load does NOT clobber it, and the write-back has to happen as usual.
// The classic exception-return pair "LDMFD R13!,{R0-R14}^ / LDMFD R13!,{R15}^" depends on this -
// the second load must see the stack pointer updated by the first (upstream MAME da1b03d6).
//
// "Does the list load the base?" is exactly "does the USER copy of rb alias the register the
// base names in the current mode?", which is what ModeRegisterIsActive() answers - and it is
// the very same test the transfer itself uses to pick its destination, so the two cannot
// disagree.  That also covers User and System mode for free: there the user bank IS the active
// bank, so every register aliases and the base is loaded as in a plain LDM (LDM ^ from user mode
// is UNPREDICTABLE anyway).
//
// Returns nonzero if the transfer loads the base register (so the write-back must be suppressed).
static int ldm_loads_base(data32_t insn, data32_t rb)
{
	if (((insn >> rb) & 1) == 0)
		return 0;						// base isn't in the transfer list at all

	// (rb == 15 cannot reach the test below: it would need bit 15 both set - to get past the
	// check above - and clear, for this to be a user bank transfer)
	if ((insn & INSN_BDT_S) && ((insn & 0x8000) == 0))
		return ModeRegisterIsActive(eARM7_MODE_USER, rb);	// user bank transfer

	return 1;
}

static void HandleMemBlock( data32_t insn)
{
	data32_t rb = (insn & INSN_RN) >> INSN_RN_SHIFT;
	data32_t rbp = GET_REGISTER(rb);
	int result;

	// An empty register list is UNPREDICTABLE, and NOT a no-op: real cores write the
	// base back by 0x40 as if all 16 registers had been transferred, and ARMv4 cores
	// (ARM7TDMI) also transfer R15 through the first slot (upstream MAME cd60f3a2)
	if ((insn & 0xffff) == 0)
	{
		data32_t addr = (insn & INSN_BDT_U)
			? (rbp + ((insn & INSN_BDT_P) ? 4 : 0))
			: (rbp - ((insn & INSN_BDT_P) ? 0x40 : 0x3c));
		#if ARM7_DEBUG_CORE
			LOG(("%08x: %s with an empty register list\n", R15, (insn & INSN_BDT_L) ? "LDM" : "STM"));
		#endif
		if (insn & INSN_BDT_L)
		{
			data32_t data = READ32(addr & ~3);
			if (ARM7.pendingAbtD == 0)
				R15 = (data & ~3) - 4;	// PC bits 1:0 ignored in ARM state; -4 because the dispatcher adds 4
			// as for a single-register LDM: nS + 1N + 1I with n = 1
			ARM7_ICOUNT -= 3;
		}
		else
		{
			// (no jit_untranslate here, matching the normal storeInc/storeDec STM paths)
			WRITE32(addr & ~3, R15 + 12);
			// as for a single-register STM: (n-1)S + 2N with n = 1
			ARM7_ICOUNT -= 2;
		}
		if ((insn & INSN_BDT_W) && (ARM7.pendingAbtD == 0))
			SET_REGISTER(rb, (insn & INSN_BDT_U) ? (rbp + 0x40) : (rbp - 0x40));

		// cancel the -3 the dispatch loop applies to every instruction
		ARM7_ICOUNT += 3;
		return;
	}

#if ARM7_DEBUG_CORE
	if(rbp & 3)
		LOG(("%08x: Unaligned Mem Transfer @ %08x\n",R15,rbp));
#endif

	// Normal LDM instructions take nS + 1N + 1I and LDM PC takes (n+1)S + 2N + 1I
	// incremental cycles, where S,N and I are as defined in 6.2 Cycle Types on page 6-2.
	// STM instructions take (n-1)S + 2N incremental cycles to execute, where n is the
	// number of words transferred.

	if (insn & INSN_BDT_L)
	{
		/* Loading */
		if (insn & INSN_BDT_U)
		{
			/* Incrementing */
			if (!(insn & INSN_BDT_P))
			{
				rbp = rbp + (- 4);
			}

			//S Flag Set, but R15 not in list = User Bank Transfer
			if(insn & INSN_BDT_S && ((insn & 0x8000)==0))
			{
				// !! actually switching to user mode triggers a section permission fault in Happy Fish 302-in-1 (BP C0030DF4, press F5 ~16 times) !!
				// set to user mode - then do the transfer, and set back
				//int curmode = GET_MODE;
				//SwitchMode(eARM7_MODE_USER);
			#if ARM7_DEBUG_CORE
				LOG(("%08x: User Bank Transfer not fully tested - please check if working properly!\n", R15));
			#endif
				result = loadIncMode(insn & 0xffff, rbp, insn & INSN_BDT_S, eARM7_MODE_USER);
				//todo - not sure if Writeback occurs on User registers also.. 
				//SwitchMode(curmode);
			}
			else
				result = loadIncMode(insn & 0xffff, rbp, insn & INSN_BDT_S, GET_MODE);

			if ((insn & INSN_BDT_W) && (ARM7.pendingAbtD == 0))
			{
				#if ARM7_DEBUG_CORE
					if(rb==15)
						LOG(("%08x:  Illegal LDRM writeback to r15\n",R15));
				#endif
				// "A LDM will always overwrite the updated base if the base is in the list." (see ldm_loads_base)
				// GBA "V-Rally 3" expects R0 not to be overwritten with the updated base value [BP 8077B0C]
				if (!ldm_loads_base(insn, rb))
				{
					SET_REGISTER(rb,GET_REGISTER(rb)+result*4);
				}
			}

			//R15 included? (NOTE: CPSR restore must occur LAST otherwise wrong registers restored!)
			if ((insn & 0x8000) && (ARM7.pendingAbtD == 0)) {
				R15-=4;		//SJE: Remove 4, since we're adding +4 after this code executes
				// S - Flag Set? Signals transfer of current mode SPSR->CPSR
				if((insn & INSN_BDT_S) && GET_MODE != eARM7_MODE_USER)
					HandleLDMS_ModeChange();

				//LDM PC - takes 2 extra cycles
				ARM7_ICOUNT -=2;
			}			
		}
		else
		{
			/* Decrementing */
			if (!(insn & INSN_BDT_P))
			{
				rbp = rbp - (- 4);
			}

			//S Flag Set, but R15 not in list = User Bank Transfer
			if(insn & INSN_BDT_S && ((insn & 0x8000)==0))
			{
				//set to user mode - then do the transfer, and set back
				//int curmode = GET_MODE;
				//SwitchMode(eARM7_MODE_USER);
			#if ARM7_DEBUG_CORE
				LOG(("%08x: User Bank Transfer not fully tested - please check if working properly!\n",R15));
			#endif
				result = loadDecMode(insn & 0xffff, rbp, insn & INSN_BDT_S, eARM7_MODE_USER);
				//todo - not sure if Writeback occurs on User registers also.. 
				//SwitchMode(curmode);
			}
			else
				result = loadDecMode(insn & 0xffff, rbp, insn & INSN_BDT_S, GET_MODE);

			if ((insn & INSN_BDT_W) && (ARM7.pendingAbtD == 0))
			{
			#if ARM7_DEBUG_CORE
				if (rb == 0xf)
					LOG(("%08x:  Illegal LDRM writeback to r15\n",R15));
			#endif
				// "A LDM will always overwrite the updated base if the base is in the list." (see ldm_loads_base)
				if (!ldm_loads_base(insn, rb))
				{
					SET_REGISTER(rb,GET_REGISTER(rb)-result*4);
				}
			}
			
			//R15 included? (NOTE: CPSR restore must occur LAST otherwise wrong registers restored!)
			if ((insn & 0x8000) && (ARM7.pendingAbtD == 0)) {
				R15-=4;		//SJE: Remove 4, since we're adding +4 after this code executes
				//S - Flag Set? Signals transfer of current mode SPSR->CPSR
				if(insn & INSN_BDT_S)
					HandleLDMS_ModeChange();

				//LDM PC - takes 2 extra cycles
				ARM7_ICOUNT -=2;
			}
		}
		//LDM (NO PC) takes nS + 1n + 1I cycles (n = # of register transfers)
		ARM7_ICOUNT -= (result+1+1);
	} /* Loading */
	else
	{
		/* Storing - STM*/
		if (insn & (1<<eR15))
		{
			#if ARM7_DEBUG_CORE
				LOG(("%08x: Writing R15 in strm\n",R15));
			#endif
			/* special case handling if writing to PC */
			R15 += 12;
		}
		// With write-back and the base in the list, the ARM7TDMI stores the original base only when
		// it is the first register stored: the base is written back after the first transfer, so a
		// later one stores the updated value
		int base_written = 0;
		if ((insn & INSN_BDT_W) && ((insn >> rb) & 1) && (insn & ((1u << rb) - 1)) && rb != eR15)
		{
			const data32_t n = popcount16(insn & 0xffff);
			SET_REGISTER(rb, (insn & INSN_BDT_U) ? (rbp + n * 4) : (rbp - n * 4));
			base_written = 1;
		}
		if (insn & INSN_BDT_U)
		{
			/* Incrementing */
			if (!(insn & INSN_BDT_P))
			{
				rbp = rbp + (- 4);
			}

			//S Flag Set, but R15 not in list = User Bank Transfer
			if(insn & INSN_BDT_S/* && ((insn & 0x8000)==0)*/)
			{
				//todo: needs to be tested..
				
				//set to user mode - then do the transfer, and set back
				//int curmode = GET_MODE;
				//SwitchMode(eARM7_MODE_USER);
			#if ARM7_DEBUG_CORE
				LOG(("%08x: User Bank Transfer not fully tested - please check if working properly!\n",R15));
			#endif
				result = storeIncMode(insn & 0xffff, rbp, eARM7_MODE_USER);
				//todo - not sure if Writeback occurs on User registers also.. 
				//SwitchMode(curmode);
			}
			else
				result = storeIncMode(insn & 0xffff, rbp, GET_MODE);

			if(( insn & INSN_BDT_W ) && (ARM7.pendingAbtD == 0) && !base_written)
			{
				SET_REGISTER(rb,GET_REGISTER(rb)+result*4);
			}
		}
		else
		{
			/* Decrementing - but real CPU writes in incrementing order */
			if (!(insn & INSN_BDT_P))
			{
				rbp = rbp - (- 4);
			}

			//S Flag Set, but R15 not in list = User Bank Transfer
			if(insn & INSN_BDT_S /*&& ((insn & 0x8000)==0)*/)
			{
				//set to user mode - then do the transfer, and set back
				//int curmode = GET_MODE;
				//SwitchMode(eARM7_MODE_USER);
			#if ARM7_DEBUG_CORE
				LOG(("%08x: User Bank Transfer not fully tested - please check if working properly!\n",R15));
			#endif
				result = storeDecMode(insn & 0xffff, rbp, eARM7_MODE_USER);
				//todo - not sure if Writeback occurs on User registers also.. 
				//SwitchMode(curmode);
			}
			else
				result = storeDecMode(insn & 0xffff, rbp, GET_MODE);

			if(( insn & INSN_BDT_W ) && (ARM7.pendingAbtD == 0) && !base_written)
			{
				SET_REGISTER(rb,GET_REGISTER(rb)-result*4);
			}
		}
		if( insn & (1<<eR15) )
			R15 -= 12; //SJE: We added 12 for storing, but put it back as it was for executing

		// STM takes (n-1)S + 2N cycles (n = # of register transfers)
		ARM7_ICOUNT -= (result - 1) + 2;
	}

	// We will specify the cycle count for each case, so remove the -3 that occurs at the end
	ARM7_ICOUNT += 3;

} /* HandleMemBlock */
