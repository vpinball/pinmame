cmake_minimum_required(VERSION 3.25)

# sdl3pinmame: the xmame based command line PinMAME (see cmake/xpinmame) using
# SDL3 for video, input, joystick and sound instead of X11/OSS/CoreAudio.
#
# Usage:
#    cp cmake/sdl3pinmame/CMakeLists.txt CMakeLists.txt
#    cmake -DPLATFORM=linux -DARCH=x64 -DCMAKE_BUILD_TYPE=Release -B build
#    cmake --build build -j$(getconf _NPROCESSORS_ONLN)

set(PLATFORM "linux" CACHE STRING "Platform: linux or macos")
set(ARCH "x64" CACHE STRING "Arch: x64 or arm64")

# By default SDL3 is downloaded and built as a static library, so the resulting
# binary has no runtime dependency on an installed SDL. Enable this to link
# against an SDL3 provided by the system (package manager, homebrew, ...) instead.
option(SDL3PINMAME_SYSTEM_SDL "Use the SDL3 installed on the system instead of building it" OFF)

# Compile in the classic MAME debugger (src/mamedbg.c), started with -debug
option(SDL3PINMAME_MAME_DEBUG "Enable the built-in MAME debugger (-debug)" OFF)

message(STATUS "PLATFORM: ${PLATFORM}")
message(STATUS "ARCH: ${ARCH}")
message(STATUS "SDL3PINMAME_SYSTEM_SDL: ${SDL3PINMAME_SYSTEM_SDL}")
message(STATUS "SDL3PINMAME_MAME_DEBUG: ${SDL3PINMAME_MAME_DEBUG}")

if(PLATFORM STREQUAL "macos")
   set(CMAKE_OSX_DEPLOYMENT_TARGET 14.0)
endif()

file(READ src/version.h version)
string(REGEX MATCH "VERSION_MAJOR[ ]+([0-9]+)" _tmp ${version})
set(VERSION_MAJOR "${CMAKE_MATCH_1}")
string(REGEX MATCH "VERSION_MINOR[ ]+([0-9]+)" _tmp ${version})
set(VERSION_MINOR "${CMAKE_MATCH_1}")
string(REGEX MATCH "VERSION_REV[ ]+([0-9]+)" _tmp ${version})
set(VERSION_REV "${CMAKE_MATCH_1}")

project(sdl3pinmame VERSION "${VERSION_MAJOR}.${VERSION_MINOR}.${VERSION_REV}"
   DESCRIPTION "PinMAME command line emulator using SDL3")

if(PLATFORM STREQUAL "macos")
   if(ARCH STREQUAL "arm64")
      set(CMAKE_OSX_ARCHITECTURES arm64)
   elseif(ARCH STREQUAL "x64")
      set(CMAKE_OSX_ARCHITECTURES x86_64)
   endif()
elseif(NOT PLATFORM STREQUAL "linux")
   message(FATAL_ERROR "Unsupported PLATFORM '${PLATFORM}', expected linux or macos")
endif()

# --- SDL3
# Built before our own compiler flags/definitions are set, so SDL is compiled with its own defaults
if(SDL3PINMAME_SYSTEM_SDL)
   find_package(SDL3 REQUIRED CONFIG)
else()
   include(FetchContent)

   set(SDL_VERSION 3.4.20)
   set(SDL_SHA256 f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f)

   set(SDL_SHARED OFF CACHE BOOL "" FORCE)
   set(SDL_STATIC ON CACHE BOOL "" FORCE)
   set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
   set(SDL_TESTS OFF CACHE BOOL "" FORCE)
   set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
   set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
   # Not used by us, avoid pulling in the (GL/Vulkan/GPU) render backends' dependencies
   set(SDL_VULKAN OFF CACHE BOOL "" FORCE)
   set(SDL_GPU OFF CACHE BOOL "" FORCE)
   set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
   set(SDL_SENSOR OFF CACHE BOOL "" FORCE)
   set(SDL_HAPTIC OFF CACHE BOOL "" FORCE)

   FetchContent_Declare(SDL3
      URL https://github.com/libsdl-org/SDL/releases/download/release-${SDL_VERSION}/SDL3-${SDL_VERSION}.tar.gz
      URL_HASH SHA256=${SDL_SHA256}
      DOWNLOAD_EXTRACT_TIMESTAMP TRUE
   )
   FetchContent_MakeAvailable(SDL3)
endif()

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_C_STANDARD 99)
set(CMAKE_C_VISIBILITY_PRESET hidden)

# Roughly match the optimization flags used by the MSVC builds (see cmake/*/CMakeLists_win-*.txt)
# on this GCC/clang toolchain. Mirrors cmake/libpinmame/CMakeLists.txt

# /fp:fast (but contraction part only): allow fp multiply+add to fuse into fma, e.g. for the resampler
# SSE hot loop. The reassociation/finite-math parts of /fp:fast are deliberately not enabled, as e.g. finite/NaN checks are screwed
add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:-ffp-contract=fast>)

# /GL: whole-program / link-time optimization: Portable via CMake IPO; self-gated on
# toolchain support and only enabled for optimized configs (leaves Debug untouched)
include(CheckIPOSupported)
check_ipo_supported(RESULT IPO_SUPPORTED OUTPUT IPO_MESSAGE LANGUAGES C CXX)
if(IPO_SUPPORTED)
   set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
   set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO TRUE)
else()
   message(STATUS "IPO/LTO not supported: ${IPO_MESSAGE}")
endif()

# /GR-: no RTTI (the code uses no dynamic_cast/typeid), C++ only
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>)

# Apple clang still defaults to -fcommon, and the common symbols of the large tables make ld warn
# about the __DATA,__common section alignment; GCC 10+ and upstream clang 11+ default to this already
add_compile_options($<$<COMPILE_LANGUAGE:C>:-fno-common>)

# /Gy + COMDAT folding: emit per-function/data sections and let the linker strip unused ones
add_compile_options(-ffunction-sections -fdata-sections)
if(APPLE)
   add_link_options(-Wl,-dead_strip)
else()
   add_link_options(-Wl,--gc-sections)
endif()

add_compile_definitions(
   HAS_M6809=1
   HAS_M6808=1
   HAS_M6800=1
   HAS_M6803=1
   HAS_M6802=1
   HAS_ADSP2101=1
   HAS_ADSP2105=1
   HAS_ADSP2104=1
   HAS_Z80=1
   HAS_M6502=1
   HAS_M65C02=1
   HAS_M68000=1
   HAS_M68306=1
   HAS_S2650=1
   HAS_8080=1
   HAS_8085A=1
   HAS_I8035=1
   HAS_I8039=1
   HAS_I86=1
   HAS_I88=1
   HAS_I186=1
   HAS_I188=1
   HAS_4004=1
   HAS_PPS4=1
   HAS_SCAMP=1
   HAS_I8051=1
   HAS_I8752=1
   HAS_TMS7000=1
   HAS_AT91=1
   HAS_PIC32MX=1
   HAS_ARM7=1
   HAS_CDP1802=1
   HAS_TMS9980=1
   HAS_TMS9995=1
   HAS_COP420=1
   HAS_DAC=1
   HAS_YM2151_YMFM=1
   HAS_YM3812_YMFM=1
   HAS_YM3526_YMFM=1
   HAS_YMF262_YMFM=1
   HAS_HC55516=1
   HAS_MC3417=1
   HAS_SAMPLES=1
   HAS_TMS5220=1
   HAS_AY8910=1
   HAS_MSM5205=1
   HAS_CUSTOM=1
   HAS_BSMT2000=1
   HAS_OKIM6295=1
   HAS_ADPCM=1
   HAS_VOTRAXSC01=1
   HAS_SN76477=1
   HAS_SN76496=1
   HAS_DISCRETE=1
   HAS_SP0250=1
   HAS_TMS320AV120=1
   HAS_M114S=1
   HAS_S14001A=1
   HAS_YM2203=1
   HAS_TMS5110=1
   HAS_SP0256=1
   HAS_Y8950=1
   HAS_ASTROCADE=1
   HAS_MEA8000=1
   HAS_SAA1099=1
   HAS_QSOUND=1

   MAMEVER=7300
   MAMENAME="PINMAME"
   PINMAME
   PINMAME_NO_UNUSED
   PINMAME_HOST_UART
   SAM_INCLUDE_COLORED
   NAME="sdl3pinmame"

   LSB_FIRST
   "INLINE=static __inline__"
   PI=M_PI
   UNIX
   stricmp=strcasecmp

   XMAME
   SIGNED_SAMPLES
   DISPLAY_METHOD="SDL3"
   XMAMEROOT="/usr/local/share/sdl3pinmame"
   # Both must be defined, otherwise src/unix/snprintf.c overrides the libc vsnprintf
   # with an implementation that crashes on vsnprintf(NULL, 0, ...) as used by SDL
   HAVE_SNPRINTF
   HAVE_VSNPRINTF
   HAVE_GETTIMEOFDAY

   # SDL3 sound plugin (src/unix/sysdep/dsp-drivers/sdl3.c)
   SYSDEP_DSP_SDL3
   # SDL joystick support in src/unix/devices.c (-joytype 7)
   SDL
)

if(SDL3PINMAME_MAME_DEBUG)
   add_compile_definitions(MAME_DEBUG)
endif()

add_executable(sdl3pinmame
   src/artwork.c
   src/artwork.h
   src/audit.c
   src/audit.h
   src/cheat.c
   src/cheat.h
   src/common.c
   src/common.h
   src/config.c
   src/config.h
   src/cpu/adsp2100/2100dasm.c
   src/cpu/adsp2100/adsp2100.c
   src/cpu/adsp2100/adsp2100.h
   src/cpu/arm7/arm7.c
   src/cpu/arm7/arm7.h
   src/cpu/arm7/arm7dasm.c
   src/cpu/at91/at91.c
   src/cpu/at91/at91.h
   src/cpu/at91/at91dasm.c
   src/cpu/cdp1802/1802dasm.c
   src/cpu/cdp1802/cdp1802.c
   src/cpu/cdp1802/cdp1802.h
   src/cpu/cop400/410ops.c
   src/cpu/cop400/420ops.c
   src/cpu/cop400/cop400.h
   src/cpu/cop400/cop420.c
   src/cpu/cop400/cop420ds.c
   src/cpu/i86/i86.c
   src/cpu/i86/i86.h
   src/cpu/i86/i86dasm.c
   src/cpu/i4004/4004dasm.c
   src/cpu/i4004/i4004.c
   src/cpu/i4004/i4004.h
   src/cpu/i8039/8039dasm.c
   src/cpu/i8039/i8039.c
   src/cpu/i8039/i8039.h
   src/cpu/i8051/8051dasm.c
   src/cpu/i8051/i8051.c
   src/cpu/i8051/i8051.h
   src/cpu/i8085/8085dasm.c
   src/cpu/i8085/i8085.c
   src/cpu/i8085/i8085.h
   src/cpu/m6502/6502dasm.c
   src/cpu/m6502/m6502.c
   src/cpu/m6502/m6502.h
   src/cpu/m6800/6800dasm.c
   src/cpu/m6800/m6800.c
   src/cpu/m6800/m6800.h
   src/cpu/m6809/6809dasm.c
   src/cpu/m6809/m6809.c
   src/cpu/m6809/m6809.h
   src/cpu/m68000/generated_by_m68kmake/m68kopac.c
   src/cpu/m68000/generated_by_m68kmake/m68kops.c
   src/cpu/m68000/generated_by_m68kmake/m68kopdm.c
   src/cpu/m68000/generated_by_m68kmake/m68kopnz.c
   src/cpu/m68000/generated_by_m68kmake/m68kops.h
   src/cpu/m68000/m68kcpu.c
   src/cpu/m68000/m68kcpu.h
   src/cpu/m68000/m68kdasm.c
   src/cpu/m68000/m68kmame.c
   src/cpu/m68000/m68kmame.h
   src/cpu/mips32/mips32.c
   src/cpu/mips32/mips32.h
   src/cpu/mips32/mips32dasm.c
   src/cpu/p8x32a/p8x32a.c
   src/cpu/p8x32a/p8x32a.h
   src/cpu/pic32mx/pic32mx.c
   src/cpu/pic32mx/pic32mx.h
   src/cpu/pic32mx/pic32mxcpu.c
   src/cpu/pic32mx/pic32mxcpu.h
   src/cpu/pps4/pps4.c
   src/cpu/pps4/pps4.h
   src/cpu/pps4/pps4dasm.c
   src/cpu/s2650/2650dasm.c
   src/cpu/s2650/s2650.c
   src/cpu/s2650/s2650.h
   src/cpu/scamp/scamp.c
   src/cpu/scamp/scamp.h
   src/cpu/scamp/scampdsm.c
   src/cpu/tms7000/7000dasm.c
   src/cpu/tms7000/tms7000.c
   src/cpu/tms7000/tms7000.h
   src/cpu/tms9900/9900dasm.c
   src/cpu/tms9900/tms9900.c
   src/cpu/tms9900/tms9900.h
   src/cpu/tms9900/tms9980a.c
   src/cpu/tms9900/tms9995.c
   src/cpu/z80/z80.c
   src/cpu/z80/z80.h
   src/cpu/z80/z80dasm.c
   src/cpu/z80/z80dasm.h
   src/cpuexec.c
   src/cpuexec.h
   src/cpuint.c
   src/cpuint.h
   src/cpuintrf.c
   src/cpuintrf.h
   src/datafile.c
   src/datafile.h
   src/drawgfx.c
   src/drawgfx.h
   src/driver.h
   src/fileio.c
   src/fileio.h
   src/harddisk.c
   src/harddisk.h
   src/hash.c
   src/hash.h
   src/hiscore.c
   src/hiscore.h
   src/info.c
   src/info.h
   src/inptport.c
   src/inptport.h
   src/input.c
   src/input.h
   src/keyscript.c
   src/keyscript.h
   src/machine/4094.c
   src/machine/4094.h
   src/machine/6522via.c
   src/machine/6522via.h
   src/machine/6530riot.c
   src/machine/6530riot.h
   src/machine/6532riot.c
   src/machine/6532riot.h
   src/machine/6821pia.c
   src/machine/6821pia.h
   src/machine/8255ppi.c
   src/machine/8255ppi.h
   src/machine/eeprom.c
   src/machine/eeprom.h
   src/machine/i8155.c
   src/machine/i8155.h
   src/machine/i8256.c
   src/machine/i8256.h
   src/machine/mathbox.c
   src/machine/mathbox.h
   src/machine/pic8259.c
   src/machine/pic8259.h
   src/machine/ticket.c
   src/machine/ticket.h
   src/machine/z80fmly.c
   src/machine/z80fmly.h
   src/mame.c
   src/mame.h
   src/mamedbg.c
   src/mamedbg.h
   src/md5.c
   src/md5.h
   src/memory.c
   src/memory.h
   src/osdepend.h
   src/palette.c
   src/palette.h
   src/pinmame.h
   src/png.c
   src/png.h
   src/profiler.c
   src/profiler.h
   src/sha1.c
   src/sha1.h
   src/sndintrf.c
   src/sndintrf.h
   src/sound/262intf.c
   src/sound/262intf.h
   src/sound/2151intf.c
   src/sound/2151intf.h
   src/sound/2203intf.c
   src/sound/2203intf.h
   src/sound/3812intf.c
   src/sound/3812intf.h
   src/sound/5110intf.c
   src/sound/5110intf.h
   src/sound/5220intf.c
   src/sound/5220intf.h
   src/sound/adpcm.c
   src/sound/adpcm.h
   src/sound/astrocde.c
   src/sound/astrocde.h
   src/sound/ay8910.c
   src/sound/ay8910.h
   src/sound/bsmt2000.c
   src/sound/bsmt2000.h
   src/sound/dac.c
   src/sound/dac.h
   src/sound/discrete.c
   src/sound/discrete.h
   src/sound/filter.c
   src/sound/filter.h
   src/sound/fm.c
   src/sound/fm.h
   src/sound/fmopl.c
   src/sound/fmopl.h
   src/sound/hc55516.c
   src/sound/hc55516.h
   src/sound/m114s.c
   src/sound/m114s.h
   src/sound/mc3417.c
   src/sound/mc3417.h
   src/sound/mea8000.c
   src/sound/mea8000.h
   src/sound/mixer.c
   src/sound/mixer.h
   src/sound/msm5205.c
   src/sound/msm5205.h
   src/sound/qsound.c
   src/sound/qsound.h
   src/sound/s14001a.c
   src/sound/s14001a.h
   src/sound/saa1099.c
   src/sound/saa1099.h
   src/sound/samples.c
   src/sound/samples.h
   src/sound/sn76477.c
   src/sound/sn76477.h
   src/sound/sn76496.c
   src/sound/sn76496.h
   src/sound/sp0250.c
   src/sound/sp0250.h
   src/sound/sp0256.c
   src/sound/sp0256.h
   src/sound/streams.c
   src/sound/streams.h
   src/sound/tms320av120.c
   src/sound/tms320av120.h
   src/sound/tms5110.c
   src/sound/tms5110.h
   src/sound/tms5220.c
   src/sound/tms5220.h
   src/sound/votrax.c
   src/sound/votrax.h
   src/sound/ymdeltat.c
   src/sound/ymdeltat.h
   src/state.c
   src/state.h
   src/tilemap.c
   src/tilemap.h
   src/timer.c
   src/timer.h
   src/ui_text.c
   src/ui_text.h
   src/unzip.c
   src/unzip.h
   src/usrintrf.c
   src/usrintrf.h
   src/version.c
   src/vidhrdw/crtc6845.c
   src/vidhrdw/crtc6845.h
   src/vidhrdw/generic.c
   src/vidhrdw/generic.h
   src/vidhrdw/tms9928a.c
   src/vidhrdw/tms9928a.h
   src/window.c
   src/window.h
   src/wpc/allied.c
   src/wpc/alvg.c
   src/wpc/alvg.h
   src/wpc/alvgdmd.c
   src/wpc/alvgdmd.h
   src/wpc/alvggames.c
   src/wpc/alvgs.c
   src/wpc/alvgs.h
   src/wpc/atari.c
   src/wpc/atari.h
   src/wpc/atarigames.c
   src/wpc/atarisnd.c
   src/wpc/barni.c
   src/wpc/bingo.c
   src/wpc/boomerang.c
   src/wpc/bowarrow.c
   src/wpc/bowlgames.c
   src/wpc/bulb.c
   src/wpc/bulb.h
   src/wpc/by35.c
   src/wpc/by35.h
   src/wpc/by35games.c
   src/wpc/by35snd.c
   src/wpc/by35snd.h
   src/wpc/by6803.c
   src/wpc/by6803.h
   src/wpc/by6803games.c
   src/wpc/by68701.c
   src/wpc/byvidgames.c
   src/wpc/byvidpin.c
   src/wpc/byvidpin.h
   src/wpc/capcom.c
   src/wpc/capcom.h
   src/wpc/capcoms.c
   src/wpc/capcoms.h
   src/wpc/capgames.c
   src/wpc/core.c
   src/wpc/core.h
   src/wpc/core_rgb.h
   src/wpc/dedmd.c
   src/wpc/dedmd.h
   src/wpc/degames.c
   src/wpc/desound.c
   src/wpc/desound.h
   src/wpc/driver.c
   src/wpc/efo.c
   src/wpc/efosnd.c
   src/wpc/flicker.c
   src/wpc/gen.h
   src/wpc/gp.c
   src/wpc/gp.h
   src/wpc/gpgames.c
   src/wpc/gpsnd.c
   src/wpc/gpsnd.h
   src/wpc/gts1.c
   src/wpc/gts1.h
   src/wpc/gts1games.c
   src/wpc/gts3.c
   src/wpc/gts3.h
   src/wpc/gts3games.c
   src/wpc/gts80.c
   src/wpc/gts80.h
   src/wpc/gts80games.c
   src/wpc/gts80s.c
   src/wpc/gts80s.h
   src/wpc/hnkgames.c
   src/wpc/hnks.c
   src/wpc/hnks.h
   src/wpc/icecoldbeer.c
   src/wpc/idsa.c
   src/wpc/inder.c
   src/wpc/inder.h
   src/wpc/indergames.c
   src/wpc/inderp.c
   src/wpc/jeutel.c
   src/wpc/joctronic.c
   src/wpc/jp.c
   src/wpc/jp.h
   src/wpc/jpgames.c
   src/wpc/jvh.c
   src/wpc/kissproto.c
   src/wpc/lancelot.c
   src/wpc/ltd.c
   src/wpc/ltd.h
   src/wpc/ltdgames.c
   src/wpc/luckydraw.c
   src/wpc/mac.c
   src/wpc/mech.c
   src/wpc/mech.h
   src/wpc/mephisto.c
   src/wpc/micropin.c
   src/wpc/mrgame.c
   src/wpc/mrgame.h
   src/wpc/mrgamegames.c
   src/wpc/nsm.c
   src/wpc/nuova.c
   src/wpc/peyper.c
   src/wpc/peyper.h
   src/wpc/peypergames.c
   src/wpc/pinheck.c
   src/wpc/pinheck.h
   src/wpc/pinheck/audio.c
   src/wpc/pinheck/audio.h
   src/wpc/pinheck/board.c
   src/wpc/pinheck/board.h
   src/wpc/pinheck/bootldr.c
   src/wpc/pinheck/bootldr.h
   src/wpc/pinheck/display.c
   src/wpc/pinheck/display.h
   src/wpc/pinheck/dmd.c
   src/wpc/pinheck/dmd.h
   src/wpc/pinheck/eeprom.c
   src/wpc/pinheck/eeprom.h
   src/wpc/pinheck/hexload.c
   src/wpc/pinheck/hexload.h
   src/wpc/pinheck/prop.c
   src/wpc/pinheck/prop.h
   src/wpc/pinheck/rtc.c
   src/wpc/pinheck/rtc.h
   src/wpc/pinheck/sd.c
   src/wpc/pinheck/sd.h
   src/wpc/pinheck/vfat.c
   src/wpc/pinheck/vfat.h
   src/wpc/pinheck/zipsrc.c
   src/wpc/pinheck/zipsrc.h
   src/wpc/pinheckgames.c
   src/wpc/play.c
   src/wpc/play.h
   src/wpc/playgames.c
   src/wpc/playsnd.c
   src/wpc/recel.c
   src/wpc/recel.h
   src/wpc/recelgames.c
   src/wpc/recelsnd.c
   src/wpc/regama.c
   src/wpc/rfranco.c
   src/wpc/rfranco.h
   src/wpc/rfrancogames.c
   src/wpc/rotation.c
   src/wpc/rowamet.c
   src/wpc/s3games.c
   src/wpc/s4.c
   src/wpc/s4.h
   src/wpc/s4games.c
   src/wpc/s6.c
   src/wpc/s6.h
   src/wpc/s6games.c
   src/wpc/s7.c
   src/wpc/s7.h
   src/wpc/s7games.c
   src/wpc/s11.c
   src/wpc/s11.h
   src/wpc/s11games.c
   src/wpc/se.c
   src/wpc/se.h
   src/wpc/segames.c
   src/wpc/sim.c
   src/wpc/sim.h
   src/wpc/sims/pinheck/amh.c
   src/wpc/sims/pinheck/dominos.c
   src/wpc/sims/pinheck/jetsons.c
   src/wpc/sims/pinheck/rzspook.c
   src/wpc/sims/wpc/full/sttng.c
   src/wpc/sims/wpc/full/fh.c
   src/wpc/sims/wpc/full/jd.c
   src/wpc/sims/wpc/full/bop.c
   src/wpc/sims/wpc/full/ft.c
   src/wpc/sims/wpc/full/gw.c
   src/wpc/sims/wpc/full/afm.c
   src/wpc/sims/wpc/full/tz.c
   src/wpc/sims/wpc/full/taf.c
   src/wpc/sims/wpc/full/pz.c
   src/wpc/sims/wpc/full/t2.c
   src/wpc/sims/wpc/full/ngg.c
   src/wpc/sims/wpc/full/dd_wpc.c
   src/wpc/sims/wpc/full/cftbl.c
   src/wpc/sims/wpc/full/mm.c
   src/wpc/sims/wpc/full/br.c
   src/wpc/sims/wpc/full/wcs.c
   src/wpc/sims/wpc/full/hd.c
   src/wpc/sims/wpc/full/drac.c
   src/wpc/sims/wpc/full/ss.c
   src/wpc/sims/wpc/full/ww.c
   src/wpc/sims/wpc/full/ij.c
   src/wpc/sims/wpc/full/tom.c
   src/wpc/sims/wpc/full/rs.c
   src/wpc/sims/wpc/full/hurr.c
   src/wpc/sims/wpc/full/gi.c
   src/wpc/sims/wpc/full/dm.c
   src/wpc/sims/wpc/prelim/cp.c
   src/wpc/sims/wpc/prelim/ts.c
   src/wpc/sims/wpc/prelim/pop.c
   src/wpc/sims/wpc/prelim/wd.c
   src/wpc/sims/wpc/prelim/jm.c
   src/wpc/sims/wpc/prelim/i500.c
   src/wpc/sims/wpc/full/nbaf.c
   src/wpc/sims/wpc/prelim/corv.c
   src/wpc/sims/wpc/prelim/fs.c
   src/wpc/sims/wpc/prelim/sc.c
   src/wpc/sims/wpc/prelim/mb.c
   src/wpc/sims/wpc/prelim/totan.c
   src/wpc/sims/wpc/prelim/congo.c
   src/wpc/sims/wpc/prelim/nf.c
   src/wpc/sims/wpc/prelim/jb.c
   src/wpc/sims/wpc/prelim/cv.c
   src/wpc/sims/wpc/prelim/dw.c
   src/wpc/sims/wpc/prelim/dh.c
   src/wpc/sims/wpc/prelim/cc.c
   src/wpc/sims/wpc/prelim/jy.c
   src/wpc/sims/se/prelim/monopoly.c
   src/wpc/sims/se/prelim/elvis.c
   src/wpc/sims/se/prelim/harley.c
   src/wpc/sims/atari/prelim/fourx4.c
   src/wpc/sims/s11/full/dd.c
   src/wpc/sims/s11/full/milln.c
   src/wpc/sims/s11/prelim/eatpm.c
   src/wpc/sims/s7/full/bk.c
   src/wpc/sims/s7/full/tmfnt.c
   src/wpc/sims/sleic/bikerace.c
   src/wpc/sims/sleic/iomoon.c
   src/wpc/sims/spinb/vrnwrld.c
   src/wpc/slalom.c
   src/wpc/sleic.c
   src/wpc/sleic.h
   src/wpc/sleicgames.c
   src/wpc/snd_cmd.c
   src/wpc/snd_cmd.h
   src/wpc/sndbrd.c
   src/wpc/sndbrd.h
   src/wpc/spectra.c
   src/wpc/spinb.c
   src/wpc/spinb.h
   src/wpc/spinbgames.c
   src/wpc/spiritof76.c
   src/wpc/stargame.c
   src/wpc/stgames.c
   src/wpc/stsnd.c
   src/wpc/stsnd.h
   src/wpc/tabart.c
   src/wpc/taito.c
   src/wpc/taito.h
   src/wpc/taitogames.c
   src/wpc/taitos.c
   src/wpc/taitos.h
   src/wpc/techno.c
   src/wpc/uart_16c450.c
   src/wpc/uart_16c450.h
   src/wpc/uart_8251.c
   src/wpc/uart_8251.h
   src/wpc/uart_host.h
   src/wpc/vd.c
   src/wpc/vpintf.c
   src/wpc/vpintf.h
   src/wpc/wico.c
   src/wpc/wmssnd.c
   src/wpc/wmssnd.h
   src/wpc/wpc.c
   src/wpc/wpc.h
   src/wpc/wpcgames.c
   src/wpc/wpcsam.c
   src/wpc/wpcsam.h
   src/wpc/zac.c
   src/wpc/zac.h
   src/wpc/zacgames.c
   src/wpc/zacproto.c
   src/wpc/zacsnd.c
   src/wpc/zacsnd.h

   ext/vgm/vgmwrite.c
   ext/vgm/vgmwrite.h

   ext/ymfm/ymfm_opm.cpp
   ext/ymfm/ymfm_opm.h
   ext/ymfm/ymfm_opl.cpp
   ext/ymfm/ymfm_opl.h
   ext/ymfm/ymfm_opn.cpp
   ext/ymfm/ymfm_opn.h
   ext/ymfm/ymfm_ssg.cpp
   ext/ymfm/ymfm_ssg.h
   ext/ymfm/ymfm_adpcm.cpp
   ext/ymfm/ymfm_adpcm.h
   ext/ymfm/ymfm_pcm.cpp
   ext/ymfm/ymfm_pcm.h

   src/unix/main.c
   src/unix/sound.c
   src/unix/keyboard.c
   src/unix/devices.c
   src/unix/video.c
   src/unix/mode.c
   src/unix/fileio.c
   src/unix/dirio.c
   src/unix/config.c
   src/unix/fronthlp.c
   src/unix/ident.c
   src/unix/network.c
   src/unix/nec765_dummy.c
   src/unix/effect.c
   src/unix/ticker.c
   src/unix/parallel.c
   src/unix/serial.c
   src/unix/sysdep/rc.c
   src/unix/sysdep/misc.c
   src/unix/sysdep/plugin_manager.c
   src/unix/sysdep/sound_stream.c
   src/unix/sysdep/sysdep_palette.c
   src/unix/sysdep/sysdep_dsp.c
   src/unix/sysdep/sysdep_mixer.c
   src/unix/sysdep/dsp-drivers/sdl3.c
   src/unix/video-drivers/sdl3.c
   # legacy joystick drivers, only their (empty) option tables are used
   src/unix/joystick-drivers/joy_i386.c
   src/unix/joystick-drivers/joy_pad.c
   src/unix/joystick-drivers/joy_x11.c
   src/unix/joystick-drivers/joy_usb.c
   src/unix/frameskip-drivers/dos.c
   src/unix/frameskip-drivers/barath.c
)

# mips32.c: fast_run's threaded dispatch (GCC/Clang) only pays off with tail merging off
set_source_files_properties(src/cpu/mips32/mips32.c PROPERTIES COMPILE_OPTIONS
   "$<$<C_COMPILER_ID:GNU>:-fno-crossjumping>;$<$<C_COMPILER_ID:Clang,AppleClang>:-mllvm>;$<$<C_COMPILER_ID:Clang,AppleClang>:-enable-tail-merge=false>"
)

find_package(ZLIB REQUIRED)

target_include_directories(sdl3pinmame PUBLIC
   src
   src/wpc
   src/cpu/m68000
   src/cpu/m68000/generated_by_m68kmake
   src/unix
   src/unix/sysdep
)

target_link_libraries(sdl3pinmame PUBLIC
   ZLIB::ZLIB
   SDL3::SDL3
)

# --- Profile-guided optimisation (PINMAME_PGO), off by default; see cmake/pgo.cmake
include(${CMAKE_SOURCE_DIR}/cmake/pgo.cmake)
pinmame_enable_pgo(sdl3pinmame)

# --- asmjit-based ARM7 JIT backend
# No-op on a target with no JIT backend; see cmake/asmjit.cmake
include(${CMAKE_SOURCE_DIR}/cmake/asmjit.cmake)
pinmame_enable_asmjit(sdl3pinmame)

# --- Pinball 2000 subsystem (src/p2k)
# On by default; -DPINMAME_P2K=OFF leaves neither the Pinball 2000 drivers nor the MediaGX
# CPU registered and the build what it was. It needs a C++17 compiler, and must come after
# the target's own options above - see cmake/p2k.cmake
include(${CMAKE_SOURCE_DIR}/cmake/p2k.cmake)
pinmame_enable_p2k(sdl3pinmame)

# --- Stern SPIKE 1 subsystem (src/spike1)
# On by default; -DPINMAME_SPIKE1=OFF leaves neither the SPIKE 1 drivers nor its CPU registered.
# After the Pinball 2000 subsystem, whose MAME compatibility layer it shares - see cmake/spike1.cmake
include(${CMAKE_SOURCE_DIR}/cmake/spike1.cmake)
pinmame_enable_spike1(sdl3pinmame)
