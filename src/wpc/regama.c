// license:BSD-3-Clause

#include "driver.h"
#include "core.h"
#include "cpu/i8085/i8085.h"
#include "machine/i8155.h"
#include "snd_cmd.h"

static struct {
  int swCol;
  int bitCnt;
  int vblankCnt;

  UINT8 lastSw7;
  UINT8 lastC;
  UINT32 latch;
} locals;

static INTERRUPT_GEN(vblank) {
  locals.vblankCnt = (locals.vblankCnt + 1) % 4;
  if (!locals.vblankCnt) {
    coreGlobals.lampMatrix[4] = coreGlobals.lampMatrix[4] & 0xef;
  }
  // TODO: wired flippers only sampled once per frame: also call core_updateWiredFlippers(core_getSol(5)) from a ~1 ms periodic interrupt, if any (see core.h)
  core_updateSw(core_getSol(5));
}

static WRITE_HANDLER(riot_porta_w) {
  locals.bitCnt = 0;
  locals.swCol = core_LowestBitColToNum(0x3f & ~data); // 0xc0 at power-up
  if (!(data & 0x0f)) {
    coreGlobals.lampMatrix[4] = (coreGlobals.lampMatrix[4] & 0x7f) | (data & 0x80);
  }
  if (data == 0x0a) coreGlobals.diagnosticLed = 2; // indicates fault, CPU is looped until reset or NMI
  logerror("%04x: A %02x %d\n", activecpu_get_pc(), data, locals.swCol);
}

static WRITE_HANDLER(riot_portb_w) {
  coreGlobals.solenoids = core_revbyte(data ^ 0xc8);
  logerror("%04x: B %02x\n", activecpu_get_pc(), data);
}

static int colForBit(UINT8 data) {
  if (~data & 0x02) return 1;
  if (~data & 0x04) return 2;
  if (~data & 0x08) return 3;
  return 0;
}

static WRITE_HANDLER(riot_portc_w) {
  int col = colForBit(data);
  if (col) {
    if (data & 1)
      locals.latch &= ~(1 << locals.bitCnt);
    else
      locals.latch |= 1 << locals.bitCnt;
    locals.bitCnt++;
    switch (col) {
      case 1:
      case 2:
        if (locals.bitCnt > 15) {
          int strobe = (locals.latch & 0x1000) ? 1 : 0; // this is probably how additional displays are accessed, needs other games to confirm
          coreGlobals.segments[strobe + 16 - 8 * col].w = core_bcd2seg7[core_revnyb(0x0f & locals.latch)];
          coreGlobals.segments[strobe + 18 - 8 * col].w = core_bcd2seg7[core_revnyb(0x0f & locals.latch >> 4)];
          coreGlobals.segments[strobe + 20 - 8 * col].w = core_bcd2seg7[core_revnyb(0x0f & locals.latch >> 8)];
          coreGlobals.segments[strobe + 22 - 8 * col].w = core_bcd2seg7[core_revnyb(0x0f & locals.latch >> 12)];
        }
        break;
      case 3:
        if (locals.bitCnt > 31) {
          coreGlobals.lampMatrix[0] = core_revbyte(locals.latch);
          coreGlobals.lampMatrix[1] = core_revbyte(locals.latch >> 8);
          coreGlobals.lampMatrix[2] = core_revbyte(locals.latch >> 16);
          coreGlobals.lampMatrix[3] = core_revbyte(locals.latch >> 24);
        }
    }
  }
  cpu_set_irq_line(0, I8085_RST75_LINE, ~locals.lastC & data & 0x20 ? ASSERT_LINE : CLEAR_LINE);
  locals.lastC = data;
  if (~data & 0x10) {
    locals.vblankCnt = 0;
    coreGlobals.lampMatrix[4] = (coreGlobals.lampMatrix[4] & 0xef) | 0x10;
  }
  // HACK to make tilt sound stop again
  if (data == 0x0b && memory_region(REGION_CPU1)[0x8014] & 1) {
    AY8910_reset(0);
  }
  logerror("%04x: C %02x %d %d\n", activecpu_get_pc(), data, col, data & 1);
}

//static WRITE_HANDLER(riot_timer_w) { logerror("8155 Timer out: %x\n", data); }

static i8155_interface i8155_intf = {
  1,
  {0}, {0}, {0},
  {riot_porta_w}, {riot_portb_w}, {riot_portc_w},
  {0} // {riot_timer_w}
};

static void sod_cb(int state) {
  coreGlobals.diagnosticLed = state;
}

static void install_sod_cb(int dummy) {
  i8085_set_SID(1); // SID line is fed by battery voltage (hi means NVRAM is good)
  i8085_set_SOD_callback(sod_cb);
}

/* No sound board and no sound command: the 8085 writes the AY-8910 itself. The game starts a sound
   script by calling a routine with its number in C, which stores it in RAM for the interrupt and marks
   it to be played ("CALL stop; LD A,C; LD (num),A; LD A,FF; LD (playing),A; RET"); the interrupt plays
   the script from a table indexed by that number. Two more sounds are a falling and a rising tone of
   their own, started by loading their counter ("LD HL,start; LD (counter),HL", then the tone registers
   written from HL), which the interrupt then counts down or up. The script number stored by the first
   routine is the sound command, the two tones are logged as 0xF0 and 0xF1 (in program order).
   The routines are found in the program by their shape. */
#define REGAMA_MAX_TONES 2
static struct {
  int numPc, numAddr;                                       // the store of the script number
  int numTones, tonePc[REGAMA_MAX_TONES], toneAddr[REGAMA_MAX_TONES]; // the stores of the tone counters
  int lo, hi;
} regamacmd;

static WRITE_HANDLER(regama_cmd_w) {
  // the 8085 core keeps no previous PC: STA and SHLD write with the PC past their 3 bytes
  const int addr = regamacmd.lo + offset, pc = activecpu_get_pc() - 3;
  int i;
  memory_region(REGION_CPU1)[addr] = data;
  if (pc == regamacmd.numPc && addr == regamacmd.numAddr)
    snd_cmd_log(0, data);
  for (i = 0; i < regamacmd.numTones; i++)
    if (pc == regamacmd.tonePc[i] && addr == regamacmd.toneAddr[i] + 1) // the high byte, written last
      snd_cmd_log(0, 0xf0 + i);
}

static void regama_findSounds(void) {
  const UINT8 *rom = memory_region(REGION_CPU1);
  int a, i;
  memset(&regamacmd, 0, sizeof(regamacmd));
  for (a = 0; a < 0x8000 - 16; a++) {
    const UINT8 *c = rom + a;
    // CALL; LD A,C; STA num; MVI A,FF; STA playing; RET
    if (c[0] == 0xcd && c[3] == 0x79 && c[4] == 0x32 && c[6] == 0x80 && c[7] == 0x3e && c[8] == 0xff && c[9] == 0x32 &&
        c[11] == 0x80 && c[12] == 0xc9) {
      if (regamacmd.numPc) { // not a single one, don't guess
        memset(&regamacmd, 0, sizeof(regamacmd));
        return;
      }
      regamacmd.numPc = a + 4;
      regamacmd.numAddr = c[5] | (c[6] << 8);
    }
    // LXI H,start; SHLD counter; then (directly or through a JMP) MOV B,H; MOV H,L; MVI L,0; SHLD AY
    else if (c[0] == 0x21 && c[3] == 0x22 && c[5] == 0x80 && regamacmd.numTones < REGAMA_MAX_TONES) {
      const UINT8 *t = c + 6;
      if (t[0] == 0xc3)
        t = rom + (t[1] | (t[2] << 8));
      if (t < rom + 0x8000 - 7 && t[0] == 0x44 && t[1] == 0x65 && t[2] == 0x2e && t[3] == 0x00 && t[4] == 0x22 &&
          t[5] == 0x01 && t[6] == 0x90) {
        regamacmd.tonePc[regamacmd.numTones] = a + 3;
        regamacmd.toneAddr[regamacmd.numTones++] = c[4] | (c[5] << 8);
      }
    }
  }
  if (!regamacmd.numPc)
    return;
  regamacmd.lo = regamacmd.hi = regamacmd.numAddr;
  for (i = 0; i < regamacmd.numTones; i++) {
    if (regamacmd.toneAddr[i] < regamacmd.lo) regamacmd.lo = regamacmd.toneAddr[i];
    if (regamacmd.toneAddr[i] + 1 > regamacmd.hi) regamacmd.hi = regamacmd.toneAddr[i] + 1;
  }
  install_mem_write_handler(0, regamacmd.lo, regamacmd.hi, regama_cmd_w);
}

static MACHINE_INIT(regama) {
  memset(&locals, 0, sizeof(locals));
  i8155_init(&i8155_intf);
  regama_findSounds();
}

static MACHINE_RESET(regama) {
  i8155_reset(0);
  AY8910_reset(0);
  timer_set(TIME_IN_USEC(1), 0, install_sod_cb); // needs to be installed after reset is through because setting CPU context overrides it!
}

static SWITCH_UPDATE(regama) {
  if (inports) {
    CORE_SETKEYSW(inports[CORE_COREINPORT] >> 8, 0x80, 1);
    CORE_SETKEYSW(inports[CORE_COREINPORT],      0x1c, 6);
    CORE_SETKEYSW(inports[CORE_COREINPORT] >> 8, 0x07, 7);
  }
  i8085_set_SID(coreGlobals.swMatrix[7] & 1 ? 0 : 1); // clear and verify RAM on reset when SID line is low
  // HACK to make coin switches work. No idea what feeds these values but I don't think it's done by manipulating the RAM directly!
  if (~locals.lastSw7 & coreGlobals.swMatrix[7] & 2) {
    memory_region(REGION_CPU1)[0x803f] = 1;
    memory_region(REGION_CPU1)[0x803d] |= 2;
  } else if (~locals.lastSw7 & coreGlobals.swMatrix[7] & 4) {
    memory_region(REGION_CPU1)[0x803f] = 2;
  } else if (~locals.lastSw7 & coreGlobals.swMatrix[7] & 8) {
    memory_region(REGION_CPU1)[0x803f] = 3;
  } else if (~locals.lastSw7 & coreGlobals.swMatrix[7] & 0x10) {
    memory_region(REGION_CPU1)[0x803f] = 4;
    memory_region(REGION_CPU1)[0x803d] |= 2;
  }
  cpu_set_irq_line(0, I8085_INTR_LINE, coreGlobals.swMatrix[7] & 0x40 ? ASSERT_LINE : CLEAR_LINE); // INTR stalls the machine
  cpu_set_nmi_line(0, coreGlobals.swMatrix[7] & 0x80 ? ASSERT_LINE : CLEAR_LINE); // NMI resets the machine
  locals.lastSw7 = coreGlobals.swMatrix[7];
}

static MEMORY_READ_START(readmem)
  { 0x0000, 0x7fff, MRA_ROM },
  { 0x8000, 0x80ff, MRA_RAM },
  { 0x8800, 0x88ff, MRA_RAM },
  { 0x8900, 0x8907, i8155_0_r },
  { 0x9000, 0x9000, AY8910_read_port_0_r },
MEMORY_END

static MEMORY_WRITE_START(writemem)
  { 0x0000, 0x7fff, MWA_NOP },
  { 0x8000, 0x80ff, MWA_RAM, &generic_nvram, &generic_nvram_size },
  { 0x8800, 0x88ff, MWA_RAM },
  { 0x8900, 0x8907, i8155_0_w },
  { 0x9001, 0x9001, AY8910_control_port_0_w },
  { 0x9002, 0x9002, AY8910_write_port_0_w },
MEMORY_END

static READ_HANDLER(ay8910_porta_r) {
  return core_getDip(0);
}

static READ_HANDLER(ay8910_portb_r) {
  return ~coreGlobals.swMatrix[1 + locals.swCol];
}

static struct AY8910interface ay8910Int = {
  1,
  6144000/2,
  { 30 },
  { ay8910_porta_r },
  { ay8910_portb_r },
};

MACHINE_DRIVER_START(regama)
  MDRV_IMPORT_FROM(PinMAME)
  MDRV_CORE_INIT_RESET_STOP(regama,regama,NULL)
  MDRV_CPU_ADD_TAG("mcpu", 8085A, 6144000./2.)
  MDRV_CPU_MEMORY(readmem, writemem)
  MDRV_CPU_VBLANK_INT(vblank, 1)
  MDRV_NVRAM_HANDLER(generic_0fill)
  MDRV_SWITCH_UPDATE(regama)
  MDRV_DIPS(8)
  MDRV_DIAGNOSTIC_LEDH(2)
  MDRV_SOUND_ADD(AY8910, ay8910Int)
MACHINE_DRIVER_END

INPUT_PORTS_START(trebol)
  CORE_PORTS
  SIM_PORTS(1)
  PORT_START /* 0 */
    COREPORT_BIT(     0x0200, "Coin #1",     KEYCODE_3)
    COREPORT_BIT(     0x0400, "Coin #2",     KEYCODE_5)
    COREPORT_BIT(     0x0004, "Start",       KEYCODE_1)
    COREPORT_BIT(     0x8000, "Tilt",        KEYCODE_DEL)
    COREPORT_BITTOG(  0x0008, "Coin Door",   KEYCODE_END)
    COREPORT_BIT(     0x0010, "Bookkeeping", KEYCODE_7)
    COREPORT_BIT(     0x0100, "Clear NVRAM", KEYCODE_0)
  PORT_START /* 1 */
    COREPORT_DIPNAME( 0x0001, 0x0000, "Credits for coin #1")
      COREPORT_DIPSET(0x0000, "1" )
      COREPORT_DIPSET(0x0001, "2" )
    COREPORT_DIPNAME( 0x0006, 0x0000, "Credits for coin #2")
      COREPORT_DIPSET(0x0000, "4" )
      COREPORT_DIPSET(0x0002, "5" )
      COREPORT_DIPSET(0x0004, "6" )
      COREPORT_DIPSET(0x0006, "7" )
    COREPORT_DIPNAME( 0x0018, 0x0000, "Balls per game")
      COREPORT_DIPSET(0x0000, "3" )
      COREPORT_DIPSET(0x0008, "4" )
      COREPORT_DIPSET(0x0010, "5" )
      COREPORT_DIPSET(0x0018, "5" )
    COREPORT_DIPNAME( 0x0060, 0x0000, "Replay scores")
      COREPORT_DIPSET(0x0000, "600K / 1.2M" )
      COREPORT_DIPSET(0x0020, "700K / 1.4M" )
      COREPORT_DIPSET(0x0040, "800K / 1.6M" )
      COREPORT_DIPSET(0x0060, "900K / 1.8M" )
    COREPORT_DIPNAME( 0x0080, 0x0080, "Repetitive Special")
      COREPORT_DIPSET(0x0080, DEF_STR(Off) )
      COREPORT_DIPSET(0x0000, DEF_STR(On) )
INPUT_PORTS_END

static core_tLCDLayout disp[] = {
  {3, 0, 0, 6,CORE_SEG7},
  {0,16, 8, 1,CORE_SEG7}, {0,20,10, 2,CORE_SEG7},
  {0}
};
static core_tGameData trebolGameData = {0,disp,{FLIP_SW(FLIP_L)}};
static void init_trebol(void) {
  core_gameData = &trebolGameData;
}

ROM_START(trebol)
  NORMALREGION(0x10000, REGION_CPU1)
    ROM_LOAD("m69.bin", 0x0000, 0x2000, CRC(8fb8cd39) SHA1(4ed505d06b489ce83316fdaa39f7ce128011fb4b))
ROM_END
CORE_GAMEDEFNV(trebol, "Trebol", 1985, "Regama (Spain)", regama, 0)
