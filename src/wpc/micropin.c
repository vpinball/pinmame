// license:BSD-3-Clause

/*
 * "Pentacup" by Micropin.
 * There were two different models:
 * One in 1978/79 and one in 1980/81.
 *
 *      1978  |  1980
 * CPU: 6800  |  8085
 * I/O: PIAs, |  CPU ports
 *      DMA   |  DMA
 * Snd: 566   |  ?
 */

#include "driver.h"
#include "core.h"
#include "machine/6821pia.h"
#include "cpu/i8085/i8085.h"
#include "cpu/m6800/m6800.h"
#include "sound/discrete.h"
#include "snd_cmd.h"

static struct {
  int col;
  int store;
  int vol, vol_on;
  int decay;
  int restart_flg;
  mame_timer *sndTimer;
  mame_timer *resetTimer;

  double volume;
  UINT8  irq;

  UINT8 lastSw5, retVal, laneMade;
  UINT8 swStatus[32];
  UINT8 swMade[16];
} locals;


/* 1978 version */

static void mp_adjust_volume(void) {
  if (locals.decay & 0x8) {
    double expdecay = 0;
    switch (locals.decay & 0x7) {                   // exp(-100 / (6.8 * 80*((decay) & 0x7 + 1)/8));
      case 0: expdecay = 0.23; break;
      case 1: expdecay = 0.47; break;
      case 2: expdecay = 0.61; break;
      case 3: expdecay = 0.69; break;
      case 4: expdecay = 0.75; break;
      case 5: expdecay = 0.78; break;
      case 6: expdecay = 0.81; break;
      case 7: expdecay = 0.83; break;
    }
    if (locals.vol_on) {
      if (locals.volume > locals.vol)
        locals.volume = ((locals.volume - locals.vol) * expdecay) + locals.vol;
      else
        locals.volume = locals.vol;
    } else {
      locals.volume *= expdecay;
    }
    timer_adjust(locals.sndTimer, TIME_IN_MSEC(100), 0, TIME_NEVER);
  } else {
    if (locals.vol_on)
      locals.volume = locals.vol;
    else
      locals.volume = 0;
  }
  mixer_set_volume(0, (int)locals.volume);
}

static WRITE_HANDLER(mp_pia0a_w) {
  if (locals.col >= 0) {
    coreGlobals.segments[15-locals.col].w = core_bcd2seg7a[data & 0x0f];
    coreGlobals.segments[31-locals.col].w = core_bcd2seg7a[data >> 4];
  }
}
static WRITE_HANDLER(mp_pia0b_w) {
  if (locals.col >= 0) {
    coreGlobals.segments[47-locals.col].w = core_bcd2seg7a[data & 0x0f];
    coreGlobals.segments[63-locals.col].w = core_bcd2seg7a[data >> 4];
  }
}
static WRITE_HANDLER(mp_pia0ca2_w) {
  if (!data && locals.col < 8) coreGlobals.lampMatrix[4] |= (1 << locals.col);
}

static READ_HANDLER(mp_pia1b_r) {
  logerror("PIA #1 B READ\n");
  return (coreGlobals.swMatrix[0] ^ 0x70);
}
static WRITE_HANDLER(mp_pia1a_w) {
  discrete_sh_reset(); // stops sound and flushes out the samples buffer
  discrete_sound_w(1 << (~data & 0x0f), 1);
  locals.vol = (int)((float)(((data ^ 0xf0) >> 4) + 1) / 16.0 * 100.0);
  mp_adjust_volume();
  logerror("PIA #1 A: %02x\n", data);
}
static WRITE_HANDLER(mp_pia1b_w) {
  locals.decay = (data & 0xf) ^ 0x7;
  mp_adjust_volume();
  logerror("PIA #1 B: %02x\n", data);
}
static WRITE_HANDLER(mp_pia1ca2_w) {
  locals.vol_on = data;
  mp_adjust_volume();
  logerror("PIA #1 CA2: %d\n", data);
}
static WRITE_HANDLER(mp_pia1cb2_w) {
// cpu_set_nmi_line(0, PULSE_LINE);
  locals.restart_flg = data;
  logerror("PIA #1 CB2: %d\n", data);
}
static void mp_pia1irq(int data) {
  logerror("PIA #1 IRQ\n");
}

static const struct pia6821_interface mp_pia[] = {{
  /*i: A/B,CA/B1,CA/B2 */ 0, 0, PIA_UNUSED_VAL(1), PIA_UNUSED_VAL(1), 0, 0,
  /*o: A/B,CA/B2       */ mp_pia0a_w, mp_pia0b_w, mp_pia0ca2_w, 0
},{
  /*i: A/B,CA/B1,CA/B2 */ 0, mp_pia1b_r, PIA_UNUSED_VAL(1), PIA_UNUSED_VAL(1), 0, 0,
  /*o: A/B,CA/B2       */ mp_pia1a_w, mp_pia1b_w, mp_pia1ca2_w, mp_pia1cb2_w,
  /*irq: A/B           */ mp_pia1irq, mp_pia1irq
}};

static WRITE_HANDLER(m400x_w) {
  switch (offset) {
  case 0:
    coreGlobals.solenoids = (coreGlobals.solenoids & 0xff00ff) | ((data ^ 0x08) << 8);
    break;
  case 5:
    coreGlobals.solenoids = (coreGlobals.solenoids & 0xffff00) | data;
    break;
  default:
    coreGlobals.lampMatrix[offset-1] = data;
  }
}

static READ_HANDLER(m400x_r) {
  UINT8 val = coreGlobals.swMatrix[offset + 1];
  if (!offset) val ^= 0x40; // invert tilt switch
  locals.col = -1;
  return val;
}

/* The chip at 510x is a PIA 6821 according to the schematics
 * but the data bus is inverted */
static WRITE_HANDLER(m510x_w) {
  pia_1_w(offset, data ^ 0xff);
}

static READ_HANDLER(m510x_r) {
  return (pia_1_r(offset) ^ 0xff);
}

static WRITE_HANDLER(m520x_w) {
  switch (offset) {
  case 0:
    coreGlobals.solenoids = (coreGlobals.solenoids & 0x00ffff) | (data << 16);
    break;
  case 2:
    locals.col = data & 0x0f;
    coreGlobals.lampMatrix[4] &= 0xff ^ (1 << data);
    break;
  case 3:
    locals.store = data & 1;
    break;
  default:
    logerror("m520%d_w: %02x\n", offset, data);
  }
}

static void snd_timer(int n) {
  mp_adjust_volume();
}

static void reset_timer(int n) {
  cpu_set_halt_line(0, CLEAR_LINE);
  locals.vol_on = 0;                  // change volume after reset because initial pia write to 5203 is not forwarded to CA2  
  mp_adjust_volume();                 // when pia port is reconfigured from input to output
}

/*-----------------------------------------------
/ Load/Save static ram
/-------------------------------------------------*/
static UINT8 *mp_CMOS;

static NVRAM_HANDLER(MICROPIN) {
  core_nvram(file, read_or_write, mp_CMOS, 0x200, 0x00);
}

/* No sound board or command: the 6800 plays its tunes on the tone generator itself (PIA #1), note by
   note, from a list it walks in its interrupt. The game starts a tune with its number (the program's
   tunes are listed in a table), and the play routine stores the address of the tune's entry in that
   table to the note pointer, then the tune's address ("ASLA; ADDA lo; STAA ptr+1; LDAA #0; ADCA hi;
   STAA ptr; LDX ptr; LDX 0,X; STX ptr"). The tune number is the sound command, logged at the store
   of the entry's high byte. The routine is found in the program by its code. */
static struct { int storePc, ptr, table; } mpcmd;

static void mp_findTuneStart(void) {
  const UINT8 *rom = memory_region(REGION_CPU1);
  int a;
  memset(&mpcmd, 0, sizeof(mpcmd));
  /* 48 BB tl tl 97 p1 86 00 B9 th th 97 p0 DE p0 EE 00 DF p0, with p1 = p0 + 1 and the table's address at th, tl */
  for (a = 0x6400; a < 0x8000 - 19; a++)
    if (rom[a] == 0x48 && rom[a+1] == 0xbb && rom[a+4] == 0x97 && rom[a+6] == 0x86 && rom[a+7] == 0x00 &&
        rom[a+8] == 0xb9 && rom[a+11] == 0x97 && rom[a+12] + 1 == rom[a+5] && rom[a+13] == 0xde &&
        rom[a+14] == rom[a+12] && rom[a+15] == 0xee && rom[a+16] == 0x00 && rom[a+17] == 0xdf && rom[a+18] == rom[a+12]) {
      const int lo = (rom[a+2] << 8) | rom[a+3], hi = (rom[a+9] << 8) | rom[a+10];
      if (hi + 1 != lo || hi < 0x6400 || hi >= 0x8000)
        return;
      mpcmd.storePc = a + 11;
      mpcmd.ptr = rom[a+12];
      mpcmd.table = (rom[hi] << 8) | rom[lo];
      return;
    }
}

static WRITE_HANDLER(mp_CMOS_w) {
  if (locals.store) {
    mp_CMOS[offset] = data;
    if (mpcmd.storePc && offset == mpcmd.ptr && activecpu_get_previouspc() == mpcmd.storePc)
      snd_cmd_log(0, ((((data << 8) | mp_CMOS[offset + 1]) - mpcmd.table) >> 1) + 1);
  } else {
    logerror("no write to %04x: %03x\n", offset, data);
  }
}

static MEMORY_WRITE_START(mp_writemem)
  { 0x0000, 0x01ff, mp_CMOS_w, &mp_CMOS },
  { 0x4000, 0x4005, m400x_w },
  { 0x5000, 0x5003, pia_0_w },
  { 0x5100, 0x5103, m510x_w },
  { 0x5200, 0x5203, m520x_w },
MEMORY_END

static MEMORY_READ_START(mp_readmem)
  { 0x0000, 0x01ff, MRA_RAM },
  { 0x4000, 0x4004, m400x_r },
  { 0x5000, 0x5003, pia_0_r },
  { 0x5100, 0x5103, m510x_r },
  { 0x6000, 0x7fff, MRA_ROM },
  { 0xfc00, 0xffff, MRA_ROM },
MEMORY_END

static MACHINE_INIT(MICROPIN) {
  memset(&locals, 0, sizeof(locals));
  locals.sndTimer = timer_alloc(snd_timer);
  locals.resetTimer = timer_alloc(reset_timer);

  pia_config(0, PIA_STANDARD_ORDERING, &mp_pia[0]);
  pia_config(1, PIA_STANDARD_ORDERING, &mp_pia[1]);
  pia_reset();
  mp_findTuneStart();
}

static MACHINE_RESET(MICROPIN) {
  // Initialize pia1 outputs at reset to emulate pullup of undriven input signals to generate reset tone
  pia_write(1, 0, 0xff);    // set vol/snd ports to outputs
  pia_write(1, 2, 0x0f);    // set decay ports to outputs      
  pia_write(1, 1, 0x3c);    // set vol_on 
  pia_write(1, 3, 0x3c);    // set reset
  pia_write(1, 0, 0xff);    // set vol/snd ports
  pia_write(1, 2, 0x0f);    // set decay ports       
  mp_adjust_volume();
  discrete_sound_w(0, 1);

  // Hold CPU in reset for 1.1s as specified in schematic
  cpu_set_halt_line(0, ASSERT_LINE);
  timer_adjust(locals.resetTimer, TIME_IN_MSEC(1100), 0, TIME_NEVER);
}

static MACHINE_STOP(MICROPIN) {
  timer_remove(locals.sndTimer);
  timer_remove(locals.resetTimer);
}

static SWITCH_UPDATE(MICROPIN) {
  if (inports) {
    CORE_SETKEYSW(inports[CORE_COREINPORT]>>8, 0xff, 0);
    CORE_SETKEYSW(inports[CORE_COREINPORT],    0xd9, 1);
  }
}

static INTERRUPT_GEN(mp_vblank) {
  // TODO: wired flippers only sampled once per frame: also call core_updateWiredFlippers(core_getSol(12)) from a ~1 ms periodic interrupt, if any (see core.h)
  core_updateSw(core_getSol(12));
}
static INTERRUPT_GEN(mp_irq) {
  cpu_set_irq_line(0, M6800_IRQ_LINE, PULSE_LINE);
}
static void mp_nmi(int data) {
  // probably a watchdog timer (will pulse NMI which causes a reset)
}

static DISCRETE_SOUND_START(mp_discInt)
  DISCRETE_INPUT(NODE_01,0x0001,0xffff,0)
  DISCRETE_INPUT(NODE_02,0x0002,0xffff,0)
  DISCRETE_INPUT(NODE_03,0x0004,0xffff,0)
  DISCRETE_INPUT(NODE_04,0x0008,0xffff,0)
  DISCRETE_INPUT(NODE_05,0x0010,0xffff,0)
  DISCRETE_INPUT(NODE_06,0x0020,0xffff,0)
  DISCRETE_INPUT(NODE_07,0x0040,0xffff,0)
  DISCRETE_INPUT(NODE_08,0x0080,0xffff,0)
  DISCRETE_INPUT(NODE_09,0x0100,0xffff,0)
  DISCRETE_INPUT(NODE_10,0x0200,0xffff,0)
  DISCRETE_INPUT(NODE_11,0x0400,0xffff,0)
  DISCRETE_INPUT(NODE_12,0x0800,0xffff,0)
  DISCRETE_INPUT(NODE_13,0x1000,0xffff,0)
  DISCRETE_INPUT(NODE_14,0x2000,0xffff,0)
  DISCRETE_INPUT(NODE_15,0x4000,0xffff,0)
  DISCRETE_INPUT(NODE_16,0x8000,0xffff,0)

  DISCRETE_SQUAREWFIX(NODE_21,NODE_01,387, 50000,50,0,0) // G4 note
  DISCRETE_SQUAREWFIX(NODE_22,NODE_02,435, 50000,50,0,0) // A4 note
  DISCRETE_SQUAREWFIX(NODE_23,NODE_03,488, 50000,50,0,0) // B4 note
  DISCRETE_SQUAREWFIX(NODE_24,NODE_04,517, 50000,50,0,0) // C5 note
  DISCRETE_SQUAREWFIX(NODE_25,NODE_05,581, 50000,50,0,0) // D5 note
  DISCRETE_SQUAREWFIX(NODE_26,NODE_06,652, 50000,50,0,0) // E5 note
  DISCRETE_SQUAREWFIX(NODE_27,NODE_07,691, 50000,50,0,0) // F5 note
  DISCRETE_SQUAREWFIX(NODE_28,NODE_08,775, 50000,50,0,0) // G5 note
  DISCRETE_SQUAREWFIX(NODE_29,NODE_09,870, 50000,50,0,0) // A5 note
  DISCRETE_SQUAREWFIX(NODE_30,NODE_10,977, 50000,50,0,0) // B5 note
  DISCRETE_SQUAREWFIX(NODE_31,NODE_11,1035,50000,50,0,0) // C6 note
  DISCRETE_SQUAREWFIX(NODE_32,NODE_12,1161,50000,50,0,0) // D6 note
  DISCRETE_SQUAREWFIX(NODE_33,NODE_13,1304,50000,50,0,0) // E6 note
  DISCRETE_SQUAREWFIX(NODE_34,NODE_14,1381,50000,50,0,0) // F6 note
  DISCRETE_SQUAREWFIX(NODE_35,NODE_15,1550,50000,50,0,0) // G6 note
  DISCRETE_SQUAREWFIX(NODE_36,NODE_16,1740,50000,50,0,0) // A6 note

  DISCRETE_ADDER4(NODE_41,1,NODE_21,NODE_22,NODE_23,NODE_24)
  DISCRETE_ADDER4(NODE_42,1,NODE_25,NODE_26,NODE_27,NODE_28)
  DISCRETE_ADDER4(NODE_43,1,NODE_29,NODE_30,NODE_31,NODE_32)
  DISCRETE_ADDER4(NODE_44,1,NODE_33,NODE_34,NODE_35,NODE_36)
  DISCRETE_ADDER4(NODE_50,1,NODE_41,NODE_42,NODE_43,NODE_44)

  /* TODO +-25000 per note, so several at once exceed 16bit full scale (about +-100000 with four) - level unverified */
  DISCRETE_OUTPUT(NODE_50, 70)
DISCRETE_SOUND_END

MACHINE_DRIVER_START(pentacup)
  MDRV_IMPORT_FROM(PinMAME)
  MDRV_CORE_INIT_RESET_STOP(MICROPIN,MICROPIN,MICROPIN)
  MDRV_CPU_ADD_TAG("mcpu", M6800, 1000000)
  MDRV_CPU_MEMORY(mp_readmem, mp_writemem)
  MDRV_CPU_PERIODIC_INT(mp_irq, 500) // noted as 11.5 us in schematics, but 500 Hz is more like the real thing. :)
  MDRV_CPU_VBLANK_INT(mp_vblank, 1)
  MDRV_TIMER_ADD(mp_nmi, 2)
  MDRV_SWITCH_UPDATE(MICROPIN)
  MDRV_NVRAM_HANDLER(MICROPIN)
  MDRV_SOUND_ADD(DISCRETE, mp_discInt)
MACHINE_DRIVER_END

INPUT_PORTS_START(pentacup)
  CORE_PORTS
  SIM_PORTS(1)
  PORT_START /* 0 */
    COREPORT_BITDEF(0x0010, IPT_START1,    IP_KEY_DEFAULT)
    COREPORT_BIT   (0x0001, "Tilt #1",     KEYCODE_COMMA)
    COREPORT_BIT   (0x0008, "Tilt #2",     KEYCODE_STOP)
    COREPORT_BIT   (0x0040, "Tilt #3",     KEYCODE_SLASH)
    COREPORT_BIT   (0x0080, "Tilt #4",     KEYCODE_DEL)
    COREPORT_BITDEF(0x1000, IPT_COIN1,     IP_KEY_DEFAULT)
    COREPORT_BIT   (0x2000, "Volume up",   KEYCODE_7)
    COREPORT_BIT   (0x4000, "Volume down", KEYCODE_8)
    COREPORT_BIT   (0x8000, "Alarm/Tilt",  KEYCODE_9)
INPUT_PORTS_END

static core_tLCDLayout mp_disp[] = {
  {0, 0,33, 2, CORE_SEG7}, {0, 6,35, 1, CORE_SEG7}, {0,10,17, 3, CORE_SEG7}, {0,16, 1, 3, CORE_SEG7}, {0,24, 4, 6, CORE_SEG7}, {0,38,10, 6, CORE_SEG7},
  {3, 8,57, 7, CORE_SEG7}, {3,24,20, 6, CORE_SEG7}, {3,38,26, 6, CORE_SEG7},
  {6, 8,50, 7, CORE_SEG7}, {6,24,36, 6, CORE_SEG7}, {6,38,42, 6, CORE_SEG7}, {0}
};
static core_tGameData pentacupGameData = {0,mp_disp,{FLIP_SWNO(6,3),0,-3}};
static void init_pentacup(void) {
  core_gameData = &pentacupGameData;
}

ROM_START(pentacup)
  NORMALREGION(0x10000, REGION_CPU1)
  ROM_LOAD("ic2.bin", 0x6400, 0x0400, CRC(fa468a0f) SHA1(e9c8028bcd5b87d24f4588516536767a869c38ff))
  ROM_LOAD("ic3.bin", 0x6800, 0x0400, CRC(7bfdaec8) SHA1(f2037c0e2d4acf0477351ecafc9f0826e9d64d76))
  ROM_LOAD("ic4.bin", 0x6c00, 0x0400, CRC(5e0fcb1f) SHA1(e529539c6eb1e174a799ad6abfce9e31870ff8af))
  ROM_LOAD("ic5.bin", 0x7000, 0x0400, CRC(a26c6e0b) SHA1(21c4c306fbc2da52887e309b1c83a1ea69501c1f))
  ROM_LOAD("ic6.bin", 0x7400, 0x0400, CRC(4715ac34) SHA1(b6d8c20c487db8d7275e36f5793666cc591a6691))
  ROM_LOAD("ic7.bin", 0x7800, 0x0400, CRC(c58d13c0) SHA1(014958bc69ff326392a5a7782703af0980e6e170))
  ROM_LOAD("ic8.bin", 0x7c00, 0x0400, CRC(9f67bc65) SHA1(504008d4c7c23a14fdf247c9e6fc00e95d907d7b))
  ROM_RELOAD(0xfc00, 0x0400)
ROM_END
CORE_GAMEDEFNV(pentacup,"Pentacup (rev. 1)",1978,"Micropin",pentacup,0)


/* 1980 Version */

static INTERRUPT_GEN(mp2_vblank) {
  coreGlobals.diagnosticLed = memory_region(REGION_CPU1)[0x2247] >> 7;
  cpu_set_irq_line(0, IRQ_LINE_NMI, core_getSw(-7) ? ASSERT_LINE : CLEAR_LINE);

  // TODO: wired flippers only sampled once per frame: also call core_updateWiredFlippers(TRUE) from a ~1 ms periodic interrupt, if any (see core.h)
  core_updateSw(TRUE);
}

static INTERRUPT_GEN(mp2_irq) {
  int i;
  if (!coreGlobals.swMatrix[0] && !coreGlobals.swMatrix[1] && !coreGlobals.swMatrix[2] && !coreGlobals.swMatrix[3]) { // don't call RST55 as long as any contact is made!
    cpu_set_irq_line(0, I8085_RST55_LINE, locals.irq ? ASSERT_LINE : CLEAR_LINE);
  }
  cpu_set_irq_line(0, I8085_RST65_LINE, !locals.irq ? ASSERT_LINE : CLEAR_LINE);
  locals.irq = !locals.irq;

  for (i = 0; i < 16; i++) {
    if (!locals.swMade[i] && core_getSw(49 + i)) {
      locals.swMade[i] = 1;
      memory_region(REGION_CPU1)[0x21a0 + i] |= 1;
    } else if (locals.swMade[i] && !core_getSw(49 + i)) {
      locals.swMade[i] = 0;
      memory_region(REGION_CPU1)[0x21a0 + i] = 0;
    }
  }
}

static SWITCH_UPDATE(MICROPIN2) {
  if (inports) {
    CORE_SETKEYSW(inports[CORE_COREINPORT] >> 8, 0xcc, 5);
    CORE_SETKEYSW(inports[CORE_COREINPORT], 0x01, 0);
    CORE_SETKEYSW(inports[CORE_COREINPORT], 0x70, 9);
  }
}

static WRITE_HANDLER(mxxxx_w) {
  logerror("%04x: Write to %04x: %02x\n", activecpu_get_pc(), offset, data);
}

static WRITE_HANDLER(disp_w) {
  const int loSeg = 63 - offset * 2;
  UINT16 lo = core_bcd2seg7a[data & 0x0f];
  if (loSeg == 5 && lo) lo |= 0x80; // comma set before the store: hosts poll segments from their own thread
  coreGlobals.segments[62 - offset * 2].w = core_bcd2seg7a[data >> 4];
  coreGlobals.segments[loSeg].w = lo;
  if (coreGlobals.segments[5].w) coreGlobals.segments[5].w |= 0x80;
  if (offset == 0x16) {
    coreGlobals.lampMatrix[8] = (coreGlobals.lampMatrix[8] & 0x0f) | (data & 0xf0);
  }
  if (offset == 0x0c) {
    coreGlobals.lampMatrix[9] = (coreGlobals.lampMatrix[9] & 0x0f) | (data & 0xf0);
  }
  if (offset == 0x1e) {
    coreGlobals.lampMatrix[8] = (coreGlobals.lampMatrix[8] & 0xf0) | (data >> 4);
    coreGlobals.lampMatrix[9] = (coreGlobals.lampMatrix[9] & 0xf0) | (data & 0x0f);
  }
}

/* The 1980 version plays its tunes the same way, with the 8085's ports 9 and $0a. The game queues a
   tune with "LXI H,tune; CALL queue", and the queue routine stores its address in a small ring buffer
   ("XCHG; LHLD wr; ...; MOV M,E; INX H; MOV M,D; INX H; SHLD wr") that the interrupt plays from.
   The address of the tune is the sound command, logged at the store of its high byte. The 8085 core
   has no previous PC, so the store is the one the PC has just passed. */
static struct { int afterStorePc, lo, hi; } mp2cmd;

static WRITE_HANDLER(mp2_ram_w) {
  memory_region(REGION_CPU1)[mp2cmd.lo + offset] = data;
  if (activecpu_get_pc() == mp2cmd.afterStorePc)
    snd_cmd_log(0, activecpu_get_reg(I8085_DE));
}

static void mp2_findQueue(void) {
  const UINT8 *rom = memory_region(REGION_CPU1);
  int a;
  memset(&mp2cmd, 0, sizeof(mp2cmd));
  /* EB 2A wr wr 01 wr wr 79 32 ?? ?? 95 C2 ?? ?? 21 base base 73 23 72 23 22 wr wr */
  for (a = 0; a < 0x2000 - 25; a++)
    if (rom[a] == 0xeb && rom[a+1] == 0x2a && rom[a+4] == 0x01 && rom[a+5] == rom[a+2] && rom[a+6] == rom[a+3] &&
        rom[a+7] == 0x79 && rom[a+11] == 0x95 && rom[a+12] == 0xc2 && rom[a+15] == 0x21 && rom[a+18] == 0x73 &&
        rom[a+19] == 0x23 && rom[a+20] == 0x72 && rom[a+21] == 0x23 && rom[a+22] == 0x22 &&
        rom[a+23] == rom[a+2] && rom[a+24] == rom[a+3]) {
      mp2cmd.lo = (rom[a+17] << 8) | rom[a+16];
      mp2cmd.hi = (rom[a+3] << 8) | rom[a+2]; // the buffer ends at its write pointer
      if (mp2cmd.lo < 0x2000 || mp2cmd.hi >= 0x23c0 || mp2cmd.hi <= mp2cmd.lo)
        return;
      mp2cmd.afterStorePc = a + 21;
      install_mem_write_handler(0, mp2cmd.lo, mp2cmd.hi - 1, mp2_ram_w);
      return;
    }
}

static MEMORY_WRITE_START(mp2_writemem)
  { 0x0000, 0x1fff, mxxxx_w },
  { 0x23c0, 0x23df, disp_w },
  { 0x2000, 0x23ff, MWA_RAM, &generic_nvram, &generic_nvram_size },
MEMORY_END

static MEMORY_READ_START(mp2_readmem)
  { 0x0000, 0x1fff, MRA_ROM },
  { 0x2000, 0x23ff, MRA_RAM },
MEMORY_END

static void control_sound(int enable) {
  if (!enable) {
    discrete_sound_w(1, 0);
    discrete_sound_w(2, 0);
  }
}

static WRITE_HANDLER(mp2_out) {
  switch (offset) {
    case 0: case 1: case 2: case 3: case 4:
      coreGlobals.lampMatrix[offset] = ~data;
      break;
    case 5:
      coreGlobals.solenoids = (coreGlobals.solenoids & 0xffffff00) | (data ^ 0xff);
      break;
    case 6:
      coreGlobals.solenoids = (coreGlobals.solenoids & 0xffff00ff) | ((data ^ 0xff) << 8);
      break;
    case 7:
      coreGlobals.solenoids = (coreGlobals.solenoids & 0xff00ffff) | ((data ^ 0xff) << 16);
      break;
    case 8:
      coreGlobals.solenoids = (coreGlobals.solenoids & 0x00ffffff) | ((data ^ 0xff) << 24);
      break;
    case 9: // tone enable and duration
      if ((data ^ 0xff) > 1) {
        discrete_sound_w(2, 1);
        timer_adjust(locals.sndTimer, TIME_IN_MSEC(5 + 10 * (data ^ 0xff)), 0, TIME_NEVER);
      } else {
        control_sound(data & 1);
      }
      break;
    case 0x0a: // tone pitch
      // if HSTD is beaten, the game will play "Call to the Post", use it to fine-tune. :)
      discrete_sound_w(1, 150 * (data ^ 0xff) / 220 - 8);
      break;
    case 0x0d: case 0x0e: case 0x0f:
      coreGlobals.lampMatrix[offset - 8] = ~data;
      break;
    default:
      logerror("out %x: %02x\n", offset, data);
  }
#ifdef MAME_DEBUG
  if (offset == 0x0d) {
    coreGlobals.segments[64].w = core_bcd2seg7a[data ^ 0xff];
  }
  if (offset == 0x0e) {
    coreGlobals.segments[65].w = core_bcd2seg7a[data ^ 0xff];
  }
  if (offset == 0x0f) {
    coreGlobals.segments[66].w = core_bcd2seg7a[data >> 4];
    coreGlobals.segments[67].w = core_bcd2seg7a[data & 0x0f];
  }
#endif
}

static READ_HANDLER(mp2_sw) {
  if (!offset) {
    int i;
    locals.retVal = locals.retVal == 0x01 ? 0x02 : 0x01;
    if (!locals.swStatus[24] && core_getSw(25)) { // the outhole works like a flip-flop!
      memory_region(REGION_CPU1)[0x23e0 + 24] ^= 0x80;
    }
    for (i = 0; i < 32; i++) {
      if (i != 24) {
        memory_region(REGION_CPU1)[0x23e0 + i] = core_getSw(1 + i) ? 0x80 : 0; // most switches are read using DMA
      }
      if (locals.laneMade > 4 && (i == 0 || i == 15 || i == 31)) { // lanes may only be triggered shortly
        memory_region(REGION_CPU1)[0x23e0 + i] = 0;
      }
      if (core_getSw(1 + i)) {
        if (i == 0 || i == 15 || i == 31) { // lanes block scoring for other lanes
          if (locals.laneMade < 5) {
            locals.laneMade++;
          }
        } else {
          locals.laneMade = 0;
        }
      }
      locals.swStatus[i] = core_getSw(1 + i);
    }
    if (locals.lastSw5 != coreGlobals.swMatrix[5]) {
      locals.retVal = locals.lastSw5 = coreGlobals.swMatrix[5];
    }
    return locals.retVal;
  }
  if (coreGlobals.swMatrix[6]) {
    locals.laneMade = 0;
  }
  return coreGlobals.swMatrix[6];
}

static READ_HANDLER(mp2_dip) {
  switch(offset + 2) {
    case 2: // 0..7 cents
      return ~core_getDip(4);
    case 3: // 00..70 cents
      return ~core_getDip(2);
    case 4: // 8+9 cents, 80+90 cents, coin, launch ball, show last score, endless tilt
      return ~((core_getDip(5) & 0x03) | ((core_getDip(3) & 0x03) << 2) | (~coreGlobals.swMatrix[9] & 0xf0)) | (core_getDip(1) << 7); 
    default: // real dips
      return ~core_getDip(0);
  }
}

static PORT_WRITE_START(mp2_writeport)
  { 0x00, 0x0f, mp2_out },
PORT_END

static PORT_READ_START(mp2_readport)
  { 0x00, 0x01, mp2_sw },
  { 0x02, 0x05, mp2_dip },
PORT_END

static MACHINE_INIT(MICROPIN2) {
  locals.sndTimer = timer_alloc(control_sound);
  mp2_findQueue();
}

static MACHINE_STOP(MICROPIN2) {
  timer_remove(locals.sndTimer);
}

static DISCRETE_SOUND_START(mp2_discInt)
  DISCRETE_INPUT(NODE_01,1,0x0003,0) // tone
  DISCRETE_INPUT(NODE_02,2,0x0003,0) // enable
  DISCRETE_MULTADD(NODE_03,1,NODE_01,10,200)
  DISCRETE_SQUAREWAVE(NODE_04,NODE_02,NODE_03,2,50,0,0)
  DISCRETE_GAIN(NODE_05,NODE_04,7500)
  DISCRETE_OUTPUT(NODE_05,50)
DISCRETE_SOUND_END

MACHINE_DRIVER_START(pentacp2)
  MDRV_IMPORT_FROM(PinMAME)
  MDRV_CORE_INIT_RESET_STOP(MICROPIN2,NULL,MICROPIN2)
  MDRV_CPU_ADD_TAG("mcpu", 8085A, 1500000) // probably 3 MHz clock, internal /2 divider
  MDRV_CPU_MEMORY(mp2_readmem, mp2_writemem)
  MDRV_CPU_PORTS(mp2_readport, mp2_writeport)
  MDRV_CPU_PERIODIC_INT(mp2_irq, 227*2) // timer @$219f runs in sync with this value
  MDRV_CPU_VBLANK_INT(mp2_vblank, 1)
  MDRV_SWITCH_UPDATE(MICROPIN2)
  MDRV_DIPS(48)
  MDRV_NVRAM_HANDLER(generic_1fill)
  MDRV_DIAGNOSTIC_LEDH(1)
  MDRV_SOUND_ADD(DISCRETE, mp2_discInt)
MACHINE_DRIVER_END

INPUT_PORTS_START(pentacp2)
  CORE_PORTS
  SIM_PORTS(1)
  PORT_START /* 0 */
    COREPORT_BIT   (0x0010, "Add Credit",        KEYCODE_5)
    COREPORT_BIT   (0x4000, "Enter Players",     KEYCODE_1)
    COREPORT_BIT   (0x0020, "Launch Ball",       KEYCODE_ENTER)
    COREPORT_BIT   (0x0040, "Show Last Score",   KEYCODE_END)
    COREPORT_BIT   (0x8800, "Tilt",              KEYCODE_DEL)
    COREPORT_BIT   (0x0001, "Reset",             KEYCODE_HOME)
  PORT_START /* 1 */
    COREPORT_DIPNAME( 0x0003, 0x0000, "Balls / Game")
      COREPORT_DIPSET(0x0000, "3" )
      COREPORT_DIPSET(0x0001, "4" )
      COREPORT_DIPSET(0x0003, "5" )
    COREPORT_DIPNAME( 0x0004, 0x0000, "S3")
      COREPORT_DIPSET(0x0000, "0" )
      COREPORT_DIPSET(0x0004, "1" )
    COREPORT_DIPNAME( 0x0008, 0x0000, "S4")
      COREPORT_DIPSET(0x0000, "0" )
      COREPORT_DIPSET(0x0008, "1" )
    COREPORT_DIPNAME( 0x0010, 0x0000, "S5")
      COREPORT_DIPSET(0x0000, "0" )
      COREPORT_DIPSET(0x0010, "1" )
    COREPORT_DIPNAME( 0x0020, 0x0000, "S6")
      COREPORT_DIPSET(0x0000, "0" )
      COREPORT_DIPSET(0x0020, "1" )
    COREPORT_DIPNAME( 0x0040, 0x0000, "S7")
      COREPORT_DIPSET(0x0000, "0" )
      COREPORT_DIPSET(0x0040, "1" )
    COREPORT_DIPNAME( 0x0080, 0x0000, "S8")
      COREPORT_DIPSET(0x0000, "0" )
      COREPORT_DIPSET(0x0080, "1" )
    COREPORT_DIPNAME( 0x0100, 0x0000, "Endless Tilt")
      COREPORT_DIPSET(0x0000, DEF_STR(Off))
      COREPORT_DIPSET(0x0100, DEF_STR(On))
  PORT_START /* 2 */
    COREPORT_DIPNAME( 0xffff, 0x0004, "10 cents x")
      COREPORT_DIPSET(0x0001, "0" )
      COREPORT_DIPSET(0x0002, "1" )
      COREPORT_DIPSET(0x0004, "2" )
      COREPORT_DIPSET(0x0008, "3" )
      COREPORT_DIPSET(0x0010, "4" )
      COREPORT_DIPSET(0x0020, "5" )
      COREPORT_DIPSET(0x0040, "6" )
      COREPORT_DIPSET(0x0080, "7" )
      COREPORT_DIPSET(0x0100, "8" )
      COREPORT_DIPSET(0x0200, "9" )
  PORT_START /* 3 */
    COREPORT_DIPNAME( 0xffff, 0x0020, " 1 cent  x")
      COREPORT_DIPSET(0x0001, "0" )
      COREPORT_DIPSET(0x0002, "1" )
      COREPORT_DIPSET(0x0004, "2" )
      COREPORT_DIPSET(0x0008, "3" )
      COREPORT_DIPSET(0x0010, "4" )
      COREPORT_DIPSET(0x0020, "5" )
      COREPORT_DIPSET(0x0040, "6" )
      COREPORT_DIPSET(0x0080, "7" )
      COREPORT_DIPSET(0x0100, "8" )
      COREPORT_DIPSET(0x0200, "9" )
INPUT_PORTS_END

static core_tLCDLayout mp2_disp[] = {
  { 0, 6,58,3,CORE_SEG7}, { 0,13,61,3,CORE_SEG7}, { 0,29,12,3,CORE_SEG7}, { 0,36,15,3,CORE_SEG7},
  { 4, 0, 0,2,CORE_SEG7}, { 4, 7,10,2,CORE_SEG7}, { 4,14, 9,1,CORE_SEG7},
  { 4,20,46,3,CORE_SEG7}, { 4,27,49,3,CORE_SEG7}, { 4,38,32,3,CORE_SEG7}, { 4,45,35,3,CORE_SEG7},
  { 7,20,52,3,CORE_SEG7}, { 7,27,55,3,CORE_SEG7}, { 7,38,26,3,CORE_SEG7}, { 7,45,29,3,CORE_SEG7},
  {10,17,39,1,CORE_SEG7}, {10,20,40,3,CORE_SEG7}, {10,38,20,3,CORE_SEG7}, {10,45,23,3,CORE_SEG7},
  {10, 0, 4,1,CORE_SEG7}, {10, 2, 5,1,CORE_SEG8D},{10, 4, 6,2,CORE_SEG7},
#ifdef MAME_DEBUG
  {10,27,43,3,CORE_SEG7}, {10,35,19,1,CORE_SEG7},
  {13,14, 8,1,CORE_SEG7},
  {13, 0,64,1,CORE_SEG7}, {13, 4,65,1,CORE_SEG7}, {13, 8,66,2,CORE_SEG7},
#endif
  {0}
};
static core_tGameData pentacup2GameData = {0,mp2_disp,{FLIP_SWNO(38,37),0,2}};
static void init_pentacp2(void) {
  core_gameData = &pentacup2GameData;
}

ROM_START(pentacp2)
  NORMALREGION(0x10000, REGION_CPU1)
  ROM_LOAD("micro_1.bin", 0x0000, 0x0800, CRC(62d04111) SHA1(f0ce705c06a43a81293d8610394ce7c4143148e9))
  ROM_LOAD("micro_2.bin", 0x0800, 0x0800, CRC(832e4223) SHA1(1409b0c7de35012b9d0eba9bb73b52aecc93c0f2))
  ROM_LOAD("micro_3.bin", 0x1000, 0x0800, CRC(9d5d04d1) SHA1(1af32c418b73ee457f06ee9a8362cfec75e61f30))
  ROM_LOAD("micro_4.bin", 0x1800, 0x0800, CRC(358ffd6a) SHA1(f5299e39d991bf882f827a62a1d9bb18e46dbcfc))
ROM_END
CORE_GAMEDEFNV(pentacp2,"Pentacup (rev. 2)",1981,"Micropin",pentacp2,0)

INPUT_PORTS_START(pentacpt)
  CORE_PORTS
  SIM_PORTS(1)
  PORT_START /* 0 */
    COREPORT_BIT   (0x0400, "Add Credit",        KEYCODE_5)
    COREPORT_BIT   (0x4000, "Enter Players",     KEYCODE_1)
    COREPORT_BIT   (0x0020, "Launch Ball",       KEYCODE_ENTER)
    COREPORT_BIT   (0x8800, "Tilt",              KEYCODE_DEL)
    COREPORT_BIT   (0x0001, "Reset",             KEYCODE_HOME)
  PORT_START /* 1 */
    COREPORT_DIPNAME( 0x0003, 0x0000, "Balls / Game")
      COREPORT_DIPSET(0x0000, "3" )
      COREPORT_DIPSET(0x0001, "4" )
      COREPORT_DIPSET(0x0003, "5" )
    COREPORT_DIPNAME( 0x0004, 0x0004, "Show highest scores")
      COREPORT_DIPSET(0x0000, DEF_STR(Off))
      COREPORT_DIPSET(0x0004, DEF_STR(On))
    COREPORT_DIPNAME( 0x0008, 0x0000, "S4")
      COREPORT_DIPSET(0x0000, "0" )
      COREPORT_DIPSET(0x0008, "1" )
    COREPORT_DIPNAME( 0x0010, 0x0000, "S5")
      COREPORT_DIPSET(0x0000, "0" )
      COREPORT_DIPSET(0x0010, "1" )
    COREPORT_DIPNAME( 0x0020, 0x0000, "S6")
      COREPORT_DIPSET(0x0000, "0" )
      COREPORT_DIPSET(0x0020, "1" )
    COREPORT_DIPNAME( 0x0040, 0x0000, "S7")
      COREPORT_DIPSET(0x0000, "0" )
      COREPORT_DIPSET(0x0040, "1" )
    COREPORT_DIPNAME( 0x0080, 0x0000, "Credits / Token")
      COREPORT_DIPSET(0x0000, "1" )
      COREPORT_DIPSET(0x0080, "4" )
    // pentacpt machines seem to hold bit 7 of port 4 high
    COREPORT_DIPNAME( 0x0100, 0x0100, "Endless Tilt")
      COREPORT_DIPSET(0x0000, DEF_STR(Off))
      COREPORT_DIPSET(0x0100, DEF_STR(On))
  PORT_START /* 2 */
    COREPORT_DIPNAME( 0xffff, 0x0004, "10 cents x")
      COREPORT_DIPSET(0x0001, "0" )
      COREPORT_DIPSET(0x0002, "1" )
      COREPORT_DIPSET(0x0004, "2" )
      COREPORT_DIPSET(0x0008, "3" )
      COREPORT_DIPSET(0x0010, "4" )
      COREPORT_DIPSET(0x0020, "5" )
      COREPORT_DIPSET(0x0040, "6" )
      COREPORT_DIPSET(0x0080, "7" )
      COREPORT_DIPSET(0x0100, "8" )
      COREPORT_DIPSET(0x0200, "9" )
  PORT_START /* 3 */
    COREPORT_DIPNAME( 0xffff, 0x0020, " 1 cent  x")
      COREPORT_DIPSET(0x0001, "0" )
      COREPORT_DIPSET(0x0002, "1" )
      COREPORT_DIPSET(0x0004, "2" )
      COREPORT_DIPSET(0x0008, "3" )
      COREPORT_DIPSET(0x0010, "4" )
      COREPORT_DIPSET(0x0020, "5" )
      COREPORT_DIPSET(0x0040, "6" )
      COREPORT_DIPSET(0x0080, "7" )
      COREPORT_DIPSET(0x0100, "8" )
      COREPORT_DIPSET(0x0200, "9" )
INPUT_PORTS_END

static core_tLCDLayout mpt_disp[] = {
  { 0, 6,58,3,CORE_SEG7}, { 0,13,61,3,CORE_SEG7}, { 0,29,12,3,CORE_SEG7}, { 0,36,15,3,CORE_SEG7},
  { 4, 0, 0,2,CORE_SEG7}, { 4, 7,10,2,CORE_SEG7}, { 4,14, 9,1,CORE_SEG7},
  { 4,20,46,3,CORE_SEG7}, { 4,27,49,3,CORE_SEG7}, { 4,38,32,3,CORE_SEG7}, { 4,45,35,3,CORE_SEG7},
  { 7,20,52,3,CORE_SEG7}, { 7,27,55,3,CORE_SEG7}, { 7,38,26,3,CORE_SEG7}, { 7,45,29,3,CORE_SEG7},
  {10,17,39,1,CORE_SEG7}, {10,20,40,3,CORE_SEG7}, {10,27,43,3,CORE_SEG7}, {10,35,19,1,CORE_SEG7}, {10,38,20,3,CORE_SEG7}, {10,45,23,3,CORE_SEG7},
  {10, 0, 4,1,CORE_SEG7}, {10, 2, 5,1,CORE_SEG8D},{10, 4, 6,2,CORE_SEG7},
#ifdef MAME_DEBUG
  {13,14, 8,1,CORE_SEG7},
  {13, 0,64,1,CORE_SEG7}, {13, 4,65,1,CORE_SEG7}, {13, 8,66,2,CORE_SEG7},
#endif
  {0}
};
static core_tGameData pentacuptGameData = {0,mpt_disp,{FLIP_SWNO(38,37),0,2}};
static void init_pentacpt(void) {
  core_gameData = &pentacuptGameData;
}

// The Rev T game has some drastic differences from the 1981 release version
// shown at https://www.ipdb.org/machine.cgi?id=3822

// See the game's display panel for comparison.
// Also:
// - No HSTD feature, but remembers the top two scores without giving replays for beating them
// - Panels for team scores with an extra million digit
// - Some input contacts were moved to different places
// - DIP switch #8 will toggle between 1 and 4 games added per push of the credits button

// The ROM labels just say "[1-4] REV. T" so I named the ROMs similar to the existing set but with a T each.

ROM_START(pentacpt)
  NORMALREGION(0x10000, REGION_CPU1)
  ROM_LOAD("microt_1.bin", 0x0000, 0x0800, CRC(690646eb) SHA1(86253b61ac9554ee5bdcdf9c0a2302fc393b9ada))
  ROM_LOAD("microt_2.bin", 0x0800, 0x0800, CRC(51d09098) SHA1(4efe3a05ad60f0fc52aa5402e660f34b99855b59))
  ROM_LOAD("microt_3.bin", 0x1000, 0x0800, CRC(cefb0966) SHA1(836491745417fc0d5f88c01a9c69a5c322d194be))
  ROM_LOAD("microt_4.bin", 0x1800, 0x0800, CRC(6f691929) SHA1(a18352312706e0f0af14a33fac31c3f5f7156ba8))
ROM_END
CORE_CLONEDEFNV(pentacpt,pentacp2,"Pentacup (rev. T)",1980,"Micropin",pentacp2,0)

INPUT_PORTS_START(pentacps)
  CORE_PORTS
  SIM_PORTS(1)
  PORT_START /* 0 */
    COREPORT_BIT   (0x0400, "Add Credit",        KEYCODE_5)
    COREPORT_BIT   (0x4000, "Enter Players",     KEYCODE_1)
    COREPORT_BIT   (0x0020, "Launch Ball",       KEYCODE_ENTER)
    COREPORT_BIT   (0x8800, "Tilt",              KEYCODE_DEL)
    COREPORT_BIT   (0x0001, "Reset",             KEYCODE_HOME)
  PORT_START /* 1 */
    COREPORT_DIPNAME( 0x0003, 0x0000, "Balls / Game")
      COREPORT_DIPSET(0x0000, "3" )
      COREPORT_DIPSET(0x0001, "4" )
      COREPORT_DIPSET(0x0003, "5" )
    COREPORT_DIPNAME( 0x0004, 0x0004, "Show highest scores")
      COREPORT_DIPSET(0x0000, DEF_STR(Off))
      COREPORT_DIPSET(0x0004, DEF_STR(On))
    COREPORT_DIPNAME( 0x0008, 0x0000, "S4")
      COREPORT_DIPSET(0x0000, "0" )
      COREPORT_DIPSET(0x0008, "1" )
    COREPORT_DIPNAME( 0x0010, 0x0000, "S5")
      COREPORT_DIPSET(0x0000, "0" )
      COREPORT_DIPSET(0x0010, "1" )
    COREPORT_DIPNAME( 0x0020, 0x0000, "S6")
      COREPORT_DIPSET(0x0000, "0" )
      COREPORT_DIPSET(0x0020, "1" )
    COREPORT_DIPNAME( 0x0040, 0x0000, "S7")
      COREPORT_DIPSET(0x0000, "0" )
      COREPORT_DIPSET(0x0040, "1" )
    COREPORT_DIPNAME( 0x0080, 0x0000, "Credits / Token")
      COREPORT_DIPSET(0x0000, "1" )
      COREPORT_DIPSET(0x0080, "4" )
    // pentacps machines seem to hold bit 7 of port 4 high
    COREPORT_DIPNAME( 0x0100, 0x0100, "Endless Tilt")
      COREPORT_DIPSET(0x0000, DEF_STR(Off))
      COREPORT_DIPSET(0x0100, DEF_STR(On))
  PORT_START /* 2 */
    COREPORT_DIPNAME( 0xffff, 0x0004, "10 cents x")
      COREPORT_DIPSET(0x0001, "0" )
      COREPORT_DIPSET(0x0002, "1" )
      COREPORT_DIPSET(0x0004, "2" )
      COREPORT_DIPSET(0x0008, "3" )
      COREPORT_DIPSET(0x0010, "4" )
      COREPORT_DIPSET(0x0020, "5" )
      COREPORT_DIPSET(0x0040, "6" )
      COREPORT_DIPSET(0x0080, "7" )
      COREPORT_DIPSET(0x0100, "8" )
      COREPORT_DIPSET(0x0200, "9" )
  PORT_START /* 3 */
    COREPORT_DIPNAME( 0xffff, 0x0020, " 1 cent  x")
      COREPORT_DIPSET(0x0001, "0" )
      COREPORT_DIPSET(0x0002, "1" )
      COREPORT_DIPSET(0x0004, "2" )
      COREPORT_DIPSET(0x0008, "3" )
      COREPORT_DIPSET(0x0010, "4" )
      COREPORT_DIPSET(0x0020, "5" )
      COREPORT_DIPSET(0x0040, "6" )
      COREPORT_DIPSET(0x0080, "7" )
      COREPORT_DIPSET(0x0100, "8" )
      COREPORT_DIPSET(0x0200, "9" )
INPUT_PORTS_END

static void init_pentacps(void) {
  core_gameData = &pentacuptGameData;
}

// The Rev S game is more or less a copy of the T model.
// Only difference we could spot:
// When you beat the top score you are awarded two replays, one when you beat the second-highest score.

// The ROM labels just say "[1-4] REV. S" so I named the ROMs similar to the existing set but with an S each.

ROM_START(pentacps)
  NORMALREGION(0x10000, REGION_CPU1)
  ROM_LOAD("micros_1.bin", 0x0000, 0x0800, CRC(c563c419) SHA1(b4e6711125c8222f4b299e23ee12edfe1c92b52f))
  ROM_LOAD("micros_2.bin", 0x0800, 0x0800, CRC(46ffd9bf) SHA1(4feae6e8fe6929481d89b00d743fca02e40fb7b8))
  ROM_LOAD("microt_3.bin", 0x1000, 0x0800, CRC(cefb0966) SHA1(836491745417fc0d5f88c01a9c69a5c322d194be)) // same as for rev. T
  ROM_LOAD("micros_4.bin", 0x1800, 0x0800, CRC(c7fcb6d8) SHA1(2f6f7aa5705e938a9fedfa4e357e720a1f743a26))
ROM_END
CORE_CLONEDEFNV(pentacps,pentacp2,"Pentacup (rev. S)",1980,"Micropin",pentacp2,0)
