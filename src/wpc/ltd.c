// license:BSD-3-Clause

/************************************************************************************************
 LTD (Brasil)
 ------------
 by Gaston

 Emulating LTD was a wee little difficult as information is relatively sparse.

 There are some very good schematics for system III redrawn by Newton Pessoa (thanks!)
 but I failed to see how the DMA access to the peripherals works for the longest time.
 Now it's understood, and there is sound for the early games as well.

 System 4 was hell at first, but some terribly good fun in the end. :)
 LTD switched over from a simple 6802 CPU to the 6803 MCU, and had me sitting and wondering
 where all the inputs and outputs were connected, as seemingly NOTHING was going on!
 Of course I had to hook up the internal register read/write handlers, and voila,
 CPU ports were suddenly available (imagine me slapping my forehead at that point)! ;)

 I had a manual for system 4 written in Portuguese that was a bit of a help,
 but I still had to guess most of the data; it seems to work fairly good now.

 Fun fact: LTD obviously didn't use any IRQ or NMI timing on system 4 at all!
 They also drive the flipper coils directly by two pulsed solenoid outputs.

   Hardware:
   ---------
		CPU:     M6802 for system III, M6803 for system 4 with NTSC quartz
		DISPLAY: 7-segment LED panels, direct segment access on system 4
		SOUND:   - discrete (tones) on early system III games
		         - unknown sound hardware on Force, Space Poker, and Black Hole
		         - 2 x AY8910 (separated for left & right speaker) for Cowboy, Zephy, and system 4 games
 ************************************************************************************************/

#include "driver.h"
#include "cpu/m6800/m6800.h"
#include "sound/ay8910.h"
#include "core.h"
#include "ltd.h"
#include "snd_cmd.h"

/*----------------
/  Local variables
/-----------------*/
static struct {
  int vblankCount;
  UINT8 diagnosticLed;
  UINT32 solenoids;
  UINT16 solenoids2;
  core_tSeg segments;
  int swCol, cycle;
  UINT8 port2, auxData;

  UINT8 isHH; // LTD4HH

  UINT8 strobe;
  UINT8 lampStrobe;
  UINT8 dispData[2];
  int clear;
  int lampCol;
  int solBank;
} locals;

#define LTD_CPUFREQ	(3579545./4.)

static WRITE_HANDLER(ay8910_0_ctrl_w)  { AY8910Write(0,0,data); }
static WRITE_HANDLER(ay8910_0_data_w)  { AY8910Write(0,1,data); }
static WRITE_HANDLER(ay8910_0_reset)   { AY8910_reset(0);  }
static WRITE_HANDLER(ay8910_1_ctrl_w)  { AY8910Write(1,0,data); }
static WRITE_HANDLER(ay8910_1_data_w)  { AY8910Write(1,1,data); }
static WRITE_HANDLER(ay8910_1_reset)   { AY8910_reset(1); }
static WRITE_HANDLER(ay8910_01_ctrl_w) { ay8910_0_ctrl_w(offset, data); ay8910_1_ctrl_w(offset, data); }
static WRITE_HANDLER(ay8910_01_data_w) { ay8910_0_data_w(offset, data); ay8910_1_data_w(offset, data); }
static WRITE_HANDLER(ay8910_01_reset)  { ay8910_0_reset(offset, data); ay8910_1_reset(offset, data); }

static WRITE_HANDLER(port_0a_w) { logerror("AY#0 port A: %02x\n", data); }
static WRITE_HANDLER(port_0b_w) { logerror("AY#0 port B: %02x\n", data); }
static WRITE_HANDLER(port_1a_w) { locals.auxData = data; }
static WRITE_HANDLER(port_1b_w) { logerror("AY#1 port B: %02x\n", data); }

struct AY8910interface LTD_ay8910Int = {
	2,					/* 2 chips */
	LTD_CPUFREQ,		/* 895 kHz */
	{ MIXER(50,MIXER_PAN_LEFT), MIXER(50,MIXER_PAN_RIGHT) },	/* Volume */
	{ NULL, NULL }, { NULL, NULL },
	{ port_0a_w, port_1a_w }, { port_0b_w, port_1b_w },
};


/* No sound board and no sound command on these boards: the game CPU drives the sound itself. What is
   logged as the sound command instead:
   - Cowboy, Zephy and the system 4 games (two AY-8910): what the game hands its sound code is a sound
     number in RAM. A routine stores it there if no sound of higher rank is playing ("TST cur; BEQ;
     CMPA cur; BGE/BCC; STAA cur" and a reset of the step counter), and the timer interrupt plays it,
     jumping through a table indexed by that number. The interrupt and the sound code store the number
     too (to chain the parts of a sound, or 0 at its end), never with a compare before it, so the value
     stored by that one STAA is the sound command. It is found in the program by its shape.
   - the other system III games (discrete tones): the game sets the sound bit of the display strobe
     with one of 8 tones, for a single write (the strobe written next clears it), and the board plays it
     for 0.1 s. The tone number is the sound command, one per tone played, as with chimes.
   - with the Ekky module: the sound lines the module reads on its NMI (see peri_w). */
static struct { int cur, pc; } ltdcmd;

static void ltd_findSoundStart(int from, int to) {
  const UINT8 *rom = memory_region(LTD_MEMREG_CPU);
  int a;
  memset(&ltdcmd, 0, sizeof(ltdcmd));
  for (a = from; a < to - 6; a++)
    // CMPA dir; Bcc; STAA dir (the same byte)
    if (rom[a] == 0x91 && rom[a+2] >= 0x22 && rom[a+2] <= 0x2f && rom[a+4] == 0x97 && rom[a+5] == rom[a+1]) {
      if (ltdcmd.pc && ltdcmd.cur != rom[a+1]) { // not one single sound number, don't guess
        memset(&ltdcmd, 0, sizeof(ltdcmd));
        return;
      }
      ltdcmd.cur = rom[a+1];
      ltdcmd.pc = a + 4;
    }
}

/* the program is mirrored (0xc000 = 0xe000 on system 4, every 0x1000 or less on system III) */
static void ltd_logSoundStart(int offset, int data, int mirror) {
  if (ltdcmd.pc && offset == ltdcmd.cur && (activecpu_get_previouspc() & mirror) == (ltdcmd.pc & mirror))
    snd_cmd_log(0, data);
}


// System III

/*-------------------------------
/  copy local data to interface
/--------------------------------*/
static INTERRUPT_GEN(LTD_vblank) {
  locals.vblankCount++;
  /*-- lamps --*/
  if ((locals.vblankCount % LTD_LAMPSMOOTH) == 0) {
    memcpy((void*)coreGlobals.lampMatrix, (void*)coreGlobals.tmpLampMatrix, sizeof(coreGlobals.tmpLampMatrix));
  }
  /*-- solenoids --*/
  if ((locals.vblankCount % LTD_SOLSMOOTH) == 0) {
    locals.solenoids &= 0x10000;
  }
  if (!strncasecmp(Machine->gamedrv->name, "force", 5) && (locals.vblankCount % 2) == 0) {
    locals.solenoids &= 0xff100ff;
    coreGlobals.tmpLampMatrix[6] = 0;
  }
  if (!strncasecmp(Machine->gamedrv->name, "spcpoker", 8) && (locals.vblankCount % 2) == 0) {
    locals.solenoids &= 0x1ffff;
    coreGlobals.tmpLampMatrix[5] = 0;
  }
  coreGlobals.solenoids = locals.solenoids;
  /*-- display --*/
  if ((locals.vblankCount % LTD_DISPLAYSMOOTH) == 0)
  {
    memcpy(coreGlobals.segments, locals.segments, sizeof(coreGlobals.segments));
  }
  /*update leds*/
  coreGlobals.diagnosticLed = locals.diagnosticLed;

  // TODO: wired flippers only sampled once per frame: also call core_updateWiredFlippers(core_getSol(17)) from a ~1 ms periodic interrupt, if any (see core.h)
  core_updateSw(core_getSol(17));
}

static INTERRUPT_GEN(LTD_irq) {
  cpu_set_irq_line(LTD_CPU, M6800_IRQ_LINE, PULSE_LINE);
}

static SWITCH_UPDATE(LTD) {
  if (inports) {
    CORE_SETKEYSW(inports[LTD_COMINPORT],    0x01, 0);
    CORE_SETKEYSW(inports[LTD_COMINPORT]>>8, 0x01, 1);
    CORE_SETKEYSW(inports[LTD_COMINPORT]>>8, 0x20, 4);
  }
  cpu_set_nmi_line(LTD_CPU, coreGlobals.swMatrix[0] & 1);
}

static DISCRETE_SOUND_START(ltd3_discInt)
	DISCRETE_INPUT(NODE_01,1,0x0003,0) // tone
	DISCRETE_INPUT(NODE_02,2,0x0003,0) // enable
	DISCRETE_MULTADD(NODE_03,1,NODE_01,10,200)
	DISCRETE_TRIANGLEWAVE(NODE_04,NODE_02,NODE_03,20000,10000,0)
	DISCRETE_GAIN(NODE_05,NODE_04,12)
	/* Unipolar (a triangle of BIAS 10000 x12, +120000 of DC even in silence: a disabled wave node outputs its BIAS),
	   hence _AC to correct/center around 0. The remaining +-120000 is 3.7x 16bit full scale, so the final mix clips - gain and frequencies are guesses */
	DISCRETE_OUTPUT_AC(NODE_05,50)
DISCRETE_SOUND_END

static void snd_stop(int param) {
  discrete_sound_w(param, 0);
}

/* Activate periphal write:
   0-6 : INT1-INT7 - Lamps & flipper enable
   7   : INT8      - Solenoids
   8   : INT9      - Display data
   9   : INT10     - Display strobe & sound
   15  : CLR       - resets all output
 */
static WRITE_HANDLER(peri_w) {
  static const int freq[] = { 105, 70, 40, 30, 21, 15, 10, 5 };
  if (offset < 0x06) {
    if (!strncasecmp(Machine->gamedrv->name, "spcpoker", 8)) {
      if (offset == 5) { // extra strobe for more lamps
        if (data & 0x08) locals.lampStrobe = 0;
        else if (data & 0x80) locals.lampStrobe = 1;
        coreGlobals.tmpLampMatrix[5] = data & 0x77;
        if (cpu_gettotalcpu() > 1) { // for Ekky sound module
          if (!(data & 0x77)) {
            locals.auxData = 0;
          } else if (~locals.auxData & data & 0x77) {
            locals.auxData = data & 0x77;
            cpu_set_nmi_line(LTD_CPU_EKKY, PULSE_LINE);
            snd_cmd_log(0, locals.auxData); // the sound lines raised, which the module reads on the NMI
          }
        }
        if (data & 0x77) {
          locals.solenoids = (locals.solenoids & 0x1ffff) | ((data & 0x77) << 17);
          coreGlobals.solenoids = locals.solenoids;
          locals.vblankCount = 0;
        }
      } else {
        if (offset == 1 && locals.lampStrobe) {
          coreGlobals.tmpLampMatrix[13] = data;
        } else {
          coreGlobals.tmpLampMatrix[offset] = data;
        }
      }
    } else {
      coreGlobals.tmpLampMatrix[offset] = data;
    }
    // map flippers enable to sol 17
    if (!offset) {
      locals.solenoids = (locals.solenoids & 0xfeffff) | ((data & 0x40) || (~data & 0x10) ? 0 : 0x10000);
      locals.diagnosticLed = data >> 7;
      if (cpu_gettotalcpu() > 1) { // for Ekky sound module: (un)mute background sound depending on enable
        mixer_set_volume(2, (locals.solenoids & 0x10000) ? 100 : 0);
      }
    }
  } else if (offset == 0x06) { // either lamps or solenoids, or a mix of both!
    coreGlobals.tmpLampMatrix[6] = data;
    if (cpu_gettotalcpu() > 1 && strncasecmp(Machine->gamedrv->name, "spcpoker", 8)) { // for Ekky sound module, all games except Space Poker (as its sound works different, see peri_w)
      const UINT8 aux = data & 0x7f; // mask out "Happy birthday" tune for the Ekky module
      if (aux && aux != locals.auxData) // the game holds the lines for a few writes, log the sound once
        snd_cmd_log(0, aux);
      locals.auxData = aux;
      if (locals.auxData) {
        cpu_set_nmi_line(LTD_CPU_EKKY, PULSE_LINE);
      }
    }
    locals.solenoids = (locals.solenoids & 0xff00ff) | (data << 8);
    coreGlobals.solenoids = locals.solenoids;
    locals.vblankCount = 0;
  } else if (offset == 0x07) {
    locals.solenoids = (locals.solenoids & 0xffff00) | data;
    coreGlobals.solenoids = locals.solenoids;
    locals.vblankCount = 0;
  } else if (offset == 0x08) {
    int seg = 9 - (locals.strobe & 0x0f);
    locals.segments[seg].w = core_bcd2seg7a[data >> 4];
    locals.segments[10 + seg].w = core_bcd2seg7a[data & 0x0f];
    if (core_gameData->hw.gameSpecific1 & (1 << seg)) {
      if (seg & 1)
        coreGlobals.tmpLampMatrix[8 + seg / 2 * 2] = (coreGlobals.tmpLampMatrix[8 + seg / 2 * 2] & 0xf0) | (data >> 4);
      else
        coreGlobals.tmpLampMatrix[8 + seg / 2 * 2] = (coreGlobals.tmpLampMatrix[8 + seg / 2 * 2] & 0x0f) | (data & 0xf0);
    }
    if (core_gameData->hw.gameSpecific2 & (1 << seg)) {
      if (seg & 1)
        coreGlobals.tmpLampMatrix[9 + seg / 2 * 2] = (coreGlobals.tmpLampMatrix[9 + seg / 2 * 2] & 0xf0) | (data & 0x0f);
      else
        coreGlobals.tmpLampMatrix[9 + seg / 2 * 2] = (coreGlobals.tmpLampMatrix[9 + seg / 2 * 2] & 0x0f) | (data << 4);
    }
  } else if (offset == 0x09) {
    locals.strobe = data;
    if (data & 0x10) {
      if (!ltdcmd.pc) // the tone the game starts, a single write: the next ones of the strobe clear the bit
        snd_cmd_log(0, data >> 5);
      discrete_sound_w(1, freq[data >> 5]);
      discrete_sound_w(2, 1);
      timer_set(0.1, 2, snd_stop);
    }
  } else if (offset == 0x0d && !strncasecmp(Machine->gamedrv->name, "force", 5)) { // drop target single reset solenoids
    locals.solenoids = (locals.solenoids & 0x1ffff) | (0x10000 << data);
    coreGlobals.solenoids = locals.solenoids;
    locals.vblankCount = 0;
  } else if (offset == 0x0f) {
    logerror("CLR\n");
  } else {
    logerror("INT%d:%02x\n", offset + 1, data);
  }
}

static WRITE_HANDLER(ram_w) {
  generic_nvram[offset] = data;
  ltd_logSoundStart(offset, data, 0xcfff);
  if (offset >= 0x70 && offset < 0x80) peri_w(offset-0x70, data);
}

static READ_HANDLER(sw_r) {
  return ~(coreGlobals.swMatrix[offset + 1] & 0x3f);
}

static READ_HANDLER(ff_r) {
  return 0xff;
}

static MACHINE_INIT(LTD) {
  memset(&locals, 0, sizeof locals);
  memset(&ltdcmd, 0, sizeof(ltdcmd));
  if (cpu_gettotalcpu() > 1) { // for Ekky sound module: mute background sound at start
    mixer_set_volume(2, 0);
  }
}

static MACHINE_INIT(LTD3A) {
  machine_init_LTD();
  ltd_findSoundStart(0xc000, 0xd000); // ram_w logs the sound commands
}

/*-----------------------------------------
/  Memory map for system III CPU board
/------------------------------------------*/
static MEMORY_READ_START(LTD_readmem)
  {0x0000,0x007f, MRA_RAM},
  {0x0080,0x0087, sw_r},
  {0x00ff,0x00ff, ff_r}, // spcpoker code flaw: lda $00FF instead of lda #$FF, read from unmapped space -> all bits should be high
  {0xc000,0xffff, MRA_ROM},
MEMORY_END

static MEMORY_WRITE_START(LTD_writemem)
  {0x0000,0x007f, ram_w, &generic_nvram, &generic_nvram_size},
  {0x0800,0x0800, ay8910_01_data_w},
  {0x0c00,0x0c00, ay8910_01_ctrl_w},
  {0x1800,0x1800, ay8910_0_data_w},
  {0x1c00,0x1c00, ay8910_0_ctrl_w},
  {0x2800,0x2800, ay8910_1_data_w},
  {0x2c00,0x2c00, ay8910_1_ctrl_w},
  {0xb000,0xb000, ay8910_01_reset},
MEMORY_END

MACHINE_DRIVER_START(LTD3)
  MDRV_IMPORT_FROM(PinMAME)
  MDRV_CPU_ADD_TAG("mcpu", M6802, LTD_CPUFREQ)
  MDRV_CPU_MEMORY(LTD_readmem, LTD_writemem)
  MDRV_CPU_VBLANK_INT(LTD_vblank, 1)
  MDRV_CPU_PERIODIC_INT(LTD_irq, 260)
  MDRV_CORE_INIT_RESET_STOP(LTD,NULL,NULL)
  MDRV_NVRAM_HANDLER(generic_1fill)
  MDRV_DIAGNOSTIC_LEDH(1)
  MDRV_SWITCH_UPDATE(LTD)
  MDRV_SOUND_ADD(DISCRETE, ltd3_discInt)
MACHINE_DRIVER_END

MACHINE_DRIVER_START(LTD3A)
  MDRV_IMPORT_FROM(LTD3)
  MDRV_CPU_MODIFY("mcpu")
  MDRV_CPU_PERIODIC_INT(LTD_irq, 1111)
  MDRV_CORE_INIT_RESET_STOP(LTD3A,NULL,NULL)

  MDRV_SOUND_ADD(AY8910, LTD_ay8910Int)
  MDRV_SOUND_ATTRIBUTES(SOUND_SUPPORTS_STEREO)
MACHINE_DRIVER_END


// System 4

static WRITE_HANDLER(ltd4_cur_w) {
  memory_region(LTD_MEMREG_CPU)[ltdcmd.cur] = data;
  ltd_logSoundStart(ltdcmd.cur, data, 0xdfff);
}

static MACHINE_INIT(LTD4) {
  memset(&locals, 0, sizeof locals);
  ltd_findSoundStart(0xc000, 0xe000);
  if (ltdcmd.pc && ltdcmd.cur >= 0x80)
    install_mem_write_handler(0, ltdcmd.cur, ltdcmd.cur, ltd4_cur_w);
}

static MACHINE_INIT(LTDHH) {
  machine_init_LTD4();
  locals.isHH = 1;
}

static INTERRUPT_GEN(LTD4_vblank) {
  locals.vblankCount++;
  /*-- lamps --*/
  if ((locals.vblankCount % LTD_LAMPSMOOTH) == 0) {
    memcpy((void*)coreGlobals.lampMatrix, (void*)coreGlobals.tmpLampMatrix, sizeof(coreGlobals.tmpLampMatrix));
  }
  /*-- solenoids --*/
  if ((locals.vblankCount % LTD4_SOLSMOOTH) == 0) {
    coreGlobals.solenoids = locals.solenoids;
    coreGlobals.solenoids2 = locals.solenoids2;
    locals.solenoids = locals.solenoids2 = 0;
  }
  /*-- display --*/
  if ((locals.vblankCount % LTD_DISPLAYSMOOTH) == 0) {
    memcpy(coreGlobals.segments, locals.segments, sizeof(coreGlobals.segments));
  }

  core_updateSw(0);
}

static SWITCH_UPDATE(LTD4) {
  if (inports) {
    CORE_SETKEYSW(inports[LTD_COMINPORT], 0x13, 2);
    CORE_SETKEYSW(inports[LTD_COMINPORT]>>8, 0xff, 0);
  }
}

static READ_HANDLER(sw4_r) {
  return (~locals.port2 & 0x10) ? ~coreGlobals.swMatrix[locals.swCol+1] : 0xff;
}

/* convert the segments to fit the usual core.c layout */
static UINT8 convDisp(UINT8 data) {
  return (data & 0x88) |
    ((data & 1) << 6) |
    ((data & 2) << 4) |
    ((data & 4) << 2) |
    ((data & 0x10) >> 2) |
    ((data & 0x20) >> 4) |
    ((data & 0x40) >> 6);
}

static WRITE_HANDLER(peri4_w) {
  if (locals.port2 & 0x10) {
    switch (locals.cycle) {
      case  0: locals.clear = data != 0xff; if (locals.clear) locals.lampCol = (1 + core_BitColToNum(data)) % 8; break;
      case  1: if (locals.isHH) {
                 if ((data & 0x0f) != 0x0f) locals.solenoids |= 0x10 << (data & 0x0f);
                 if ((data & 0xf0) != 0xf0) locals.solenoids |= 0x4000 << (data >> 4);
                 coreGlobals.solenoids = locals.solenoids;
               } else
                 locals.solBank = core_LowestBitColToNum(data); // 0xff at power-up
               break;
      case  2: locals.solenoids |= (data >> 4) << (locals.solBank * 4);
               locals.solenoids2 |= (data & 0x0f) << 4;
               coreGlobals.solenoids = locals.solenoids; coreGlobals.solenoids2 = locals.solenoids2; break;
      case  6: if (locals.clear) locals.swCol = data >> 4;
               locals.segments[31-(data & 0x0f)].w = locals.dispData[0];
               locals.segments[15-(data & 0x0f)].w = locals.dispData[1]; break;
      case  7: if (locals.clear) locals.dispData[0] = convDisp(data); break;
      case  8: if (locals.clear) locals.dispData[1] = convDisp(data); break;
      case  9: if (locals.clear) coreGlobals.tmpLampMatrix[(locals.lampCol % 2 ? 8 : 12) + locals.lampCol / 2] = locals.auxData; break;
      case 10: if (locals.clear) coreGlobals.tmpLampMatrix[locals.lampCol] = data; break;
      default: logerror("peri_%d_w = %02x\n", locals.cycle, data);
    }
  }
}

static READ_HANDLER(tilt_r) {
  return coreGlobals.swMatrix[0];
}

static WRITE_HANDLER(cycle_w) {
  if (~locals.port2 & data & 0x10) locals.cycle++;
  if (locals.port2 == 0x04) locals.cycle = 0;
  locals.port2 = data;
}

/*-----------------------------------------
/  Memory map for system 4 CPU board
/------------------------------------------*/
static MEMORY_READ_START(LTD4_readmem)
  {0x0000,0x001f, m6803_internal_registers_r},
  {0x0080,0x00ff, MRA_RAM},
  {0x0100,0x01ff, MRA_RAM},
  {0xc000,0xffff, MRA_ROM},
MEMORY_END

static MEMORY_WRITE_START(LTD4_writemem)
  {0x0000,0x001f, m6803_internal_registers_w},
  {0x0080,0x00ff, MWA_RAM},
  {0x0100,0x01ff, MWA_RAM, &generic_nvram, &generic_nvram_size},
  {0x0800,0x0800, ay8910_1_ctrl_w},
  {0x0c00,0x0c00, ay8910_1_reset},
  {0x1000,0x1000, ay8910_0_ctrl_w},
  {0x1400,0x1400, ay8910_0_reset},
  {0x1800,0x1800, ay8910_01_ctrl_w},
  {0x1c00,0x1c00, ay8910_01_reset},
  {0x2800,0x2800, ay8910_1_data_w},
  {0x3000,0x3000, ay8910_0_data_w},
  {0x3800,0x3800, ay8910_01_data_w},
MEMORY_END

static PORT_READ_START(LTD4_readport)
  { M6803_PORT1, M6803_PORT1, sw4_r },
  { M6803_PORT2, M6803_PORT2, tilt_r },
PORT_END

static PORT_WRITE_START(LTD4_writeport)
  { M6803_PORT1, M6803_PORT1, peri4_w },
  { M6803_PORT2, M6803_PORT2, cycle_w },
PORT_END

MACHINE_DRIVER_START(LTD4)
  MDRV_IMPORT_FROM(PinMAME)
  MDRV_CPU_ADD_TAG("mcpu", M6803, LTD_CPUFREQ)
  MDRV_CPU_MEMORY(LTD4_readmem, LTD4_writemem)
  MDRV_CPU_PORTS(LTD4_readport, LTD4_writeport)
  MDRV_CPU_VBLANK_INT(LTD4_vblank, 1)
  MDRV_CORE_INIT_RESET_STOP(LTD4,NULL,NULL)
  MDRV_NVRAM_HANDLER(generic_0fill)
  MDRV_SWITCH_UPDATE(LTD4)
  MDRV_SOUND_ADD(AY8910, LTD_ay8910Int)
  MDRV_SOUND_ATTRIBUTES(SOUND_SUPPORTS_STEREO)
MACHINE_DRIVER_END

MACHINE_DRIVER_START(LTD4HH)
  MDRV_IMPORT_FROM(LTD4)
  MDRV_CORE_INIT_RESET_STOP(LTDHH,NULL,NULL)
MACHINE_DRIVER_END


// "EKKY" sound board - plays 8 different sounds (including "happy birthday", and a background sound)

static READ_HANDLER(m1000_r) {
  return ~core_revbyte(locals.auxData);
}

static WRITE_HANDLER(m1800_w) {
  if (data & 1) DAC_DC_offset_correction_data_w(0, 0x80);
  if (data & 2) DAC_DC_offset_correction_data_w(0, 0x00);
  if (data & 4) DAC_DC_offset_correction_data_w(1, 0x80);
  if (data & 8) DAC_DC_offset_correction_data_w(1, 0x00);
}

static MEMORY_READ_START(ekky_readmem)
  {0x0000, 0x07ff, MRA_ROM},
  {0x1000, 0x1000, m1000_r},
MEMORY_END

static MEMORY_WRITE_START(ekky_writemem)
  {0x0000, 0x17ff, MWA_NOP},
  {0x1800, 0x1800, m1800_w},
  {0x1801, 0xffff, MWA_NOP},
MEMORY_END

static struct DACinterface ekky_dacInt = {
  2,
  { 30, 15 },
  { 1, 1 } // DC offset correction: the output is AC-coupled (the square waves swing between 0x00 and 0x80)
};

MACHINE_DRIVER_START(LTD3_EKKY)
  MDRV_IMPORT_FROM(LTD3)
  MDRV_CPU_ADD_TAG("scpu", Z80, 3579545./2.)
  MDRV_CPU_MEMORY(ekky_readmem, ekky_writemem)
  MDRV_CPU_FLAGS(CPU_AUDIO_CPU)
  MDRV_SOUND_ADD(DAC, ekky_dacInt)
MACHINE_DRIVER_END
