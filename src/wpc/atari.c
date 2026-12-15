/************************************************************************************************
 Atari Pinball
 -----------------

   Generation 1: Hardware: (From Atarians -> Space Riders)
		CPU: M6800? (Fixed Frequency of 1MHz)
			 INT: NMI @ 250Hz

   Generation 2: Hardware: (Superman -> Hercules)
		CPU: M6800 (Alternating frequency of 1MHz & 0.667MHz)
			 INT: IRQ - Fixed @ 488Hz?
		IO: DMA (Direct Memory Access/Address)
		DISPLAY: 5x6 Digit 7 Segment Display
		SOUND:	 Frequency + Noise Generator, Programmable Timers

   Generation 3: Hardware: (Road Runner and beyond?)
		same as generation 2, but more dip switches (maybe related to prototype states)

************************************************************************************************/
#include <stdarg.h>
#include "driver.h"
#include "cpu/m6800/m6800.h"
#include "core.h"
#include "sndbrd.h"
#include "snd_cmd.h"
#include "atari.h"

#define ATARI_VBLANKFREQ      60 /* VBLANK frequency in HZ*/
#define ATARI_IRQFREQ        488 /* IRQ interval in HZ */
#define ATARI_NMIFREQ        244 /* NMI frequency in HZ */

/*----------------
/  Local variables
/-----------------*/
static struct {
  int    vblankCount;
  UINT8  diagnosticLed;
  int    soldisable;
  UINT8  testSwBits;
  UINT32 solenoids;
  core_tSeg segments, pseg;
  int    snd1Enable;

  UINT8  dmaCount;
  UINT8  toggle;
} locals;

static UINT8 latch[] = {
  0, 0, 0, 0, 0
};

static INTERRUPT_GEN(ATARI1_nmihi) {
	cpu_set_nmi_line(ATARI_CPU, PULSE_LINE);
	locals.dmaCount++;
	if (locals.dmaCount > 1) {
		locals.dmaCount = 0;
		locals.toggle = !locals.toggle;
	}
}

static void ATARI2_irq(int state) {
  cpu_set_irq_line(ATARI_CPU, M6800_IRQ_LINE, state ? ASSERT_LINE : CLEAR_LINE);
}

static INTERRUPT_GEN(ATARI2_irqhi) {
  ATARI2_irq(1);
}

static WRITE_HANDLER(intack_w) {
  ATARI2_irq(0);
}

/* only needed for real hardware */
static WRITE_HANDLER(watchdog_w) {
//logerror("Watchdog reset!\n");
}

/*-------------------------------
/  copy local data to interface
/--------------------------------*/
static INTERRUPT_GEN(ATARI1_vblank) {
  locals.vblankCount++;

  /*-- solenoids --*/
  coreGlobals.solenoids = locals.solenoids;
  if ((locals.vblankCount % ATARI_SOLSMOOTH) == 0) {
    locals.solenoids = coreGlobals.pulsedSolState;
  }

  /*-- display --*/
  if ((locals.vblankCount % ATARI_DISPLAYSMOOTH) == 0) {
    memcpy(coreGlobals.segments, locals.segments, sizeof(coreGlobals.segments));
  }

  //Flippers are activated differently for almost every pinball of this generation...
  // TODO: wired flippers only sampled once per frame: also call core_updateWiredFlippers(TRUE) from a ~1 ms periodic interrupt, if any (see core.h)
  core_updateSw(TRUE);
}

static INTERRUPT_GEN(ATARI2_vblank) {
  locals.vblankCount ++;

  /*-- lamps --*/
  if ((locals.vblankCount % ATARI_LAMPSMOOTH) == 0) {
    memcpy((void*)coreGlobals.lampMatrix, (void*)coreGlobals.tmpLampMatrix, sizeof(coreGlobals.tmpLampMatrix));
  }

  /*-- solenoids --*/
  if ((locals.vblankCount % ATARI_SOLSMOOTH) == 0) {
    coreGlobals.solenoids = locals.solenoids;
    if (locals.soldisable) locals.solenoids = coreGlobals.pulsedSolState;
  }

  /*-- display --*/
  if ((locals.vblankCount % ATARI_DISPLAYSMOOTH) == 0)
  {
    memcpy(coreGlobals.segments, locals.segments, sizeof(coreGlobals.segments));
	memset(locals.segments, 0x00, sizeof locals.segments);
  }

  /*update leds*/
  coreGlobals.diagnosticLed = locals.diagnosticLed;

  // TODO: wired flippers only sampled once per frame: also call core_updateWiredFlippers(core_getSol(16)) from a ~1 ms periodic interrupt, if any (see core.h)
  core_updateSw(core_getSol(16));
}

/*-- 4x4 does not multiplex anything that needs integrating here.  The game
/   blits all 33 output ports every second interrupt and slice_write puts the
/   digits, lamps and solenoids straight into coreGlobals as they arrive, so
/   this only has to advance the flipper state and read the cabinet.
/
/   It cannot share ATARI2_vblank: that one copies coreGlobals.lampMatrix from
/   tmpLampMatrix, copies coreGlobals.segments from locals.segments and then
/   zeroes locals.segments, and copies coreGlobals.solenoids from
/   locals.solenoids.  None of those three are written by this generation, so
/   sharing it wiped every output just before it reached the screen --*/
static INTERRUPT_GEN(ATARI4_vblank) {
  locals.vblankCount++;
  /*-- TODO: The flippers are always enabled here, in attract and on tilt too: the
  /   switch or relay that gates them on the board is not identified (yet).  $200A
  /   bits 0 and 4 hold rather than pulse, but no flipper button has a
  /   handler, so the ROM does not show they follow the button or the game --*/
  // TODO: wired flippers only sampled once per frame: also call core_updateWiredFlippers(TRUE) from a ~1 ms periodic interrupt, if any (see core.h)
  core_updateSw(TRUE);
}


static SWITCH_UPDATE(ATARI0) {
	if (inports) {
		coreGlobals.swMatrix[1] = (coreGlobals.swMatrix[1] & 0xc0) | (inports[ATARI_COMINPORT] & 0x0f) | ((inports[ATARI_COMINPORT] & 0x0300) >> 4);
		coreGlobals.swMatrix[0] = (inports[ATARI_COMINPORT] & 0x8000) >> 15;
	}
}

static SWITCH_UPDATE(ATARI1) {
	if (inports) {
		coreGlobals.swMatrix[1] = (coreGlobals.swMatrix[1] & 0xf0) | (inports[ATARI_COMINPORT] & 0x0f);
		coreGlobals.swMatrix[3] = (coreGlobals.swMatrix[3] & 0xfc) | ((inports[ATARI_COMINPORT] & 0x0300) >> 8);
		coreGlobals.swMatrix[0] = (inports[ATARI_COMINPORT] & 0x8000) >> 15;
	}
}

static SWITCH_UPDATE(ATARI2) {
	if (inports) {
		coreGlobals.swMatrix[1] = (coreGlobals.swMatrix[1] & 0x62) | (inports[ATARI_COMINPORT] & 0x9d);
	}
}

static int ATARI_sw2m(int no) {
	return no + 8;
}

static int ATARI_m2sw(int col, int row) {
	return col*8 + row - 8;
}

/* Switch reading */
// Gen 1
static READ_HANDLER(swg1_r) {
	/* the replay selector influences this readout */
	int i, dip2 = core_getDip(2);
	for (i=0; i < 4; i++) {
		core_setSw(ATARI_m2sw(8, 5+i), dip2 & (1 << i));
	}
	return (coreGlobals.swMatrix[1+(offset/8)] & (1 << (offset % 8))) ? 0xff : 0;
}

static READ_HANDLER(dipg1_r) {
	UINT8 *dipram = memory_region(ATARI_MEMREG_CPU) + 0x2000;
	dipram[offset] = (core_getDip(offset/8) & (1 << (offset % 8))) ? 0xff : 0;
	/* test switch and dip switch 1/1 are the same line */
	if (offset == 11) {
		dipram[offset] ^= locals.testSwBits;
		dipram[offset] = dipram[offset] ^ (coreGlobals.swMatrix[0] ? 0xff : 0x00);
	}
	if (offset)
		return dipram[offset];
	/* every second NMI pulse, a DMA interrupt is triggered.
	   Only if the 7th bit of dip switch 2/4 has changed when
	   that dip is read, the game code will proceed! */
	return locals.toggle ? (dipram[offset] | 0x40) : (dipram[offset] & 0xbf);
}
static WRITE_HANDLER(dipg1_w) {
	/* In fact, some games try to do that bit toggling stuff by themselves,
	   only MAME has a problem handling this: The code does a ROL instruction,
	   so MAME will perform a read followed by a write to that address.
	   The read process will overwrite the data with the dip settings. */
	UINT8 *dipram = memory_region(ATARI_MEMREG_CPU) + 0x2000;
	dipram[offset] = data;
}

// Gen 2
static READ_HANDLER(sw_r) {
	return ~coreGlobals.swMatrix[offset+1];
}

static READ_HANDLER(dip_r)  {
	UINT8 *dipram = memory_region(ATARI_MEMREG_CPU) + 0x2000;
	dipram[offset] = ~core_getDip(offset);
	return dipram[offset];
}
static WRITE_HANDLER(dip_w)  {
	UINT8 *dipram = memory_region(ATARI_MEMREG_CPU) + 0x2000;
	dipram[offset] = data;
}
static READ_HANDLER(dip2_r)  {
	UINT8 *dipram2 = memory_region(ATARI_MEMREG_CPU) + 0x2008;
	dipram2[offset] = core_getDip(offset+4);
	return dipram2[offset];
}

/* display */
// Gen 1
static UINT8 *ram;

// Track Sound Commands:

/* The Atari boards have no sound command: the game CPU writes the tone registers of the
   board one step at a time (the latches below), and those writes are what sndbrd_data_w() logs.
   What the game asks its sound routine for is a value in RAM, which the routine then plays one
   step per call. Generation 1 (The Atarians, Time 2000, Airborne Avenger) keeps one down-counter
   per sound, and the game starts a sound by storing its length there ("LDAA #1F; STAA $A5"); the
   routine only decrements. The sound command is the counter's address and that length (0xA51F).
   The routine and the stores are read from the program: the routine is the only code that tests a
   counter and decrements it, and the stores are the STAA/STAB of an immediate length to one of the
   counters (The other two generation 1 programs and generation 2 are handled below) */
#define ATARI1_MAX_COUNTERS 8
#define ATARI1_MAX_STARTS   128
#define ATARI1_MAX_PENDING  32
static struct {
	int numCounters, counter[ATARI1_MAX_COUNTERS];
	int numStarts, pc[ATARI1_MAX_STARTS], addr[ATARI1_MAX_STARTS];
	/* the other layouts: a pending count per sound that the game raises, and the sound routine's code */
	int numPending, pending[ATARI1_MAX_PENDING], id[ATARI1_MAX_PENDING], routineLo, routineHi;
	UINT8 watch[0x200]; /* the RAM addresses above, by the handlers' offset: a write to any other returns at once */
} atari1cmd;

/* Space Riders: 13 slots of a step byte and a pending count (LDX #base ... LDAA 0,X; BNE; LDAA 1,X;
   BEQ; DEC 1,X), the game asks for slot n by adding to its pending count; Middle Earth: sound
   descriptors (LDX #descriptor; BSR routine) that point at their own step and pending bytes. The
   sound command is the slot number, or the address of the descriptor. The game's request is a
   rise of the pending count by code outside of the sound routine */
static void atari1_findPending(const UINT8 *rom) {
	int a, k;
	for (a = 0x7000; a < 0x8000 - 24; a++) {
		/* CE 00 base DF ?? 7F 00 ?? DE ?? A6 00 26 ?? A6 01 27 ?? 6A 01 */
		if (rom[a] == 0xce && rom[a+1] == 0x00 && rom[a+3] == 0xdf && rom[a+5] == 0x7f && rom[a+6] == 0x00 &&
		    rom[a+8] == 0xde && rom[a+10] == 0xa6 && rom[a+11] == 0x00 && rom[a+12] == 0x26 && rom[a+14] == 0xa6 &&
		    rom[a+15] == 0x01 && rom[a+16] == 0x27 && rom[a+18] == 0x6a && rom[a+19] == 0x01) {
			int base = rom[a+2], end = 0;
			for (k = a; k < a + 0x60; k++)
				if (rom[k] == 0x8c && rom[k+1] == 0x00 && rom[k+2] > base) {
					end = rom[k+2];
					break;
				}
			for (k = 0; k < (end - base) / 2 && k < ATARI1_MAX_PENDING; k++) {
				atari1cmd.pending[k] = base + 2 * k + 1;
				atari1cmd.id[k] = k;
				atari1cmd.numPending++;
			}
			atari1cmd.routineLo = a;
			atari1cmd.routineHi = a + 0x40;
			return;
		}
		/* DF ?? DF ?? EE 01 A6 00 26 ?? A6 01 26: the descriptor routine at r, called by LDX #d; BSR r */
		if (rom[a] == 0xdf && rom[a+2] == 0xdf && rom[a+4] == 0xee && rom[a+5] == 0x01 && rom[a+6] == 0xa6 &&
		    rom[a+7] == 0x00 && rom[a+8] == 0x26 && rom[a+10] == 0xa6 && rom[a+11] == 0x01 && rom[a+12] == 0x26) {
			for (k = 0x7000; k < 0x8000 - 6; k++)
				if (rom[k] == 0xce && rom[k+3] == 0x8d && k + 5 + (signed char)rom[k+4] == a) {
					int d = (rom[k+1] << 8) | rom[k+2], i, known = 0;
					if (d < 0x7000 || d >= 0x8000)
						continue;
					for (i = 0; i < atari1cmd.numPending; i++)
						known |= (atari1cmd.id[i] == d);
					if (!known && atari1cmd.numPending < ATARI1_MAX_PENDING) {
						int state = (rom[d+1] << 8) | rom[d+2]; // the pending byte follows the step byte
						atari1cmd.pending[atari1cmd.numPending] = (state >= 0x1000 ? state - 0x1000 : state) + 1; // (RAM mirror)
						atari1cmd.id[atari1cmd.numPending++] = d;
					}
				}
			atari1cmd.routineLo = a;
			atari1cmd.routineHi = a + 0x40;
			return;
		}
	}
}

static void atari1_findCounters(void) {
	const UINT8 *rom = memory_region(REGION_CPU1);
	int a, i;
	memset(&atari1cmd, 0, sizeof(atari1cmd));
	/* LDAA c; BEQ; LDX #table; JSR index; LDAB wave; DEC c */
	for (a = 0x7000; a < 0x8000 - 16; a++)
		if (rom[a] == 0x96 && rom[a+2] == 0x27 && rom[a+4] == 0xce && rom[a+7] == 0xbd && rom[a+10] == 0xf6 &&
		    rom[a+13] == 0x7a && rom[a+14] == 0x00 && rom[a+15] == rom[a+1] && atari1cmd.numCounters < ATARI1_MAX_COUNTERS)
			atari1cmd.counter[atari1cmd.numCounters++] = rom[a+1];
	if (atari1cmd.numCounters < 2) { // not this kind of program
		atari1cmd.numCounters = 0;
		atari1_findPending(rom);
		return;
	}
	/* STAA/STAB c, with the LDAA/LDAB # of its length a few bytes before */
	for (a = 0x7000 + 2; a < 0x8000 - 1; a++) {
		int reg = (rom[a] == 0x97) ? 0x86 : (rom[a] == 0xd7) ? 0xc6 : 0, k;
		if (!reg)
			continue;
		for (i = 0; i < atari1cmd.numCounters; i++)
			if (rom[a+1] == atari1cmd.counter[i]) {
				for (k = a - 2; k >= a - 10 && k >= 0x7000; k--)
					if (rom[k] == reg) {
						if (rom[k+1] && atari1cmd.numStarts < ATARI1_MAX_STARTS) {
							atari1cmd.pc[atari1cmd.numStarts] = a;
							atari1cmd.addr[atari1cmd.numStarts++] = rom[a+1];
						}
						break;
					}
			}
	}
}

static void atari1_logStart(int offset, int data, int old) {
	int i, pc;
	if (offset >= 0x200 || !atari1cmd.watch[offset])
		return;
	pc = activecpu_get_previouspc();
	for (i = 0; i < atari1cmd.numStarts; i++)
		if (atari1cmd.pc[i] == pc && atari1cmd.addr[i] == offset) {
			snd_cmd_log(0, (offset << 8) | data);
			return;
		}
	for (i = 0; i < atari1cmd.numPending; i++)
		if (atari1cmd.pending[i] == offset && data > old && (pc < atari1cmd.routineLo || pc >= atari1cmd.routineHi)) {
			snd_cmd_log(0, atari1cmd.id[i]);
			return;
		}
}

static WRITE_HANDLER(ram_w) {
	int old = ram[offset];
	ram[offset] = data;
	if (atari1cmd.numStarts || atari1cmd.numPending)
		atari1_logStart(offset, data, old);
	if (offset < 0x10) {
		if (offset % 4 == 3) {
			/* 1up to 4up lights */
			if ((data & 0x0f) == 0x08)
				coreGlobals.lampMatrix[16] |= (0x08 >> (offset/4));
			else
				coreGlobals.lampMatrix[16] &= ~(0x08 >> (offset/4));
		} else {
			/* player score displays */
			locals.segments[30 - offset*2].w = core_bcd2seg7a[data >> 4];
			locals.segments[31 - offset*2].w = core_bcd2seg7a[data & 0x0f];
		}
	} else if (offset == 0x1c || offset == 0x1d) {
		/* match & credit display */
		offset -= 0x1c;
		locals.segments[32 + offset*2].w = core_bcd2seg7a[data >> 4];
		locals.segments[33 + offset*2].w = core_bcd2seg7a[data & 0x0f];
	} else if (offset > 0x2f && offset < 0x40) {
		/* lamps (128 of them!) */
		int col;
		offset -= 0x30;
		col = (offset%4)*2 + offset/8;
		if (offset % 8 < 4) {
			coreGlobals.lampMatrix[col] = (coreGlobals.lampMatrix[col] & 0xf0) | (data & 0x0f);
			coreGlobals.lampMatrix[col+8] = (coreGlobals.lampMatrix[col+8] & 0xf0) | (data >> 4);
		} else {
			coreGlobals.lampMatrix[col] = (coreGlobals.lampMatrix[col] & 0x0f) | (data << 4);
			coreGlobals.lampMatrix[col+8] = (coreGlobals.lampMatrix[col+8] & 0x0f) | (data & 0xf0);
		}
	}
}
static WRITE_HANDLER(ram_w1) {
	int old = ram[offset+0x81];
	ram[offset+0x81] = data;
	if (atari1cmd.numPending)
		atari1_logStart(offset+0x81, data, old);
}
static WRITE_HANDLER(ram_w2) {
	int old = ram[offset+0x85];
	ram[offset+0x85] = data;
	if (atari1cmd.numPending)
		atari1_logStart(offset+0x85, data, old);
}
static WRITE_HANDLER(ram_w3) {
	int old = ram[offset+0x89];
	ram[offset+0x89] = data;
	if (atari1cmd.numPending)
		atari1_logStart(offset+0x89, data, old);
}
static WRITE_HANDLER(ram_w4) {
	int old = ram[offset+0x8d];
	ram[offset+0x8d] = data;
	if (atari1cmd.numPending)
		atari1_logStart(offset+0x8d, data, old);
}

static READ_HANDLER(ram_r) {
	if (offset == 0x80) return latch[0];
	if (offset == 0x84) return latch[1];
	if (offset == 0x88) return latch[2];
	if (offset == 0x8C) return latch[3];
	return ram[offset];
}

/*static READ_HANDLER(test_r) {
	logerror("read 0x%04x\n", offset);
	return 0xFF;
}*/

// Gen 2
static WRITE_HANDLER(disp0_w) {
	locals.pseg[offset].w = core_bcd2seg7a[data & 0x0f];
}

static WRITE_HANDLER(disp1_w) {
	static const int dispPos[] = { 49, 1, 9, 21, 29, 41, 61, 69 };
	int ii;
	data &= 0x07;
	for (ii = 0; ii < 7; ii++) {
		locals.segments[dispPos[ii]+data].w = locals.pseg[ii].w;
	}
}

/* solenoids */
// Gen 1
static void setLatch(int no, UINT8 data, UINT8 mask, int cnt) {
	/* table to adjust for original Atari sol numbers */
	static const UINT32 solTable[] = {
		0x00001, 0x00010, 0x04000, 0x00040,
		0x00002, 0x00020, 0x00008, 0x08000,
		0x00800, 0x00004, 0x00080, 0x02000,
		0x00400, 0x00200, 0x00100, 0x01000,
		0x20000, 0x10000, 0x40000, 0x80000
	};
	latch[no] = data;
	if (data & mask) {
		int i;
		for (i=0; i < cnt; i++) {
			if (data & (0x80 >> i))
				locals.solenoids |= solTable[4*no + i];
		}
	}
}
static WRITE_HANDLER(latch1080_w) {
	setLatch(0, data, 0xf0, 4);
	sndbrd_0_ctrl_w(0, (latch[0] & 0xF) | ((locals.snd1Enable & 1) << 4)); // Control line gets waveform and enable
}
static WRITE_HANDLER(latch1084_w) {
	setLatch(1, data, 0xf0, 4);
	sndbrd_0_data_w(0, (latch[2] & 0xF) | ((latch[1] & 0xF) << 4)); // Data line gets frequency and volume
}
static WRITE_HANDLER(latch1088_w) {
	setLatch(2, data, 0xf0, 4);
	sndbrd_0_data_w(0, (latch[2] & 0xF) | ((latch[1] & 0xF) << 4)); // Data line gets frequency and volume
}
static WRITE_HANDLER(latch108c_w) {
	setLatch(3, data, 0xff, 8);
}
/* Additional outputs on Time 2000 */
static WRITE_HANDLER(latch508c_w) {
	latch[4] = data;
	if (data) {
		locals.solenoids |= (data << 20);
	}
}

static READ_HANDLER(latch1080_r) {
	return latch[0];
}
static READ_HANDLER(latch1084_r) {
	return latch[1];
}
static READ_HANDLER(latch1088_r) {
	return latch[2];
}
static READ_HANDLER(latch108c_r) {
	return latch[3];
}
// Gen 2
static WRITE_HANDLER(sol0_w) {
	data &= 0x0f;
	if (data) {
		locals.solenoids |= 1 << (data-1);
		locals.soldisable = 0;
	} else locals.soldisable = 1;
}

static WRITE_HANDLER(sol1_w) {
	if (offset != 7) {
		if (data & 0x01) locals.solenoids |= (1 << (15 + offset));
		else locals.solenoids &= ~(1 << (15 + offset));
	}
}

/* lamps */
// Gen 1 (handled by display routine, see ram_w)
// Gen 2
static WRITE_HANDLER(lamp_w) {
	coreGlobals.tmpLampMatrix[offset] = data;
}

/* sound */
// Gen 1
static WRITE_HANDLER(soundg1_w) { // enable
	if (core_gameData->hw.gameSpecific1 & 2) { // spcrider / midearth
		locals.snd1Enable = 1;
		sndbrd_0_ctrl_w(0, (latch[0] & 0xF) | 0x10);
	}
}

static WRITE_HANDLER(audiog1_w) { // reset
	locals.snd1Enable = (data) ? 1 : 0; 
	if (core_gameData->hw.gameSpecific1 & 2) // spcrider / midearth
		locals.snd1Enable = 0;
	sndbrd_0_ctrl_w(0, (latch[0] & 0xF) | ((locals.snd1Enable & 1) << 4));
}
// Gen 2
static WRITE_HANDLER(sound0_w) {
	locals.diagnosticLed = data & 0x0f; /* coupled with waveform select */
	sndbrd_ctrl_w(0, data);
}

static WRITE_HANDLER(sound1_w) {
	sndbrd_data_w(0, data);
}

/*-----------------------------------------
/  Memory map for CPU board (GENERATION 1)
/------------------------------------------*/
static MEMORY_READ_START(ATARI1_readmem)
{0x0000,0x01ff, ram_r},			/* RAM */
{0x0200,0x0200,	MRA_ROM},		/* fake NVRAM */
{0x1080,0x1080,	latch1080_r},	/* read latches */
{0x1084,0x1084,	latch1084_r},	/* read latches */
{0x1088,0x1088,	latch1088_r},	/* read latches */
{0x108c,0x108c,	latch108c_r},	/* read latches */
{0x2000,0x200f,	dipg1_r},		/* dips */
{0x2010,0x204f,	swg1_r},		/* inputs */
{0x7000,0x7fff,	MRA_ROM},		/* ROM */
{0xf000,0xffff,	MRA_ROM},		/* reset vector */
MEMORY_END

static MEMORY_WRITE_START(ATARI1_writemem)
{0x0000,0x01ff, ram_w, &ram},	/* RAM */
{0x0200,0x0200,	MWA_RAM, &generic_nvram, &generic_nvram_size},	/* fake NVRAM */
{0x1000,0x107f, ram_w},			/* RAM mirror, on Middle Earth only */
{0x1080,0x1080,	latch1080_w},	/* solenoids */
{0x1081,0x1083, ram_w1},		/* RAM mirror, on Middle Earth only */
{0x1084,0x1084,	latch1084_w},	/* solenoids */
{0x1085,0x1087, ram_w2},		/* RAM mirror, on Middle Earth only */
{0x1088,0x1088,	latch1088_w},	/* solenoids */
{0x1089,0x108b, ram_w3},		/* RAM mirror, on Middle Earth only */
{0x108c,0x108c,	latch108c_w},	/* solenoids */
{0x108d,0x11ff, ram_w4},		/* RAM mirror, on Middle Earth only */
{0x2000,0x200f,	dipg1_w},		/* dip switch memory area is written to by code */
{0x3000,0x3000,	soundg1_w},		/* audio enable */
{0x4000,0x4000,	watchdog_w},	/* watchdog reset? */
{0x508c,0x508c,	latch508c_w},	/* additional solenoids, on Time 2000 only */
{0x6000,0x6fff,	audiog1_w},		/* audio reset */
{0xffff,0xffff,	MWA_NOP},		/* Middle Earth writes here */
MEMORY_END

// Gen 2 memory handling - RAM and NVRAM is mirrored!
static UINT8 *atari_RAM, *atari_CMOS;
static NVRAM_HANDLER(ATARI) {
  core_nvram(file, read_or_write, atari_CMOS, 0x100, 0x00);
}
static READ_HANDLER(ram2_r) { return atari_RAM[offset]; }

// Track Sound Commands:

/* Generation 2 (Superman, Hercules, Road Runner): the system program keeps one pending count per
   sound number, and the game's sound instruction (the same routine in every game, "PSHA; LDX #base;
   ANDA #1F; JSR add; ...; INC 0,X") raises it. The driver in the interrupt plays the pending sounds
   and takes the counts down itself. The sound command is the sound number. The INC is in a loop
   (the high bits of the operand are a repeat count), only the first one is a command: the next
   ones are not preceded by another RAM write */
static struct { int base, incPc, inLoop; } atari2cmd;

static void atari2_findInstruction(void) {
	const UINT8 *rom = memory_region(REGION_CPU1);
	int a, k;
	memset(&atari2cmd, 0, sizeof(atari2cmd));
	for (a = 0x2800; a < 0x4000 - 48; a++)
		if (rom[a] == 0x36 && rom[a+1] == 0xce && rom[a+2] == 0x00 && rom[a+4] == 0x84 && rom[a+5] == 0x1f && rom[a+6] == 0xbd)
			for (k = a + 7; k < a + 40; k++)
				if (rom[k] == 0x6c && rom[k+1] == 0x00) { // INC 0,X
					atari2cmd.base = rom[a+3];
					atari2cmd.incPc = k;
					return;
				}
}

static WRITE_HANDLER(ram2_w) {
	atari_RAM[offset] = data;
	if (atari2cmd.incPc) {
		int inc = (activecpu_get_previouspc() == atari2cmd.incPc);
		if (inc && !atari2cmd.inLoop)
			snd_cmd_log(0, (offset & 0xff) - atari2cmd.base);
		atari2cmd.inLoop = inc;
	}
}
// NVRAM only uses bottom nybble
static READ_HANDLER(nvram_r) { return atari_CMOS[offset]; }
static WRITE_HANDLER(nvram_w) { atari_CMOS[offset] = data & 0x0f; }

/*-----------------------------------------
/  Memory map for CPU board (GENERATION 2)
/------------------------------------------*/
static MEMORY_READ_START(ATARI2_readmem)
{0x0000,0x00ff,	ram2_r},	/* RAM */
{0x0100,0x01ff,	ram2_r},	/* mirrored RAM */
{0x0800,0x08ff,	nvram_r},	/* NVRAM */
{0x0900,0x09ff,	nvram_r},	/* mirrored NVRAM */
{0x1000,0x1007,	sw_r},		/* inputs */
{0x2000,0x2003,	dip_r},		/* dip switches */
{0x2008,0x200b,	dip2_r},	/* more dip switches??? Road Runner only! */
{0x2800,0x3fff,	MRA_ROM},	/* ROM */
{0xa800,0xbfff,	MRA_ROM},	/* ROM */
{0xe800,0xffff,	MRA_ROM},	/* reset vector */
MEMORY_END

static MEMORY_WRITE_START(ATARI2_writemem)
{0x0000,0x00ff,	ram2_w, &atari_RAM},	/* RAM */
{0x0100,0x01ff,	ram2_w},	/* mirrored RAM */
{0x0700,0x07ff,	ram2_w},	/* mirrored RAM */
{0x0800,0x08ff,	nvram_w, &atari_CMOS},	/* NVRAM */
{0x1800,0x1800,	sound0_w},	/* sound */
{0x1820,0x1820,	sound1_w},	/* sound */
{0x1840,0x1846,	disp0_w},	/* display data output */
{0x1847,0x1847,	disp1_w},	/* display digit enable & diagnostic LEDs */
{0x1860,0x1867,	lamp_w},	/* lamp output */
{0x1880,0x1880,	sol0_w},	/* solenoid output */
{0x18a0,0x18a7,	sol1_w},	/* solenoid enable & independent control output */
{0x18c0,0x18c1,	watchdog_w},/* watchdog reset */
{0x18e0,0x18e0,	intack_w},	/* interrupt acknowledge (resets IRQ state) */
{0x2000,0x2003,	dip_w},		/* dip switch memory area is written to by code */
MEMORY_END

static void init_common(void) {
  memset(&locals, 0, sizeof locals);
  sndbrd_0_init(core_gameData->hw.soundBoard, 1, memory_region(REGION_SOUND1), NULL, NULL);
}

static void atari1_initCmd(void) {
  int i;
  atari1_findCounters();
  for (i = 0; i < atari1cmd.numStarts; i++)
    atari1cmd.watch[atari1cmd.addr[i]] = 1;
  for (i = 0; i < atari1cmd.numPending; i++)
    if (atari1cmd.pending[i] < 0x200)
      atari1cmd.watch[atari1cmd.pending[i]] = 1;
  if (atari1cmd.numStarts || atari1cmd.numPending)
    sndbrd_logData(0, SNDBRD_DATALOG_OFF); // ram_w logs the sound commands
}

static MACHINE_INIT(ATARI1) {
  init_common();
  atari1_initCmd();
  locals.snd1Enable = 0;
}

/* Middle Earth uses an unusual way of polling the test switch. */
static MACHINE_INIT(ATARI1A) {
  init_common();
  atari1_initCmd();
  locals.testSwBits = 0x0f;
  locals.snd1Enable = 0;
}

static MACHINE_INIT(ATARI2) {
  init_common();
  atari2_findInstruction();
  if (atari2cmd.incPc)
    sndbrd_logData(0, SNDBRD_DATALOG_OFF); // ram2_w logs the sound commands
}

static MACHINE_STOP(ATARI) {
  sndbrd_0_exit();
}

MACHINE_DRIVER_START(ATARI1)
  MDRV_IMPORT_FROM(PinMAME)
  MDRV_CPU_ADD_TAG("mcpu", M6800, 1000000)
  MDRV_CPU_MEMORY(ATARI1_readmem, ATARI1_writemem)
  MDRV_CPU_VBLANK_INT(ATARI1_vblank, 1)
  MDRV_CPU_PERIODIC_INT(ATARI1_nmihi, ATARI_NMIFREQ)
  MDRV_CORE_INIT_RESET_STOP(ATARI1,NULL,ATARI)
  MDRV_NVRAM_HANDLER(generic_0fill)
  MDRV_DIPS(20)
  MDRV_SWITCH_UPDATE(ATARI1)

  MDRV_IMPORT_FROM(atari1s)
  MDRV_SOUND_CMD(sndbrd_0_data_w)
  MDRV_SOUND_CMDHEADING("ATARI1")
MACHINE_DRIVER_END

MACHINE_DRIVER_START(ATARI0)
  MDRV_IMPORT_FROM(ATARI1)
  MDRV_SWITCH_UPDATE(ATARI0)
MACHINE_DRIVER_END

MACHINE_DRIVER_START(ATARI1A)
  MDRV_IMPORT_FROM(ATARI1)
  MDRV_CORE_INIT_RESET_STOP(ATARI1A,NULL,ATARI)
MACHINE_DRIVER_END

MACHINE_DRIVER_START(ATARI2)
  MDRV_IMPORT_FROM(PinMAME)
  MDRV_CPU_ADD_TAG("mcpu", M6800, 780000)
  MDRV_CPU_MEMORY(ATARI2_readmem, ATARI2_writemem)
  MDRV_CPU_VBLANK_INT(ATARI2_vblank, 1)
  MDRV_CPU_PERIODIC_INT(ATARI2_irqhi, ATARI_IRQFREQ)
  MDRV_CORE_INIT_RESET_STOP(ATARI2,NULL,ATARI)
  MDRV_NVRAM_HANDLER(ATARI)
  MDRV_DIPS(32)
  MDRV_SWITCH_UPDATE(ATARI2)
  MDRV_DIAGNOSTIC_LEDH(4)
  MDRV_SWITCH_CONV(ATARI_sw2m,ATARI_m2sw)

  MDRV_IMPORT_FROM(atari2s)
  MDRV_SOUND_CMD(sndbrd_0_data_w)
  MDRV_SOUND_CMDHEADING("ATARI2")
MACHINE_DRIVER_END

MACHINE_DRIVER_START(ATARI3)
  MDRV_IMPORT_FROM(ATARI2)
  MDRV_DIPS(64)
MACHINE_DRIVER_END

/*-----------------------------------------
/  4x4 custom I/O -- the Atari "Pinball Slice"
/
/  4x4 shares no I/O with generations 1-3.  It uses Atari custom gate arrays
/  silkscreened PINBALL SLICE (schematic 039032-01, designators 12E and 13E).
/  Each is a 40-pin part with a 4-bit data bus, A0-A3 selecting 16 registers,
/  8 switch inputs and 16 outputs in four groups; two of them share a chip
/  select and split the byte, one driving D0-D3 and the other D4-D7.  Five such
/  pairs sit at $2000-$2400; the two 16-register devices at $2600/$2700 are
/  POKEYs.
/
/  Only the register roles the game code proves are decoded here.  Everything
/  else is stored and logged, because no datasheet for this part is known to
/  exist and the CPU-board sheet of the schematic has never surfaced.
/------------------------------------------*/
#define ATARI4_SLICE_DEVS 7  /* $2000,$2100,$2200,$2300,$2400,$2600,$2700 */

/*-- CPU: 1.5 MHz, given by one of the two owners.  Atari's other 6502 boards
/   of the era run 12.096 MHz / 8 = 1.512 MHz, within a percent of it.
/
/   IRQ: 60 Hz, the AC line frequency.  A mains zero-crossing interrupt is the
/   usual arrangement for a pinball of this period, and this is a US 60 Hz
/   machine (the wiring diagram's transformer has 120 V and 100 V primaries).
/   The interrupt handler costs a near-constant 3328 cycles, 13% of the CPU at
/   this rate. --*/
#define ATARI4_CPUFREQ 1500000
#define ATARI4_IRQFREQ 60

/*-- The game kicks $230C on every interrupt and inside its power-up busy-wait,
/   so a gap of a second means it has stopped running and the real board would
/   have reset. --*/
#define ATARI4_WDOG_IRQS (ATARI4_IRQFREQ)  /* ~1 s without a kick */
#define ATARI4_TEST_HOOKS 0  /* 1 = log every slice access */

#if ATARI4_TEST_HOOKS
#define SLICE_LOG logerror
#else
#define SLICE_LOG 1 ? (void)0 : (void)logerror  /* not variadic, for compilers before C99 */
#endif

static UINT8 *atari4_taskram;   /* $1000-$17FF: eight 256-byte task pages */
static UINT8 *atari4_CMOS;
static int atari4_taskbank;
static void atari4_setbank(int bank);

/*-- [dev][reg-0x0e] -> switch matrix column, or 0 for "not a switch port".
/   Matrix columns are 1-based, so column n here is the game's column n-1. --*/
static const UINT8 atari4_swcol[ATARI4_SLICE_DEVS][2] = {
  /* $200E, $200F */ { 2, 1 },
  /* $210E, $210F */ { 4, 3 },
  /* $220E, $220F */ { 6, 5 },
  /* $230E, $230F */ { 7, 0 },
  /* $240E, $240F */ { 0, 0 },
  /* $260E, $260F */ { 0, 0 },
  /* $270E, $270F */ { 0, 0 },
};

static struct {
  UINT8 reg[ATARI4_SLICE_DEVS][16];
  int   wdog;   /* interrupts since the last $230C kick */
} slice;

static UINT8 slice_read(int dev, int offset) {
  int reg = offset & 0x0f;
  UINT8 data;
  if (offset & 0xf0)
    SLICE_LOG("4x4 slice R dev=%d OFFPAGE off=%02X\n", dev, offset & 0xff);
  /*-- The debounce routine at $9248 does not scan the switch columns in device
  /   order.  It reads their addresses from a pointer table at $8834, and that
  /   table is
  /
  /       col 0  $200F    col 1  $200E
  /       col 2  $210F    col 3  $210E
  /       col 4  $220F    col 5  $220E
  /       col 6  $230E
  /
  /   -- register F before register E within each device, and a seventh column
  /   on device 3.  Seven ports of eight give the 56 switches SW00-SW37, and
  /   the switch number the game dispatches on is col*8+bit (the identity table
  /   at $875F).
  /
  /   The inputs have 470R pull-ups to +5V and the switches pull to switch
  /   ground, so a closed switch reads low and $9248 inverts before storing. --*/
  /*-- The two POKEYs carry the game's sixteen DIP switches on their pot
  /   inputs.  The board has two CTS 206-8 packs, each switch in series with a
  /   resistor, and the game reads them the canonical way: write POTGO at
  /   register $0B, then read ALLPOT at $08.  A closed switch pulls its line
  /   down so the conversion finishes at once and its ALLPOT bit is already
  /   clear by the time the read happens; an open one leaves the bit set.  So
  /   ALLPOT reads back as the complement of the switches.
  /
  /   There are only three reads of ALLPOT in the whole ROM, and between them
  /   they account for every dip the game uses:
  /
  /     $93D6   first pack, AND #$1C -- bits 2, 3 and 4.  A three-bit level
  /             that sets a lamp duty cycle: the tick routine at $93DE adds it
  /             to the free-running counter $300E and turns lamp layer $3148
  /             on at $20 and off again at $40, so a larger value is a shorter
  /             on-time.
  /     $992D   first pack, whole byte.  Its one caller, $9F4D, masks #$C0 and
  /             decrements the BCD credit counter at $07C5 when either bit is
  /             set.  Both clear is free play.
  /     $993D   second pack, whole byte -- and nothing calls it.  No JSR
  /             reaches it and its address appears nowhere as a cell, so the
  /             second CTS 206-8 is not read by this ROM at all.
  /
  /   Bits 0, 1 and 5 of the first pack are never masked out of either read,
  /   so eight of the sixteen dips do nothing.  The game runs in any
  /   combination; with the stock defaults it is on free play.
  /
  /   POT0-7 read the same switches as counts: 0 for a closed switch, whose
  /   conversion ends at once, and 228, the end of the scan, for an open one.
  /   The other POKEY registers are answered by atarisnd.c --*/
  if (dev >= 5) {
    if (reg == 0x08) {
      data = ~core_getDip(dev - 5);
      SLICE_LOG("4x4 ALLPOT pokey%d -> %02X\n", dev - 5, data);
    }
    else if (reg <= 0x07)
      data = (core_getDip(dev - 5) & (1 << reg)) ? 0 : 228;
    else
      data = (UINT8)atari4snd_r(dev - 5, reg);
    return data;
  }

  if (reg >= 0x0e && atari4_swcol[dev][reg - 0x0e]) {
    int col = atari4_swcol[dev][reg - 0x0e];
    data = ~coreGlobals.swMatrix[col];
    SLICE_LOG("4x4 switchmap dev=%d reg=%X -> col=%d matrix=%02X data=%02X\n",
              dev, reg, col, coreGlobals.swMatrix[col], data);
  }
  else
    data = slice.reg[dev][reg];
  SLICE_LOG("4x4 slice R dev=%d reg=%X data=%02X\n", dev, reg, data);
  return data;
}

static void slice_write(int dev, int offset, UINT8 data) {
  int reg = offset & 0x0f;
  if (offset & 0xf0)
    SLICE_LOG("4x4 slice W dev=%d OFFPAGE off=%02X data=%02X\n", dev, offset & 0xff, data);
  if (dev == 3 && reg == 0x0f && ((data >> 4) & 7) != 7
      && ((data >> 4) & 7) != atari4_taskbank)
    atari4_setbank((data >> 4) & 7);     /* all ones = hold */
  /*-- Registers 8 and 9 of the five slice devices are configuration, written
  /   once at power up -- $DD to $2008, $4B to $2108, zero to the rest, and
  /   register 9 from cold start.  Nothing in the ROM ever reads them back, so
  /   whatever they set up inside the part cannot be observed from the bus and
  /   nothing here needs to model it.  (Devices 0 and 1 are the display pair,
  /   so the two non-zero values are most likely the multiplex divider.) --*/
  if (reg == 0x0c) {
    if (dev == 2) cpu_set_irq_line(ATARI_CPU, 0, CLEAR_LINE);  /* $220C: IRQ ack */
    if (dev == 3) { slice.wdog = 0; SLICE_LOG("4x4 watchdog kick\n"); }  /* $230C */
  }
  /*-- Displays.  Registers 0-7 of the first two devices hold BCD digits,
  /   decoded to segments inside the slice -- there is no font table anywhere
  /   in the ROM.  Each device is a nibble-paired slice: 12E takes BD4-BD7 and
  /   drives SEG1 through ULN2803A 12D/A, 13E takes BD0-BD3 and drives SEG2
  /   through 13D.  So one register byte carries two digits, one per segment
  /   bus, and the register index is the digit position: four buses of eight.
  /   $F in a digit blanks it, which is what an unused player's display holds.
  /
  /   The index counts up from the least significant digit: a six-digit score
  /   reads $2005 down to $2000, and $2000 is the units digit, always 0 since
  /   nothing in the game scores less than ten.  The display layout puts the
  /   most significant digit first, so the index is reversed here.
  /
  /   Device 0 carries the two-digit heat and credit displays in registers 6
  /   and 7, past the end of the six-digit score, so only the first six turn
  /   around there.  Those two keep register order, and on ball 1 they read
  /   01 and 02.  Device 1 has no such pair -- its registers 0 and 1 are
  /   lamps -- and its six digits are registers 2 to 7. --*/
  if (dev <= 1 && reg <= 7 && !(dev == 1 && reg <= 1)) {
    int pos = (dev == 0) ? ((reg <= 5) ? 5 - reg : reg) : (7 - reg);
    coreGlobals.segments[dev * 16 + pos].w     = core_bcd2seg7a[data >> 4];
    coreGlobals.segments[dev * 16 + 8 + pos].w = core_bcd2seg7a[data & 0x0f];
  }

  /*-- Registers $0A and $0B of device 0 are the solenoids.  The slices are
  /   nibble-paired: two four-bit parts share each address, one wired to
  /   BD0-BD3 and the other to BD4-BD7, so one byte drives both.  Each part
  /   sends OUT00-OUT03 and OUT10-OUT13 into a UDN2981, and the schematic
  /   names all sixteen drivers:
  /
  /     $200A low  OUT00-03 (13E -> 13EA)  right flipper, upper/mid/lower pop
  /     $200A high OUT00-03 (12E -> 12E/A) left flipper, SOL 5, SOL 6, SOL 7
  /     $200B low  OUT10-13 (13E -> 13EA)  hole, ball feed, reset L/R bank
  /     $200B high OUT10-13 (12E -> 12E/A) extra game, SOL D, SOL E, SOL F
  /
  /   Of all 33 ports only $200A, $200B and $210A go high for under a dozen
  /   frames, and $200B bit 1 -- the ball feed -- fires once, at the start of
  /   a game.
  /
  /   The pulse engine at $9286 pops the next queued solenoid, sets its image
  /   bit and loads a countdown from the table at $8802; when that expires it
  /   ANDs the two solenoid bytes with $8817, which holds 11 00.  Every
  /   solenoid is dropped on expiry except $200A bits 0 and 4, whose timing
  /   bytes are FF rather than a pulse length: they are the two flipper
  /   enables, held for as long as the button is in. --*/
  /*-- $2600 and $2700 are two POKEYs.  The CPU board carries a CO12294 at
  /   position C and a second one the photograph does not show; the game drives
  /   their frequency and control registers through the same ramp engine that
  /   fades the lamps, sixteen slots onto sixteen registers: the game programs
  /   a value, a delta and a count into three parallel arrays at $31A6, $31B6
  /   and $31C6, $9588 steps them every tick into an image at $31D6, and $961E
  /   blits that image to $2600-$2607 and $2700-$2707.  atarisnd.c carries the
  /   chip model. --*/
  if (dev >= 5) { atari4snd_w(dev - 5, offset & 0x0f, data); return; }

  /*-- Lamps.
  /
  /   The ROM numbers every output as blitIndex*8 + bit, where blitIndex is the
  /   port's slot in the 33-entry list at $8844 that $91B9 blits from the image
  /   at $3082.  The solenoid pulse engine at $92BE builds that number -- TYA,
  /   three ASLs, ADC the bit index -- to index the per-solenoid timing table
  /   at $8802, and the solenoid numbering in this driver is the same scheme.
  /
  /   The four lamp-layer routines at $9344, $936B, $938D and $93AF each take
  /   an on/off flag and OR or AND a 33-byte RAM mask ($30E5, $3106, $3127,
  /   $3148) into the output image, looping the image index from $12 down to 2.
  /   Image bytes 2-18 are the lamp range; 0 and 1 are the solenoids and 19-32
  /   the score digits.
  /
  /   The lamp column is the blit index, so a PinMAME lamp number and the ROM's
  /   own output number are the same value:
  /
  /     col  2  $230F   bits 0-3 and 7; 4-6 are the task bank, see slice_write
  /     col  3  $210A   col  8  $220B   col 13  $2301
  /     col  4  $210B   col  9  $2200   col 14  $230A
  /     col  5  $2100   col 10  $2201   col 15  $240A
  /     col  6  $2101   col 11  $230B   col 16  $240B
  /     col  7  $220A   col 12  $2300   col 17  $2400
  /                                     col 18  $2401
  /
  /   Which switch lights which bit.  Each bit latches and stays latched, and a
  /   second hit of the same switch does nothing; $210A walks 10, 30, 70, F0 as
  /   $0C, $0D and $0E are hit in turn, a four-target bank showing how many are
  /   down:
  /
  /     sw $0C $0D $0E -> $210A.5 .6 .7      sw $0F -> $210B.4
  /     sw $10 $11 $12 -> $2101.5 .6 .7      sw $13 -> $220A.0
  /     sw $14 $15 $16 -> $220B.5 .6 .7      sw $17 -> $2200.0
  /     sw $18 $19 $1A -> $2100.5 .6 .7      sw $1B -> $2101.4
  /     sw $1C $1D $1E -> $2201.5 .6 .7      sw $1F -> $230B.0
  /     sw $20 $21 $22 -> $210B.5 .6 .7      sw $23 -> $2100.4
  /
  /   Those are switch numbers, not swMatrix indices: ATARI_m2sw is
  /   col*8 + row - 8, so the matrix index is eight higher than the number.
  /
  /   $2301, $230A, $240A and $240B move constantly in attract and settle when
  /   a ball is in play: general illumination.  $2300, $2400 and $2401 stay at
  /   00 in attract, in play and on tilt.
  /
  /   The playfield diagram labels its lamps L11 upwards in hex, and those
  /   labels land on these numbers with no offset:
  /
  /     $2101.5 .6 .7, $220A.0  = 53, 54, 55, 56 = L35 L36 L37 L38, one run of
  /                               lane lamps on the diagram
  /     $220B.5 .6 .7, $2200.0  = 69, 70, 71, 72 = L45 L46 L47 L48
  /     $2201.5 .6 .7, $230B.0  = 85, 86, 87, 88 = L55 L56 L57 L58, the cluster
  /                               the diagram draws above the pops
  /     $210A.5 .6 .7           = 29, 30, 31     = L1D L1E L1F, the bottom row
  /                               of the left four by four grid (L11-L20)
  /     $210B.5 .6 .7           = 37, 38, 39     = L25 L26 L27, row two of the
  /                               right grid (L21-L30)
  /     $2100.5 .6 .7           = 45, 46, 47     = L2D L2E L2F, row four of it
  /
  /   L11-L17 are the exception: they would be image byte 2 bits 1-7, and bits
  /   4-6 of that byte are the task bank, so three lamps of the left grid have
  /   no position under this numbering.  The main PCB schematic would settle
  /   it; the set available is sheet 4 of 7. --*/
  {
    static const struct { UINT8 dev, reg, col; } lampport[] = {
      {3,0x0f, 2}, {1,0x0a, 3}, {1,0x0b, 4}, {1,0x00, 5}, {1,0x01, 6},
      {2,0x0a, 7}, {2,0x0b, 8}, {2,0x00, 9}, {2,0x01,10}, {3,0x0b,11},
      {3,0x00,12}, {3,0x01,13}, {3,0x0a,14}, {4,0x0a,15}, {4,0x0b,16},
      {4,0x00,17}, {4,0x01,18}
    };
    int i;
    for (i = 0; i < sizeof(lampport)/sizeof(lampport[0]); i++)
      if (lampport[i].dev == dev && lampport[i].reg == reg) {
        /* image byte 2 shares $230F with the task bank in bits 4-6 */
        coreGlobals.lampMatrix[lampport[i].col] =
          (lampport[i].col == 2) ? (data & 0x8f) : data;
        break;
      }
  }

  if (dev == 0 && (reg == 0x0a || reg == 0x0b)) {
    int shift = (reg == 0x0a) ? 0 : 8;
    coreGlobals.solenoids = (coreGlobals.solenoids & ~(0xff << shift))
                          | ((UINT32)data << shift);
  }

  if (slice.reg[dev][reg] != data)
    SLICE_LOG("4x4 out dev=%d reg=%X %02X -> %02X\n", dev, reg, slice.reg[dev][reg], data);
  slice.reg[dev][reg] = data;
  SLICE_LOG("4x4 slice W dev=%d reg=%X data=%02X\n", dev, reg, data);
}

static READ_HANDLER(slice_r)   { return slice_read(offset >> 8, offset); }
static WRITE_HANDLER(slice_w)  { slice_write(offset >> 8, offset, data); }
static READ_HANDLER(slice2_r)  { return slice_read(5 + (offset >> 8), offset); }
static WRITE_HANDLER(slice2_w) { slice_write(5 + (offset >> 8), offset, data); }

/*-- Zero page $E0-$FF is the current task's working context, banked.  Only
/   the task pages are aliased: $0000-$01FF is banked onto the current task's
/   page inside $1000-$17FF, so a task's record and the live zero page are the
/   same bytes.  $0200-$07FF is mapped as its own RAM rather than as a second
/   window onto $1200-$17FF.
/
/   Each task owns a 23-byte record at TASK-SLOT(i) = $1iE9:
/
/       +$00  $1iE9  parameter stack base      (S0 = $DE)
/       +$01  $1iEA  parameter stack pointer   (the stack itself is in zero page, indexed by X)
/       +$02  $1iEB  return stack base         (R0 = $6F, the 6502 hardware stack)
/       +$03  $1iEC  return stack pointer
/       +$04  $1iED  sleep timer, 2 bytes, decremented by 8 per tick at $9541
/       +$06  $1iEF  17-byte interpreter context: IP at $F8/$F9, and $FA-$FC
/
/   No instruction anywhere in the ROM writes that context: zero page IS the
/   current task's record, so running a task writes that task's state, and the
/   dispatch stubs at $1nEF-$1nFF read back the live zero page.  $96B9 (the
/   variant START-TASK uses) reads $E9 and $EB to start the incoming task on
/   its own stack bases -- reads that only make sense through the bank.
/
/   The task number is latched from $230F bits 4-6.  The switcher computes
/   task*16 | (image & $8F) and stores it there immediately before it touches
/   the record, which is the only reason that store sits at that point in the
/   routine.  All ones means "hold", which is why the display refresh at $8FDC
/   writes (image & $0F) | $70 instead of the image: it has to drive the low
/   nibble without disturbing the task selection.  The other two writers, $9064
/   and $91DF, write the image back unchanged and so preserve it.
/
/   This has to be a bank rather than a read/write handler.  NEXT ends with
/   "jmp $00FA", and $00FA-$00FC hold a self-modifying JMP (cfa) whose operand
/   bytes ARE the code field address the inner interpreter just fetched.  MAME
/   reads those operand bytes with cpu_readop_arg, which bypasses memory
/   handlers, so a handler-based window would run every task through whatever
/   code field page zero happened to hold.
/
/   The eight pages live in the 2K at $1000-$17FF, which the ROM also addresses
/   directly: that is how the scheduler reads another task's sleep timer at
/   $1iED and how the switcher reads the outgoing task's context at $1iEF. --*/
static void atari4_setbank(int bank) {
  atari4_taskbank = bank;
  cpu_setbank(2, atari4_taskram + (bank << 8));   /* $0000-$00FF */
  cpu_setbank(3, atari4_taskram + (bank << 8));   /* $0100-$01FF, the same page */
}

static NVRAM_HANDLER(ATARI4) {
  core_nvram(file, read_or_write, atari4_CMOS, 0x100, 0x00);
}
/*-- $2500 is a 256 by 4 CMOS, so only the low nibble of each byte exists.
/   The write handler masks it off; every read of it in the ROM is followed
/   immediately by ORA #$F0 or AND #$0F.
/
/   The only 6502 code that touches it is the record routine at $8EF8 -- the
/   three other apparent references are thread cells whose bytes happen to
/   decode as absolute addressing.  It takes a record number in A, doubles it
/   for the index, and works on an eight-byte record: six BCD digits, one per
/   nibble, and a checksum.  It does three passes.  First it sums the eight
/   nibbles and folds the result back into the record, which is the verify.
/   Then it decrements the six-digit value in decimal mode and, if that
/   borrows past the top, fills all six with 9.  Then it sums the first seven
/   nibbles again, negates, and stores that as the eighth -- so the checksum
/   is the two's complement of the nibble sum, and a record reads back
/   consistent only if its nibbles sum to zero.
/
/   That is why a blank NVRAM is safe to boot on: the routine rewrites the
/   checksum from whatever it finds, so the zero fill below heals on first
/   use rather than wedging the game. --*/
static READ_HANDLER(nvram4_r)  { return atari4_CMOS[offset]; }
static WRITE_HANDLER(nvram4_w) { atari4_CMOS[offset] = data & 0x0f; }

/*-----------------------------------------
/  Memory map for 4x4
/------------------------------------------*/
static MEMORY_READ_START(ATARI4_readmem)
  {0x0000,0x00ff,	MRA_BANK2},	/* the current task's page */
  {0x0100,0x01ff,	MRA_BANK3},	/* the same page again: A8 is not decoded */
  {0x0200,0x07ff,	MRA_RAM},
  {0x1000,0x17ff,	MRA_RAM},	/* the eight task pages, addressed directly */
  {0x2000,0x24ff,	slice_r},	/* five Pinball Slice pairs */
  {0x2500,0x25ff,	nvram4_r},	/* 256x4 CMOS */
  {0x2600,0x27ff,	slice2_r},	/* two POKEYs */
  {0x3000,0x37ff,	MRA_RAM},
  {0x8000,0xffff,	MRA_ROM},
MEMORY_END

static MEMORY_WRITE_START(ATARI4_writemem)
  {0x0000,0x00ff,	MWA_BANK2},
  {0x0100,0x01ff,	MWA_BANK3},
  {0x0200,0x07ff,	MWA_RAM},
  {0x1000,0x17ff,	MWA_RAM, &atari4_taskram},
  {0x2000,0x24ff,	slice_w},
  {0x2500,0x25ff,	nvram4_w, &atari4_CMOS},
  {0x2600,0x27ff,	slice2_w},
  {0x3000,0x37ff,	MWA_RAM},
  /*-- Writes above $8000 hit ROM and do nothing on the real board.  They must
  /   be mapped: MAME's unmapped-write handler stores into the region for a
  /   16-bit address bus, so a stray write would silently patch the loaded ROM
  /   image.  The game does make two, through a generic pointer-store routine
  /   at $836D/$8377 that lands on $FFF8.  ATARI1_writemem has the same guard. --*/
  {0x8000,0xffff,	MWA_NOP},
MEMORY_END

/*-- The IRQ handler at $9665 acknowledges by writing $01 to $220C as its very
/   first act, and kicks $230C with $10 on the way out.  $230C is also poked
/   twice inside the power-up self-test's busy-wait at $DFD1/$DFDD, where
/   nothing else happens at all -- a register written inside a delay loop is a
/   watchdog, not an interrupt control. --*/
static INTERRUPT_GEN(ATARI4_irq) {
  if (++slice.wdog > ATARI4_WDOG_IRQS) {
    logerror("4x4 watchdog timeout: $230C not kicked for %d interrupts\n", slice.wdog);
    slice.wdog = 0;
    /*-- A reset-line pulse does not re-run MACHINE_INIT, so the latched
    /   outputs are cleared here, as MACHINE_INIT leaves them; on the board the
    /   reset clears the driver latches, the task bank latch at $230F with
    /   them.  POKEY has no reset input: the boot code silences both at $DF8B --*/
    cpu_set_irq_line(ATARI_CPU, 0, CLEAR_LINE);
    memset(&slice.reg, 0, sizeof slice.reg);
    atari4_setbank(0);
    coreGlobals.solenoids = 0;
    memset((void *)coreGlobals.lampMatrix, 0, sizeof coreGlobals.lampMatrix);
    memset((void *)coreGlobals.segments, 0, sizeof coreGlobals.segments);
    cpu_set_reset_line(ATARI_CPU, PULSE_LINE);
    return;
  }
  cpu_set_irq_line(ATARI_CPU, 0, ASSERT_LINE);
}

static MACHINE_INIT(ATARI4) {
  memset(&locals, 0, sizeof locals);
  memset(&slice, 0, sizeof slice);
  memset(memory_region(ATARI_MEMREG_CPU), 0, 0x2000);
  /*-- $1000-$17FF holds the eight task pages.  It is mapped as plain RAM
  /   rather than through a read/write handler because the power-up RAM test
  /   at $DF10 copies self-modifying code into $1000 and does JMP $1000, and
  /   an opcode fetch bypasses memory handlers. --*/
  atari4_taskram = memory_region(ATARI_MEMREG_CPU) + 0x1000;
  atari4_setbank(0);
}

/*-- The cabinet switches are SW28 start, SW29 tilt, SW2A left coin, SW2B right
/   coin and SW2C test, per the playfield diagram's legend, so they live in
/   switch column 6.  SW2D-SW2F have no handler in the ROM, so their bits are
/   left alone. --*/
static SWITCH_UPDATE(ATARI4) {
	if (inports) {
		coreGlobals.swMatrix[6] = (coreGlobals.swMatrix[6] & 0xe0)
			| ((inports[ATARI_COMINPORT] & 0x0002) ? 0x02 : 0)   /* Tilt       -> SW29 */
			| ((inports[ATARI_COMINPORT] & 0x0004) ? 0x01 : 0)   /* Game       -> SW28 */
			| ((inports[ATARI_COMINPORT] & 0x0008) ? 0x04 : 0)   /* Left coin  -> SW2A */
			| ((inports[ATARI_COMINPORT] & 0x0010) ? 0x08 : 0)   /* Right coin -> SW2B */
			| ((inports[ATARI_COMINPORT] & 0x0081) ? 0x10 : 0);  /* Test       -> SW2C */
		/*-- The right flipper button is switch $00.  core_updateSw wires the
		/   flipper buttons from FLIP_SWNO with "if (FLIP_SWR(flip))", and
		/   FLIP_SWR of switch $00 is zero, which it cannot tell from "this
		/   game has no right flipper switch", so it is set here instead.  The
		/   left one, switch $04, goes through FLIP_SWNO as usual. --*/
		core_setSw(0x00, inports[CORE_FLIPINPORT] & CORE_LRFLIPKEY);
	}
}

MACHINE_DRIVER_START(ATARI4)
  MDRV_IMPORT_FROM(PinMAME)
  MDRV_CPU_ADD_TAG("mcpu", M6502, ATARI4_CPUFREQ)
  MDRV_CPU_MEMORY(ATARI4_readmem, ATARI4_writemem)
  MDRV_CPU_VBLANK_INT(ATARI4_vblank, 1)
  MDRV_CPU_PERIODIC_INT(ATARI4_irq, ATARI4_IRQFREQ)
  MDRV_CORE_INIT_RESET_STOP(ATARI4,NULL,ATARI)
  MDRV_NVRAM_HANDLER(ATARI4)
  MDRV_DIPS(16)
  MDRV_SWITCH_UPDATE(ATARI4)
  MDRV_SWITCH_CONV(ATARI_sw2m,ATARI_m2sw)
  MDRV_IMPORT_FROM(atari4s)
MACHINE_DRIVER_END
