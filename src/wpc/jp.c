// license:BSD-3-Clause

/************************************************************************************************
 Juegos Populares (Spain)
 ------------------------
   NOTES:
   This system doesn't seem to have any kind of diagnostic tests, which makes emulation a pain in the a..
   Also, the display board is just being fed 3 serial bits, and everything else goes from there.
   The external sound board gets its morse-code style sound commands from an undocumented lamp output!!!

   Hardware:
   ---------
		CPU:     Z80 @ 4 MHz
		    INT: IRQ @ 977 Hz (4MHz/2048/2)
		IO:      DMA, AY8910 input ports
		DISPLAY: 7-digit 8-segment panels with direct segment access, driven by 4x 4094 serial controllers.
		SOUND:   AY8910 @ 2 MHz on CPU board,
		         Z80 CPU with ADPCM chip (probably an MSM5205 @ 384 kHz) on separate board.
 ************************************************************************************************/

//Games: America 1492 1986, Aqualand 1986, Faeton 1985, Halley Comet 1986,
//       Lortium 1987, Olympus 1986, Petaco 1984, Petaco2 1985

#include "driver.h"
#include "cpu/z80/z80.h"
#include "core.h"
#include "jp.h"
#include "sound/ay8910.h"
#include "machine/4094.h"
#include "snd_cmd.h"

#define JP_VBLANKFREQ   60 /* VBLANK frequency */
#define JP_CPUFREQ 4000000 /* CPU clock frequency */

/*----------------
/  Local variables
/-----------------*/
static struct {
  int    vblankCount, solCount;
  UINT32 solenoids;
  core_tSeg segments;
  UINT32 dispData;
  int    swCol;
  int    i8279cmd;
  int    i8279reg;
  UINT8  i8279ram[16];
  int    sixColumns;

  UINT8 mdata;
  UINT8 which;
  UINT8 lastData;
} locals;

static INTERRUPT_GEN(JP_irq) {
  cpu_set_irq_line(JP_CPU, 0, PULSE_LINE);
}

/*-------------------------------
/  copy local data to interface
/--------------------------------*/
static INTERRUPT_GEN(JP_vblank) {
  locals.vblankCount++;

  /*-- lamps --*/
  if ((locals.vblankCount % JP_LAMPSMOOTH) == 0)
    memcpy((void*)coreGlobals.lampMatrix, (void*)coreGlobals.tmpLampMatrix, sizeof(coreGlobals.tmpLampMatrix));
  /*-- solenoids --*/
  coreGlobals.solenoids = locals.solenoids;
  if ((++locals.solCount % JP_SOLSMOOTH) == 0)
    locals.solenoids = 0;
  /*-- display --*/
  if ((locals.vblankCount % JP_DISPLAYSMOOTH) == 0) {
    memcpy(coreGlobals.segments, locals.segments, sizeof(locals.segments));
    memset(locals.segments, 0xff, sizeof(locals.segments));
  }

  // TODO: wired flippers only sampled once per frame: also call core_updateWiredFlippers(core_getSol(7)) from a ~1 ms periodic interrupt, if any (see core.h)
  core_updateSw(core_getSol(7));
}

static SWITCH_UPDATE(JP) {
#ifdef MAME_DEBUG
  static char s[3];
  static int sndcmd = 3;
  int i;
  if (cpu_gettotalcpu() > 1) {
    if (keyboard_pressed_memory_repeat(KEYCODE_Z, 4) && sndcmd > 3) {
      sndcmd--;
      sprintf(s, "%2d", sndcmd);
      core_textOut(s, 2, 45, 0, 5);
      for (i=0; i < sndcmd; i++) {
        cpu_set_nmi_line(1, PULSE_LINE);
      }
    } else if (keyboard_pressed_memory_repeat(KEYCODE_X, 4) && sndcmd < 0x20) {
      sndcmd++;
      sprintf(s, "%2d", sndcmd);
      core_textOut(s, 2, 45, 0, 5);
      for (i=0; i < sndcmd; i++) {
        cpu_set_nmi_line(1, PULSE_LINE);
      }
    }
  }
#endif /* MAME_DEBUG */
  if (inports) {
    CORE_SETKEYSW(inports[CORE_COREINPORT], 0x7e, 4);
  }
}

// bits 24 to 27 decide about the lit segment (4 bits decoded by a 4028 chip),
// the rest of the bits enable the single digits (therefore 28 digits possible).
static void dispStrobe(void) {
//static UINT32 oldDisp;
  static const int pos[32] = { 31, 30, 29, 28, 26, 25, 24, 23, 22, 19, 18, 17, 16, 15,
    12, 11, 10, 9, 8, 5, 4, 3, 2, 1, 33, 34, 35, 36, 21, 14, 7, 0 };
  int i, data = locals.sixColumns ? (!(locals.dispData >> 24) ? 8 : 
    core_BitColToNum(locals.dispData >> 24)) : (locals.dispData >> 24) & 0x0f;
//if (oldDisp != locals.dispData) printf(" %08x ", locals.dispData); oldDisp = locals.dispData;
  switch (data) {
  case 9: case 10: case 11: case 12: case 13: case 14: case 15:
    logerror("Undocumented write to display register %d!\n", data);
    break;
  case 8:
    if (!locals.sixColumns) {
      // number of balls: data is bit 6 - 13 reversed
      locals.segments[32].w = core_revbyte((locals.dispData >> 6) ^ 0xff);
      // lottery LEDs: strobed by bits 14 - 23
      coreGlobals.tmpLampMatrix[14] = core_revbyte((locals.dispData >> 14) ^ 0xff);
      coreGlobals.tmpLampMatrix[15] = core_revbyte(~(locals.dispData >> 22)) >> 6;
    } else { // lottery LEDs, million lamps, player up lamps and other stuff on petaco2
      coreGlobals.tmpLampMatrix[14] = 0xff ^ core_revbyte((locals.dispData & 0x00ff0000) >> 16);
      coreGlobals.tmpLampMatrix[15] = 0xff ^ core_revbyte((locals.dispData & 0x0000ff00) >> 8);
      coreGlobals.tmpLampMatrix[16] = 0x03 ^ core_revbyte(locals.dispData & 0x000000ff);
    }
    break;
  case 7: // extra outputs, some blink when HSTD is displayed, no idea what the others are!?
    if (!locals.sixColumns) {
      coreGlobals.tmpLampMatrix[16] = 0xff ^ (locals.dispData & 0x000000ff);
      coreGlobals.tmpLampMatrix[17] = 0xff ^ ((locals.dispData & 0x0000ff00) >> 8);
      coreGlobals.tmpLampMatrix[18] = 0xff ^ ((locals.dispData & 0x00ff0000) >> 16);
      coreGlobals.tmpLampMatrix[19] = 0xff ^ ((locals.dispData & 0xff000000) >> 24);
    } else {
      coreGlobals.tmpLampMatrix[17] = 0xff ^ (locals.dispData & 0x000000ff);
      coreGlobals.tmpLampMatrix[18] = 0xff ^ ((locals.dispData & 0x0000ff00) >> 8);
      coreGlobals.tmpLampMatrix[19] = 0xff ^ ((locals.dispData & 0x00ff0000) >> 16);
    }
    break;
  default:
    // all player scores, match & credits displays
    for (i=0; i < 32; i++)
      if (locals.dispData & (1 << i)) locals.segments[pos[i]].w &= ~(1u << (locals.sixColumns ? data : 6 - data));
    // fake single points zero digits
    for (i=0; i < 4; i++)
      locals.segments[i*7 + 6].w = (locals.segments[i*7 + 5].w) ? core_bcd2seg7[0] : 0;
  }
}

// The schematics won't tell, but the order should be:
// DATA, CLOCK, LATCH, X0, X1, X2, X3, X4
static WRITE_HANDLER(disp_w) {
  data ^= 0xff;
  // top 5 bits: switch column strobes
  locals.swCol = core_LowestBitColToNum(data >> 3); // all strobes active once during boot
  // bottom 3 bits: serial display data
  HC4094_data_w (0, GET_BIT0);
  HC4094_strobe_w(0, GET_BIT2);
  HC4094_strobe_w(1, GET_BIT2);
  HC4094_strobe_w(2, GET_BIT2);
  HC4094_strobe_w(3, GET_BIT2);
  HC4094_clock_w(0, GET_BIT1);
  HC4094_clock_w(1, GET_BIT1);
  HC4094_clock_w(2, GET_BIT1);
  HC4094_clock_w(3, GET_BIT1);
  dispStrobe();
}

// As usually on spanish-made games, lamps and solenoids are heavily mixed up...
static WRITE_HANDLER(lamp1_w) {
  if (offset == 0 && (data & 0x07)) {
    locals.solCount = 0;
    locals.solenoids |= (data & 0x07) << 8;
  } else if (offset == 2 && (data & 0x07)) {
    locals.solCount = 0;
    locals.solenoids |= (data & 0x07) << 11;
  } else if (offset == 4 && (data & 0x03)) {
    locals.solCount = 0;
    locals.solenoids |= (data & 0x03) << 14;
  }
  coreGlobals.tmpLampMatrix[offset] = data;
}

static WRITE_HANDLER(lamp2_w) {
  // morse code; pulses the NMI of the external sound board CPU a couple of times!
  if (cpu_gettotalcpu() > 1 && offset == 5 && (data & 0x02)) {
    cpu_set_nmi_line(1, PULSE_LINE);
  }
  coreGlobals.tmpLampMatrix[6+offset] = data;
}

static WRITE_HANDLER(sol_w) {
  locals.solCount = 0;
  locals.solenoids |= data;
}

static WRITE_HANDLER(parallel_0_out) {
  locals.dispData = (locals.dispData & 0xffffff00) | data;
}
static WRITE_HANDLER(parallel_1_out) {
  locals.dispData = (locals.dispData & 0xffff00ff) | (data << 8);
}
static WRITE_HANDLER(parallel_2_out) {
  locals.dispData = (locals.dispData & 0xff00ffff) | (data << 16);
}
static WRITE_HANDLER(parallel_3_out) {
  locals.dispData = (locals.dispData & 0x00ffffff) | (data << 24);
}
static WRITE_HANDLER(qs1pin_0_out) {
  HC4094_data_w(1, data);
}
static WRITE_HANDLER(qs1pin_1_out) {
  HC4094_data_w(2, data);
}
static WRITE_HANDLER(qs1pin_2_out) {
  HC4094_data_w(3, data);
}

static HC4094interface hc4094jp = {
  4, // 4 chips
  { parallel_0_out, parallel_1_out, parallel_2_out, parallel_3_out },
  { 0, 0, 0, 0 },
  { qs1pin_0_out, qs1pin_1_out, qs1pin_2_out, NULL }
};

static WRITE_HANDLER(ay8910_ctrl_w) { AY8910Write(0,0,data); }
static WRITE_HANDLER(ay8910_data_w) { AY8910Write(0,1,data); }
static READ_HANDLER (ay8910_r)      { return AY8910Read(0); }

// Funny: they use the ports of the AY8910 sound chip as switch inputs! :)
static READ_HANDLER (ay8910_portA_r) {
	if (locals.swCol == 4)
		return ~core_getDip(2);
	else if (locals.swCol)
		return ~coreGlobals.swMatrix[4+locals.swCol];
	else
		return ~core_getDip(1);
}
static READ_HANDLER (ay8910_portB_r) {
	if (locals.swCol)
		return ~coreGlobals.swMatrix[locals.swCol];
	else
		return ~core_getDip(0);
}

struct AY8910interface JP_ay8910Int = {
	1,					/* 1 chip */
	2000000,			/* 2 MHz */
	{ 30 },				/* Volume */
	{ ay8910_portA_r },	/* Input Port A callback */
	{ ay8910_portB_r },	/* Input Port B callback */
};

static MEMORY_READ_START(JP_readmem)
  {0x0000,0x3fff, MRA_ROM},
  {0x4000,0x47ff, MRA_RAM},
  {0x6001,0x6001, ay8910_r},
MEMORY_END

static MEMORY_WRITE_START(JP_writemem)
  {0x0000,0x3fff, MWA_NOP},
  {0x4000,0x47ff, MWA_RAM, &generic_nvram, &generic_nvram_size},
  {0x6000,0x6000, ay8910_ctrl_w},
  {0x6002,0x6002, ay8910_data_w},
  {0xa000,0xa000, sol_w},
  {0xa001,0xa001, disp_w},
  {0xa002,0xa007, lamp1_w},
  {0xc000,0xc007, lamp2_w},
MEMORY_END

/* Sound commands. Nothing on these boards carries a sound number as such, so the stores that hand one
   to the game's own sound code are trapped instead (found in the program by their code):
   - The external sound board (Halley Comet, Aqualand, America 1492, Olympus, Petaco 2, and also in
     Lortium and Pimbal) gets its command as a burst of NMI pulses: the game asks for sound n by setting
     a count in RAM to n + 3, and the interrupt sends that many pulses at once, then clears the count
     ("LD A,(count); ...; LD IX,$C005; ...; OR A; RET Z; LD B,A; XOR A; LD (count),A", then a DJNZ loop
     of pulses). The number of pulses, what the board receives, is the command.
   - The AY-8910 on the CPU board plays sounds of the game's own too. In the games with the external
     board, a sound number in RAM selects six tone registers from a table; the routine that sets them
     ("LD A,(n); OR A; RET Z; DI; LD HL,$6000; CP $FF ...") ends with "XOR A; CPL; LD (n),A". Its
     number is logged as 0x100 + n.
   - In the games with the AY-8910 only (Faeton, Petaco new hardware, and Lortium and Pimbal), the AY
     runs scripts: a sound number in RAM picks the script ("LD A,(n); OR A; RET Z; CP $FF; RET Z; ADD
     A,A; ... LD HL,table; ... LD (script),DE"), and the routine marks the number as taken with
     "CPL; LD (n),A". Its number is logged as 0x200 + n.
   - Petaco (the first hardware, two AY-8910s on the CPU board) plays its sounds from a task of its
     own, which takes the number the game has set in RAM by copying it to the number it plays
     ("LD A,(request); OR A; JR NZ ...; ...; JR ...; LD (playing),A"). That number is logged as 0x100 + n.
   Only the store done by that code counts, logging the value it replaces (the value it stores for Petaco) */
#define JP_MAX_CMDS 3
static struct { int addr, ram, pc, base, logNew; } jpCmd[JP_MAX_CMDS];
static int jpNumCmds;

static void jp_cmdWrite(int n, int data) {
  UINT8 *ram = generic_nvram + jpCmd[n].addr - jpCmd[n].ram;
  const int value = jpCmd[n].logNew ? data : *ram;
  *ram = data;
  if (activecpu_get_previouspc() == jpCmd[n].pc && value && value != 0xff)
    snd_cmd_log(0, jpCmd[n].base + value);
}
static WRITE_HANDLER(jp_cmd0_w) { jp_cmdWrite(0, data); }
static WRITE_HANDLER(jp_cmd1_w) { jp_cmdWrite(1, data); }
static WRITE_HANDLER(jp_cmd2_w) { jp_cmdWrite(2, data); }

static void jp_addCmd(int addr, int ram, int pc, int base, int logNew) {
  static const write8_handler handlers[JP_MAX_CMDS] = { jp_cmd0_w, jp_cmd1_w, jp_cmd2_w };
  int i;
  if (jpNumCmds == JP_MAX_CMDS || addr < ram || addr > ram + 0x7ff)
    return;
  for (i = 0; i < jpNumCmds; i++)
    if (jpCmd[i].addr == addr)
      return;
  jpCmd[jpNumCmds].addr = addr;
  jpCmd[jpNumCmds].ram = ram;
  jpCmd[jpNumCmds].pc = pc;
  jpCmd[jpNumCmds].logNew = logNew;
  jpCmd[jpNumCmds].base = base;
  install_mem_write_handler(JP_CPU, addr, addr, handlers[jpNumCmds++]);
}

static void jp_findSounds(void) {
  const UINT8 *rom = memory_region(JP_MEMREG_CPU);
  int a, k;
  jpNumCmds = 0;
  for (a = 0; a < 0x4000 - 40; a++) {
    const int ram = rom[a+1] | (rom[a+2] << 8);
    if (rom[a] != 0x3a)
      continue;
    /* the pulses: 3A cnt 21 ?? ?? DD 21 05 C0 CB 8E 4E DD 71 00 B7 C8 47 AF 32 cnt */
    if (rom[a+3] == 0x21 && rom[a+6] == 0xdd && rom[a+7] == 0x21 && rom[a+8] == 0x05 && rom[a+9] == 0xc0 &&
        rom[a+10] == 0xcb && rom[a+11] == 0x8e && rom[a+12] == 0x4e && rom[a+13] == 0xdd && rom[a+14] == 0x71 &&
        rom[a+16] == 0xb7 && rom[a+17] == 0xc8 && rom[a+18] == 0x47 && rom[a+19] == 0xaf && rom[a+20] == 0x32 &&
        rom[a+21] == rom[a+1] && rom[a+22] == rom[a+2])
      jp_addCmd(ram, 0x4000, a + 20, 0, 0);
    /* the tones: 3A n B7 C8 F3 21 00 60 FE FF ... AF 2F 32 n C9 */
    else if (rom[a+3] == 0xb7 && rom[a+4] == 0xc8 && rom[a+5] == 0xf3 && rom[a+6] == 0x21 && rom[a+7] == 0x00 &&
             rom[a+8] == 0x60 && rom[a+9] == 0xfe && rom[a+10] == 0xff) {
      for (k = a + 11; k < a + 0x100 && k < 0x4000 - 5; k++)
        if (rom[k] == 0xaf && rom[k+1] == 0x2f && rom[k+2] == 0x32 && rom[k+3] == rom[a+1] && rom[k+4] == rom[a+2] &&
            rom[k+5] == 0xc9) {
          jp_addCmd(ram, 0x4000, k + 2, 0x100, 0);
          break;
        }
    }
    /* the scripts: 3A n B7 C8 FE FF C8 87 5F 16 00 21 ?? ?? 19 5E 23 56 ED 53 ... 2F 32 n */
    else if (rom[a+3] == 0xb7 && rom[a+4] == 0xc8 && rom[a+5] == 0xfe && rom[a+6] == 0xff && rom[a+7] == 0xc8 &&
             rom[a+8] == 0x87 && rom[a+9] == 0x5f && rom[a+10] == 0x16 && rom[a+11] == 0x00 && rom[a+12] == 0x21 &&
             rom[a+15] == 0x19 && rom[a+16] == 0x5e && rom[a+17] == 0x23 && rom[a+18] == 0x56 && rom[a+19] == 0xed &&
             rom[a+20] == 0x53) {
      for (k = a + 23; k < a + 0x30; k++)
        if (rom[k] == 0x2f && rom[k+1] == 0x32 && rom[k+2] == rom[a+1] && rom[k+3] == rom[a+2]) {
          jp_addCmd(ram, 0x4000, k + 1, 0x200, 0);
          break;
        }
    }
    /* Petaco: 3A req B7 20 0D 3E 00 32 ?? ?? 32 ?? ?? CD ?? ?? 18 ED 32 playing */
    else if (rom[a+3] == 0xb7 && rom[a+4] == 0x20 && rom[a+5] == 0x0d && rom[a+6] == 0x3e && rom[a+7] == 0x00 &&
             rom[a+8] == 0x32 && rom[a+11] == 0x32 && rom[a+14] == 0xcd && rom[a+17] == 0x18 && rom[a+18] == 0xed &&
             rom[a+19] == 0x32)
      jp_addCmd(rom[a+20] | (rom[a+21] << 8), 0x6000, a + 19, 0x100, 1);
  }
}

static MACHINE_INIT(JP) {
  memset(&locals, 0, sizeof locals);
  jp_findSounds();
  HC4094_init(&hc4094jp);
  HC4094_oe_w(0, 1);
  HC4094_oe_w(1, 1);
  HC4094_oe_w(2, 1);
  HC4094_oe_w(3, 1);
}

static MACHINE_STOP(JP) {
  int i;
  cpu_set_nmi_line(0, PULSE_LINE); // NMI routine makes sure the NVRAM is valid!
  for (i = 0; i < (cpu_gettotalcpu() > 1 ? 40 : 6); i++) { // run some timeslices before shutdown so the NMI routine can finish
    run_one_timeslice();
  }
}

MACHINE_DRIVER_START(JP)
  MDRV_IMPORT_FROM(PinMAME)
  MDRV_CPU_ADD_TAG("mcpu", Z80, JP_CPUFREQ)
  MDRV_CPU_MEMORY(JP_readmem, JP_writemem)
  MDRV_CPU_VBLANK_INT(JP_vblank, 1)
  MDRV_CPU_PERIODIC_INT(JP_irq, JP_CPUFREQ / 4096.)
  MDRV_CORE_INIT_RESET_STOP(JP,NULL,JP)
  MDRV_NVRAM_HANDLER(generic_0fill)
  MDRV_DIPS(20)
  MDRV_SWITCH_UPDATE(JP)
  MDRV_SOUND_ADD(AY8910, JP_ay8910Int)
MACHINE_DRIVER_END


// external sound board section

static MACHINE_INIT(JPS) {
  machine_init_JP();
}

static MACHINE_INIT(JP1) {
  machine_init_JP();
  locals.sixColumns = 1;
}

static INTERRUPT_GEN(JPS_irq) {
  cpu_set_irq_line(1, 0, PULSE_LINE);
}

/* MSM5205 interrupt callback */
static void JP_msmIrq(int data) {
	MSM5205_data_w(0, (locals.which = !locals.which) ? locals.mdata >> 4 : locals.mdata & 0x0f);
}

static struct MSM5205interface JP_msm5205Int = {
	1,					//# of chips
	384000,				//Clock Frequency
	{JP_msmIrq},		//VCLK Int. Callback
	{MSM5205_S48_4B},	//Sample Mode
	{0},
	{60}				//Volume
};

static WRITE_HANDLER(bank_w) {
//logerror("bank_w: %02x\n", data);
  cpu_setbank(1, memory_region(REGION_SOUND1) + 0x8000 * (data & 0x0f));
}

static WRITE_HANDLER(snd_w) {
//logerror("snd_w: %02x\n", data);
  locals.mdata = data;
  locals.which = 0;
}

static WRITE_HANDLER(enable_w) {
//logerror("enable_w: %02x\n", data);
  MSM5205_reset_w(0, data & 1);
}

static MEMORY_READ_START(jpsnd_readmem)
  {0x0000,0x3fff, MRA_ROM},
  {0x4000,0x47ff, MRA_RAM},
  {0x8000,0xffff, MRA_BANKNO(1) },
MEMORY_END

static MEMORY_WRITE_START(jpsnd_writemem)
  {0x4000,0x47ff, MWA_RAM},
  {0x5000,0x5000, bank_w},
  {0x6000,0x6000, snd_w},
  {0x7000,0x7000, enable_w},
MEMORY_END

MACHINE_DRIVER_START(JPS)
  MDRV_IMPORT_FROM(JP)
  MDRV_CPU_ADD_TAG("scpu", Z80, JP_CPUFREQ)
  MDRV_CPU_FLAGS(CPU_AUDIO_CPU)
  MDRV_CPU_MEMORY(jpsnd_readmem, jpsnd_writemem)
  MDRV_CPU_PERIODIC_INT(JPS_irq, 4000)
  MDRV_CORE_INIT_RESET_STOP(JPS,NULL,JP)
  MDRV_INTERLEAVE(50)
  MDRV_SOUND_ADD(MSM5205, JP_msm5205Int)
MACHINE_DRIVER_END

MACHINE_DRIVER_START(JP1)
  MDRV_IMPORT_FROM(JP)
  MDRV_CORE_INIT_RESET_STOP(JP1,NULL,JP)
MACHINE_DRIVER_END


// petaco: totally different hardware setup with Intel 8279 KDI chip and CPU port access!

static INTERRUPT_GEN(JP2_vblank) {

  /*-- lamps --*/
  memcpy((void*)coreGlobals.lampMatrix, (void*)coreGlobals.tmpLampMatrix, sizeof(coreGlobals.tmpLampMatrix));
  /*-- solenoids --*/
  coreGlobals.solenoids = locals.solenoids;
  /*-- display --*/
  memcpy(coreGlobals.segments, locals.segments, sizeof(locals.segments));

  // TODO: wired flippers only sampled once per frame: also call core_updateWiredFlippers(core_getSol(12)) from a ~1 ms periodic interrupt, if any (see core.h)
  core_updateSw(core_getSol(12));
}

static SWITCH_UPDATE(JP2) {
  if (inports) {
    CORE_SETKEYSW(inports[CORE_COREINPORT], 0x0e, 1);
    CORE_SETKEYSW(inports[CORE_COREINPORT]>>4, 0x40, 5);
    CORE_SETKEYSW(inports[CORE_COREINPORT]>>8, 0xc0, 6);
  }
}

static WRITE_HANDLER (ay8910_0_portA_w) {
  coreGlobals.tmpLampMatrix[0] = data;
}
static WRITE_HANDLER (ay8910_0_portB_w) {
  coreGlobals.tmpLampMatrix[1] = data;
}
static WRITE_HANDLER (ay8910_1_portA_w) {
  coreGlobals.tmpLampMatrix[2] = data;
}
static WRITE_HANDLER (ay8910_1_portB_w) {
  coreGlobals.tmpLampMatrix[3] = data;
}
struct AY8910interface JP2_ay8910Int2 = {
    2,              /* 2 chips */
    2000000,        /* 2 MHz ? */
    { MIXER(30,MIXER_PAN_LEFT), MIXER(30,MIXER_PAN_RIGHT) },     /* Volume */
    { NULL, NULL },
    { NULL, NULL },
    { ay8910_0_portA_w, ay8910_1_portA_w },
    { ay8910_0_portB_w, ay8910_1_portB_w },
};

// handles the 8279 keyboard / display interface chip
static READ_HANDLER(i8279_r) {
  if ((locals.i8279cmd & 0xe0) == 0x40) locals.lastData = coreGlobals.swMatrix[1 + (locals.i8279cmd & 0x07)]; // read switches
  else if ((locals.i8279cmd & 0xe0) == 0x60) locals.lastData = locals.i8279ram[locals.i8279reg]; // read display ram
  else logerror("i8279 r:%02x\n", locals.i8279cmd);
  if (locals.i8279cmd & 0x10) locals.i8279reg = (locals.i8279reg+1) % 16; // auto-increase if register is set
  return locals.lastData;
}
static WRITE_HANDLER(i8279_w) {
  static const int pos[32] = { 26, 24, 27, 25,  5, 23,  4, 22,  3, 21,  2, 20,  1, 19,  0, 18,
                               28, 30, 29, 31, 11, 17, 10, 16,  9, 15,  8, 14,  7, 13,  6, 12 };
  if (offset) { // command
    locals.i8279cmd = data;
    if ((locals.i8279cmd & 0xe0) == 0x40)
      logerror("I8279 read switches: %x\n", data & 0x07);
    else if ((locals.i8279cmd & 0xe0) == 0x80)
      logerror("I8279 write display: %x\n", data & 0x0f);
    else if ((locals.i8279cmd & 0xe0) == 0x60)
      logerror("I8279 read display: %x\n", data & 0x0f);
    else if ((locals.i8279cmd & 0xe0) == 0x20)
      logerror("I8279 scan rate: %02x\n", data & 0x1f);
    else if ((locals.i8279cmd & 0xe0) == 0)
      logerror("I8279 set modes: display %x, keyboard %x\n", (data >> 3) & 0x03, data & 0x07);
    else logerror("i8279 w1:%d:%02x ", offset, data);
    if (locals.i8279cmd & 0x10) locals.i8279reg = 0; // reset data for auto-increment
  } else { // data
    if ((locals.i8279cmd & 0xe0) == 0x80) { // write display ram
      locals.i8279ram[locals.i8279reg] = data;
      if (locals.i8279reg % 8 == 2) { // single zeroes, always on, but they also contain the player up lamps
        locals.segments[pos[locals.i8279reg*2]].w = core_bcd2seg7[0];
        locals.segments[pos[locals.i8279reg*2 + 1]].w = core_bcd2seg7[0];
        coreGlobals.tmpLampMatrix[4 + locals.i8279reg / 8] = data;
      } else if (locals.i8279reg == 8) {
        coreGlobals.tmpLampMatrix[6] = (1 << ((data >> 4) & 7)) | (data & 0x80);
      } else if (locals.i8279reg == 9) {
        UINT16 d = 1 << (data >> 4);
        coreGlobals.tmpLampMatrix[7] = d & 0xff;
        coreGlobals.tmpLampMatrix[8] = d >> 8;
      } else {
        locals.segments[pos[locals.i8279reg*2]].w = core_bcd2seg7[data >> 4];
        locals.segments[pos[locals.i8279reg*2 + 1]].w = core_bcd2seg7[data & 0x0f];
      }
    } else logerror("i8279 w0:%d:%02x\n", offset, data);
    if (locals.i8279cmd & 0x10) locals.i8279reg = (locals.i8279reg+1) % 16; // auto-increase if register is set
  }
}

static MEMORY_READ_START(JP2_readmem)
  {0x0000,0x3fff, MRA_ROM},
  {0x6000,0x67ff, MRA_RAM},
  {0x8000,0x8000, i8279_r},
MEMORY_END

static MEMORY_WRITE_START(JP2_writemem)
  {0x6000,0x67ff, MWA_RAM, &generic_nvram, &generic_nvram_size},
  {0x8000,0x8001, i8279_w},
MEMORY_END

static READ_HANDLER(sw2_r) {
  switch (offset) {
    case 0: return (~coreGlobals.swMatrix[5] & 0x40) | (~core_getDip(0) & 0xbf);
    case 1: return (~coreGlobals.swMatrix[6] & 0xc0) | (~core_getDip(1) & 0x3f);
    default: return ~core_getDip(offset);
  }
}

static PORT_READ_START(JP2_readport)
  {0x08,0x0a, sw2_r},
  {0x0d,0x0d, AY8910_read_port_0_r},
MEMORY_END

static WRITE_HANDLER(sol1_w) {
  locals.solenoids = (locals.solenoids & 0xffffff00) | data;
}

static WRITE_HANDLER(sol2_w) {
  locals.solenoids = (locals.solenoids & 0xffff00ff) | (data << 8);
}

static PORT_WRITE_START(JP2_writeport)
  {0x0c,0x0c, AY8910_control_port_0_w},
  {0x0e,0x0e, AY8910_write_port_0_w},
  {0x10,0x10, AY8910_control_port_1_w},
  {0x12,0x12, AY8910_write_port_1_w},
  {0x14,0x14, sol1_w},
  {0x18,0x18, sol2_w},
MEMORY_END

MACHINE_DRIVER_START(JP2)
  MDRV_IMPORT_FROM(PinMAME)
  MDRV_CPU_ADD_TAG("mcpu", Z80, 5000000) // taken from schematics
  MDRV_CPU_MEMORY(JP2_readmem, JP2_writemem)
  MDRV_CPU_PORTS(JP2_readport, JP2_writeport)
  MDRV_CPU_VBLANK_INT(JP2_vblank, 1)
  MDRV_CPU_PERIODIC_INT(JP_irq, 400) // guessed, schematics show IRQ not connected?
  MDRV_CORE_INIT_RESET_STOP(JP,NULL,NULL)
  MDRV_NVRAM_HANDLER(generic_0fill)
  MDRV_SWITCH_UPDATE(JP2)
  MDRV_DIPS(24)
  MDRV_SOUND_ADD(AY8910, JP2_ay8910Int2)
  MDRV_SOUND_ATTRIBUTES(SOUND_SUPPORTS_STEREO)
MACHINE_DRIVER_END
