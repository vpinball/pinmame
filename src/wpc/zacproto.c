// license:BSD-3-Clause

/* Zaccaria Prototype Solid State machines */
/* CPU: National Semiconductor SC/MP ISP-8A 500D */

/* Sound emulation: 2MHz clock, divided by latch U36 (128..255, U44/U45),
   clocks an 8 bit down counter (U46/U47), one of whose bits (selected by U37, which also mutes) drives the speaker */

#include <math.h>
#include "driver.h"
#include "cpu/scamp/scamp.h"
#include "core.h"
#include "sim.h"
#include "snd_cmd.h"

#define ZACPROTO_SND_CLOCK 2000000. /* 4MHz XTAL / 2 */
#define ZACPROTO_SND_RATE (4*48000) /* the mixer then resamples it (band-limited) to the output rate */
#define ZACPROTO_DC_CUTOFF_HZ 1.6   /* output coupling capacitor, as in the discrete output node (disc_out.c) */

static struct {
  core_tSeg segments;
  UINT32 solenoids;
  int vblankCount;
  int dispCount;
} locals;

static struct {
  int stream;
  UINT8 u36;    /* preset divider for U44/U45 */
  UINT8 u37;    /* bits 0-2: counter bit select (U48), bit 3: sound on */
  UINT8 u44u45; /* divider counter */
  UINT8 u46u47; /* frequency counter */
  int level;    /* speaker level 0/1, updated on each divider reload (as MAME) */
  double clk, clkStep; /* fractional 2MHz clocks per output sample */
  double dcInteg, dcPrev, dcCoeff;
} snd;

static INTERRUPT_GEN(vblank) {
  locals.vblankCount++;

  /*-------------------------------
  /  copy local data to interface
  /--------------------------------*/
  memcpy((void*)coreGlobals.lampMatrix, (void*)coreGlobals.tmpLampMatrix, sizeof(coreGlobals.tmpLampMatrix));
  memcpy(coreGlobals.segments, locals.segments, sizeof(coreGlobals.segments));
  if (++locals.dispCount > 15) {
    locals.dispCount = 0;
    memset(locals.segments, 0, sizeof(locals.segments));
  }
  if (locals.solenoids & 0xffff) {
    coreGlobals.solenoids = locals.solenoids;
    locals.vblankCount = 1;
  }
  if ((locals.vblankCount % 4) == 0)
    coreGlobals.solenoids = locals.solenoids;

  // TODO: wired flippers only sampled once per frame: also call core_updateWiredFlippers(core_getSol(17)) from a ~1 ms periodic interrupt, if any (see core.h)
  core_updateSw(core_getSol(17));
}

/* There is no sound command: the program sets the two sound latches itself, from a small sequencer
   that steps through a script of notes. The sequencer keeps the script pointer in RAM and swaps it
   with one of its pointer registers when it starts (Strike and Ski Jump: "LD ptr+1; ANDI #$1F;
   XPAH P2; ST ptr+1; LD ptr; XPAL P2; ST ptr", so the high byte is the one to read first, Space City: "LD 0(P2); XPAL P3; ST 0(P2); LD 1(P2);
   XPAH P3; ST 1(P2)" for each of its two channels) and back when it is done, so the pointer it
   leaves is the one it will take next time. The game starts a sound by storing the address of a
   script there, so a pointer that the sequencer did not leave itself is the start of a sound: its
   address is the sound command. The sequencer is found in the program by its code. The SC/MP core
   has no previous PC: its PC is on the last byte of the instruction that accesses the memory. */
#define ZAC_MAX_PTRS 4
static struct {
  int readPc, readHi, loStorePc, hiStorePc; // the sequencer's first read of the pointer (its low or high byte), its stores
  int num, addr[ZAC_MAX_PTRS], last[ZAC_MAX_PTRS];
} zaccmd;

static int *zac_last(int addr) {
  int i;
  for (i = 0; i < zaccmd.num; i++)
    if (zaccmd.addr[i] == addr)
      return &zaccmd.last[i];
  if (zaccmd.num == ZAC_MAX_PTRS)
    return NULL;
  zaccmd.addr[zaccmd.num] = addr;
  zaccmd.last[zaccmd.num] = -1;
  return &zaccmd.last[zaccmd.num++];
}

static READ_HANDLER(zac_ram_r) {
  const UINT8 *ram = memory_region(REGION_CPU1) + 0x0d00;
  if (activecpu_get_pc() == zaccmd.readPc && (zaccmd.readHi ? offset > 0 : offset < 0xff)) {
    const int lo = zaccmd.readHi ? offset - 1 : offset;
    const int ptr = (ram[lo + 1] << 8) | ram[lo];
    int *last = zac_last(0x0d00 + lo);
    if (last && *last != ptr) {
      snd_cmd_log(0, ptr);
      *last = ptr;
    }
  }
  return ram[offset];
}

static WRITE_HANDLER(zac_ram_w) {
  UINT8 *ram = memory_region(REGION_CPU1) + 0x0d00;
  const int pc = activecpu_get_pc();
  int *last;
  ram[offset] = data;
  if (pc == zaccmd.loStorePc && offset < 0xff && (last = zac_last(0x0d00 + offset)))
    *last = (ram[offset + 1] << 8) | data;
  else if (pc == zaccmd.hiStorePc && offset > 0 && (last = zac_last(0x0d00 + offset - 1)))
    *last = (data << 8) | ram[offset - 1];
}

static int zac_find(const UINT8 *rom, const UINT8 *pat, int len, int from, int to) {
  int a, i;
  for (a = from; a < to - len; a++) {
    for (i = 0; i < len && (pat[i] == 0xff || rom[a + i] == pat[i]); i++);
    if (i == len)
      return a;
  }
  return -1;
}

static void zac_findSequencer(void) {
  /* 0xff = any byte */
  static const UINT8 entry1[] = { 0xc1,0xff,0x9f,0x00,0xc1,0xff,0xc9,0xff,0xc1,0xff,0xd4,0x1f,0x36,0xc9,0xff,0xc1,0xff,0x32,0xc9,0xff };
  static const UINT8 swap2[] = { 0xc2,0x00,0x33,0xca,0x00,0xc2,0x01,0x37,0xca,0x01 };
  const UINT8 *rom = memory_region(REGION_CPU1);
  int a, b;
  memset(&zaccmd, 0, sizeof(zaccmd));
  a = zac_find(rom, entry1, sizeof(entry1), 0, 0x0c00);
  if (a >= 0 && rom[a+9] == rom[a+14] && rom[a+16] == rom[a+19] && rom[a+16] + 1 == rom[a+9]) {
    /* and on exit: LD ptr+1; XPAH P2; ST ptr+1; LD ptr; XPAL P2; ST ptr */
    for (b = a + sizeof(entry1); b < a + 0x80; b++)
      if (rom[b] == 0xc1 && rom[b+1] == rom[a+9] && rom[b+2] == 0x36 && rom[b+3] == 0xc9 && rom[b+4] == rom[a+9] &&
          rom[b+5] == 0xc1 && rom[b+6] == rom[a+16] && rom[b+7] == 0x32 && rom[b+8] == 0xc9 && rom[b+9] == rom[a+16])
        break;
    if (b == a + 0x80)
      return;
    zaccmd.readPc = a + 9;
    zaccmd.readHi = 1;
    zaccmd.hiStorePc = b + 4;
    zaccmd.loStorePc = b + 9;
  } else {
    a = zac_find(rom, swap2, sizeof(swap2), 0, 0x1800);
    b = a < 0 ? -1 : zac_find(rom, swap2, sizeof(swap2), a + 1, a + 0x80);
    if (b < 0)
      return;
    zaccmd.readPc = a + 1;
    zaccmd.loStorePc = b + 4;
    zaccmd.hiStorePc = b + 9;
  }
  install_mem_read_handler(0, 0x0d00, 0x0dff, zac_ram_r);
  install_mem_write_handler(0, 0x0d00, 0x0dff, zac_ram_w);
}

static MACHINE_INIT(zacProto) {
  memset(&locals, 0, sizeof(locals));
  zac_findSequencer();
}

static MACHINE_STOP(zacProto) {
}

static SWITCH_UPDATE(zacProto) {
  if (inports) {
    CORE_SETKEYSW(inports[CORE_COREINPORT],     0x03,0);
    CORE_SETKEYSW(inports[CORE_COREINPORT] >> 8,0x0f,1);
  }
}

static READ_HANDLER(sw_r) {
  SCAMP_set_sense_a(coreGlobals.swMatrix[0] & 0x01);
  SCAMP_set_sense_b(coreGlobals.swMatrix[0] & 0x02);
  return coreGlobals.swMatrix[offset+1];
}

static READ_HANDLER(dip_r) {
  return core_getDip(offset);
}

static const int bcd2seg7f[16] = {
/* 0    1    2    3    4    5    6    7    8    9  */
  0x3f,0x06,0x5b,0x4f,0x66,0x6d,0x7d,0x07,0x7f,0x6f,
/* A    B    C    D    E    F */
  0x77,0x7c,0x39,0x5e,0x79,0x71
};

static WRITE_HANDLER(disp_w) {
  locals.dispCount = 0;
  locals.segments[9-offset*2].w = bcd2seg7f[data & 0x0f];
  locals.segments[8-offset*2].w = bcd2seg7f[data >> 4];
  // fake single 0 digit
  locals.segments[10].w = locals.segments[9].w ? bcd2seg7f[0] : 0;
  // turn on periods
  if (locals.segments[4].w) locals.segments[4].w |= 0x80;
  if (locals.segments[7].w) locals.segments[7].w |= 0x80;
}

static WRITE_HANDLER(sol_w) {
  if (!offset)
    locals.solenoids = (locals.solenoids & 0xffffff00) | data;
  else
    locals.solenoids = (locals.solenoids & 0xffff00ff) | (data << 8);
}

static WRITE_HANDLER(sound_w) {
  stream_update(snd.stream, 0);
  data &= 0x3f;
  if (offset) {
    data ^= 0x0e;
    /* the schematic labels bit 1 as enable, but the pin numbers show bit 4 (as MAME) */
    snd.u37 = (data >> 1) & 0x0f;
    snd.u36 = (snd.u36 & 0x3f) | ((data & 0x01) << 6) | 0x80;
  } else
    snd.u36 = (snd.u36 & 0x40) | data | 0x80;
}

static void zacProto_snd_update(int param, INT16 *buffer, int length) {
  float * const out = (float *)buffer; /* float stream */
  int i;
  for (i = 0; i < length; i++) {
    int n, k, high = 0;
    double x;
    snd.clk += snd.clkStep;
    n = (int)snd.clk;
    snd.clk -= n;
    for (k = 0; k < n; k++) {
      if (--snd.u44u45 == 0) {
        snd.u44u45 = snd.u36;
        snd.u46u47--;
        snd.level = (snd.u37 & 0x08) && ((snd.u46u47 >> (snd.u37 & 0x07)) & 1); /* muted and low are both 0 */
      }
      high += snd.level;
    }
    x = n ? (double)high / n : snd.level; /* averaged over the sample (otherwise aliasing) */
    snd.dcInteg = snd.dcInteg * snd.dcCoeff + (x - snd.dcPrev);
    snd.dcPrev = x;
    out[i] = (float)snd.dcInteg;
  }
}

static void zacProto_sh_reset(void) {
  snd.u36 = 0x80; snd.u37 = snd.u44u45 = snd.u46u47 = 0; snd.level = 0;
  snd.clk = snd.dcInteg = snd.dcPrev = 0.;
}

static int zacProto_sh_start(const struct MachineSound *msound) {
  const double w = (2.*M_PI*ZACPROTO_DC_CUTOFF_HZ) / ZACPROTO_SND_RATE;
  zacProto_sh_reset();
  snd.clkStep = ZACPROTO_SND_CLOCK / ZACPROTO_SND_RATE;
  snd.dcCoeff = (1. - sin(w)) / cos(w);
  snd.stream = stream_init_float("Zaccaria Prototype", 50, ZACPROTO_SND_RATE, 0, zacProto_snd_update, 1); /* 0/1 at 50, as MAME's speaker at 0.5 */
  return snd.stream < 0;
}

static struct CustomSound_interface zacProto_custInt = {zacProto_sh_start, NULL, NULL, zacProto_sh_reset};

static WRITE_HANDLER(lamp_w) {
  coreGlobals.tmpLampMatrix[offset] = data;
  if (!offset)
    locals.solenoids = (locals.solenoids & 0xfffeffff) | ((data & 0x01) << 16);
  if (offset > 7) logerror("lamp write to col. %d: %02x\n", offset, data);
}

static MEMORY_READ_START(readmem)
  { 0x0000, 0x0bff, MRA_ROM },
  { 0x0d00, 0x0dff, MRA_RAM },
  { 0x0e00, 0x0e04, sw_r },
  { 0x0e05, 0x0e07, dip_r },
  { 0x13ff, 0x17ff, MRA_ROM },
MEMORY_END

static MEMORY_WRITE_START(writemem)
  { 0x0d00, 0x0dff, MWA_RAM, &generic_nvram, &generic_nvram_size },
  { 0x0e00, 0x0e01, sol_w },
  { 0x0e02, 0x0e06, disp_w },
  { 0x0e07, 0x0e08, sound_w },
  { 0x0e09, 0x0e16, lamp_w },
MEMORY_END

static core_tLCDLayout disp[] = {
  {0, 0, 4, 1,CORE_SEG8D},{0, 2, 5, 2,CORE_SEG7},{0, 6, 7, 1,CORE_SEG8D},{0, 8, 8, 3,CORE_SEG7},
  {3, 2, 0, 2,CORE_SEG7S},
  {3,13, 2, 2,CORE_SEG7S},
  {0}
};
static core_tGameData strikeGameData = {GEN_ZAC1,disp};
static void init_strike(void) {
  core_gameData = &strikeGameData;
}

MACHINE_DRIVER_START(zacProto)
  MDRV_IMPORT_FROM(PinMAME)
  MDRV_CORE_INIT_RESET_STOP(zacProto,NULL,zacProto)
  MDRV_CPU_ADD_TAG("mcpu", SCAMP, 1000000)
  MDRV_SWITCH_UPDATE(zacProto)
  MDRV_CPU_MEMORY(readmem, writemem)
  MDRV_CPU_VBLANK_INT(vblank, 1)
  MDRV_NVRAM_HANDLER(generic_0fill)
  MDRV_DIPS(24)
  MDRV_SOUND_ADD(CUSTOM, zacProto_custInt)
MACHINE_DRIVER_END

INPUT_PORTS_START(strike) \
  CORE_PORTS \
  SIM_PORTS(1) \
  PORT_START /* 0 */ \
    COREPORT_BIT   (0x0400, "Start Button",  KEYCODE_1) \
    COREPORT_BIT   (0x0100, "Coin Slot #1",  KEYCODE_3) \
    COREPORT_BIT   (0x0200, "Coin Slot #2",  KEYCODE_5) \
    COREPORT_BITTOG(0x0002, "Coin Door",     KEYCODE_END) \
    COREPORT_BIT   (0x0800, "Tilt/Advance",  KEYCODE_INSERT) \
    COREPORT_BITTOG(0x0001, "Sense Input A", KEYCODE_PGDN) \
  PORT_START /* 1 */ \
    COREPORT_DIPNAME( 0x000f, 0x0002, "Coin slot #1 plays") \
      COREPORT_DIPSET(0x0000, "0" ) \
      COREPORT_DIPSET(0x0001, "1/2" ) \
      COREPORT_DIPSET(0x0002, "1" ) \
      COREPORT_DIPSET(0x0003, "1 1/2" ) \
      COREPORT_DIPSET(0x0004, "2" ) \
      COREPORT_DIPSET(0x0005, "2 1/2" ) \
      COREPORT_DIPSET(0x0006, "3" ) \
      COREPORT_DIPSET(0x0007, "3 1/2" ) \
      COREPORT_DIPSET(0x0008, "4" ) \
      COREPORT_DIPSET(0x0009, "4 1/2" ) \
      COREPORT_DIPSET(0x000a, "5" ) \
      COREPORT_DIPSET(0x000b, "5 1/2" ) \
      COREPORT_DIPSET(0x000c, "6" ) \
      COREPORT_DIPSET(0x000d, "6 1/2" ) \
      COREPORT_DIPSET(0x000e, "7" ) \
      COREPORT_DIPSET(0x000f, "7 1/2" ) \
    COREPORT_DIPNAME( 0x00f0, 0x0040, "Coin slot #2 plays") \
      COREPORT_DIPSET(0x0000, "0" ) \
      COREPORT_DIPSET(0x0010, "1/2" ) \
      COREPORT_DIPSET(0x0020, "1" ) \
      COREPORT_DIPSET(0x0030, "1 1/2" ) \
      COREPORT_DIPSET(0x0040, "2" ) \
      COREPORT_DIPSET(0x0050, "2 1/2" ) \
      COREPORT_DIPSET(0x0060, "3" ) \
      COREPORT_DIPSET(0x0070, "3 1/2" ) \
      COREPORT_DIPSET(0x0080, "4" ) \
      COREPORT_DIPSET(0x0090, "4 1/2" ) \
      COREPORT_DIPSET(0x00a0, "5" ) \
      COREPORT_DIPSET(0x00b0, "5 1/2" ) \
      COREPORT_DIPSET(0x00c0, "6" ) \
      COREPORT_DIPSET(0x00d0, "6 1/2" ) \
      COREPORT_DIPSET(0x00e0, "7" ) \
      COREPORT_DIPSET(0x00f0, "7 1/2" ) \
    COREPORT_DIPNAME( 0x0300, 0x0200, "Replays for beating HSTD") \
      COREPORT_DIPSET(0x0000, "0" ) \
      COREPORT_DIPSET(0x0100, "1" ) \
      COREPORT_DIPSET(0x0200, "2" ) \
      COREPORT_DIPSET(0x0300, "3" ) \
    COREPORT_DIPNAME( 0x0400, 0x0000, "HSTD/Match award") \
      COREPORT_DIPSET(0x0000, "Replay" ) \
      COREPORT_DIPSET(0x0400, "Super Bonus" ) \
    COREPORT_DIPNAME( 0x0800, 0x0800, "Match feature") \
      COREPORT_DIPSET(0x0000, " off" ) \
      COREPORT_DIPSET(0x0800, " on" ) \
    COREPORT_DIPNAME( 0x3000, 0x2000, "HSTD/Random award") \
      COREPORT_DIPSET(0x0000, "500,000 Pts" ) \
      COREPORT_DIPSET(0x1000, "Extra Ball" ) \
      COREPORT_DIPSET(0x2000, "Replay" ) \
      COREPORT_DIPSET(0x3000, "Super Bonus" ) \
    COREPORT_DIPNAME( 0xc000, 0x8000, "Special award") \
      COREPORT_DIPSET(0x0000, "500,000 Pts" ) \
      COREPORT_DIPSET(0x4000, "Extra Ball" ) \
      COREPORT_DIPSET(0x8000, "Replay" ) \
      COREPORT_DIPSET(0xc000, "Super Bonus" ) \
  PORT_START /* 2 */ \
    COREPORT_DIPNAME( 0x0001, 0x0000, "Random feature") \
      COREPORT_DIPSET(0x0000, " on" ) \
      COREPORT_DIPSET(0x0001, " off" ) \
    COREPORT_DIPNAME( 0x0006, 0x0004, "Balls per game") \
      COREPORT_DIPSET(0x0000, "1" ) \
      COREPORT_DIPSET(0x0002, "3" ) \
      COREPORT_DIPSET(0x0004, "5" ) \
      COREPORT_DIPSET(0x0006, "7" ) \
    COREPORT_DIPNAME( 0x0018, 0x0018, "Strikes needed for Special") \
      COREPORT_DIPSET(0x0000, "1" ) \
      COREPORT_DIPSET(0x0008, "2" ) \
      COREPORT_DIPSET(0x0010, "3" ) \
      COREPORT_DIPSET(0x0018, "4" ) \
    COREPORT_DIPNAME( 0x0020, 0x0000, "Unlimited Specials") \
      COREPORT_DIPSET(0x0000, " off" ) \
      COREPORT_DIPSET(0x0020, " on" ) \
    COREPORT_DIPNAME( 0x0040, 0x0040, "Bonus Ball Award") \
      COREPORT_DIPSET(0x0000, "200,000 Pts" ) \
      COREPORT_DIPSET(0x0040, "Bonus Ball" ) \
    COREPORT_DIPNAME( 0x0080, 0x0000, "Unknown ") \
      COREPORT_DIPSET(0x0000, " off" ) \
      COREPORT_DIPSET(0x0080, " on" )
INPUT_PORTS_END

ROM_START(strike) \
  NORMALREGION(0x8000, REGION_CPU1) \
    ROM_LOAD("strike1.bin", 0x0000, 0x0400, CRC(650abc54) SHA1(6a4f83016a38338ba6a04271532f0880264e61a7)) \
    ROM_LOAD("strike2.bin", 0x0400, 0x0400, CRC(13c5a168) SHA1(2da3a5bc0c28a2aacd8c1396dac95cf35f8797cd)) \
    ROM_LOAD("strike3.bin", 0x0800, 0x0400, CRC(ebbbf315) SHA1(c87e961c8e5e99b0672cd632c5e104ea52088b5d)) \
    ROM_LOAD("strike4.bin", 0x1400, 0x0400, CRC(ca0eddd0) SHA1(52f9faf791c56b68b1806e685d0479ea67aba019))
ROM_END

CORE_GAMEDEFNV(strike, "Strike", 1978, "Zaccaria", zacProto, 0)

INPUT_PORTS_START(skijump) \
  CORE_PORTS \
  SIM_PORTS(1) \
  PORT_START /* 0 */ \
    COREPORT_BIT   (0x0400, "Start Button",  KEYCODE_1) \
    COREPORT_BIT   (0x0100, "Coin Slot #1",  KEYCODE_3) \
    COREPORT_BIT   (0x0200, "Coin Slot #2",  KEYCODE_5) \
    COREPORT_BITTOG(0x0002, "Coin Door",     KEYCODE_END) \
    COREPORT_BIT   (0x0800, "Tilt/Advance",  KEYCODE_INSERT) \
    COREPORT_BITTOG(0x0001, "Sense Input A", KEYCODE_PGDN) \
  PORT_START /* 1 */ \
    COREPORT_DIPNAME( 0x000f, 0x0002, "Coin slot #1 plays") \
      COREPORT_DIPSET(0x0000, "0" ) \
      COREPORT_DIPSET(0x0001, "1/2" ) \
      COREPORT_DIPSET(0x0002, "1" ) \
      COREPORT_DIPSET(0x0003, "1 1/2" ) \
      COREPORT_DIPSET(0x0004, "2" ) \
      COREPORT_DIPSET(0x0005, "2 1/2" ) \
      COREPORT_DIPSET(0x0006, "3" ) \
      COREPORT_DIPSET(0x0007, "3 1/2" ) \
      COREPORT_DIPSET(0x0008, "4" ) \
      COREPORT_DIPSET(0x0009, "4 1/2" ) \
      COREPORT_DIPSET(0x000a, "5" ) \
      COREPORT_DIPSET(0x000b, "5 1/2" ) \
      COREPORT_DIPSET(0x000c, "6" ) \
      COREPORT_DIPSET(0x000d, "6 1/2" ) \
      COREPORT_DIPSET(0x000e, "7" ) \
      COREPORT_DIPSET(0x000f, "7 1/2" ) \
    COREPORT_DIPNAME( 0x00f0, 0x0040, "Coin slot #2 plays") \
      COREPORT_DIPSET(0x0000, "0" ) \
      COREPORT_DIPSET(0x0010, "1/2" ) \
      COREPORT_DIPSET(0x0020, "1" ) \
      COREPORT_DIPSET(0x0030, "1 1/2" ) \
      COREPORT_DIPSET(0x0040, "2" ) \
      COREPORT_DIPSET(0x0050, "2 1/2" ) \
      COREPORT_DIPSET(0x0060, "3" ) \
      COREPORT_DIPSET(0x0070, "3 1/2" ) \
      COREPORT_DIPSET(0x0080, "4" ) \
      COREPORT_DIPSET(0x0090, "4 1/2" ) \
      COREPORT_DIPSET(0x00a0, "5" ) \
      COREPORT_DIPSET(0x00b0, "5 1/2" ) \
      COREPORT_DIPSET(0x00c0, "6" ) \
      COREPORT_DIPSET(0x00d0, "6 1/2" ) \
      COREPORT_DIPSET(0x00e0, "7" ) \
      COREPORT_DIPSET(0x00f0, "7 1/2" ) \
    COREPORT_DIPNAME( 0x0300, 0x0200, "Replays for beating HSTD") \
      COREPORT_DIPSET(0x0000, "0" ) \
      COREPORT_DIPSET(0x0100, "1" ) \
      COREPORT_DIPSET(0x0200, "2" ) \
      COREPORT_DIPSET(0x0300, "3" ) \
    COREPORT_DIPNAME( 0x0400, 0x0000, "HSTD/Match award") \
      COREPORT_DIPSET(0x0000, "Replay" ) \
      COREPORT_DIPSET(0x0400, "Super Bonus" ) \
    COREPORT_DIPNAME( 0x0800, 0x0800, "Match feature") \
      COREPORT_DIPSET(0x0000, " off" ) \
      COREPORT_DIPSET(0x0800, " on" ) \
    COREPORT_DIPNAME( 0x3000, 0x2000, "HSTD/Random award") \
      COREPORT_DIPSET(0x0000, "500,000 Pts" ) \
      COREPORT_DIPSET(0x1000, "Extra Ball" ) \
      COREPORT_DIPSET(0x2000, "Replay" ) \
      COREPORT_DIPSET(0x3000, "Super Bonus" ) \
    COREPORT_DIPNAME( 0xc000, 0x8000, "Special award") \
      COREPORT_DIPSET(0x0000, "500,000 Pts" ) \
      COREPORT_DIPSET(0x4000, "Extra Ball" ) \
      COREPORT_DIPSET(0x8000, "Replay" ) \
      COREPORT_DIPSET(0xc000, "Super Bonus" ) \
  PORT_START /* 2 */ \
    COREPORT_DIPNAME( 0x0001, 0x0000, "Random feature") \
      COREPORT_DIPSET(0x0000, " on" ) \
      COREPORT_DIPSET(0x0001, " off" ) \
    COREPORT_DIPNAME( 0x0006, 0x0004, "Balls per game") \
      COREPORT_DIPSET(0x0000, "1" ) \
      COREPORT_DIPSET(0x0002, "3" ) \
      COREPORT_DIPSET(0x0004, "5" ) \
      COREPORT_DIPSET(0x0006, "7" ) \
    COREPORT_DIPNAME( 0x0008, 0x0000, "S20") \
      COREPORT_DIPSET(0x0000, "0" ) \
      COREPORT_DIPSET(0x0008, "1" ) \
    COREPORT_DIPNAME( 0x0010, 0x0000, "S21") \
      COREPORT_DIPSET(0x0000, "0" ) \
      COREPORT_DIPSET(0x0010, "1" ) \
    COREPORT_DIPNAME( 0x0020, 0x0000, "S22") \
      COREPORT_DIPSET(0x0000, "0" ) \
      COREPORT_DIPSET(0x0020, "1" ) \
    COREPORT_DIPNAME( 0x0040, 0x0000, "S23") \
      COREPORT_DIPSET(0x0000, "0" ) \
      COREPORT_DIPSET(0x0040, "1" ) \
    COREPORT_DIPNAME( 0x0080, 0x0000, "S24") \
      COREPORT_DIPSET(0x0000, "0" ) \
      COREPORT_DIPSET(0x0080, "1" ) \
INPUT_PORTS_END

ROM_START(skijump) \
  NORMALREGION(0x8000, REGION_CPU1) \
    ROM_LOAD("skijump1.bin", 0x0000, 0x0400, CRC(c0c0e18c) SHA1(d28ec2541f6c2e86e5b5514c7f9e558df68be72a)) \
    ROM_LOAD("skijump2.bin", 0x0400, 0x0400, CRC(b08aafb5) SHA1(ff6df4efa20a4461d525209a487d04896eeef29e)) \
    ROM_LOAD("skijump3.bin", 0x0800, 0x0400, CRC(9a8731c0) SHA1(9f7aaa8c6df04b925c8beff8b426c59bc3696f50)) \
    ROM_LOAD("skijump4.bin", 0x1400, 0x0400, CRC(fa064b51) SHA1(d4d02ca661e4084805f00247f31c0701320ab62d))
ROM_END
#define init_skijump init_strike

CORE_GAMEDEFNV(skijump,"Ski Jump", 1978, "Zaccaria", zacProto, 0)

INPUT_PORTS_START(spacecty) \
  CORE_PORTS \
  SIM_PORTS(1) \
  PORT_START /* 0 */ \
    COREPORT_BIT   (0x0400, "Start Button",  KEYCODE_1) \
    COREPORT_BIT   (0x0100, "Coin Slot #1",  KEYCODE_3) \
    COREPORT_BIT   (0x0200, "Coin Slot #2",  KEYCODE_5) \
    COREPORT_BITTOG(0x0002, "Coin Door",     KEYCODE_END) \
    COREPORT_BIT   (0x0800, "Tilt/Advance",  KEYCODE_INSERT) \
    COREPORT_BITTOG(0x0001, "Sense Input A", KEYCODE_PGDN) \
  PORT_START /* 1 */ \
    COREPORT_DIPNAME( 0x000f, 0x0002, "Coin slot #1 plays") \
      COREPORT_DIPSET(0x0000, "0" ) \
      COREPORT_DIPSET(0x0001, "1/2" ) \
      COREPORT_DIPSET(0x0002, "1" ) \
      COREPORT_DIPSET(0x0003, "1 1/2" ) \
      COREPORT_DIPSET(0x0004, "2" ) \
      COREPORT_DIPSET(0x0005, "2 1/2" ) \
      COREPORT_DIPSET(0x0006, "3" ) \
      COREPORT_DIPSET(0x0007, "3 1/2" ) \
      COREPORT_DIPSET(0x0008, "4" ) \
      COREPORT_DIPSET(0x0009, "4 1/2" ) \
      COREPORT_DIPSET(0x000a, "5" ) \
      COREPORT_DIPSET(0x000b, "5 1/2" ) \
      COREPORT_DIPSET(0x000c, "6" ) \
      COREPORT_DIPSET(0x000d, "6 1/2" ) \
      COREPORT_DIPSET(0x000e, "7" ) \
      COREPORT_DIPSET(0x000f, "7 1/2" ) \
    COREPORT_DIPNAME( 0x00f0, 0x0040, "Coin slot #2 plays") \
      COREPORT_DIPSET(0x0000, "0" ) \
      COREPORT_DIPSET(0x0010, "1/2" ) \
      COREPORT_DIPSET(0x0020, "1" ) \
      COREPORT_DIPSET(0x0030, "1 1/2" ) \
      COREPORT_DIPSET(0x0040, "2" ) \
      COREPORT_DIPSET(0x0050, "2 1/2" ) \
      COREPORT_DIPSET(0x0060, "3" ) \
      COREPORT_DIPSET(0x0070, "3 1/2" ) \
      COREPORT_DIPSET(0x0080, "4" ) \
      COREPORT_DIPSET(0x0090, "4 1/2" ) \
      COREPORT_DIPSET(0x00a0, "5" ) \
      COREPORT_DIPSET(0x00b0, "5 1/2" ) \
      COREPORT_DIPSET(0x00c0, "6" ) \
      COREPORT_DIPSET(0x00d0, "6 1/2" ) \
      COREPORT_DIPSET(0x00e0, "7" ) \
      COREPORT_DIPSET(0x00f0, "7 1/2" ) \
    COREPORT_DIPNAME( 0x0300, 0x0200, "Special award") \
      COREPORT_DIPSET(0x0000, "500,000 Pts" ) \
      COREPORT_DIPSET(0x0100, "Extra Ball" ) \
      COREPORT_DIPSET(0x0200, "Replay" ) \
      COREPORT_DIPSET(0x0300, "Super Bonus" ) \
    COREPORT_DIPNAME( 0x0c00, 0x0800, "Score award") \
      COREPORT_DIPSET(0x0000, "500,000 Pts" ) \
      COREPORT_DIPSET(0x0400, "Extra Ball" ) \
      COREPORT_DIPSET(0x0800, "Replay" ) \
      COREPORT_DIPSET(0x0c00, "Super Bonus" ) \
    COREPORT_DIPNAME( 0x3000, 0x2000, "Type of Random number") \
      COREPORT_DIPSET(0x0000, " off" ) \
      COREPORT_DIPSET(0x1000, "Low" ) \
      COREPORT_DIPSET(0x2000, "Random" ) \
      COREPORT_DIPSET(0x3000, "High" ) \
    COREPORT_DIPNAME( 0x4000, 0x0000, "Random award") \
      COREPORT_DIPSET(0x0000, "Replay" ) \
      COREPORT_DIPSET(0x4000, "Super Bonus" ) \
    COREPORT_DIPNAME( 0x8000, 0x8000, "Extra ball award") \
      COREPORT_DIPSET(0x0000, "200,000 Pts" ) \
      COREPORT_DIPSET(0x8000, "Extra Ball" ) \
  PORT_START /* 2 */ \
    COREPORT_DIPNAME( 0x0001, 0x0000, "HSTD award") \
      COREPORT_DIPSET(0x0000, "Replay" ) \
      COREPORT_DIPSET(0x0001, "Super Bonus" ) \
    COREPORT_DIPNAME( 0x0002, 0x0002, "Match feature") \
      COREPORT_DIPSET(0x0000, " off" ) \
      COREPORT_DIPSET(0x0002, " on" ) \
    COREPORT_DIPNAME( 0x0004, 0x0000, "Match award") \
      COREPORT_DIPSET(0x0000, "Replay" ) \
      COREPORT_DIPSET(0x0004, "Super Bonus" ) \
    COREPORT_DIPNAME( 0x0018, 0x0008, "Balls per game") \
      COREPORT_DIPSET(0x0000, "1" ) \
      COREPORT_DIPSET(0x0008, "3" ) \
      COREPORT_DIPSET(0x0010, "5" ) \
      COREPORT_DIPSET(0x0018, "7" ) \
    COREPORT_DIPNAME( 0x0060, 0x0000, "Pre-light lamps") \
      COREPORT_DIPSET(0x0000, " off" ) \
      COREPORT_DIPSET(0x0020, "1st row" )
      COREPORT_DIPSET(0x0040, "2nd row" ) \
    COREPORT_DIPNAME( 0x0080, 0x0000, "Unlimited Specials") \
      COREPORT_DIPSET(0x0000, " off" ) \
      COREPORT_DIPSET(0x0080, " on" ) \
INPUT_PORTS_END

ROM_START(spacecty) \
  NORMALREGION(0x8000, REGION_CPU1) \
    ROM_LOAD("zsc1.dat", 0x0000, 0x0400, CRC(4405368f) SHA1(037ad7e7158424bb714b28e4effa2c96c8736ce4)) \
    ROM_LOAD("zsc2.dat", 0x0400, 0x0400, CRC(a6c41475) SHA1(7d7d851efb2db7d9a1988265cdff676260d753c3)) \
    ROM_LOAD("zsc3.dat", 0x0800, 0x0400, CRC(e6a2dcee) SHA1(d2dfff896ae90208c28179f9bbe43f93d7f2131c)) \
    ROM_LOAD("zsc4.dat", 0x1400, 0x0400, CRC(69e0bb95) SHA1(d9a1d0159bf49445b0ece0f9d7806ed80657c2b2))
ROM_END
#define init_spacecty init_strike

CORE_GAMEDEFNV(spacecty,"Space City", 1979, "Zaccaria", zacProto, 0)
