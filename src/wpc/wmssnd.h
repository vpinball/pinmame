#pragma once

/* DCS sound needs this one */
#include "cpu/adsp2100/adsp2100.h"

/*----------------------------------------------------------------------
/ For System 11C and WPC89 (pre-DCS) sound boards, optionally fill
/ in core_tGameData.hw.gameSpecific2 with this macro to set the
/ HC55516 gain and/or YM2151 relative mixing volume:
/
/ - Set the HC55516 gain according to observed max analog level of
/   the game's speech clips.  Set this as a percentage of the default
/   gain, 0..1000, where 100 = the normal gain.
/
/ - Set the YM2151 relative volume to equalize loudness between FM
/   music and speech clips (percent volume, 0..100; ~30 is typical)
/
/ - Set the DAC relative volume level to equalize loudness between
/   the DAC and HC55516 (percent volume, 0..100)
/
/ See hc55516.c for details, including how to create an instrumented
/ build that logs information useful to select the parameters for a
/ given game.
/
/ Use 0 for either parameter to keep the defaults.
/-------------------------------------------------------------------- */
#define WPCSND_HC55516_LEVELS(hcgain, ymvol, dacvol) ((hcgain) | ((ymvol) << 18) | ((dacvol) << 25))

/*-------------------------
/  S3-S7 sound board
/--------------------------*/
#define S67S_CPUNO        1
#define S67S_MEMREG_SCPU  (REGION_CPU1+S67S_CPUNO)
extern MACHINE_DRIVER_EXTERN(wmssnd_s4s);
extern MACHINE_DRIVER_EXTERN(wmssnd_s67s);

#define S67S_SOUNDROMS0(ic12, chk12) \
  SOUNDREGION(0x10000, S67S_MEMREG_SCPU) \
    ROM_LOAD(ic12, 0x7000, 0x1000, chk12) \
    ROM_RELOAD(    0xf000, 0x1000)

#define S67S_SOUNDROMS8(ic12, chk12) \
  SOUNDREGION(0x10000, S67S_MEMREG_SCPU) \
    ROM_LOAD(ic12, 0x7000, 0x0800, chk12) \
    ROM_RELOAD(    0x7800, 0x0800) \
    ROM_RELOAD(    0xf000, 0x0800) \
    ROM_RELOAD(    0xf800, 0x0800)

#define S67S_SPEECHROMS0000(ic7,chk7, ic5,chk5, ic6,chk6, ic4, chk4) \
    ROM_LOAD(ic7, 0x3000, 0x1000, chk7) \
    ROM_RELOAD(   0xb000, 0x1000) \
    ROM_LOAD(ic5, 0x4000, 0x1000, chk5) \
    ROM_RELOAD(   0xc000, 0x1000) \
    ROM_LOAD(ic6, 0x5000, 0x1000, chk6) \
    ROM_RELOAD(   0xd000, 0x1000) \
    ROM_LOAD(ic4, 0x6000, 0x1000, chk4) \
    ROM_RELOAD(   0xe000, 0x1000)

#define S67S_SPEECHROMS000x(ic7,chk7, ic5,chk5, ic6,chk6) \
    ROM_LOAD(ic7, 0x3000, 0x1000, chk7) \
    ROM_RELOAD(   0xb000, 0x1000) \
    ROM_LOAD(ic5, 0x4000, 0x1000, chk5) \
    ROM_RELOAD(   0xc000, 0x1000) \
    ROM_LOAD(ic6, 0x5000, 0x1000, chk6) \
    ROM_RELOAD(   0xd000, 0x1000)

/*-------------------------
/  S11C sound board
/--------------------------*/
#define S11CS_CPUNO     1
#define S11CS_CPUREGION (REGION_CPU1+S11CS_CPUNO)
#define S11CS_ROMREGION (REGION_SOUND1)
extern MACHINE_DRIVER_EXTERN(wmssnd_s11cs);

#define S11CS_STDREG \
  SOUNDREGION(0x10000, S11CS_CPUREGION) \
  SOUNDREGION(0x70000, S11CS_ROMREGION)

#define S11CS_ROMLOAD8(start, n, chk) \
  ROM_LOAD(n, start, 0x8000, chk) \
    ROM_RELOAD(start+0x8000, 0x8000) \
    ROM_RELOAD(start+0x40000, 0x8000) \
    ROM_RELOAD(start+0x48000, 0x8000)

#define S11CS_ROMLOAD0(start, n, chk) \
  ROM_LOAD(n, start, 0x10000, chk) \
    ROM_RELOAD(start+0x40000, 0x10000)

#define S11CS_SOUNDROM000(n1,chk1,n2,chk2,n3,chk3) \
  S11CS_STDREG \
  S11CS_ROMLOAD0(0x00000, n1, chk1) \
  S11CS_ROMLOAD0(0x10000, n2, chk2) \
  S11CS_ROMLOAD0(0x20000, n3, chk3)

#define S11CS_SOUNDROM008(n1,chk1,n2,chk2,n3,chk3) \
  S11CS_STDREG \
  S11CS_ROMLOAD0(0x00000, n1, chk1) \
  S11CS_ROMLOAD0(0x10000, n2, chk2) \
  S11CS_ROMLOAD8(0x20000, n3, chk3)

#define S11CS_SOUNDROM888(n1,chk1,n2,chk2,n3,chk3) \
  S11CS_STDREG \
  S11CS_ROMLOAD8(0x00000, n1, chk1) \
  S11CS_ROMLOAD8(0x10000, n2, chk2) \
  S11CS_ROMLOAD8(0x20000, n3, chk3)

#define S11CS_SOUNDROM88(n1,chk1,n2,chk2) \
  S11CS_STDREG \
  S11CS_ROMLOAD8(0x00000, n1, chk1) \
  S11CS_ROMLOAD8(0x10000, n2, chk2)

#define S11CS_SOUNDROM8(n1,chk1) \
  S11CS_STDREG \
  S11CS_ROMLOAD8(0x00000, n1, chk1)

/*-------------------------
/  S11 sound on CPU board
/--------------------------*/
#define S11XS_CPUNO 2
#define S11S_CPUNO  1
#define S11XS_CPUREGION (REGION_CPU1+S11XS_CPUNO)
#define S11XS_ROMREGION (REGION_SOUND2)
#define S11S_CPUREGION (REGION_CPU1+S11S_CPUNO)
#define S11S_ROMREGION (REGION_SOUND2)
extern MACHINE_DRIVER_EXTERN(wmssnd_s11s);   /* without extra sound board */
extern MACHINE_DRIVER_EXTERN(wmssnd_s11xs);  /* with s11c sound board */
extern MACHINE_DRIVER_EXTERN(wmssnd_s11b2s); /* with jokerz sound board */

#define S11XS_STDREG \

#define S11XS_SOUNDROM44(n1, chk1, n2, chk2) \
  SOUNDREGION(0x10000, S11XS_CPUREGION) \
  SOUNDREGION(0x10000, S11XS_ROMREGION) \
    ROM_LOAD(n1, 0x4000, 0x4000, chk1) \
    ROM_LOAD(n2, 0xc000, 0x4000, chk2) \
      ROM_RELOAD(  0x8000, 0x4000)

#define S11XS_SOUNDROMx8(n2, chk2) \
  SOUNDREGION(0x10000, S11XS_CPUREGION) \
  SOUNDREGION(0x10000, S11XS_ROMREGION) \
    ROM_LOAD(n2, 0x4000, 0x4000, chk2) \
      ROM_CONTINUE(0xc000, 0x4000)

#define S11XS_SOUNDROM88(n1, chk1, n2, chk2) \
  SOUNDREGION(0x10000, S11XS_CPUREGION) \
  SOUNDREGION(0x10000, S11XS_ROMREGION) \
    ROM_LOAD(n1, 0x0000, 0x8000, chk1) \
    ROM_LOAD(n2, 0x8000, 0x8000, chk2)

#define S11S_SOUNDROM88(n1, chk1, n2, chk2) \
  SOUNDREGION(0x10000, S11S_CPUREGION) \
  SOUNDREGION(0x10000, S11S_ROMREGION) \
    ROM_LOAD(n1, 0x0000, 0x8000, chk1) \
    ROM_LOAD(n2, 0x8000, 0x8000, chk2)

/*-------------------------
/  S9 sound on CPU board
/--------------------------*/
#define S9S_CPUNO     1
#define S9S_CPUREGION (REGION_CPU1+S9S_CPUNO)
extern MACHINE_DRIVER_EXTERN(wmssnd_s9s);
extern MACHINE_DRIVER_EXTERN(wmssnd_s9ps);  /* pennant fever */

#define S9S_STDREG SOUNDREGION(0x10000, S9S_CPUREGION)

#define S9S_SOUNDROM41111(u49,chk49, u4,chk4, u5,chk5, u6,chk6, u7,chk7) \
   S9S_STDREG \
     ROM_LOAD(u49, 0xc000, 0x4000, chk49)  \
     ROM_LOAD(u7,  0x8000, 0x1000, chk7)  \
     ROM_LOAD(u5,  0x9000, 0x1000, chk5)  \
     ROM_LOAD(u6,  0xa000, 0x1000, chk6)  \
     ROM_LOAD(u4,  0xb000, 0x1000, chk4)

#define S9S_SOUNDROM4111(u49,chk49, u4,chk4, u5,chk5, u6,chk6) \
   S9S_STDREG \
     ROM_LOAD(u49, 0xc000, 0x4000, chk49)  \
     ROM_LOAD(u5,  0x9000, 0x1000, chk5) \
     ROM_LOAD(u6,  0xa000, 0x1000, chk6) \
     ROM_LOAD(u4,  0xb000, 0x1000, chk4)

#define S9S_SOUNDROM4(u49,chk49) \
   S9S_STDREG \
     ROM_LOAD(u49, 0xc000, 0x4000, chk49) \
     ROM_RELOAD(0x8000, 0x4000)

#define S9RR_SOUNDROM(u49, chk49) \
   S9S_STDREG \
     ROM_LOAD(u49, 0xe000, 0x2000, chk49) \
     ROM_RELOAD(0xc000, 0x2000) \
     ROM_RELOAD(0xa000, 0x2000) \
     ROM_RELOAD(0x8000, 0x2000)

/*-------------------------
/  Jokerz! sound board
/--------------------------*/
#define S11JS_CPUNO 1
#define S11JS_CPUREGION (REGION_CPU1+S11JS_CPUNO)
#define S11JS_ROMREGION (REGION_SOUND1)
extern MACHINE_DRIVER_EXTERN(wmssnd_s11js);

#define S11JS_SOUNDROM(n1, chk1) \
  SOUNDREGION(0x10000, S11JS_CPUREGION) \
    ROM_LOAD(n1, 0x0000, 0x10000, chk1) \
  SOUNDREGION(0x10000, S11JS_ROMREGION) \
    ROM_LOAD(n1, 0x0000, 0x10000, chk1)

/*-------------------------
/  WPC sound board
/--------------------------*/
#define WPCS_CPUNO 1
#define WPCS_CPUREGION (REGION_CPU1+WPCS_CPUNO)
#define WPCS_ROMREGION (REGION_SOUND1)
extern MACHINE_DRIVER_EXTERN(wmssnd_wpcs);

#define WPCS_STDREG \
  SOUNDREGION(0x010000, WPCS_CPUREGION) \
  SOUNDREGION(0x180000, WPCS_ROMREGION)

#define WPCS_ROMLOAD2(start, n, chk) \
  ROM_LOAD(n, start,  0x20000, chk) \
    ROM_RELOAD( start + 0x20000, 0x20000) \
    ROM_RELOAD( start + 0x40000, 0x20000) \
    ROM_RELOAD( start + 0x60000, 0x20000)

#define WPCS_ROMLOAD4(start, n, chk) \
  ROM_LOAD(n, start,  0x40000, chk) \
    ROM_RELOAD( start + 0x40000, 0x40000)

#define WPCS_ROMLOAD8(start, n, chk) \
  ROM_LOAD(n, start, 0x80000, chk)

#define WPCS_SOUNDROM882(u18,chk18,u15,chk15,u14,chk14) \
  WPCS_STDREG \
  WPCS_ROMLOAD8(0x000000, u18, chk18) \
  WPCS_ROMLOAD8(0x080000, u15, chk15) \
  WPCS_ROMLOAD2(0x100000, u14, chk14)
#define WPCS_SOUNDROM288(u18,chk18,u15,chk15,u14,chk14) \
  WPCS_STDREG \
  WPCS_ROMLOAD2(0x000000, u18, chk18) \
  WPCS_ROMLOAD8(0x080000, u15, chk15) \
  WPCS_ROMLOAD8(0x100000, u14, chk14)
#define WPCS_SOUNDROM222(u18,chk18,u15,chk15,u14,chk14) \
  WPCS_STDREG \
  WPCS_ROMLOAD2(0x000000, u18, chk18) \
  WPCS_ROMLOAD2(0x080000, u15, chk15) \
  WPCS_ROMLOAD2(0x100000, u14, chk14)
#define WPCS_SOUNDROM422(u18,chk18,u15,chk15,u14,chk14) \
  WPCS_STDREG \
  WPCS_ROMLOAD4(0x000000, u18, chk18) \
  WPCS_ROMLOAD2(0x080000, u15, chk15) \
  WPCS_ROMLOAD2(0x100000, u14, chk14)
#define WPCS_SOUNDROM224(u18,chk18,u15,chk15,u14,chk14) \
  WPCS_STDREG \
  WPCS_ROMLOAD2(0x000000, u18, chk18) \
  WPCS_ROMLOAD2(0x080000, u15, chk15) \
  WPCS_ROMLOAD4(0x100000, u14, chk14)
#define WPCS_SOUNDROM248(u18,chk18,u15,chk15,u14,chk14) \
  WPCS_STDREG \
  WPCS_ROMLOAD2(0x000000, u18, chk18) \
  WPCS_ROMLOAD4(0x080000, u15, chk15) \
  WPCS_ROMLOAD8(0x100000, u14, chk14)
#define WPCS_SOUNDROM2x8(u18,chk18,u14,chk14) \
  WPCS_STDREG \
  WPCS_ROMLOAD2(0x000000, u18, chk18) \
  WPCS_ROMLOAD8(0x100000, u14, chk14)
#define WPCS_SOUNDROM84x(u18,chk18,u15,chk15) \
  WPCS_STDREG \
  WPCS_ROMLOAD8(0x000000, u18, chk18) \
  WPCS_ROMLOAD4(0x080000, u15, chk15)
#define WPCS_SOUNDROM22x(u18,chk18,u15,chk15) \
  WPCS_STDREG \
  WPCS_ROMLOAD2(0x000000, u18, chk18) \
  WPCS_ROMLOAD2(0x080000, u15, chk15)
#define WPCS_SOUNDROM888(u18,chk18,u15,chk15,u14,chk14) \
  WPCS_STDREG \
  WPCS_ROMLOAD8(0x000000, u18, chk18) \
  WPCS_ROMLOAD8(0x080000, u15, chk15) \
  WPCS_ROMLOAD8(0x100000, u14, chk14)
#define WPCS_SOUNDROM8xx(u18,chk18) \
  WPCS_STDREG \
  WPCS_ROMLOAD8(0x000000, u18, chk18)

/*-------------------------
/  DCS sound board
/--------------------------*/
#define DCS_CPUNO 1
#define DCS_CPUREGION  (REGION_CPU1+DCS_CPUNO)
#define DCS_ROMREGION  (REGION_SOUND1)
#define DCS_BANKREGION (REGION_USER3)
extern MACHINE_DRIVER_EXTERN(wmssnd_dcs1);
/* DCS on WPC95 audio/visual board */
extern MACHINE_DRIVER_EXTERN(wmssnd_dcs2);

/*----------------------------------------------------------------------
/  Pinball 2000 DCS2 sound board (ADSP-2104 + SDRC ASIC, stereo)
/
/  See docs/pin2k_sound.md for how to attach this from a game driver,
/  and for the list of known gaps.  UNTESTED: there is no Pin2K driver
/  in-tree yet, so this code has never been run.
/
/  Board layout differs from both WPC variants: banking goes through the
/  SDRC ASIC at data 0x0480-0x0483 instead of discrete bank registers,
/  the host handshake lives at data 0x0400-0x0413, and the SPORT1
/  autobuffer carries two interleaved channels.
/
/  DCS_P2K_SRAMREGION  32K words of SDRC-banked SRAM (board scratch)
/  DCS_P2K_SNDREGION   optional separate sound flash.  If a driver does
/                      not provide it, the SDRC falls back to treating
/                      DCS_ROMREGION as both boot ROM and sound data
/                      (the "EPROM" case in the SDRC documentation).
/----------------------------------------------------------------------*/
#define DCS_P2K_SRAMREGION (REGION_USER4)
#define DCS_P2K_SNDREGION  (REGION_SOUND2)
extern MACHINE_DRIVER_EXTERN(wmssnd_dcs3);

/* Standard regions for a Pin2K sound board.  'size' is the size of the boot
   ROM region -- the 28F800 sound flash, stored as 16-bit words.  The ADSP
   boot port is wired to the LOW byte of each flash word, and the board
   de-interleaves it internally, so load the flash image as-is. */
#define DCS_P2K_STDREG(size) \
   SOUNDREGION(ADSP2100_SIZE,  DCS_CPUREGION) \
   SOUNDREGION(0x8000*2,       DCS_P2K_SRAMREGION) \
   SOUNDREGION(size,           DCS_ROMREGION)

/*-- 16-bit host interface.
    The Pin2K protocol is 16-bit end to end, so a driver must use these
    rather than the 8-bit sndbrd_0_data_w / _data_r / _ctrl_r entry points
    (those still work, but truncate).  See docs/pin2k_sound.md. --*/
/*  On real hardware these sit in the PRISM BAR4 window at 0x13000000:
      byte offset 0, word access - command write / response read
      byte offset 0, byte access - echo (liveness probe)
      byte offset 2              - status / flag register
    Status bits are independent flags: 0x40 ready to accept (always set),
    0x80 response available, OR'd with whatever was last written there. */
extern void   dcs_p2k_data_w(UINT16 data);
extern UINT16 dcs_p2k_data_r(void);
extern UINT16 dcs_p2k_status_r(void);
extern void   dcs_p2k_status_w(UINT16 data);
extern void   dcs_p2k_echo_w(UINT8 data);
extern UINT8  dcs_p2k_echo_r(void);

/*-- pmoptions.factory_volume_max (see sndbrd.c): the master volume byte the game sent to a DCS board
     (Pinball 2000: the high byte of its word) and the one the board got in its place. Scales the
     board's stream by what separates them. game < 0: none, or a mute --*/
extern void dcs_masterVolume(int game, int board);

#define DCS_STDREG(size) \
   SOUNDREGION(ADSP2100_SIZE, DCS_CPUREGION) \
   SOUNDREGION(0x1000*2,      DCS_BANKREGION) \
   SOUNDREGION(0x800000,      DCS_ROMREGION)

#define DCS_ROMLOADx(start, n, chk) \
   ROM_LOAD(n, start, 0x080000, chk) ROM_RELOAD(start+0x080000, 0x080000)
#define DCS_ROMLOADm(start, n,chk) \
   ROM_LOAD(n, start, 0x100000, chk)

#define DCS_SOUNDROM1x(n2,chk2) \
   DCS_STDREG(0x100000) \
   DCS_ROMLOADx(0x000000,n2,chk2)

#define DCS_SOUNDROM1m(n2,chk2) \
   DCS_STDREG(0x100000) \
   DCS_ROMLOADm(0x000000,n2,chk2)

#define DCS_SOUNDROM2m(n2,chk2,n3,chk3) \
   DCS_STDREG(0x200000) \
   DCS_ROMLOADm(0x000000,n2,chk2) \
   DCS_ROMLOADm(0x100000,n3,chk3)

#define DCS_SOUNDROM3m(n2,chk2,n3,chk3,n4,chk4) \
   DCS_STDREG(0x300000) \
   DCS_ROMLOADm(0x000000,n2,chk2) \
   DCS_ROMLOADm(0x100000,n3,chk3) \
   DCS_ROMLOADm(0x200000,n4,chk4)

#define DCS_SOUNDROM4m(n2,chk2,n3,chk3,n4,chk4,n5,chk5) \
   DCS_STDREG(0x400000) \
   DCS_ROMLOADm(0x000000,n2,chk2) \
   DCS_ROMLOADm(0x100000,n3,chk3) \
   DCS_ROMLOADm(0x200000,n4,chk4) \
   DCS_ROMLOADm(0x300000,n5,chk5)

#define DCS_SOUNDROM4xm(n2,chk2,n3,chk3,n4,chk4,n5,chk5) \
   DCS_STDREG(0x400000) \
   DCS_ROMLOADx(0x000000,n2,chk2) \
   DCS_ROMLOADm(0x100000,n3,chk3) \
   DCS_ROMLOADm(0x200000,n4,chk4) \
   DCS_ROMLOADm(0x300000,n5,chk5)

#define DCS_SOUNDROM4mx(n2,chk2,n3,chk3,n4,chk4,n5,chk5) \
   DCS_STDREG(0x400000) \
   DCS_ROMLOADm(0x000000,n2,chk2) \
   DCS_ROMLOADm(0x100000,n3,chk3) \
   DCS_ROMLOADm(0x200000,n4,chk4) \
   DCS_ROMLOADx(0x300000,n5,chk5)

#define DCS_SOUNDROM5xm(n2,chk2,n3,chk3,n4,chk4,n5,chk5,n6,chk6) \
   DCS_STDREG(0x500000) \
   DCS_ROMLOADx(0x000000,n2,chk2) \
   DCS_ROMLOADm(0x100000,n3,chk3) \
   DCS_ROMLOADm(0x200000,n4,chk4) \
   DCS_ROMLOADm(0x300000,n5,chk5) \
   DCS_ROMLOADm(0x400000,n6,chk6)

#define DCS_SOUNDROM5x(n2,chk2,n3,chk3,n4,chk4,n5,chk5,n6,chk6) \
   DCS_STDREG(0x500000) \
   DCS_ROMLOADx(0x000000,n2,chk2) \
   DCS_ROMLOADx(0x100000,n3,chk3) \
   DCS_ROMLOADx(0x200000,n4,chk4) \
   DCS_ROMLOADx(0x300000,n5,chk5) \
   DCS_ROMLOADx(0x400000,n6,chk6)

#define DCS_SOUNDROM5m(n2,chk2,n3,chk3,n4,chk4,n5,chk5,n6,chk6) \
   DCS_STDREG(0x500000) \
   DCS_ROMLOADm(0x000000,n2,chk2) \
   DCS_ROMLOADm(0x100000,n3,chk3) \
   DCS_ROMLOADm(0x200000,n4,chk4) \
   DCS_ROMLOADm(0x300000,n5,chk5) \
   DCS_ROMLOADm(0x400000,n6,chk6)

#define DCS_SOUNDROM6x(n2,chk2,n3,chk3,n4,chk4,n5,chk5,n6,chk6,n7,chk7) \
   DCS_STDREG(0x600000) \
   DCS_ROMLOADx(0x000000,n2,chk2) \
   DCS_ROMLOADx(0x100000,n3,chk3) \
   DCS_ROMLOADx(0x200000,n4,chk4) \
   DCS_ROMLOADx(0x300000,n5,chk5) \
   DCS_ROMLOADx(0x400000,n6,chk6) \
   DCS_ROMLOADx(0x500000,n7,chk7)

#define DCS_SOUNDROM6m(n2,chk2,n3,chk3,n4,chk4,n5,chk5,n6,chk6,n7,chk7) \
   DCS_STDREG(0x600000) \
   DCS_ROMLOADm(0x000000,n2,chk2) \
   DCS_ROMLOADm(0x100000,n3,chk3) \
   DCS_ROMLOADm(0x200000,n4,chk4) \
   DCS_ROMLOADm(0x300000,n5,chk5) \
   DCS_ROMLOADm(0x400000,n6,chk6) \
   DCS_ROMLOADm(0x500000,n7,chk7)

#define DCS_SOUNDROM6xm(n2,chk2,n3,chk3,n4,chk4,n5,chk5,n6,chk6,n7,chk7) \
   DCS_STDREG(0x600000) \
   DCS_ROMLOADx(0x000000,n2,chk2) \
   DCS_ROMLOADm(0x100000,n3,chk3) \
   DCS_ROMLOADm(0x200000,n4,chk4) \
   DCS_ROMLOADm(0x300000,n5,chk5) \
   DCS_ROMLOADm(0x400000,n6,chk6) \
   DCS_ROMLOADm(0x500000,n7,chk7)

#define DCS_SOUNDROM7x(n2,chk2,n3,chk3,n4,chk4,n5,chk5,n6,chk6,n7,chk7,n8,chk8) \
   DCS_STDREG(0x700000) \
   DCS_ROMLOADx(0x000000,n2,chk2) \
   DCS_ROMLOADx(0x100000,n3,chk3) \
   DCS_ROMLOADx(0x200000,n4,chk4) \
   DCS_ROMLOADx(0x300000,n5,chk5) \
   DCS_ROMLOADx(0x400000,n6,chk6) \
   DCS_ROMLOADx(0x500000,n7,chk7) \
   DCS_ROMLOADx(0x600000,n8,chk8)

#define DCS_SOUNDROM8x(n2,chk2,n3,chk3,n4,chk4,n5,chk5,n6,chk6,n7,chk7,n8,chk8,n9,chk9) \
   DCS_STDREG(0x800000) \
   DCS_ROMLOADx(0x000000,n2,chk2) \
   DCS_ROMLOADx(0x100000,n3,chk3) \
   DCS_ROMLOADx(0x200000,n4,chk4) \
   DCS_ROMLOADx(0x300000,n5,chk5) \
   DCS_ROMLOADx(0x400000,n6,chk6) \
   DCS_ROMLOADx(0x500000,n7,chk7) \
   DCS_ROMLOADx(0x600000,n8,chk8) \
   DCS_ROMLOADx(0x700000,n9,chk9)
