/************************************************************************************************
  Spinball
  -----------------
  by Steve Ellenoff (07/26/2004)
  Thanks to Gerrit for helping improve the lamps & solenoids.


  Hardware from 1995-1996

  Main CPU Board:

  CPU: Z80
  Clock: 5Mhz/2 = 2.5Mhz?
  Interrupt: Tied to a Fixed? System Timer?
  I/O: PIA 8255 (x4)
  Roms: ROM0 (8192 Bytes), ROM1 (8192 Bytes)
  Ram: 8192 Bytes

  Display Board:
  CPU: 80C31
  Clock: 16Mhz
  Interrupt: INT0 (P3.2) to CI7 - Triggered by !ZCS & ZR/W lines
  I/O: None
  Roms: CI-4 (65536 Bytes), CI-11 (131,072 Bytes)
  Ram: 6264 (8192 Bytes)

  Sound Board: (2 Sections - Sound Effects & Music)
  Page 1 - Sound Effects Section
  CPU: Z80
  Clock: 5Mhz/2 = 2.5Mhz or 6Mhz/2 = 3Mhz
  Interrupt: Not used!
  I/O: PIA 8255
  Roms: IC9 (8192 Bytes), IC15, IC16, IC17 (524288 Bytes)
  Ram: 6116 - 2048 Bytes Hooked to the PIA
  Audio: MSM6585 (5205 with higher clocking) - Toggles between 4Khz, 8Khz from PIA - PC5 Pin

  Page 2 - Music Section
  CPU: Z80
  Clock: 5Mhz/2 = 2.5Mhz or 6Mhz/2 = 3Mhz
  Interrupt: Not used!
  I/O: PIA 8255
  Roms: IC30 (8192 Bytes), IC25, IC26, IC27 (524288 Bytes)
  Ram: 6116 - 2048 Bytes Hooked to the PIA
  Audio: MSM6585 (5205 with higher clocking) - Toggles between 4Khz, 8Khz from PIA - PC5 Pin

  To get past "Introduzca Bola" (Install Ball) - set the 4 ball switches to 1 in column 7, switches 1 - 4 (keys: T+A,T+S,T+D,T+F)
  To begin a game, press start, then open first ball switch (T+A) and put in switch #5 (T+G)
  To drain, reapply in order, ball switches 1,2,3,4.

  Issues:
  #1) Timing all guessed, and still far from good as a result:
      a) switch registering doesn't always seem to work (although it's pretty decent now)
      b) game sometimes is unresponsive - especially when it says Ball is Lost
      c) After a special is awarded - cpu totally freezes.
  #2) DMD Flicker or DMD Paging problems
      If we use serial port for data, flicker is kind of bad, but paging is fine.
      If we use ram for data, there's paging problems
  #3) Would love to hear samples of the real machine to see if the music/effects are playing
      at the proper speed.
  #4) After entering sound commander, game does strange things..

**************************************************************************************

PIA 8255 CHIPS - PIN DESCRIPTIONS

CI-20 8255 PPI
--------------
  Port A:
  (out) P0-P2: Dip Switch Strobe
  (out) P3-P7: J2 - Pins 6 - 10 (Marked Nivel C03-C07) - Switch Strobe (5 lines)

  Port B:
  (out) P0-P3: J2 - Pins 1 - 4 (Marked Nivel C08-C11) - Switch Strobe (4 lines)
  (xxx) P4-P7: Not Used?

  Port C:
  (in) P0-P7 : J2 - Pins 11-18 (Marked Bit 0 - 7) - Switch & Dip Returns

CI-21 8255 PPI
--------------
  Port A:
  (out) P0-P7 : J6 - Pins 1 - 8 (Marked Various) - Solenoids 1-8

  Port B:
  (out) P0-P5 : J5 - Pins 1 - 6 (Marked Various) - Solenoids 19-24?
  (out) P6-P7 : J6 - Pins 18-19 (Marked Various) - Solenoids 17-18?

  Port C:
  (out) P0-P7 : J6 - Pins 9 - 17 (no 15) (Marked Various) - Solenoids 9-16

CI-22 8255 PPI
--------------
  Port A:
  (out) P0-P7 : J5 - Pins 7 - 14 (Marked Various) - Fixed Lamps Head & Playfield (??)

  Port B:
  (out) P0-P7 : J4 - Pins 5 - 12 (Marked Various) - Flasher Control 5-12

  Port C:
  (out) P0-P3 : J4 - Pins 1 - 4 (Marked Various) - Flasher Control 1-4
  (out) P4-P7 : J5 - Pins 15-19 (no 16) (Marked Various) - Fixed Lamps Head & Playfield (??)

CI-23 8255 PPI
-------
  Port A:
  (out) P0-P1 : J3 - Pins 1 - 2 (Bit Luces 0-1) - Lamp Data 0-1
  (out) P2-P7 : J4 - Pins 13-19 (no 17) (Bit Luces 2-7) - Lamp Data 2-7
  Summary: P0-P7 - Lamp Data Bits 0-7

  Port B:
  (out) P0-P7 : J3 - Pins 11 - 19 (no 18) (Nivel Luces 0-7) - Lamp Column Strobe 0 - 7

  Port C:
  (out) P0-P7 : J3 - Pins 3 - 10 (Marked Various)
        (P0-P3)Pins 3 - 5 : NC
		(P4)   Pin  6     : To Sound Board (Ready)
		(P0)   Pin  7     : To DMD Board (Stat0)
		(P1)   Pin  8     : To DMD Board (Stat1)
		(P2)   Pin  9     : To DMD Board (Busy)
		(P3)   Pin 10     : Test De Contactos

SND CPU #1 8255 PPI
-------------------
  Port A:
  (out) Address 8-15 for DATA ROM		(manual showes this as Port B incorrectly!)

  Port B:
  (out) Address 0-7 for DATA ROM		(manual showes this as Port A incorrectly!)

  Port C:
  (out)
    (IN)(P0)    - Detects nibble feeds to MSM6585
		(P1-P3) - Not Used?
		(P4)    - Ready Status to Main CPU
		(P5)    - S1 Pin on MSM6585 (Sample Rate Select 1)
		(P6)    - Reset on MSM6585
		(P7)    - Not Used?

SND CPU #2 8255 PPI
-------------------
  Port A:
  (out) Address 8-15 for DATA ROM		(manual showes this as Port B incorrectly!)

  Port B:
  (out) Address 0-7 for DATA ROM		(manual showes this as Port A incorrectly!)

  Port C:
  (out)
		(IN)(P0)- Detects nibble feeds to MSM6585
		(P1-P3) - Not Used?
		(P4)    - Not Used?
		(P5)    - S1 Pin on MSM6585 (Sample Rate Select 1)
		(P6)    - Reset on MSM6585
		(P7)    - Not Used?

***************************************************************************************/

#include <stdarg.h>
#include "driver.h"
#include "cpu/z80/z80.h"
#include "cpu/i8051/i8051.h"
#include "machine/8255ppi.h"
#include "sound/msm5205.h"
#include "core.h"
#include "sndbrd.h"
#include "snd_cmd.h"
#include "spinb.h"

//#define VERBOSE

#ifdef VERBOSE
#define LOG(x)    logerror x // printf x
#define LOGSND(x) printf x
#else
#define LOG(x)
#define LOGSND(x)
#endif

//Set to 1 to display DMD from RAM, otherwise, it uses Serial Port Data (more accurate, but flicker problem)
#define DMD_FROM_RAM 0

/* The schematics of Mach 2, Jolly Park and Verne's World all draw a 5 MHz crystal divided by two
   for the main Z80 and a 16 MHz crystal for the display 80C31, but the ROMs only work right at the
   values below (5 MHz / 20 MHz):
   - the game code counts 256 IRQ ticks per second (Mach 2's manual gives its New Shot times as
     10/12/15 s = $09FF/$0BFF/$0EFF ticks, the timer constants of the later games are $xxFF too);
     at 2.5 MHz the IRQ handler takes 4.7-6.8 ms, longer than a 256 Hz period, at 5 MHz it fits
   - with the display at 16 MHz, Jolly Park's attract mode stalls the main CPU for seconds at a time
     (waiting for the display to drop STAT 3) from ~225 Hz IRQ on; at 20 MHz it is clean up to ~265 Hz */
#define SPINB_Z80CPU_FREQ   5000000 /* should be  2500000 2.5 MHz, tweaked for playability */
#define SPINB_8051CPU_FREQ 20000000 /* should be 16000000  16 MHz, tweaked for playability */

#define INTCYCLES             90 /* keep irq high for this many cycles */
#define SPINB_NMIFREQ       1440 /* Z80 NMI frequency (confirmed by Jolly Park schematics) (should probably be INTFRQ*8=2000) */

/* Declarations */
WRITE_HANDLER(spinb_sndCmd_w);
READ_HANDLER(ci20_porta_r);
READ_HANDLER(ci20_portb_r);
READ_HANDLER(ci20_portc_r);
READ_HANDLER(ci21_porta_r);
READ_HANDLER(ci21_portb_r);
READ_HANDLER(ci21_portc_r);
READ_HANDLER(ci22_porta_r);
READ_HANDLER(ci22_portb_r);
READ_HANDLER(ci22_portc_r);
READ_HANDLER(ci23_porta_r);
READ_HANDLER(ci23_portb_r);
READ_HANDLER(ci23_portc_r);
READ_HANDLER(snd1_porta_r);
READ_HANDLER(snd1_portb_r);
READ_HANDLER(snd1_portc_r);
READ_HANDLER(snd2_porta_r);
READ_HANDLER(snd2_portb_r);
READ_HANDLER(snd2_portc_r);
WRITE_HANDLER(ci20_porta_w);
WRITE_HANDLER(ci20_portb_w);
WRITE_HANDLER(ci20_portc_w);
WRITE_HANDLER(ci21_porta_w);
WRITE_HANDLER(ci21_portb_w);
WRITE_HANDLER(ci21_portc_w);
WRITE_HANDLER(ci22_porta_w);
WRITE_HANDLER(ci22_portb_w);
WRITE_HANDLER(ci22_portc_w);
WRITE_HANDLER(ci23_porta_w);
WRITE_HANDLER(ci23_portb_w);
WRITE_HANDLER(ci23_portc_w);
WRITE_HANDLER(snd1_porta_w);
WRITE_HANDLER(snd1_portb_w);
WRITE_HANDLER(snd1_portc_w);
WRITE_HANDLER(snd2_porta_w);
WRITE_HANDLER(snd2_portb_w);
WRITE_HANDLER(snd2_portc_w);
static void SPINB_S1_msmIrq(int data);
static void SPINB_S2_msmIrq(int data);
static READ_HANDLER(SPINB_S1_MSM5205_READROM);
static READ_HANDLER(SPINB_S2_MSM5205_READROM);
static WRITE_HANDLER(SPINB_S1_MSM5205_w);
static WRITE_HANDLER(SPINB_S2_MSM5205_w);
static void spinb_z80int(int data);
static INTERRUPT_GEN(SPINBdmd_update);

#if DMD_FROM_RAM
	static UINT8  *dmd32RAM;
#else
	// up to 3 frames, 32 rows, 128 columns
	static UINT8 dmd32RAM[3][32][128/8];
#endif

/*----------------
/ Local variables
/-----------------*/
static struct {
  int    vblankCount;
  UINT32 solenoids;
  UINT16 lampColumn;
  int    lampRow, swCol;
  //UINT8  diagnosticLed;
  int    ssEn;
  int    L16isGameOn;
  int    mainIrq;
  int    DMDReady;
  int    DMDStat0,DMDStat0pend;
  int    DMDStat1;
  int    DMDData;
  int    DMDPort2;
  int    DMDRamEnabled;
  int    DMDRom1Enabled;
  int    DMDRom2Enabled;
  int    DMDA16Enabled;
  int    DMDA17Enabled;
  int    DMDA18Enabled;
  int    DMDPage;
  int    DMDFrame;
  int    DMDRow;
  int    DMDCol;
  int    S1_ALO;
  int    S1_AHI;
  int    S1_CS0;
  int    S1_CS1;
  int    S1_CS2;
  int    S1_A16;
  int    S1_A17;
  int    S1_A18;
  int    S1_PC0;
  int    S1_MSMDATA;
  int    S1_Reset;
  int    S1_S1pin; /* last seen PC5 = S1 rate select, -1 = not yet written */
  int    S2_ALO;
  int    S2_AHI;
  int    S2_CS0;
  int    S2_CS1;
  int    S2_CS2;
  int    S2_A16;
  int    S2_A17;
  int    S2_A18;
  int    S2_PC0;
  int    S2_MSMDATA;
  int    S2_Reset;
  int    S2_S1pin; /* last seen PC5 = S1 rate select, -1 = not yet written */
  int    SoundReady;
  int    SoundCmd;
  int    TestContactos;
  UINT8  volume;
  UINT8  solInv0,solInv1,solInv2;
  mame_timer *irqtimer;
  int    irqfreq;
  int    nmiSeries;
  int    dmdframes;
  UINT8  dmdP1;
  UINT8  rawDMD[128 * 32];
} SPINBlocals;

// meaning of the DMD stat0/1 lines and a macro to evaluate them
enum DMDSTATUSCODE { IDLE=0, SB_ERROR, UNKNOWN, BUSY };
#define DMDSTATUS (SPINBlocals.DMDStat1*2 + SPINBlocals.DMDStat0)

// 80C31 port 1 bits on the display board
enum P1BITS { RAMCE=0, DESP=1, RDATA=2, ROWCK=3, COLATCH=4, READY=5, STAT0=6, STAT1=7 };
#define GETBIT(value,bitno) (((value) >> (bitno)) & 1)

/* -------------------*/
/* --- Interfaces --- */
/* -------------------*/

/* I8255 CHIPS */
static ppi8255_interface ppi8255_intf =
{
	6, 																							/* 6 chips */
	{ci20_porta_r, ci23_porta_r, ci22_porta_r, ci21_porta_r, snd1_porta_r, snd2_porta_r},		/* Port A read */
	{ci20_portb_r, ci23_portb_r, ci22_portb_r, ci21_portb_r, snd1_portb_r, snd2_portb_r},		/* Port B read */
	{ci20_portc_r, ci23_portc_r, ci22_portc_r, ci21_portc_r, snd1_portc_r, snd2_portc_r},		/* Port C read */
	{ci20_porta_w, ci23_porta_w, ci22_porta_w, ci21_porta_w, snd1_porta_w, snd2_porta_w},		/* Port A write */
	{ci20_portb_w, ci23_portb_w, ci22_portb_w, ci21_portb_w, snd1_portb_w, snd2_portb_w},		/* Port B write */
	{ci20_portc_w, ci23_portc_w, ci22_portc_w, ci21_portc_w, snd1_portc_w, snd2_portc_w},		/* Port C write */
};
/* MSM5205 ADPCM CHIP INTERFACE */
static struct MSM5205interface SPINB_msm5205Int = { // Bushido, Mach 2
	2,										//# of chips
	384000,									//384Khz Clock Frequency
	{SPINB_S1_msmIrq, SPINB_S2_msmIrq},		//VCLK Int. Callback
	{MSM5205_S48_4B, MSM5205_S48_4B},		//Sample Mode
	{0,0},
	{100,75}								//Volume
};
/* MSM6585 ADPCM CHIP INTERFACE */

/* PC5 drives S1 on both chips (S2 is tied low per the schematic), so the two reachable
   rates are the S2=L pair of the datasheet table: /160 and /80. Which two frequencies
   that actually is, depends on the crystal. The Verne's World and Jolly Park schematics print
   640kHz, but the sample data says otherwise: the play routine always sets S1 high, and the
   English speech callouts of Verne's World ("Extra ball", "Super jackpot", "You're entering
   Verne's World", ...) only come out as words at 16KHz (checked with speech recognition on samples
   decoded straight from the ROM). Feeding 16KHz takes a 5 MHz sound Z80 (~445 cycles per byte):
     0 = the nominal 640kHz, so S1 picks 4KHz / 8KHz. This is the schematic taken at
         standard value (and what MAME currently does = too slow)
     1 = 1.28MHz, so S1 picks 8KHz / 16KHz (default). The 5205 datasheet documents
         running these parts at double the nominal clock to double every rate, and this
         is the only reading found so far that explains all of: the schematic as drawn,
         the 16KHz we used and that sounds right, and MAME's result being a full 4x slow. See explanation in msm5205.h
   Either way, S1 high is the faster of the pair, and the power-on selector below is the
   S1-high one, so until the game first writes PC5 the rate is what it has always been
   (16KHz with the default, i.e. no change unless the pin actually moves) */
#define SPINB_MSM6585_DOUBLE_CLOCK 1

#if SPINB_MSM6585_DOUBLE_CLOCK
 #define SPINB_MSM6585_CLOCK 1280000
#else
 #define SPINB_MSM6585_CLOCK 640000
#endif
/* S2 tied low: S1=L -> /160, S1=H -> /80 */
#define SPINB_MSM6585_S1(hi) ((hi) ? MSM6585_S80_4B : MSM6585_S160_4B)

static struct MSM5205interface SPINB_msm6585Int = { // Jolly Park, Verne's World
	2,										//# of chips
	SPINB_MSM6585_CLOCK,					//Clock Frequency, see above
	{SPINB_S1_msmIrq, SPINB_S2_msmIrq},		//VCLK Int. Callback
	{MSM6585_S80_4B, MSM6585_S80_4B},		//Sample Mode, S1 high = the faster rate
	{1,1},
	{100,75}								//Volume
};
/* Sound board */
struct sndbrdIntf spinbIntf = {
   "SPINB", NULL, NULL, NULL, spinb_sndCmd_w, NULL, NULL, NULL, NULL, SNDBRD_NODATASYNC
};

/* -- Manual IRQ Timing Adjustments for debugging -- */
#ifdef MAME_DEBUG
static void adjust_timer(int offset) {
  static char s[8];
  SPINBlocals.irqfreq += offset;
  if (SPINBlocals.irqfreq < 1) SPINBlocals.irqfreq = 1;
  sprintf(s, "IRQ:%4d", SPINBlocals.irqfreq);
  core_textOut(s, 8, 40, 0, 5);
  timer_adjust(SPINBlocals.irqtimer, 1.0/(double)SPINBlocals.irqfreq, 0, 1.0/(double)SPINBlocals.irqfreq);
}
#endif /* MAME_DEBUG */

//Total hack to determine where in RAM the 8031 is reading data to send via the serial port to the DMD Display
void dmd_serial_callback(int data)
{
#if DMD_FROM_RAM
	int r4,r5;
	r4 = i8051_internal_r(0x04);		//Controls the lo byte into RAM.
	r5 = i8051_internal_r(0x05);		//Controls the hi byte into RAM.
	//yucky code to determine the starting dmd page in ram for display
	if(r5 >= 6 && r5 <= 9) SPINBlocals.DMDPage = 0x600;
	if(r5 >= 10 && r5 <= 13) SPINBlocals.DMDPage = 0xa00;
	if(r5 >= 14 && r5 <= 17) SPINBlocals.DMDPage = 0xe00;
	if(r5 >= 18 && r5 <= 21) SPINBlocals.DMDPage = 0x1200;
	if(r5 >= 22 && r5 <= 25) SPINBlocals.DMDPage = 0x1600;
	if(r5 >= 26 && r5 <= 29) SPINBlocals.DMDPage = 0x1a00;
	if(r5 >= 30 && r5 <= 33) SPINBlocals.DMDPage = 0x1e00;
#else
  if (    (SPINBlocals.DMDFrame >= SPINBlocals.dmdframes )
       || (SPINBlocals.DMDRow   >= 32)
       || (SPINBlocals.DMDCol   >= 16)) {
    logerror("bad DMD position, frame=%d, row=%d, col=%d", SPINBlocals.DMDFrame,
                                                           SPINBlocals.DMDRow,
                                                           SPINBlocals.DMDCol);
  }
  else {
    dmd32RAM [SPINBlocals.DMDFrame] [SPINBlocals.DMDRow] [SPINBlocals.DMDCol] = data;
    SPINBlocals.DMDCol++;
  }
#endif
}

/* -------------------------------- */
/* DMD External Hardware Addressing */
/* -------------------------------- */
//Here we must generate the appropriate 20 bit address based on the hardware configuration for
//external ram access..
//Because we had to map everything in linear address space in our memory map, we must translate the
//hardware control pins to generate the proper address for the cpu to pull from memory properly
//
//There are 2 enable bits, RAM & ROM1+2 respectively.. if BOTH are disabled, data on the bus
//is coming from the Main CPU
//
//To generate an address, the offset passed is either: 8 bit (MOVX @R0/R1) or 16 bit (MOVX @DPTR)
//for 8 Bit: offset = bits 0-7, Port 2 is used for bits 8-15, and we track A16-A19, and add them.
//for 16 Bit: offset = bits 0-15, and we track A16-A19, and add them.
//NOTE: A16-A19 ONLY apply to ROM1+2 as those address pins are not wired to RAM.
//
//Then we must translate the address to the appropriate space in the map!
//The 8051 CPU will automatically add 0x10000 to the address we return because this is external addressing!
//
//RAM does not need to translate since it begins at 0x10000.
//ROM must translate to begin @ 0x14000 (so we add 0x4000)
//DMD Commands translate to a fixed address of 0x13fff (so we set it to 0x3fff)
READ32_HANDLER(dmd_eram_address)
{
	UINT32 addr = offset;

	//DMD Command?
	if(!SPINBlocals.DMDRamEnabled && !SPINBlocals.DMDRom1Enabled && !SPINBlocals.DMDRom2Enabled)
		addr = 0x3fff;		//Fixed location we use
	else
	{
		//If 8 bit offset, add port2 as upper 8 bits.
		if(mem_mask < 0x100)
			addr = offset | (SPINBlocals.DMDPort2<<8);

		//Accessing ROM1+2? Translate to begin @ 0x14000 and add A16 - A18
		if(SPINBlocals.DMDRom1Enabled || SPINBlocals.DMDRom2Enabled) {
			addr |= (SPINBlocals.DMDA16Enabled<<16)
        | (SPINBlocals.DMDA17Enabled<<17);
      if (SPINBlocals.nmiSeries == 2) {
        addr |= (SPINBlocals.DMDA18Enabled << 18) | (SPINBlocals.DMDRom2Enabled << 19);
      }
			addr += 0x4000;
		}
	}
	return addr;
}

/*Solenoids - Need to verify correct solenoid # here!*/
static WRITE_HANDLER(solenoid_w)
{
	switch(offset){
		case 0:
			SPINBlocals.solenoids |=
			coreGlobals.pulsedSolState = (coreGlobals.pulsedSolState & 0xFFFFFF00) | data;
			break;
		case 1:
			SPINBlocals.solenoids |=
			coreGlobals.pulsedSolState = (coreGlobals.pulsedSolState & 0xFFFF00FF) | (data<<8);
			break;
		case 2:
			SPINBlocals.solenoids |=
			coreGlobals.pulsedSolState = (coreGlobals.pulsedSolState & 0xFF00FFFF) | (data<<16);
			break;
		default:
			LOG(("Solenoid_W Logic Error\n"));
	}
}

READ_HANDLER(ci20_porta_r) { LOG(("UNDOCUMENTED: ci20_porta_r\n")); return 0; }
READ_HANDLER(ci20_portb_r) { LOG(("UNDOCUMENTED: ci20_portb_r\n")); return 0; }

//Switch Returns
READ_HANDLER(ci20_portc_r) {
	UINT8 data;
	if (SPINBlocals.swCol > 2)	//Switch Column Strobe
		data = coreGlobals.swMatrix[SPINBlocals.swCol-2];	//so we begin by reading column 1 of input matrix instead of 0 which is used for special switches in many drivers
	else	//Dip Column Strobe
		data = core_getDip(SPINBlocals.swCol);

	return data; //(data & 0xf0) | (core_revnyb(data & 0x0f));	//Lower nibble is reversed according to schematic, but not IRL!
}
READ_HANDLER(ci23_porta_r) { LOG(("UNDOCUMENTED: ci23_porta_r\n")); return 0; }
READ_HANDLER(ci23_portb_r) { LOG(("UNDOCUMENTED: ci23_portb_r\n")); return 0; }

/*
CI-23 8255 PPI
--------------
  Not marked as inputs on the schematics, but i'm guessing they are!
  Port C:
  (in) P0-P7 : J3 - Pins 3 - 10 (Marked Various)
		(P0)   Pin  7     : To DMD Board (Stat0)
		(P1)   Pin  8     : To DMD Board (Stat1)
		(P2)   Pin  9     : To DMD Board (Busy)
		(P3)   Pin 10     : Test De Contactos
		(P4)   Pin  6     : To Sound Board (Ready)
        (P5-P7)Pins 3 - 5 : NC
*/


READ_HANDLER(ci23_portc_r) {
	int data = 0;
	data |= (SPINBlocals.DMDStat0)<<0;
	data |= (SPINBlocals.DMDStat1)<<1;
	data |= !(SPINBlocals.DMDReady)<<2;
	data |= !(SPINBlocals.TestContactos)<<3;
	data |= (SPINBlocals.SoundReady)<<4;
//	LOG(("ci23 = %04x\n",data));

	// let the DMD get some work done
	if ((SPINBlocals.DMDReady==0) || (DMDSTATUS==BUSY)) {
		activecpu_abort_timeslice();
	}
	return data;
}

READ_HANDLER(ci22_porta_r) { LOG(("UNDOCUMENTED: ci22_porta_r\n")); return 0; }
READ_HANDLER(ci22_portb_r) { LOG(("UNDOCUMENTED: ci22_portb_r\n")); return 0; }
READ_HANDLER(ci22_portc_r) { LOG(("UNDOCUMENTED: ci22_portc_r\n")); return 0; }

READ_HANDLER(ci21_porta_r) { LOG(("UNDOCUMENTED: ci21_porta_r\n")); return 0; }
READ_HANDLER(ci21_portb_r) { LOG(("UNDOCUMENTED: ci21_portb_r\n")); return 0; }
READ_HANDLER(ci21_portc_r) { LOG(("UNDOCUMENTED: ci21_portc_r\n")); return 0; }

/*
CI-20 8255 PPI
--------------
  Port A:
(out) P0-P2: Dip Switch Strobe
(out) P3-P7: J2 - Pins 6 - 10 (Marked Nivel C03-C07) - Switch Strobe (5 lines)
*/
WRITE_HANDLER(ci20_porta_w) {
	SPINBlocals.swCol = core_BitColToNum(data);
}
/*
CI-20 8255 PPI
--------------
  Port B:
  (out) P0-P3: J2 - Pins 1 - 4 (Marked Nivel C08-C11) - Switch Strobe (4 lines)
  (xxx) P4-P7: Not Used?
*/
WRITE_HANDLER(ci20_portb_w) {
	if (data) SPINBlocals.swCol = 8 + core_BitColToNum(data & 0x0f);
}

WRITE_HANDLER(ci20_portc_w) { LOG(("UNDOCUMENTED: ci20_portc_w = %x\n",data)); }

/*
CI-23 8255 PPI
--------------
  Port A:
  (out) P0-P1 : J3 - Pins 1 - 2 (Bit Luces 0-1) - Lamp Data 0-1
  (out) P2-P7 : J4 - Pins 13-19 (no 17) (Bit Luces 2-7) - Lamp Data 2-7
  Summary: P0-P7 - Lamp Data Bits 0-7
*/
WRITE_HANDLER(ci23_porta_w) {
	if (!SPINBlocals.nmiSeries)
		coreGlobals.tmpLampMatrix[4] |= data;
	else
		coreGlobals.tmpLampMatrix[SPINBlocals.lampColumn] |= data;
}
/*
CI-23 8255 PPI
--------------
  Port B:
  (out) P0-P7 : J3 - Pins 11 - 19 (no 18) (Nivel Luces 0-7) - Lamp Column Strobe 0 - 7
*/
WRITE_HANDLER(ci23_portb_w) {
	if (!SPINBlocals.nmiSeries)
		coreGlobals.tmpLampMatrix[5] |= data;
	else if  (SPINBlocals.nmiSeries == 2)
		SPINBlocals.lampColumn = data & 0x07;
	else
		SPINBlocals.lampColumn = core_BitColToNum(data);
}
/*
CI-23 8255 PPI
--------------
  Port C:
  (out) P0-P7 : J3 - Pins 3 - 10 (Marked Various)
        (P5-P7)Pins 3 - 5 : NC
		(P4)   Pin  6     : To Sound Board (Ready)
		(P0)   Pin  7     : To DMD Board (Stat0)
		(P1)   Pin  8     : To DMD Board (Stat1)
		(P2)   Pin  9     : To DMD Board (Busy)
		(P3)   Pin 10     : Test De Contactos
*/
WRITE_HANDLER(ci23_portc_w) {
	//LOG("ci23_portc_w = %x\n",data);
#if 0
	if(data & 0xe0) LOG(("CI23 - Not Connected = %x\n",data));
	if(data & 0x10) LOG(("Sound Board Ready = %x\n",data & 0x10));
	if(data & 0x03) LOG(("DMD Board Stat0/1 = %x\n",data & 0x03));
	if(data & 0x04) LOG(("DMD Board Busy = %x\n",data & 0x04));
	if(data & 0x08) LOG(("Test De Contactos = %x\n",data & 0x08));
#endif
}

static WRITE_HANDLER(lamp_ex_w) {
	coreGlobals.tmpLampMatrix[6+offset] |= data;
}

/*
CI-22 8255 PPI
--------------
  Port A:
  (out) P0-P7 : J5 - Pins 7 - 14 (Marked Various) - Fixed Lamps Head & Playfield (??)
*/
WRITE_HANDLER(ci22_porta_w) {
	if (SPINBlocals.L16isGameOn) {
		SPINBlocals.solenoids |=
		coreGlobals.pulsedSolState = (coreGlobals.pulsedSolState & 0xFEFFFFFF) | ((data & 0x80)<<17);
		data &= 0x7f;
	}
	if (!SPINBlocals.nmiSeries)
		coreGlobals.tmpLampMatrix[1] |= data;
	else
		coreGlobals.tmpLampMatrix[8] |= data;
}
/*
CI-22 8255 PPI
--------------
  Port B:
  (out) P0-P7 : J4 - Pins 5 - 12 (Marked Various) - Flasher Control 5-12
*/
WRITE_HANDLER(ci22_portb_w) {
	if (!SPINBlocals.nmiSeries)
		coreGlobals.tmpLampMatrix[2] |= data;
	else
		coreGlobals.tmpLampMatrix[9] |= data;
}
/*
CI-22 8255 PPI
--------------
  Port C:
  (out) P0-P3 : J4 - Pins 1 - 4 (Marked Various) - Flasher Control 1-4
  (out) P4-P7 : J5 - Pins 15-19 (no 16) (Marked Various) - Fixed Lamps Head & Playfield (??)
*/
WRITE_HANDLER(ci22_portc_w) {
	if (!SPINBlocals.nmiSeries)
		coreGlobals.tmpLampMatrix[3] |= data;
	else
		coreGlobals.tmpLampMatrix[10] |= data;
}
/*
CI-21 8255 PPI
--------------
  Port A:
  (out) P0-P7 : J6 - Pins 1 - 8 (Marked Various) - Solenoids 1-8
*/

WRITE_HANDLER(ci21_porta_w) {
  if (data) solenoid_w(0, data ^ ~SPINBlocals.solInv0);
}

/*
CI-21 8255 PPI
--------------
  Port B:
  (out) P0-P5 : J5 - Pins 1 - 6 (Marked Various) - Solenoids 19-24?
  (out) P6-P7 : J6 - Pins 18-19 (Marked Various) - Solenoids 17-18?
*/
WRITE_HANDLER(ci21_portb_w) {
  if (!SPINBlocals.nmiSeries)
    coreGlobals.tmpLampMatrix[0] |= data;
  else
    solenoid_w(2,data ^ ~SPINBlocals.solInv2);
}
/*
CI-21 8255 PPI
--------------
  Port C:
  (out) P0-P7 : J6 - Pins 9 - 17 (no 15) (Marked Various) - Solenoids 9-16
*/
WRITE_HANDLER(ci21_portc_w) {
  if (data) solenoid_w(1,data ^ ~SPINBlocals.solInv1);
}

/*
SND CPU #1 8255 PPI
-------------------
  Port C:
    (IN)(P0)    - Detects nibble feeds to MSM6585
*/
READ_HANDLER(snd1_porta_r) { LOGSND(("SND1_PORTA_R\n")); return 0; }
READ_HANDLER(snd1_portb_r) { LOGSND(("SND1_PORTB_R\n")); return 0; }
READ_HANDLER(snd1_portc_r) {
	int data = SPINBlocals.S1_PC0;
//	LOGSND(("SND1_PORTC_R = %x\n",data));
	return data;
}

/*
SND CPU #1 8255 PPI
-------------------
  Port A:
  (out) Address 8-15 for DATA ROM		(manual shows this as Port B incorrectly!)

  Port B:
  (out) Address 0-7 for DATA ROM		(manual shows this as Port A incorrectly!)

  Port C:
  (out)
    (IN)(P0)    - Detects nibble feeds to MSM6585
		(P1-P3) - Not Used?
		(P4)    - Ready Status to Main CPU
		(P5)    - S1 Pin on MSM6585 (Sample Rate Select 1)
		(P6)    - Reset on MSM6585
		(P7)    - Not Used?
*/
WRITE_HANDLER(snd1_porta_w) { SPINBlocals.S1_AHI = data; }
WRITE_HANDLER(snd1_portb_w) { SPINBlocals.S1_ALO = data; }
WRITE_HANDLER(snd1_portc_w)
{
//	LOGSND(("SND1_PORTC_W = %02x\n",data));
	SPINBlocals.SoundReady = GET_BIT4;

	//Set Reset Line on the chip
	MSM5205_reset_w(0, GET_BIT6);

	/* PC5 = S1, the sample rate selector. Only the MSM6585 boards (nmiSeries != 0, i.e.
	   Jolly Park and Verne's World); Bushido, Mach 2 and (maybe) Gun Shot share this handler but carry an MSM5205 */
	if (SPINBlocals.nmiSeries && GET_BIT5 != SPINBlocals.S1_S1pin) {
		SPINBlocals.S1_S1pin = GET_BIT5;
		MSM5205_playmode_w(0, SPINB_MSM6585_S1(SPINBlocals.S1_S1pin));
		LOG(("MSM6585 #0: S1 -> %d, %d Hz\n", SPINBlocals.S1_S1pin, SPINB_MSM6585_CLOCK / (SPINBlocals.S1_S1pin ? 80 : 160)));
	}

	//PC0 = 1 on Reset
	if(GET_BIT6)
		SPINBlocals.S1_PC0 = 1;
	else {
	//Read Data from ROM & Write Data To MSM Chip
		int msmdata = SPINB_S1_MSM5205_READROM(0);
		SPINB_S1_MSM5205_w(0,msmdata);
	}
	//Store reset value
	SPINBlocals.S1_Reset = GET_BIT6;
}


/*
SND CPU #2 8255 PPI
-------------------
  Port A:
  (out) Address 8-15 for DATA ROM		(manual shows this as Port B incorrectly!)

  Port B:
  (out) Address 0-7 for DATA ROM		(manual shows this as Port A incorrectly!)

  Port C:
  (out)
    (IN)(P0)    - Detects nibble feeds to MSM6585
		(P1-P3) - Not Used?
		(P4)    - Not Used?
		(P5)    - S1 Pin on MSM6585 (Sample Rate Select 1)
		(P6)    - Reset on MSM6585
		(P7)    - Not Used?
*/
READ_HANDLER(snd2_porta_r) { LOGSND(("SND2_PORTA_R\n")); return 0; }
READ_HANDLER(snd2_portb_r) { LOGSND(("SND2_PORTB_R\n")); return 0; }
READ_HANDLER(snd2_portc_r)
{
	int data = SPINBlocals.S2_PC0;
	//LOGSND(("SND2_PORTC_R = %x\n",data));
	return data;

}


WRITE_HANDLER(snd2_porta_w) { SPINBlocals.S2_AHI = data; }
WRITE_HANDLER(snd2_portb_w) { SPINBlocals.S2_ALO = data; }
WRITE_HANDLER(snd2_portc_w)
{
	//LOGSND(("SND2_PORTC_W = %02x\n",data));

	//Set Reset Line on the chip
	MSM5205_reset_w(1, GET_BIT6);

	/* PC5 = S1, see the note in snd1_portc_w */
	if (SPINBlocals.nmiSeries && GET_BIT5 != SPINBlocals.S2_S1pin) {
		SPINBlocals.S2_S1pin = GET_BIT5;
		MSM5205_playmode_w(1, SPINB_MSM6585_S1(SPINBlocals.S2_S1pin));
		LOG(("MSM6585 #1: S1 -> %d, %d Hz\n", SPINBlocals.S2_S1pin, SPINB_MSM6585_CLOCK / (SPINBlocals.S2_S1pin ? 80 : 160)));
	}

	//PC0 = 1 on Reset
	if(GET_BIT6)
		SPINBlocals.S2_PC0 = 1;
	else {
	//Read Data from ROM & Write Data To MSM Chip
		int msmdata = SPINB_S2_MSM5205_READROM(0);
		SPINB_S2_MSM5205_w(0,msmdata);
	}
	//Store reset value
	SPINBlocals.S2_Reset = GET_BIT6;
}

static WRITE_HANDLER(soundbd_w)
{
	LOG(("SOUND WRITE = %x\n",data));
	// The sound CPUs poll this latch and only take a byte while its bit 7 is set. The game rewrites
	// the latch every pass, so log a command once, when the latch changes to a value with bit 7 set
	// (what the game writes is the sound command AltSound packs are keyed by). 00 releases the latch.
	if ((data & 0x80) && data != SPINBlocals.SoundCmd)
		snd_cmd_log(0, data);
	SPINBlocals.SoundCmd = data;
}

static WRITE_HANDLER(dmdbd_w)
{
	LOG(("DMD WRITE = %x\n",data));
	SPINBlocals.DMDData = data;
	/* Verne's World: the write clocks a 74HC74 (CI7) whose Q is BUSY and /Q is /INT0. Its CLR is
	   the 74HC139 Y3 output, so while the 80C31 has Y3 selected (P1.0 = P1.5 = 1) the flip-flop is
	   held reset: the byte is still latched, but BUSY and INT0 stay low */
	if (SPINBlocals.nmiSeries == 2 && GETBIT(SPINBlocals.dmdP1,RAMCE) && GETBIT(SPINBlocals.dmdP1,READY)) {
		activecpu_abort_timeslice();
		return;
	}
	SPINBlocals.DMDReady = 0;
	//Trigger an interrupt on INT0
	cpu_set_irq_line(SPINB_CPU_DMD, I8051_INT0_LINE, ASSERT_LINE);
	activecpu_abort_timeslice();
}

static INTERRUPT_GEN(spinb_vblank) {
//  spinb_z80int(0);

  /*-------------------------------
  /  copy local data to interface
  /--------------------------------*/
  SPINBlocals.vblankCount += 1;

  /*-- lamps --*/
  if ((SPINBlocals.vblankCount % SPINB_LAMPSMOOTH) == 0) {
	memcpy((void*)coreGlobals.lampMatrix, (void*)coreGlobals.tmpLampMatrix, sizeof(coreGlobals.tmpLampMatrix));
	memset((void*)coreGlobals.tmpLampMatrix, 0, sizeof(coreGlobals.tmpLampMatrix));
  }
  /*-- solenoids --*/
  if ((SPINBlocals.vblankCount % SPINB_SOLSMOOTH) == 0) {
	coreGlobals.solenoids = SPINBlocals.solenoids;
	SPINBlocals.ssEn = (coreGlobals.solenoids >> (SPINBlocals.L16isGameOn ? 25-1 : 5-1)) & 1;
	SPINBlocals.solenoids = coreGlobals.pulsedSolState;
	if (SPINBlocals.nmiSeries == 2) coreGlobals.pulsedSolState = 0;
  }
  // TODO: wired flippers only sampled once per frame: also call core_updateWiredFlippers(SPINBlocals.ssEn) from a ~1 ms periodic interrupt, if any (see core.h)
  core_updateSw(SPINBlocals.ssEn);
}

static SWITCH_UPDATE(spinb) {
#ifdef MAME_DEBUG
  /* keypad keys: the letters are taken by the simulators (vrnwrld.c) */
  if(!debugger_focus) {
    if      (keyboard_pressed_memory_repeat(KEYCODE_SLASH_PAD, 60))
      adjust_timer(-10);
    else if (keyboard_pressed_memory_repeat(KEYCODE_MINUS_PAD, 60))
      adjust_timer(-1);
    else if (keyboard_pressed_memory_repeat(KEYCODE_PLUS_PAD, 60))
      adjust_timer(1);
    else if (keyboard_pressed_memory_repeat(KEYCODE_ASTERISK, 60))
      adjust_timer(10);
  }
#endif /* MAME_DEBUG */
  if (inports) {
	  coreGlobals.swMatrix[0] = (inports[SPINB_COMINPORT] & 0x0100)>>8;  //Column 0 Switches
	  coreGlobals.swMatrix[1] = (coreGlobals.swMatrix[1] & 0x06) | (inports[SPINB_COMINPORT] & 0x00f9);     //Column 1 Switches
  }
  SPINBlocals.TestContactos = (core_getSw(SPINB_SWTEST)>0?1:0);
}

//Send a sound command to the sound board
WRITE_HANDLER(spinb_sndCmd_w) {
	soundbd_w(0,data);
}

// Unknown write address. Used on Bushido only.
static WRITE_HANDLER(X6ce0_w) {
  static int suppresslog=0;
  if (!suppresslog) {
    logerror("Unknown write to 0x6ce0\n");
    suppresslog=1;
  }
}

/*Switches are mapped in the manual as:
  30-37, 40-47, 50-57, 60-67, 70-77, 80-87, 90-97
  which must map to pinmame's internal numbering of 1-64.*/
static int spinb_sw2m(int no) {
  if (no < 0) return no + 8;
  else return (no%10) + ((( no / 10) - 3) * 8) + 8;
}

/*Col 1, Row 1 = 30... Col 2, Row 1 = 40, etc..*/
static int spinb_m2sw(int col, int row) {
	return col*10 + row + 20;
}

static void setirqline(int state) {
  cpu_set_irq_line(SPINB_CPU_GAME, 0, state);
}

static void spinb_z80int(int data) {
  setirqline(ASSERT_LINE);
  timer_set(TIME_IN_CYCLES(INTCYCLES,SPINB_CPU_GAME),CLEAR_LINE,setirqline);
}

static INTERRUPT_GEN(spinb_z80nmi) {  cpu_set_nmi_line(SPINB_CPU_GAME, PULSE_LINE); }

/*Machine Init*/
static MACHINE_INIT(spinb) {
  memset(&SPINBlocals, 0, sizeof(SPINBlocals));
  /* -1 so the first PC5 write is always treated as a change, whichever level it is */
  SPINBlocals.S1_S1pin = SPINBlocals.S2_S1pin = -1;

  memset(dmd32RAM,0,sizeof(dmd32RAM));
  SPINBlocals.dmdframes = core_gameData->hw.display;

  SPINBlocals.solInv0     = (core_gameData->hw.gameSpecific1 >> 24) & 0xff;
  SPINBlocals.solInv1     = (core_gameData->hw.gameSpecific1 >> 16) & 0xff;
  SPINBlocals.solInv2     = (core_gameData->hw.gameSpecific1 >>  8) & 0xff;
  SPINBlocals.L16isGameOn =  core_gameData->hw.gameSpecific1        & 0xff;

  SPINBlocals.irqtimer = timer_alloc(spinb_z80int);
  SPINBlocals.irqfreq = core_gameData->hw.gameSpecific2;
  timer_adjust(SPINBlocals.irqtimer, 1.0/(double)SPINBlocals.irqfreq, 0, 1.0/(double)SPINBlocals.irqfreq);

  /* init PPI */
  ppi8255_init(&ppi8255_intf);

  /* Setup DMD External Address Callback*/
  i8051_set_eram_iaddr_callback(dmd_eram_address);
  /* Setup DMD Serial Port Callback */
  i8051_set_serial_tx_callback(dmd_serial_callback);

  // Gun Shot has no display at all
  if ((core_gameData->lcdLayout->type & CORE_SEGALL) == CORE_DMD)
    core_dmd_pwm_init(core_gameData->lcdLayout, CORE_DMD_PWM_PREINTEGRATED_LINEAR_4, CORE_DMD_PWM_PREINTEGRATED_LINEAR_4, 0);

  /* Init the dmd & sound board */
  sndbrd_0_init(core_gameData->hw.soundBoard,   2, memory_region(SPINB_MEMREG_SND1),NULL,NULL);
  SPINBlocals.nmiSeries = 0;
}

static MACHINE_INIT(spinbnmi) {
  machine_init_spinb();
  SPINBlocals.nmiSeries = 1;
}

static MACHINE_INIT(spinbnmi2) {
  machine_init_spinb();
  SPINBlocals.nmiSeries = 2;
}

static MACHINE_RESET(spinb) {
  SPINBlocals.volume = 122;
}

static MACHINE_STOP(spinb) {
  sndbrd_0_exit();

  timer_remove(SPINBlocals.irqtimer);
}

//Only the INT0 pin is configured for read access and we handle that in the dmd command handler
static READ_HANDLER(i8031_port_read)
{
	int data = 0;
	LOG(("%4x:port read @ %x data = %x\n",activecpu_get_pc(),offset,data));
	return data;
}

static void P1_update(int data)
{
  int chg = data ^ SPINBlocals.dmdP1;	// bits which have changed
  int whi = chg & data;					// bits which went high
  int wlo = chg & SPINBlocals.dmdP1;	// bits which went low

  if (SPINBlocals.DMDStat0pend) {
    SPINBlocals.DMDStat0 = GETBIT(data,STAT0);
    SPINBlocals.DMDStat0pend = FALSE;
  }

  if (chg)
  {
    // RAM Chip ~Enable
    if (SPINBlocals.nmiSeries != 2) {
      if (GETBIT(chg,RAMCE)) {
        SPINBlocals.DMDRamEnabled = !GETBIT(data,RAMCE);
      }
    } else {
      if (chg & 0x21) {
        SPINBlocals.DMDRamEnabled = !GETBIT(data,RAMCE) && !GETBIT(data,READY);
      }
    }

    // Data Enable
    if (GETBIT(chg,DESP)) {
    }

    // Row Data
    if (GETBIT(whi,RDATA)) {
      SPINBlocals.DMDRow = 0;
      SPINBlocals.DMDCol = 0;
    }

    // Row Clock
    if (GETBIT(whi,ROWCK)) {
      SPINBlocals.DMDCol = 0;
      SPINBlocals.DMDRow++;
      if (SPINBlocals.DMDRow >= 32) {
        SPINBlocals.DMDRow = 0;
        SPINBlocals.DMDFrame++;
        if (SPINBlocals.DMDFrame >= SPINBlocals.dmdframes) {
          SPINBlocals.DMDFrame = 0;
        }
      }
    }

    // Column Latch
    if (GETBIT(chg,COLATCH)) {
    }

    // DMD Ready (to read next command)
    if (SPINBlocals.nmiSeries != 2) {
      if (GETBIT(chg,READY)) {
        SPINBlocals.DMDReady = GETBIT(data,READY);
        if (GETBIT(wlo,READY)) {
          cpu_set_irq_line(SPINB_CPU_DMD, I8051_INT0_LINE, CLEAR_LINE);
        }
      }
    } else {
      if (chg & 0x21) {
        SPINBlocals.DMDRom1Enabled = GETBIT(data,RAMCE) && !GETBIT(data,READY);
        SPINBlocals.DMDRom2Enabled = !GETBIT(data,RAMCE) && GETBIT(data,READY);
        /* P1.0/P1.5 drive a 74HC139: Y0 = RAM, Y1 = ROM1, Y2 = ROM2, Y3 = command latch. Y3 also
           clears the CI7 flip-flop, which drops BUSY and releases /INT0 (see dmdbd_w) */
        if (GETBIT(data,RAMCE) && GETBIT(data,READY)) {
          SPINBlocals.DMDReady = 1;
          cpu_set_irq_line(SPINB_CPU_DMD, I8051_INT0_LINE, CLEAR_LINE);
        }
      }
    }

    // DMD Status 0
    if (GETBIT(chg,STAT0)) {
      SPINBlocals.DMDStat0pend = TRUE;
    }

    // DMD Status 1
    if (GETBIT(chg,STAT1)) {
      SPINBlocals.DMDStat1 = GETBIT(data,STAT1);
    }
  }

#ifdef MAME_DEBUG
{
  static int prvstat;
  int newstat=DMDSTATUS;
  if (newstat!=prvstat && newstat==SB_ERROR) logerror("DMD reports error\n");
  prvstat=newstat;
}
#endif

  SPINBlocals.dmdP1 = data;
}

static WRITE_HANDLER(i8031_port_write)
{
    switch(offset) {
        //Used for external addressing...
        case 0:
        // break ?

        //Port 2 Used for external addressing, but we need to capture it here for access to external ram
        case 2:
            SPINBlocals.DMDPort2 = data;
            break;

        /*PORT 1:
            P1.0    (O) = Active Low Chip Enable for RAM (must be 0 to access ram) / A input of 2-of-4 decoder on VW
            P1.1    (O) = DESP (Data Enable?) - Goes to 0 while not sending serial data, 1 otherwise
            P1.2    (O) = RDATA  (Set to 1 when beginning @ row 0)
            P1.3    (O) = ROWCK  (Clocked after 16 bytes sent (ie, 1 row) : 0->1 transition)
            P1.4    (O) = COLATCH (Clocked after 1 row sent also) 1->0 transition
            P1.5    (O) = Active Low - Clears INT0? & Enables data in from main cpu / B input of 2-of-4 decoder on VW
            P1.6    (O) = STAT0
            P1.7    (O) = STAT1 */
        case 1:
            P1_update(data);
            break;

        /*PORT 3:
            P3.0/RXD (O) = SDATA (Output?)
            P3.1/TXD (O) = DOTCK
            P3.2/INT0(I) = Command Ready from Main CPU
            P3.3/INT1(O) = A16 to ROM1
            P3.4/TO  (O) = ROM1 Chip Enable (Active Low) / A18 to ROM1 on VW
            P3.5/T1  (O) = A17 to ROM1
            P3.6     (O) = /WR
            P3.7     (O) = /RD*/
        case 3:
            if (SPINBlocals.nmiSeries != 2) {
              SPINBlocals.DMDRom1Enabled = !(GET_BIT4);
            } else {
              SPINBlocals.DMDA17Enabled = GET_BIT5;
              SPINBlocals.DMDA18Enabled = GET_BIT4;
            }
            SPINBlocals.DMDA16Enabled = GET_BIT3;
            break;

        default:
            LOG(("writing to port %x data = %x\n",offset,data));
    }
}

//Read the command from the main cpu
static READ_HANDLER(dmd_readcmd)
{
	//LOG(("Reading DMD Command: %x\n",SPINBlocals.DMDData));
	return SPINBlocals.DMDData;
}

//Read Command from Main CPU
READ_HANDLER(sndcmd_r) { return SPINBlocals.SoundCmd; }

//Send commands to Digital Volume
WRITE_HANDLER(digvol_w) {
	if (data && SPINBlocals.volume < 142) SPINBlocals.volume++;
	if (!data && SPINBlocals.volume > 0)  SPINBlocals.volume--;
	LOGSND(("digvol_w = %x; volume = %d\n", data, SPINBlocals.volume));
	MSM5205_set_volume(0, SPINBlocals.volume*100/142);
	MSM5205_set_volume(1, SPINBlocals.volume*100/142);
}

//Sound Control - CPU #1 & CPU #2 (identical)
//FROM MANUAL (AND TOTALLY WRONG!)
//Bit 0 = Chip Select Data Rom 1
//Bit 1 = Chip Select Data Rom 2
//Bit 2 = A16 Select  Data Roms
//Bit 3 = Chip Select Data Rom 3
//Bit 4 = A17 Select  Data Roms
//Bit 5 = NC
//Bit 6 = A18 Select  Data Roms
//Bit 7 = NC

//GUESSED FROM WATCHING EMULATION
//Bit 0 = A16 Select  Data Roms
//Bit 1 = A17 Select  Data Roms
//Bit 2 = A18 Select  Data Roms
//Bit 3 = NC
//Bit 4 = NC
//Bit 5 = Chip Select Data Rom 3
//Bit 6 = Chip Select Data Rom 2
//Bit 7 = Chip Select Data Rom 1

WRITE_HANDLER(sndctrl_1_w)
{
	SPINBlocals.S1_A16 = GET_BIT0;
	SPINBlocals.S1_A17 = GET_BIT1;
	SPINBlocals.S1_A18 = GET_BIT2;
	SPINBlocals.S1_CS0 = !(GET_BIT7);	//Active Low
	SPINBlocals.S1_CS1 = !(GET_BIT6);	//Active Low
	SPINBlocals.S1_CS2 = !(GET_BIT5);	//Active Low
}

WRITE_HANDLER(sndctrl_2_w)
{
	SPINBlocals.S2_A16 = GET_BIT0;
	SPINBlocals.S2_A17 = GET_BIT1;
	SPINBlocals.S2_A18 = GET_BIT2;
	SPINBlocals.S2_CS0 = !(GET_BIT7);	//Active Low
	SPINBlocals.S2_CS1 = !(GET_BIT6);	//Active Low
	SPINBlocals.S2_CS2 = !(GET_BIT5);	//Active Low
}

static READ_HANDLER(SPINB_S1_MSM5205_READROM)
{
	int addr, data;
	addr = (SPINBlocals.S1_CS2<<20) | (SPINBlocals.S1_CS1<<19) |
		   (SPINBlocals.S1_A18<<18) | (SPINBlocals.S1_A17<<17) |
		   (SPINBlocals.S1_A16<<16) | (SPINBlocals.S1_AHI<<8) |
		   (SPINBlocals.S1_ALO);
	data = (UINT8)*(memory_region(REGION_USER1) + addr);
	return data;
}

static READ_HANDLER(SPINB_S2_MSM5205_READROM)
{
	int addr, data;
	addr = (SPINBlocals.S2_CS2<<20) | (SPINBlocals.S2_CS1<<19) |
		   (SPINBlocals.S2_A18<<18) | (SPINBlocals.S2_A17<<17) |
		   (SPINBlocals.S2_A16<<16) | (SPINBlocals.S2_AHI<<8)  |
		   (SPINBlocals.S2_ALO);
	data = (UINT8)*(memory_region(REGION_USER2) + addr);
	return data;
}


static WRITE_HANDLER(SPINB_S1_MSM5205_w) {
  SPINBlocals.S1_MSMDATA = data;
}
static WRITE_HANDLER(SPINB_S2_MSM5205_w) {
  SPINBlocals.S2_MSMDATA = data;
}

/* MSM5205 interrupt callback */
static void SPINB_S1_msmIrq(int data) {
  //Write data
  if(!SPINBlocals.S1_Reset) {
	int mdata = SPINBlocals.S1_MSMDATA>>(4*SPINBlocals.S1_PC0);	//PC0 determines if lo or hi nibble is fed
	MSM5205_data_w(0, mdata&0x0f);
  }
  //Flip it..
  SPINBlocals.S1_PC0 = !SPINBlocals.S1_PC0;
}

/* MSM5205 interrupt callback */
static void SPINB_S2_msmIrq(int data) {
  //Write data
  if(!SPINBlocals.S2_Reset) {
	int mdata = SPINBlocals.S2_MSMDATA>>(4*SPINBlocals.S2_PC0);	//PC0 determines if lo or hi nibble is fed
	MSM5205_data_w(1, mdata&0x0f);
  }
  //Flip it..
  SPINBlocals.S2_PC0 = !SPINBlocals.S2_PC0;
}

/* ------------------- */
/* MAIN CPU MEMORY MAP */
/* ------------------- */
static MEMORY_READ_START(spinb_readmem)
{0x0000,0x3fff,MRA_ROM},
{0x4000,0x5fff,MRA_RAM},
{0x6000,0x6003,ppi8255_0_r},
{0x6400,0x6403,ppi8255_1_r},
{0x6800,0x6803,ppi8255_2_r},
{0x6c00,0x6c03,ppi8255_3_r},
MEMORY_END

static MEMORY_WRITE_START(spinb_writemem)
{0x0000,0x3fff,MWA_ROM},
{0x4000,0x43ff,MWA_RAM},
{0x4400,0x45ff,MWA_RAM, &generic_nvram, &generic_nvram_size},
{0x4600,0x5fff,MWA_RAM},
{0x6000,0x6003,ppi8255_0_w},
{0x6400,0x6403,ppi8255_1_w},
{0x6800,0x6803,ppi8255_2_w},
{0x6c00,0x6c03,ppi8255_3_w},
{0x6c20,0x6c20,soundbd_w},
{0x6c40,0x6c45,lamp_ex_w},
{0x6c60,0x6c60,dmdbd_w},
{0x6ce0,0x6ce0,X6ce0_w},
MEMORY_END

static MEMORY_READ_START(spinb_readmem2)
{0x0000,0x7fff,MRA_ROM},
{0x8000,0x85ff,MRA_RAM},
{0x8600,0x86ff,MRA_RAM},
{0xc000,0xc003,ppi8255_0_r},
{0xc400,0xc403,ppi8255_1_r},
{0xc800,0xc803,ppi8255_2_r},
{0xcc00,0xcc03,ppi8255_3_r},
MEMORY_END

static MEMORY_WRITE_START(spinb_writemem2)
{0x8000,0x83ff,MWA_RAM},
{0x8400,0x85ff,MWA_RAM, &generic_nvram, &generic_nvram_size},
{0x8600,0x86ff,MWA_RAM},
{0xc000,0xc003,ppi8255_0_w},
{0xc400,0xc403,ppi8255_1_w},
{0xc800,0xc803,ppi8255_2_w},
{0xcc00,0xcc03,ppi8255_3_w},
{0xcc20,0xcc20,soundbd_w},
{0xcc60,0xcc60,dmdbd_w},
MEMORY_END

/* ------------------- */
/* DMD CPU MEMORY MAP  */
/* ------------------- */

//The MC51 cpu's can all access up to 64K ROM & 64K RAM in the SAME ADDRESS SPACE
//It uses separate commands to distinguish which area it's reading/writing!
//So to handle this, the cpu core automatically adjusts all external memory access to the follwing setup..
//00000 -  FFFF is used for MOVC(/PSEN=0) commands
//10000 - 1FFFF is used for MOVX(/RD=0 or /WR=0) commands
// We'll map as follows to make it all fit into linear address space:
//     00000 - 0FFFF (ROM0 - 64K)
//     10000 - 13FFE (RAM - 16K minus 1 byte... which should suffice all needs)
//     13FFF         (DATA CMD FROM CPU)
//     14000 - FFFFF (ROM1 and ROM2)
// The region only covers the DMD ROMs a game has (0x14000 bytes when there is no ROM1/ROM2),
// and the boot RAM test reads up to 0x1ffff: read unpopulated space as open bus
static READ_HANDLER(dmd_extrom_r)
{
	const UINT32 addr = 0x14000 + offset;
	return addr < memory_region_length(SPINB_MEMREG_DMD) ? memory_region(SPINB_MEMREG_DMD)[addr] : 0xff;
}

static MEMORY_READ_START(spinbdmd_readmem)
	{ 0x00000, 0x0ffff, MRA_ROM },
	{ 0x10000, 0x13ffe, MRA_RAM },
	{ 0x13fff, 0x13fff, dmd_readcmd },
	{ 0x14000, 0xfffff, dmd_extrom_r },
MEMORY_END

static MEMORY_WRITE_START(spinbdmd_writemem)
	{ 0x00000, 0x0ffff, MWA_ROM },		//This area can never really be accessed by the cpu core but we'll put this here anyway
#if DMD_FROM_RAM
	{ 0x10000, 0x13ffe, MWA_RAM, &dmd32RAM },
#else
	{ 0x10000, 0x13ffe, MWA_RAM },
#endif
	{ 0x13fff, 0xfffff, MWA_NOP },
MEMORY_END

static PORT_READ_START( spinbdmd_readport )
	{ 0x00,0xff, i8031_port_read },
PORT_END

static PORT_WRITE_START( spinbdmd_writeport )
	{ 0x00,0xff, i8031_port_write },
PORT_END


/* --------------------- */
/* SOUND CPU MEMORY MAP  */
/* --------------------- */

//CPU #1 - SOUND EFFECTS SAMPLES
static MEMORY_READ_START(spinbsnd1_readmem)
	{ 0x0000, 0x1fff, MRA_ROM },
	{ 0x2000, 0x3fff, MRA_RAM },
	{ 0x4000, 0x4003, ppi8255_4_r},
	{ 0x8000, 0x8000, sndcmd_r},
MEMORY_END
static MEMORY_WRITE_START(spinbsnd1_writemem)
	{ 0x0000, 0x1fff, MWA_ROM },
	{ 0x2000, 0x3fff, MWA_RAM },
	{ 0x4000, 0x4003, ppi8255_4_w},
	{ 0x6000, 0x6000, sndctrl_1_w},
MEMORY_END

//CPU #2 - MUSIC SAMPLES
static MEMORY_READ_START(spinbsnd2_readmem)
	{ 0x0000, 0x1fff, MRA_ROM },
	{ 0x2000, 0x3fff, MRA_RAM },
	{ 0x4000, 0x4003, ppi8255_5_r},
	{ 0x8000, 0x8000, sndcmd_r},
MEMORY_END
static MEMORY_WRITE_START(spinbsnd2_writemem)
	{ 0x0000, 0x1fff, MWA_ROM },
	{ 0x2000, 0x3fff, MWA_RAM },
	{ 0x4000, 0x4003, ppi8255_5_w},
	{ 0x6000, 0x6000, sndctrl_2_w},
	{ 0xa000, 0xa000, digvol_w},
MEMORY_END

/* DMD DRIVER */
static MACHINE_DRIVER_START(spinbdmd)
  MDRV_CPU_ADD(I8051, SPINB_8051CPU_FREQ)	/*16 Mhz*/
  MDRV_CPU_MEMORY(spinbdmd_readmem, spinbdmd_writemem)
  MDRV_CPU_PORTS(spinbdmd_readport, spinbdmd_writeport)
  // FIXME Correctly implement PWM DMD implementation (This is a quick hack with flickering issues)
  MDRV_CPU_PERIODIC_INT(SPINBdmd_update, 60)
  MDRV_INTERLEAVE(50)
MACHINE_DRIVER_END

/* SOUND SECTION DRIVER */
static MACHINE_DRIVER_START(spinbs5205) // Bushido, Mach2
  MDRV_CPU_ADD(Z80, 5000000)		// Schem shows 5/2 = 2.5Mhz, Bushido works with 2.5MHz, Mach2 has some stuttering then
  MDRV_CPU_FLAGS(CPU_AUDIO_CPU)
  MDRV_CPU_MEMORY(spinbsnd1_readmem, spinbsnd1_writemem)
  MDRV_CPU_ADD(Z80, 5000000)		// Schem shows 5/2 = 2.5Mhz, Bushido works with 2.5MHz, Mach2 has some stuttering then
  MDRV_CPU_FLAGS(CPU_AUDIO_CPU)
  MDRV_CPU_MEMORY(spinbsnd2_readmem, spinbsnd2_writemem)
  MDRV_INTERLEAVE(50)
  MDRV_SOUND_ADD(MSM5205, SPINB_msm5205Int)
MACHINE_DRIVER_END

/* SOUND SECTION DRIVER */
static MACHINE_DRIVER_START(spinbs6585) // Jolly Park
  MDRV_CPU_ADD(Z80, 5000000)		// Schem shows 5/2 = 2.5Mhz, but too slow to feed the MSM6585 at 16KHz (sound distorted), see above
  MDRV_CPU_FLAGS(CPU_AUDIO_CPU)
  MDRV_CPU_MEMORY(spinbsnd1_readmem, spinbsnd1_writemem)
  MDRV_CPU_ADD(Z80, 5000000)		// Schem shows 5/2 = 2.5Mhz, but too slow to feed the MSM6585 at 16KHz (sound distorted), see above
  MDRV_CPU_FLAGS(CPU_AUDIO_CPU)
  MDRV_CPU_MEMORY(spinbsnd2_readmem, spinbsnd2_writemem)
  MDRV_INTERLEAVE(50)
  MDRV_SOUND_ADD(MSM5205, SPINB_msm6585Int)
MACHINE_DRIVER_END

//Main Machine Driver (Main CPU Only)
MACHINE_DRIVER_START(spinb)
  MDRV_IMPORT_FROM(PinMAME)
  MDRV_CORE_INIT_RESET_STOP(spinb,spinb,spinb)
  MDRV_NVRAM_HANDLER(generic_0fill)
  MDRV_CPU_ADD_TAG("mcpu", Z80, SPINB_Z80CPU_FREQ)
  MDRV_CPU_MEMORY(spinb_readmem, spinb_writemem)
  MDRV_CPU_VBLANK_INT(spinb_vblank, 1)
  MDRV_SWITCH_UPDATE(spinb)
  MDRV_SWITCH_CONV(spinb_sw2m,spinb_m2sw)
  MDRV_DIPS(24) /* SL1-SL3; also places a simulator's game ports after the DIP ports */
MACHINE_DRIVER_END

//Main CPU without NMI, DMD, Sound hardware Driver (Bushido, Mach2)
MACHINE_DRIVER_START(spinbs1)
  MDRV_IMPORT_FROM(spinb)
  MDRV_IMPORT_FROM(spinbdmd)
  MDRV_IMPORT_FROM(spinbs5205)
  MDRV_SOUND_CMD(spinb_sndCmd_w)
  MDRV_SOUND_CMDHEADING("spinb")
MACHINE_DRIVER_END

//Main CPU with NMI, DMD, Sound hardware Driver (Jolly Park)
MACHINE_DRIVER_START(spinbs1n)
  MDRV_IMPORT_FROM(spinb)
  MDRV_CPU_MODIFY("mcpu")
  MDRV_CORE_INIT_RESET_STOP(spinbnmi,spinb,spinb)
  MDRV_CPU_PERIODIC_INT(spinb_z80nmi, SPINB_NMIFREQ)
  MDRV_IMPORT_FROM(spinbdmd)
  MDRV_IMPORT_FROM(spinbs6585)
  MDRV_SOUND_CMD(spinb_sndCmd_w)
  MDRV_SOUND_CMDHEADING("spinb")
MACHINE_DRIVER_END

//Main CPU with NMI, DMD, Sound hardware Driver, extended DMD memory (Verne's World)
MACHINE_DRIVER_START(spinbs1n2)
  MDRV_IMPORT_FROM(spinb)
  MDRV_CPU_MODIFY("mcpu")
  MDRV_CORE_INIT_RESET_STOP(spinbnmi2,spinb,spinb)
  MDRV_CPU_MEMORY(spinb_readmem2, spinb_writemem2)
  MDRV_CPU_PERIODIC_INT(spinb_z80nmi, SPINB_NMIFREQ)
  MDRV_IMPORT_FROM(spinbdmd)
  MDRV_CPU_ADD(Z80, 5000000)		// Schem shows 5/2 = 2.5Mhz, but too slow to feed the MSM6585 at 16KHz (sound distorted), see above
  MDRV_CPU_FLAGS(CPU_AUDIO_CPU)
  MDRV_CPU_MEMORY(spinbsnd1_readmem, spinbsnd1_writemem)
  MDRV_CPU_ADD(Z80, 5000000)		// Schem shows 5/2 = 2.5Mhz, but too slow to feed the MSM6585 at 16KHz (sound distorted), see above
  MDRV_CPU_FLAGS(CPU_AUDIO_CPU)
  MDRV_CPU_MEMORY(spinbsnd2_readmem, spinbsnd2_writemem)
  MDRV_INTERLEAVE(50)
  MDRV_SOUND_ADD(MSM5205, SPINB_msm6585Int)
  MDRV_SOUND_CMD(spinb_sndCmd_w)
  MDRV_SOUND_CMDHEADING("spinb")
MACHINE_DRIVER_END

// Gun Shot: single MSM6585(?) sound board, no display, no NVRAM, just 8 DIPs
static SWITCH_UPDATE(gunshot) {
  if (inports) {
    CORE_SETKEYSW(inports[CORE_COREINPORT], 0x29, 1);
  }
}
/* TODO: Which chip Gun Shot actually carries is not 100% clear yet AFAIK. The name here says 6585 but
   everything in it describes an MSM5205 - 384kHz rather than 640kHz, an MSM5205_ rate
   selector, and variant 0 - and it is only the 5205 that has a 384kHz mode at all, so
   the name is the part that looks wrong. MAME reached the same place from the other
   side: "Gun Shot has been connected to MSM5205 for now, and the sounds are correct".
   Left as is for now; needs to be verified, and then the clock and the selector both have to change with it, not just the variant flag.
   Note this also decides what a VGM log claims the chip is, via the header attr in MSM5205_sh_start() */
static struct MSM5205interface gunshot_msm6585Int = {
  1,
  384000,
  {SPINB_S1_msmIrq},
  {MSM5205_S48_4B},
  {0},
  {50}
};
MACHINE_DRIVER_START(gunshot)
  MDRV_IMPORT_FROM(PinMAME)
  MDRV_CORE_INIT_RESET_STOP(spinb,spinb,spinb)
  MDRV_CPU_ADD(Z80, 4000000) // Z80A, pics show 8 MHz quartz, so divided by 2
  MDRV_CPU_MEMORY(spinb_readmem, spinb_writemem)
  MDRV_CPU_VBLANK_INT(spinb_vblank, 1)
  MDRV_SWITCH_UPDATE(gunshot)
  MDRV_DIPS(8)

  MDRV_CPU_ADD(Z80, 3000000)
  MDRV_CPU_FLAGS(CPU_AUDIO_CPU)
  MDRV_CPU_MEMORY(spinbsnd1_readmem, spinbsnd1_writemem)
  MDRV_SOUND_ADD(MSM5205, gunshot_msm6585Int)
  MDRV_SOUND_CMD(spinb_sndCmd_w)
  MDRV_SOUND_CMDHEADING("spinb")
MACHINE_DRIVER_END

/* -------------------- */
/* DMD DRAWING ROUTINES */
/* -------------------- */

//DRAW DMD FROM RAM OPTION

#if DMD_FROM_RAM
static INTERRUPT_GEN(SPINBdmd_update) {
#ifdef MAME_DEBUG
  static int offset = 0;
#endif
  UINT8 *RAM  = ((UINT8 *)dmd32RAM);
  UINT8 *RAM2;
  int ii,jj;

  RAM = RAM + SPINBlocals.DMDPage;
  RAM2 = RAM + 0x200;

#ifdef MAME_DEBUG
  core_textOutf(50,20,1,"offset=%08x", offset);
  memset(SPINBlocals.rawDMD,0,sizeof(SPINBlocals.rawDMD));

  if(!debugger_focus) {
  if(keyboard_pressed_memory_repeat(KEYCODE_C,2))
	  offset=0;
  if(keyboard_pressed_memory_repeat(KEYCODE_V,2))
	  offset+=0x400;
  if(keyboard_pressed_memory_repeat(KEYCODE_B,2))
	  offset-=0x400;
  if(keyboard_pressed_memory_repeat(KEYCODE_N,2))
	  offset+=0x100;
  if(keyboard_pressed_memory_repeat(KEYCODE_M,2))
	  offset-=0x100;
  if(keyboard_pressed_memory_repeat(KEYCODE_Z,2))
	  offset+=0x10;
  if(keyboard_pressed_memory_repeat(KEYCODE_X,2))
	  offset-=0x10;
  if(keyboard_pressed_memory_repeat(KEYCODE_COMMA,2))
	  offset+=0x1;
  if(keyboard_pressed_memory_repeat(KEYCODE_STOP,2))
	  offset-=0x1;
  }
  RAM += offset;
  RAM2 += offset;
#endif

  for (ii = 0; ii < 32; ii++) {
    UINT8 *line = &SPINBlocals.rawDMD[ii * layout->length];
    for (jj = 0; jj < (128/8); jj++) {
	  UINT8 intens1, intens2, dot1, dot2;
	  dot1 = core_revbyte(RAM[0]);
	  dot2 = core_revbyte(RAM2[0]);
	  intens1 = 2*(dot1 & 0x55) + (dot2 & 0x55);
      intens2 =   (dot1 & 0xaa) + (dot2 & 0xaa)/2;

      *line++ = (intens2>>6) & 0x03;
      *line++ = (intens1>>6) & 0x03;
      *line++ = (intens2>>4) & 0x03;
      *line++ = (intens1>>4) & 0x03;
      *line++ = (intens2>>2) & 0x03;
      *line++ = (intens1>>2) & 0x03;
      *line++ = (intens2)    & 0x03;
      *line++ = (intens1)    & 0x03;
      RAM += 1; RAM2 += 1;
    }
  }
  core_dmd_submit_frame(layout, SPINBlocals.rawDMD, 1);
}

#else

//DRAW DMD FROM SERIAL PORT DATA

// translate dot intensities
static const int intens[3][4]= {
 {0,3,3,3},
 {0,1,3,3},
 {0,1,2,3}
};

static INTERRUPT_GEN(SPINBdmd_update) {
  int     row,col,bit,dot;
  UINT8   *line;
  UINT8   d1,d2,d3;

  for (row=0; row < 32; row++)
  {
    line = &SPINBlocals.rawDMD[row * 128];
    for (col=0; col < 16; col++)
    {
      d1=dmd32RAM[0][row][col];
      d2=dmd32RAM[1][row][col];
      d3=dmd32RAM[2][row][col];
      for(bit=0; bit < 8; bit++)
      {
        dot = (d1&1) + (d2&1) + (d3&1);
        dot = intens[SPINBlocals.dmdframes-1][dot];
        *line++ = dot;
        d1>>=1; d2>>=1; d3>>=1;
      }
    }
  }
  core_dmd_submit_frame(core_gameData->lcdLayout->importedLayout ? core_gameData->lcdLayout->importedLayout : core_gameData->lcdLayout, SPINBlocals.rawDMD, 1);
}
#endif
