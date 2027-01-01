// license:BSD-3-Clause

#include "libpinmame.h"

#include "../../ext/libsamplerate/samplerate.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <thread>
#include <vector>
#include <algorithm>
#include <string>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <map>

#if (defined(_M_IX86_FP) && _M_IX86_FP >= 2) || defined(__SSE2__) || defined(_M_X64) || defined(_M_AMD64) || defined(__ia64__) || defined(__x86_64__)
 #define SSE_DISPLAY_OPT
 #include <emmintrin.h>
#elif (defined(_M_ARM) || defined(_M_ARM64) || defined(__arm__) || defined(__arm64__) || defined(__aarch64__)) && (!defined(__ARM_ARCH) || __ARM_ARCH >= 7)
 #define SSE_DISPLAY_OPT // uses sse2neon then
 #include "../../ext/sse2neon.h"
#else
 #pragma message ( "Warning: No SSE optimizations for Display enabled" )
#endif

// MinGW has strcasecmp: renaming it there makes <string.h>'s inline wrapper call itself
#if (defined(_WIN32) || defined(_WIN64)) && !defined(__MINGW32__)
#define strcasecmp _stricmp
#endif

extern "C" {
#include "stdio.h"
#include "driver.h"
#include "core.h"
#include "vpintf.h"
#include "mame.h"
#include "video.h"
#include "audit.h"
#include "mech.h"
#include "snd_cmd.h"
#include "memory.h"

extern int throttle;
extern int autoframeskip;
extern int allow_sleep;

int g_fHandleKeyboard = 0;
int g_fHandleMechanics = 0xFF;
int g_fDumpFrames = 0;
int g_fPause = 0;
PINMAME_DMD_MODE g_fDmdMode = PINMAME_DMD_MODE_BRIGHTNESS;

char g_szGameName[256] = {}; // String containing requested game name (may be different from ROM if aliased), set by PinmameRun
}

// Run state: 0 stopped, 2 starting (PinmameRun), 1 running (end of the core's machine init), 3 stopping (start of its
// machine stop). The API only touches the emulation in state 1, under a shared lock of _stateMutex: the game thread
// takes it exclusively to change the state, so it can't leave state 1 (and tear down) while an API call is in flight
static std::atomic<int> _isRunning = 0;
static char _recordName[256] = {};   // PinmameSetRecord()
static char _playbackName[256] = {}; // PinmameSetPlayback()
static std::shared_mutex _stateMutex;
static inline bool IsEmulationRunning() { return _isRunning == 1; }
static int _timeToQuit = 0;
static PinmameConfig* _p_Config = nullptr;
static std::thread* _p_gameThread = nullptr;
static std::atomic<std::thread::id> _gameThreadId; // set by the game thread itself, so it is valid before PinmameRun stores _p_gameThread
static void* _p_userData = nullptr;

static char _aliasFromFile[50];

static int _mechInit[MECH_MAXMECH];
static PinmameMechInfo _mechInfo[MECH_MAXMECH];

static PinmameAudioInfo _audioInfo;
static float _audioData[PINMAME_ACCUMULATOR_SAMPLES * 2];

static int _nvramInit = 0;
static uint8_t _nvram[CORE_MAXNVRAM];
static PinmameNVRAMState _nvramState[CORE_MAXNVRAM];

// The file types PinmameSetPath() can override, indexed by PINMAME_FILE_TYPE, with the folder each one defaults to
// below PinmameConfig::vpmPath. An override replaces that default and outlives later PinmameSetConfig() calls
static const struct {
	int fileType;
	const char* defaultFolder;
} _pathTypes[] = {
	{ FILETYPE_ROM, "roms" },
	{ FILETYPE_NVRAM, "nvram" },
	{ FILETYPE_SAMPLE, "samples" },
	{ FILETYPE_CONFIG, "cfg" },
	{ FILETYPE_HIGHSCORE, "hi" },
};
static constexpr int PINMAME_FILE_TYPE_COUNT = sizeof(_pathTypes) / sizeof(_pathTypes[0]);
static_assert(PINMAME_FILE_TYPE_COUNT == PINMAME_FILE_TYPE_HIGHSCORE + 1, "_pathTypes must cover every PINMAME_FILE_TYPE");
static char* _pathOverrides[PINMAME_FILE_TYPE_COUNT] = {};

typedef struct {
	PinmameDisplayLayout layout;
	void* pData;
	int size;
	unsigned int frameId;
	UINT32* xrgb; // a CORE_VIDEO layout's picture from its frame function (core_dispLayout.videoFrame), allocated on first use
} PinmameDisplay;

static std::vector<PinmameDisplay*> _displays;

static const PinmameKeyboardInfo _keyboardInfo[] = {
	{ "A", PINMAME_KEYCODE_A, KEYCODE_A },
	{ "B", PINMAME_KEYCODE_B, KEYCODE_B },
	{ "C", PINMAME_KEYCODE_C, KEYCODE_C },
	{ "D", PINMAME_KEYCODE_D, KEYCODE_D },
	{ "E", PINMAME_KEYCODE_E, KEYCODE_E },
	{ "F", PINMAME_KEYCODE_F, KEYCODE_F },
	{ "G", PINMAME_KEYCODE_G, KEYCODE_G },
	{ "H", PINMAME_KEYCODE_H, KEYCODE_H },
	{ "I", PINMAME_KEYCODE_I, KEYCODE_I },
	{ "J", PINMAME_KEYCODE_J, KEYCODE_J },
	{ "K", PINMAME_KEYCODE_K, KEYCODE_K },
	{ "L", PINMAME_KEYCODE_L, KEYCODE_L },
	{ "M", PINMAME_KEYCODE_M, KEYCODE_M },
	{ "N", PINMAME_KEYCODE_N, KEYCODE_N },
	{ "O", PINMAME_KEYCODE_O, KEYCODE_O },
	{ "P", PINMAME_KEYCODE_P, KEYCODE_P },
	{ "Q", PINMAME_KEYCODE_Q, KEYCODE_Q },
	{ "R", PINMAME_KEYCODE_R, KEYCODE_R },
	{ "S", PINMAME_KEYCODE_S, KEYCODE_S },
	{ "T", PINMAME_KEYCODE_T, KEYCODE_T },
	{ "U", PINMAME_KEYCODE_U, KEYCODE_U },
	{ "V", PINMAME_KEYCODE_V, KEYCODE_V },
	{ "W", PINMAME_KEYCODE_W, KEYCODE_W },
	{ "X", PINMAME_KEYCODE_X, KEYCODE_X },
	{ "Y", PINMAME_KEYCODE_Y, KEYCODE_Y },
	{ "Z", PINMAME_KEYCODE_Z, KEYCODE_Z },
	{ "0", PINMAME_KEYCODE_NUMBER_0, KEYCODE_0 },
	{ "1", PINMAME_KEYCODE_NUMBER_1, KEYCODE_1 },
	{ "2", PINMAME_KEYCODE_NUMBER_2, KEYCODE_2 },
	{ "3", PINMAME_KEYCODE_NUMBER_3, KEYCODE_3 },
	{ "4", PINMAME_KEYCODE_NUMBER_4, KEYCODE_4 },
	{ "5", PINMAME_KEYCODE_NUMBER_5, KEYCODE_5 },
	{ "6", PINMAME_KEYCODE_NUMBER_6, KEYCODE_6 },
	{ "7", PINMAME_KEYCODE_NUMBER_7, KEYCODE_7 },
	{ "8", PINMAME_KEYCODE_NUMBER_8, KEYCODE_8 },
	{ "9", PINMAME_KEYCODE_NUMBER_9, KEYCODE_9 },
	{ "KEYPAD 0", PINMAME_KEYCODE_KEYPAD_1, KEYCODE_0_PAD },
	{ "KEYPAD 1", PINMAME_KEYCODE_KEYPAD_2, KEYCODE_1_PAD },
	{ "KEYPAD 2", PINMAME_KEYCODE_KEYPAD_2, KEYCODE_2_PAD },
	{ "KEYPAD 3", PINMAME_KEYCODE_KEYPAD_3, KEYCODE_3_PAD },
	{ "KEYPAD 4", PINMAME_KEYCODE_KEYPAD_4, KEYCODE_4_PAD },
	{ "KEYPAD 5", PINMAME_KEYCODE_KEYPAD_5, KEYCODE_5_PAD },
	{ "KEYPAD 6", PINMAME_KEYCODE_KEYPAD_6, KEYCODE_6_PAD },
	{ "KEYPAD 7", PINMAME_KEYCODE_KEYPAD_7, KEYCODE_7_PAD },
	{ "KEYPAD 8", PINMAME_KEYCODE_KEYPAD_8, KEYCODE_8_PAD },
	{ "KEYPAD 9", PINMAME_KEYCODE_KEYPAD_9, KEYCODE_9_PAD },
	{ "F1", PINMAME_KEYCODE_F1, KEYCODE_F1 },
	{ "F2", PINMAME_KEYCODE_F2, KEYCODE_F2 },
	{ "F3", PINMAME_KEYCODE_F3, KEYCODE_F3 },
	{ "F4", PINMAME_KEYCODE_F4, KEYCODE_F4 },
	{ "F5", PINMAME_KEYCODE_F5, KEYCODE_F5 },
	{ "F6", PINMAME_KEYCODE_F6, KEYCODE_F6 },
	{ "F7", PINMAME_KEYCODE_F7, KEYCODE_F7 },
	{ "F8", PINMAME_KEYCODE_F8, KEYCODE_F8 },
	{ "F9", PINMAME_KEYCODE_F9, KEYCODE_F9 },
	{ "F10", PINMAME_KEYCODE_F10, KEYCODE_F10 },
	{ "F11", PINMAME_KEYCODE_F11, KEYCODE_F11 },
	{ "F12", PINMAME_KEYCODE_F12, KEYCODE_F12 },
	{ "ESCAPE", PINMAME_KEYCODE_ESCAPE, KEYCODE_ESC },
	{ "GRAVE ACCENT", PINMAME_KEYCODE_GRAVE_ACCENT, KEYCODE_TILDE },
	{ "MINUS", PINMAME_KEYCODE_MINUS, KEYCODE_MINUS },
	{ "EQUALS", PINMAME_KEYCODE_EQUALS, KEYCODE_EQUALS },
	{ "BACKSPACE", PINMAME_KEYCODE_BACKSPACE, KEYCODE_BACKSPACE },
	{ "TAB", PINMAME_KEYCODE_TAB, KEYCODE_TAB },
	{ "LEFT BRACKET", PINMAME_KEYCODE_LEFT_BRACKET, KEYCODE_OPENBRACE },
	{ "RIGHT BRACKET", PINMAME_KEYCODE_RIGHT_BRACKET, KEYCODE_CLOSEBRACE },
	{ "ENTER", PINMAME_KEYCODE_ENTER, KEYCODE_ENTER },
	{ "SEMICOLON", PINMAME_KEYCODE_SEMICOLON, KEYCODE_COLON },
	{ "QUOTE", PINMAME_KEYCODE_QUOTE, KEYCODE_QUOTE },
	{ "BACKSLASH", PINMAME_KEYCODE_BACKSLASH, KEYCODE_BACKSLASH },
	{ "COMMA", PINMAME_KEYCODE_COMMA, KEYCODE_COMMA },
	{ "PERIOD", PINMAME_KEYCODE_PERIOD, KEYCODE_STOP },
	{ "SLASH", PINMAME_KEYCODE_SLASH, KEYCODE_SLASH },
	{ "SPACE", PINMAME_KEYCODE_SPACE, KEYCODE_SPACE },
	{ "INSERT", PINMAME_KEYCODE_INSERT, KEYCODE_INSERT },
	{ "DELETE", PINMAME_KEYCODE_DELETE, KEYCODE_DEL },
	{ "HOME", PINMAME_KEYCODE_HOME, KEYCODE_HOME },
	{ "END", PINMAME_KEYCODE_END, KEYCODE_END },
	{ "PAGE UP", PINMAME_KEYCODE_PAGE_UP, KEYCODE_PGUP },
	{ "PAGE DOWN", PINMAME_KEYCODE_PAGE_DOWN, KEYCODE_PGDN },
	{ "LEFT", PINMAME_KEYCODE_LEFT, KEYCODE_LEFT },
	{ "RIGHT", PINMAME_KEYCODE_RIGHT, KEYCODE_RIGHT },
	{ "UP", PINMAME_KEYCODE_UP, KEYCODE_UP },
	{ "DOWN", PINMAME_KEYCODE_DOWN, KEYCODE_DOWN },
	{ "KEYPAD DIVIDE", PINMAME_KEYCODE_KEYPAD_DIVIDE, KEYCODE_SLASH_PAD },
	{ "KEYPAD MULTIPLY", PINMAME_KEYCODE_KEYPAD_MULTIPLY, KEYCODE_ASTERISK },
	{ "KEYPAD SUBTRACT", PINMAME_KEYCODE_KEYPAD_SUBTRACT, KEYCODE_MINUS_PAD },
	{ "KEYPAD ADD", PINMAME_KEYCODE_KEYPAD_ADD, KEYCODE_PLUS_PAD },
	{ "KEYPAD ENTER", PINMAME_KEYCODE_KEYPAD_ENTER, KEYCODE_ENTER_PAD },
	{ "PRINT SCREEN", PINMAME_KEYCODE_PRINT_SCREEN, KEYCODE_PRTSCR },
	{ "PAUSE", PINMAME_KEYCODE_PAUSE, KEYCODE_PAUSE },
	{ "LEFT SHIFT", PINMAME_KEYCODE_LEFT_SHIFT, KEYCODE_LSHIFT },
	{ "RIGHT SHIFT", PINMAME_KEYCODE_RIGHT_SHIFT, KEYCODE_RSHIFT },
	{ "LEFT CONTROL", PINMAME_KEYCODE_LEFT_CONTROL, KEYCODE_LCONTROL },
	{ "RIGHT CONTROL", PINMAME_KEYCODE_RIGHT_CONTROL, KEYCODE_RCONTROL },
	{ "LEFT ALT", PINMAME_KEYCODE_LEFT_ALT, KEYCODE_LALT },
	{ "RIGHT ALT", PINMAME_KEYCODE_RIGHT_ALT, KEYCODE_RALT },
	{ "SCROLL LOCK", PINMAME_KEYCODE_SCROLL_LOCK, KEYCODE_SCRLOCK },
	{ "NUM LOCK", PINMAME_KEYCODE_NUM_LOCK, KEYCODE_NUMLOCK },
	{ "CAPS LOCK", PINMAME_KEYCODE_CAPS_LOCK, KEYCODE_CAPSLOCK },
	{ "LEFT SUPER", PINMAME_KEYCODE_LEFT_SUPER, KEYCODE_LWIN },
	{ "RIGHT SUPER", PINMAME_KEYCODE_RIGHT_SUPER, KEYCODE_RWIN },
	{ "MENU", PINMAME_KEYCODE_MENU, KEYCODE_MENU },
	{ nullptr, (PINMAME_KEYCODE)0, 0 }
};

// Controller plugin message support

#include "plugins/ControllerPlugin.h"
#include "PinMAMEPlugin.h"

#include "../ext/nlohmann/json.hpp"
using json = nlohmann::json;

typedef enum StateMappingType {
   LPM_DM_CORE_SOL1,         // srcId = bit mask against coreGlobals.nSolenoids
   LPM_DM_CORE_SOL2,         // srcId = bit mask against coreGlobals.nSolenoids2
   LPM_DM_CORE_CUST_SOL,     // srcId = solenoid number, as published from core_gameData->hw.getSol(srcId) (core_outputs()->custSol)
   LPM_DM_CORE_GI,           // srcId = GI index (note that this is 0 based)
   LPM_DM_CORE_LAMP,         // srcId = lamp index (note that this is 0 based)
   LPM_DM_CORE_MECH,         // srcId = mech index (note that this is 0 based)
   LPM_DM_CUSTOM_MECH_POS,   // srcId = mech index (note that user defined mech start at MECH_MAXMECH/2 = 5)
   LPM_DM_CUSTOM_MECH_SPEED, // srcId = mech index (note that user defined mech start at MECH_MAXMECH/2 = 5)
   LPM_DM_PHYSOUT,           // srcId = physic output index (ee CORE_MODOUT_SOL0, CORE_MODOUT_GI0,...)
   LPM_DM_PHYSOUT_HOLD,      // srcId = index of flipper hold solenoid, which must be followed by the power solenoid
   LPM_DM_CORE_SWITCH,
   LPM_DM_CORE_DIPSWITCH,
   LPM_DM_MEMMAP
} StateMappingType;

typedef struct StateMapping
{
   int srcId;
} StateMapping;

static struct MsgLocals
{
   MsgPluginAPI* msgApi;
   unsigned int endpointId;
   bool registered;
   unsigned int onSaveNVRAMId;

   std::string gameId;
   std::unique_ptr<PinballPlugin::Controller::CtrlItemProvider<ControllerDef>> controllerProvider;

   struct StateGroup
   {
      StateSrcId groupDef;
      std::vector<StateMapping> stateMap;
      std::vector<StateDef> states;
   };
   std::array<StateGroup, PMPI_GROUP_VPM_MECH> stateGroups;
   std::unique_ptr<PinballPlugin::Controller::CtrlItemProvider<StateSrcId>> stateProvider;

   int nSegDisplays; // Number of block displays
   struct SegDisplay
   {
      SegSrcId srcId;
      int sortedSegPos; // Position of first element in sortedSegLayout
      unsigned int segFrameId;
   } segDisplays[16];
   int nSortedSegLayout;
   struct {
      const core_dispLayout* srcLayout;
      int srcType;                        // source CORE_SEGxx after performing conversions
      int displayIndex;                   // Index of this display
      int nElements;                      // Number of elements forming this display
      int elementIndex;                   // Index of this element inside display
      int statePos;                       // Position of state
      SegElementType segType;
   } sortedSegLayout[CORE_SEGCOUNT]; // Sorted individual segment element
   float segLuminances[CORE_SEGCOUNT * 16];
   float segPrevLuminances[CORE_SEGCOUNT * 16];
   std::unique_ptr<PinballPlugin::Controller::CtrlItemProvider<SegSrcId>> segDisplayProvider;

   int nDisplays = 0;
   struct
   {
      DisplaySrcId srcId;
      const core_tLCDLayout* layout;
   } displays[32]; // WPT declares 15 DMD layouts
   std::unique_ptr<PinballPlugin::Controller::CtrlItemProvider<DisplaySrcId>> displayProvider;

   unsigned int onAudioCmdId;
   unsigned int onAudioLegacyCmdId;
   unsigned int onAudioUpdateId;
   unsigned int nAudioChannels;
   std::unique_ptr<AudioUpdateMsg> audioUpdate;
   std::unique_ptr<PinballPlugin::Controller::CtrlItemProvider<AudioSrcId>> audioProvider;

   unsigned int onDmdCmdId;

   unsigned int onConsoleDataId;

   unsigned int onGetMachineStateId;
   unsigned int onReadMemoryId;
   unsigned int onWriteMemoryId;

   struct MemMapState
   {
      std::string group;
      std::string name;
      unsigned int type;
      std::function<void(unsigned int index, void* pResult)> getState;
   };
   char memMapStringBuffer[256];
   std::vector<MemMapState> memMapStates;

   // I/O names gathered from a machine definition provided through PinmameSetGameDef,
   // keyed by state group id (PMPI_GROUP_SOLENOID/GI/LAMP/SWITCH/DIPSWITCH) and mappingId
   std::map<std::pair<uint32_t, uint32_t>, std::string> gameDefStates;
} msgLocals = {};


/******************************************************
 * ComposePath
 ******************************************************/

static char* ComposePath(const char* const path, const char* const file)
{
	const size_t pathLength = strlen(path);
	const size_t fileLength = strlen(file);
	char* const newPath = (char*)malloc(pathLength + fileLength + 4);

	strcpy(newPath, path);
	if (pathLength > 0 && path[pathLength - 1] != '/' && path[pathLength - 1] != '\\')
		strcat(newPath, "/");
	strcat(newPath, file);
	return newPath;
}

/******************************************************
 * CopyPath
 ******************************************************/

static char* CopyPath(const char* const path)
{
	char* const newPath = (char*)malloc(strlen(path) + 1);
	strcpy(newPath, path);
	return newPath;
}

/******************************************************
 * ApplyPath
 ******************************************************/

static void ApplyPath(const PINMAME_FILE_TYPE fileType)
{
	// setPath() takes ownership of the string
	if (_pathOverrides[fileType])
		setPath(_pathTypes[fileType].fileType, CopyPath(_pathOverrides[fileType]));
	else
		setPath(_pathTypes[fileType].fileType, ComposePath(_p_Config ? _p_Config->vpmPath : "", _pathTypes[fileType].defaultFolder));
}

/******************************************************
 * CheckGameAlias
 ******************************************************/

static const char* CheckGameAlias(const char* const romName)
{
	if (!_p_Config || !_p_Config->vpmPath[0])
		return romName;

	char aliasPath[PINMAME_MAX_PATH];
	strcpy(aliasPath, _p_Config->vpmPath);
	const size_t len = strlen(_p_Config->vpmPath);
	if (len > 0 && aliasPath[len - 1] != '/' && aliasPath[len - 1] != '\\')
		strcat(aliasPath, "/");
	strcat(aliasPath, "alias.txt");

	FILE* file = fopen(aliasPath, "r");

	if (file != nullptr) {
		char line[128];
		while (fgets(line, sizeof(line), file)) {
			// Skip lines that start with "#"
			if (line[0] == '#')
				continue;

			char* token = strtok(line, ", ");

			if (token && !strcasecmp(token, romName))
			{
				const char* const alias = strtok(nullptr, " ,\r\n#;'");
				if (!alias)
					continue;
				strcpy(_aliasFromFile, alias);
				fclose(file);
				return _aliasFromFile;
			}
		}
		fclose(file);
	}
	return romName;
}

/******************************************************
 * GetGameNumFromString
 ******************************************************/

static int GetGameNumFromString(const char* const name)
{
	int gameNum = 0;
	const char* gameName = CheckGameAlias(name);

	while (drivers[gameNum]) {
		if (!strcasecmp(drivers[gameNum]->name, gameName))
			break;
		gameNum++;
	}

	if (!drivers[gameNum])
		return -1;

	return gameNum;
}

/* Expand a 5 or 6 bit colour channel to 8 bits, replicating the high bits into the low ones so that the channel maximum maps to 255 */
static inline UINT8 ExpandChannel5To8(const UINT32 v) { return (UINT8)((v << 3) | (v >> 2)); }
static inline UINT8 ExpandChannel6To8(const UINT32 v) { return (UINT8)((v << 2) | (v >> 4)); }

/* 0rrrrrgggggbbbbb to rrrrrggggggbbbbb, the same channel order the 15 bpp arm of the expansion below reads */
static inline UINT16 Pack555To565(const UINT32 c) { return (UINT16)(((c & 0x7fe0) << 1) | ((c >> 4) & 0x20) | (c & 0x1f)); }

/* Pinball 2000's screen is a 15 bpp VIDEO_RGB_DIRECT bitmap, so packed 555. Unrotated, it is
   handed over repacked to 565 instead of expanded to 888. Every other display stays 888 */
static bool IsPacked565Display(const int type)
{
	return ((type & CORE_SEGMASK) == CORE_VIDEO)
		&& !(type & PINMAME_DISPLAY_TYPE_VIDEO_ROT90)
		&& (Machine->drv->video_attributes & VIDEO_RGB_DIRECT)
		&& (Machine->color_depth == 15);
}

/* With a plugin host (PinmameSetMsgAPI, i.e. VPX, which ships with libpinmame) every other video display is handed over
   as b,g,r,a (CTLPI_DISPLAY_FORMAT_SBGRA8888): 32 bit sources pass through as they are and hosts upload it without widening.
   Hosts that only use the C API keep three bytes per pixel */
static bool IsBGRADisplay(const int type)
{
	return ((type & CORE_SEGMASK) == CORE_VIDEO) && !IsPacked565Display(type) && (msgLocals.msgApi != nullptr);
}

/******************************************************
 * UpdatePinmameDisplayBitmap
 ******************************************************/

/* 0x00RRGGBB pixels to r,g,b bytes. Compares with what dst held only until the first difference, then just copies;
   true when a byte changed, or when `changed` already was (it then only copies) */
static bool CopyXRGBToRGB888(UINT8* __restrict dst, const UINT32* __restrict src, const int count, bool changed)
{
	int x = 0;
#if defined(SSE_DISPLAY_OPT)
	/* 16 pixels per step with SSE2 only (no byte shuffle, so sse2neon maps it 1:1 to NEON): swap red and blue, pack each
	   64 bit lane's two pixels to 6 bytes, join both lanes to 12 bytes, then four of those to three full 16 byte stores */
	const __m128i mG = _mm_set1_epi32(0x0000FF00), mR = _mm_set1_epi32(0x00FF0000), mB = _mm_set1_epi32(0x000000FF);
	const __m128i mLo = _mm_set_epi32(0, 0x00FFFFFF, 0, 0x00FFFFFF), mHi = _mm_set_epi32(0x0000FFFF, (int)0xFF000000u, 0x0000FFFF, (int)0xFF000000u);
	const auto pack12 = [&](const UINT32* const s4) { /* 4 pixels to 12 bytes, top 4 bytes zero */
		const __m128i s = _mm_loadu_si128((const __m128i*)s4);
		const __m128i p = _mm_or_si128(_mm_and_si128(s, mG), _mm_or_si128(_mm_and_si128(_mm_slli_epi32(s, 16), mR), _mm_and_si128(_mm_srli_epi32(s, 16), mB)));
		const __m128i l = _mm_or_si128(_mm_and_si128(p, mLo), _mm_and_si128(_mm_srli_epi64(p, 8), mHi));
		return _mm_or_si128(_mm_move_epi64(l), _mm_slli_si128(_mm_srli_si128(l, 8), 6));
	};
	const auto pack48 = [&](const UINT32* const s16, __m128i& o0, __m128i& o1, __m128i& o2) {
		const __m128i v0 = pack12(s16), v1 = pack12(s16 + 4), v2 = pack12(s16 + 8), v3 = pack12(s16 + 12);
		o0 = _mm_or_si128(v0, _mm_slli_si128(v1, 12));
		o1 = _mm_or_si128(_mm_srli_si128(v1, 4), _mm_slli_si128(v2, 8));
		o2 = _mm_or_si128(_mm_srli_si128(v2, 8), _mm_slli_si128(v3, 4));
	};
	__m128i o0, o1, o2;
	for (; !changed && x + 16 <= count; x += 16, dst += 48) {
		pack48(src + x, o0, o1, o2);
		const __m128i d = _mm_or_si128(_mm_xor_si128(_mm_loadu_si128((const __m128i*)dst), o0),
			_mm_or_si128(_mm_xor_si128(_mm_loadu_si128((const __m128i*)(dst + 16)), o1), _mm_xor_si128(_mm_loadu_si128((const __m128i*)(dst + 32)), o2)));
		changed = _mm_movemask_epi8(_mm_cmpeq_epi8(d, _mm_setzero_si128())) != 0xFFFF;
		_mm_storeu_si128((__m128i*)dst, o0);
		_mm_storeu_si128((__m128i*)(dst + 16), o1);
		_mm_storeu_si128((__m128i*)(dst + 32), o2);
	}
	for (; x + 16 <= count; x += 16, dst += 48) {
		pack48(src + x, o0, o1, o2);
		_mm_storeu_si128((__m128i*)dst, o0);
		_mm_storeu_si128((__m128i*)(dst + 16), o1);
		_mm_storeu_si128((__m128i*)(dst + 32), o2);
	}
#endif
	for (; x < count; x++, dst += 3) {
		const UINT32 c = src[x];
		const UINT8 r = (UINT8)(c >> 16), g = (UINT8)(c >> 8), b = (UINT8)c;
		changed |= ((dst[0] ^ r) | (dst[1] ^ g) | (dst[2] ^ b)) != 0;
		dst[0] = r; dst[1] = g; dst[2] = b;
	}
	return changed;
}

/* 0x00RRGGBB pixels to 0xFFRRGGBB, i.e. b,g,r,a bytes on the little endian machines PinMAME runs on. Compares with what
   dst held only until the first difference, then just copies; true when a pixel changed, or when `changed` already was */
static bool CopyXRGBToBGRA(UINT32* __restrict dst, const UINT32* __restrict src, const int count, bool changed)
{
	int x = 0;
#if defined(SSE_DISPLAY_OPT)
	const __m128i alpha = _mm_set1_epi32((int)0xFF000000u);
	for (; !changed && x + 4 <= count; x += 4) {
		const __m128i p = _mm_or_si128(_mm_loadu_si128((const __m128i*)(src + x)), alpha);
		changed = _mm_movemask_epi8(_mm_cmpeq_epi8(_mm_loadu_si128((const __m128i*)(dst + x)), p)) != 0xFFFF;
		_mm_storeu_si128((__m128i*)(dst + x), p);
	}
	for (; x + 4 <= count; x += 4)
		_mm_storeu_si128((__m128i*)(dst + x), _mm_or_si128(_mm_loadu_si128((const __m128i*)(src + x)), alpha));
#endif
	for (; x < count; x++) {
		const UINT32 p = src[x] | 0xFF000000u;
		changed |= dst[x] != p;
		dst[x] = p;
	}
	return changed;
}

static bool UpdatePinmameDisplayBitmap(PinmameDisplay* pDisplay, struct mame_bitmap* p_bitmap, const struct core_dispLayout* coreLayout)
{
	UINT8* __restrict const dst = (UINT8*)pDisplay->pData;
	bool diff = false;
	const int height = pDisplay->layout.height; // layout->start
	const int width = pDisplay->layout.width; // layout->length
	const int rotation = (pDisplay->layout.type & PINMAME_DISPLAY_TYPE_VIDEO_ROT90) ? 1 : 0;
	/* where the layout puts the display on the screen: a video display need not be the only one
	   (Stern SPIKE 1 draws its LCD insert below the DMD) */
	const int top = pDisplay->layout.top, left = pDisplay->layout.left;
	const bool bgra = (pDisplay->layout.depth == 32); /* see IsBGRADisplay() */
	const int bpp = bgra ? 4 : 3;
	const int incr = (rotation == 0) ? bpp : ((rotation == 1) ? height*bpp : -height*bpp);
	/* A VIDEO_RGB_DIRECT screen holds packed colour, not palette indices - reading it through
	   palette_get_color() gives nonsense, and for a 15 bpp bitmap the index runs up to 0x7fff,
	   far past the palette. Machines with a true-colour screen (Pinball 2000's 640x240 among
	   them) therefore need the value unpacked instead of looked up. */
	const int direct = (Machine->drv->video_attributes & VIDEO_RGB_DIRECT) != 0;
	const int depth = p_bitmap->depth;

	/* The renderer drew the same picture as in its previous call (core_video_unchanged): pData still holds it */
	if (coreLayout && core_video_is_unchanged())
		return false;

	/* A layout with a frame function hands its picture over in 32-bit colour, as its source has it, rather than as it is
	   drawn into PinMAME's screen (which may be palette based at 15 bits, e.g. Stern SPIKE 1's colour displays) */
	if (coreLayout && coreLayout->videoFrame && (rotation == 0) && !IsPacked565Display(pDisplay->layout.type)) {
		if (pDisplay->xrgb == nullptr)
			pDisplay->xrgb = (UINT32*)calloc((size_t)width * height, sizeof(UINT32));
		if (pDisplay->xrgb) {
			((ptPinMAMEvideoFrame)coreLayout->videoFrame)(coreLayout, pDisplay->xrgb);
			return bgra ? CopyXRGBToBGRA((UINT32*)dst, pDisplay->xrgb, width * height, false) : CopyXRGBToRGB888(dst, pDisplay->xrgb, width * height, false);
		}
	}

	/* A 32 bpp direct colour screen (VIDEO_NEEDS_6BITS_PER_GUN): whole rows, not read() per pixel */
	if (direct && (depth == 32) && (rotation == 0)) {
		bool changed = false;
		for (int y = 0; y < height; y++) {
			const UINT32* const src = (const UINT32*)p_bitmap->line[top + y] + left;
			changed = bgra ? CopyXRGBToBGRA((UINT32*)dst + (size_t)y * width, src, width, changed) : CopyXRGBToRGB888(dst + (size_t)y * width * 3, src, width, changed);
		}
		return changed;
	}

	/* Fast path for the larger highcolor screen of Pinball 2000 (640x480). Rather
	   than fetch every pixel through the bitmap's read() function pointer and re-test the format per pixel,
	   walk the rows directly - rp_16() is just ((UINT16*)line[y])[x], orientation being baked into the line pointers.
	   The frame is kept packed in 16 bits rather than expanded to 888 - see Pack555To565() */
	if (IsPacked565Display(pDisplay->layout.type)) {
		assert(direct && (depth == 15) && (rotation == 0));
		bool changed = false; /* once a row differs, the rest are only copied, without reading what they held */
#if defined(SSE_DISPLAY_OPT)
		/* Lane wise throughout, so this is the same three terms eight pixels at a time with no shuffling */
		const __m128i m7fe0 = _mm_set1_epi16(0x7fe0), m20 = _mm_set1_epi16(0x0020), m1f = _mm_set1_epi16(0x001f);
		const auto pack8 = [&](const UINT16* const s8) {
			const __m128i v = _mm_loadu_si128((const __m128i*)s8);
			return _mm_or_si128(_mm_slli_epi16(_mm_and_si128(v, m7fe0), 1), _mm_or_si128(_mm_and_si128(_mm_srli_epi16(v, 4), m20), _mm_and_si128(v, m1f)));
		};
#endif
		for (int y = 0; y < height; y++) {
			const UINT16* __restrict const src = (const UINT16*)p_bitmap->line[top + y] + left;
			UINT16* __restrict const row = (UINT16*)dst + (size_t)y * width;
			int x = 0;
#if defined(SSE_DISPLAY_OPT)
			if (!changed) {
				__m128i acc = _mm_setzero_si128();
				for (; x + 8 <= width; x += 8) {
					const __m128i p = pack8(src + x);
					acc = _mm_or_si128(acc, _mm_xor_si128(_mm_loadu_si128((const __m128i*)(row + x)), p));
					_mm_storeu_si128((__m128i*)(row + x), p);
				}
				/* Folded per row rather than kept as a vector across them */
				changed = _mm_movemask_epi8(_mm_cmpeq_epi8(acc, _mm_setzero_si128())) != 0xFFFF;
			}
			else
				for (; x + 8 <= width; x += 8)
					_mm_storeu_si128((__m128i*)(row + x), pack8(src + x));
#endif
			for (; x < width; x++) {
				const UINT16 p = Pack555To565(src[x]);
				changed |= row[x] != p;
				row[x] = p;
			}
		}
		return changed;
	}

	for (int y = 0; y < height; y++) {
		int pos = (rotation == 0) ? y*width : ((rotation == 1) ? (height - 1 - y) : (y + (width - 1)*height));
		pos *= bpp;
		for (int x = 0; x < width; x++,pos+=incr) {
			UINT8 r,g,b;
			if (direct) {
				const UINT32 c = p_bitmap->read(p_bitmap, left + x, top + y);
				if (depth == 32) { r = (c >> 16) & 0xff; g = (c >> 8) & 0xff; b = c & 0xff; } //!! b & r positions correct?
				else if (depth == 16) { r = ExpandChannel5To8((c >> 11) & 0x1f); g = ExpandChannel6To8((c >> 5) & 0x3f); b = ExpandChannel5To8(c & 0x1f); } // RGB565
				else                  { r = ExpandChannel5To8((c >> 10) & 0x1f); g = ExpandChannel5To8((c >> 5) & 0x1f); b = ExpandChannel5To8(c & 0x1f); } // RGB555
			}
			else
				palette_get_color(p_bitmap->read(p_bitmap, left + x, top + y), &r, &g, &b);
			if (bgra) {
				diff |= (dst[pos] != b || dst[pos + 1] != g || dst[pos + 2] != r);
				dst[pos    ] = b;
				dst[pos + 1] = g;
				dst[pos + 2] = r; /* alpha is set to 255 when the buffer is allocated */
				continue;
			}
			diff |= (dst[pos] != r || dst[pos + 1] != g || dst[pos + 2] != b);
			dst[pos    ] = r;
			dst[pos + 1] = g;
			dst[pos + 2] = b;
		}
	}

	/* Optimized implementation but missing rotation support
	if (p_bitmap->depth == 8) {
		for(int j = 0; j < pDisplay->layout.height; j++) {
			const UINT8* __restrict src = (UINT8*)p_bitmap->line[j];
			for(int i=0; i < pDisplay->layout.width; i++) {
				UINT8 r,g,b;
				palette_get_color((*src++),&r,&g,&b);
				if (dst[0] != r || dst[1] != g || dst[2] != b)
					diff = true;
				*(dst++) = r;
				*(dst++) = g;
				*(dst++) = b;
			}
		}
	}
	else if(p_bitmap->depth == 15 || p_bitmap->depth == 16) {
		for(int y = 0; y < pDisplay->layout.height; y++) {
			const UINT16* __restrict src = (UINT16*)p_bitmap->line[y];
			for(int x=0; x < pDisplay->layout.width; x++) {
				UINT8 r,g,b;
				palette_get_color((*src++),&r,&g,&b);
				if (dst[0] != r || dst[1] != g || dst[2] != b)
					diff = true;
				*(dst++) = r;
				*(dst++) = g;
				*(dst++) = b;
			}
		}
	}
	else {
      for(int j = 0; j < pDisplay->layout.height; j++) {
			const UINT32* __restrict src = (UINT32*)p_bitmap->line[j];
			for(int i=0; i < pDisplay->layout.width; i++) {
				UINT8 r,g,b;
				palette_get_color((*src++),&r,&g,&b);
				if (dst[0] != r || dst[1] != g || dst[2] != b)
					diff = true;
				*(dst++) = r;
				*(dst++) = g;
				*(dst++) = b;
			}
		}
	}*/

	return diff;
}

/******************************************************
 * osd_init
 ******************************************************/

extern "C" int osd_init(void)
{
	return 0;
}

/******************************************************
 * osd_get_key_list
 ******************************************************/

extern "C" const struct KeyboardInfo* osd_get_key_list(void)
{
	return (const struct KeyboardInfo*)_keyboardInfo;
}

/******************************************************
 * osd_is_key_pressed
 ******************************************************/

extern "C" int osd_is_key_pressed(const int keycode)
{
	if (_p_Config->fn_IsKeyPressed)
		return (*(_p_Config->fn_IsKeyPressed))((PINMAME_KEYCODE)keycode, _p_userData);

	return 0;
}

/******************************************************
 * osd_readkey_unicode
 ******************************************************/

extern "C" int osd_readkey_unicode(const int flush)
{
	return 0;
}

/******************************************************
 * osd_start_audio_stream
 ******************************************************/

extern "C" int osd_start_audio_stream(const int stereo)
{
   msgLocals.nAudioChannels = stereo ? 2 : 1;

   // float output skips the mixer's INT16 conversion (no clipping at full scale, no dither)
   mixer_set_float_output(_p_Config->audioFormat == PINMAME_AUDIO_FORMAT_FLOAT);

   if (msgLocals.msgApi != nullptr)
   {
      // Number of samples per frame supported by the output, which we suppose to be the default of the machine
      return static_cast<int>(Machine->sample_rate / Machine->drv->frames_per_second);
   }
   else if (_p_Config->cb_OnAudioAvailable)
   {
      memset(&_audioInfo, 0, sizeof(PinmameAudioInfo));
      _audioInfo.format = _p_Config->audioFormat;
      _audioInfo.channels = stereo ? 2 : 1;
      _audioInfo.sampleRate = Machine->sample_rate;
      _audioInfo.framesPerSecond = Machine->drv->frames_per_second;
      _audioInfo.samplesPerFrame = (int)(Machine->sample_rate / Machine->drv->frames_per_second);
      _audioInfo.bufferSize = PINMAME_ACCUMULATOR_SAMPLES * 2;

      return (*(_p_Config->cb_OnAudioAvailable))(&_audioInfo, _p_userData);
   }
   else
   {
      return 0;
   }
}

/******************************************************
 * osd_update_audio_stream
 ******************************************************/

extern "C" int osd_update_audio_stream(INT16* p_buffer)
{
   if (msgLocals.registered)
   {
      // Sound disabled (sample rate 0): nothing to stream. Sending empty 0 Hz updates makes the host
      // try (and fail) to open an audio stream on every frame.
      if (Machine->sample_rate == 0)
         return 0;

      const int samplesThisFrame = mixer_samples_this_frame();
      const bool isFloat = _p_Config->audioFormat == PINMAME_AUDIO_FORMAT_FLOAT;

      // Data are only valid in the context of the call, we need to copy the data to feed them on the message thread.
      AudioUpdateMsg* audioUpdate = new AudioUpdateMsg();
      audioUpdate->volume = 1.0f;
      audioUpdate->sourceId = { msgLocals.endpointId, 0 }; // Source is always tied to endpoint
      audioUpdate->streamId = { msgLocals.endpointId, 0 }; // Single stream source
      audioUpdate->channelFormat = (msgLocals.nAudioChannels == 1) ? CTLPI_AUDIO_FORMAT_CHANNEL_MONO : CTLPI_AUDIO_FORMAT_CHANNEL_STEREO;
      audioUpdate->sampleFormat = isFloat ? CTLPI_AUDIO_FORMAT_SAMPLE_FLOAT : CTLPI_AUDIO_FORMAT_SAMPLE_INT16;
      audioUpdate->sampleRate = Machine->sample_rate;
      audioUpdate->bufferSize = samplesThisFrame * (isFloat ? (int)sizeof(float) : (int)sizeof(INT16)) * msgLocals.nAudioChannels;
      audioUpdate->buffer = new uint8_t[audioUpdate->bufferSize];
      memcpy(audioUpdate->buffer, isFloat ? static_cast<const void*>(mixer_float_buffer()) : static_cast<const void*>(p_buffer), audioUpdate->bufferSize);

      msgLocals.msgApi->RunOnMainThread(msgLocals.endpointId, 0, [](void* userData) {
         AudioUpdateMsg* msg = static_cast<AudioUpdateMsg*>(userData);
         msgLocals.msgApi->BroadcastMsg(msgLocals.endpointId, msgLocals.onAudioUpdateId, msg);
         delete[] msg->buffer;
         delete msg;
         }, audioUpdate);

      // Number of samples processed by the output, which we suppose to be the default of the machine (different from the callback size that can goes down to 0 when silent)
      return static_cast<int>(Machine->sample_rate / Machine->drv->frames_per_second);
   }
   else if (_p_Config->cb_OnAudioUpdated)
   {
      const int samplesThisFrame = mixer_samples_this_frame();

      if (_p_Config->audioFormat == PINMAME_AUDIO_FORMAT_INT16)
         return (*(_p_Config->cb_OnAudioUpdated))((void*)p_buffer, samplesThisFrame, _p_userData);

      memcpy(_audioData, mixer_float_buffer(), samplesThisFrame * _audioInfo.channels * sizeof(float));

      return (*(_p_Config->cb_OnAudioUpdated))((void*)_audioData, samplesThisFrame, _p_userData);
   }
   else
   {
      return 0;
   }
}

/******************************************************
 * osd_stop_audio_stream
 ******************************************************/

extern "C" void osd_stop_audio_stream(void)
{
}

/******************************************************
 * osd_sound_enable
 ******************************************************/

extern "C" void osd_sound_enable(int enable)
{
}

/******************************************************
 * osd_set_mastervolume
 ******************************************************/

extern "C" void osd_set_mastervolume(int attenuation)
{
}

/******************************************************
 * osd_get_mastervolume
 ******************************************************/

extern "C" int osd_get_mastervolume(void)
{
	return 0;
}

/******************************************************
 * osd_exit
 ******************************************************/

extern "C" void osd_exit(void)
{
}

/******************************************************
 * libpinmame_time_to_quit
 ******************************************************/

extern "C" int libpinmame_time_to_quit(void)
{
	return _timeToQuit;
}

/******************************************************
 * libpinmame_update_display
 ******************************************************/

extern "C" int libpinmame_needs_update_display() { return _p_Config->cb_OnDisplayUpdated != nullptr; }

extern "C" void libpinmame_update_display(const struct core_dispLayout* layout, void* p_data)
{
	// If layout is null, update the custom DMD generated from alphanumeric segment displays
	int index = layout == nullptr ? ((int)_displays.size() - 1) : layout->index;
	PinmameDisplay* pDisplay = _displays[index];
	if ((pDisplay->layout.type & CORE_SEGMASK) == CORE_VIDEO) {
		const bool changed = UpdatePinmameDisplayBitmap(pDisplay, (mame_bitmap*)p_data, layout);
		if (changed)
			pDisplay->frameId++;
		if (_p_Config->cb_OnDisplayUpdated)
			(*(_p_Config->cb_OnDisplayUpdated))(index, changed ? pDisplay->pData : nullptr, &pDisplay->layout, _p_userData);
	}
	else if (_p_Config->cb_OnDisplayUpdated) {
		if ((pDisplay->layout.type & CORE_SEGMASK) == CORE_DMD) {
			if (memcmp(pDisplay->pData, p_data, pDisplay->size)) {
				memcpy(pDisplay->pData, p_data, pDisplay->size);
				pDisplay->frameId++;
				(*(_p_Config->cb_OnDisplayUpdated))(index, pDisplay->pData, &pDisplay->layout, _p_userData);
			}
			else
				(*(_p_Config->cb_OnDisplayUpdated))(index, nullptr, &pDisplay->layout, _p_userData);
		}
		else
		{
			if (memcmp(pDisplay->pData, p_data, pDisplay->size)) {
				memcpy(pDisplay->pData, p_data, pDisplay->size);
				pDisplay->frameId++;
				(*(_p_Config->cb_OnDisplayUpdated))(index, pDisplay->pData, &pDisplay->layout, _p_userData);
			}
			else
				(*(_p_Config->cb_OnDisplayUpdated))(index, nullptr, &pDisplay->layout, _p_userData);
		}
	}
}

/******************************************************
 * libpinmame_snd_cmd_log
 ******************************************************/

static void OnSoundCommand(void* userData)
{
   PinMAMEChildBoardEventMsg* msg = static_cast<PinMAMEChildBoardEventMsg*>(userData);
	if (msgLocals.msgApi != nullptr && msgLocals.registered)
		msgLocals.msgApi->BroadcastMsg(msgLocals.endpointId, msgLocals.onAudioCmdId, msg);
	delete msg;
}

static void OnLegacySoundCommand(void* userData)
{
   PinMAMEChildBoardEventMsg* msg = static_cast<PinMAMEChildBoardEventMsg*>(userData);
	if (msgLocals.msgApi != nullptr && msgLocals.registered)
		msgLocals.msgApi->BroadcastMsg(msgLocals.endpointId, msgLocals.onAudioLegacyCmdId, msg);
	delete msg;
}

// Where the command comes from (src, SND_CMD_*, see snd_cmd.h) and whether the board logs its old data writes for the
// old packs (legacyBoard, SNDBRD_DATALOG_LEGACY) go to the message listeners, as alt_sound_handle needs them to take the
// stream a pack was made for (new_sound_commands). The SND_CMD_LEGACY writes only go out as OnAudioLegacyCmd, so
// that a listener that doesn't know about them doesn't play them next to the driver's own commands, and the C callback
// is not called for them, for the same reason.
extern "C" void libpinmame_snd_cmd_log(int boardNo, int cmd, int src, int legacyBoard)
{
	const bool legacy = (src == SND_CMD_LEGACY);

	if (!legacy && _p_Config->cb_OnSoundCommand)
		(*(_p_Config->cb_OnSoundCommand))(boardNo, cmd, _p_userData);

	if (msgLocals.msgApi != nullptr && msgLocals.registered)
	{
      PinMAMEChildBoardEventMsg* msg = new PinMAMEChildBoardEventMsg();
		msg->boardNo = static_cast<unsigned int>(boardNo);
		msg->cmd = static_cast<unsigned int>(cmd);
		msg->src = static_cast<unsigned int>(src);
		msg->legacyBoard = legacyBoard ? 1u : 0u;
		msgLocals.msgApi->RunOnMainThread(msgLocals.endpointId, 0, legacy ? OnLegacySoundCommand : OnSoundCommand, msg);
	}
}

/******************************************************
 * libpinmame_forward_console_data
 ******************************************************/

static void OnConsoleDataCommand(void* userData)
{
   PinMAMEConsoleDataMsg* msg = static_cast<PinMAMEConsoleDataMsg*>(userData);
   if (msgLocals.msgApi != nullptr && msgLocals.registered)
      msgLocals.msgApi->BroadcastMsg(msgLocals.endpointId, msgLocals.onConsoleDataId, msg);
   
   delete[] msg->data;
   delete msg;
}

extern "C" void libpinmame_forward_console_data(void* p_data, int size)
{
	if (_p_Config->cb_OnConsoleDataUpdated)
   	(*(_p_Config->cb_OnConsoleDataUpdated))(p_data, size, _p_userData);

   if (p_data != nullptr && size > 0 && msgLocals.msgApi != nullptr && msgLocals.registered)
   {
      auto* pending = new PinMAMEConsoleDataMsg();
      pending->size = static_cast<uint32_t>(size);
      auto* data = new uint8_t[pending->size];
      memcpy(data, p_data, pending->size);
      pending->data = data;
      msgLocals.msgApi->RunOnMainThread(msgLocals.endpointId, 0, OnConsoleDataCommand, pending);
   }
}

///////////////////////////////////////////////////////////////////////////////
// NVRAM autosave
//
// MAME writes NVRAM exactly once: mame.c loads it before cpu_run() and writes it
// after cpu_run() returns. A host that ends without unwinding -- an appliance
// switched off at the mains, a crash, a session killed by the window manager --
// therefore loses the entire session, which on a pinball machine means the high
// scores, the audits, and whatever the operator just changed in the service menu.
//
// This writes it while the machine runs, and it does so on the emulation thread.
// That is not a precaution, it is the whole difficulty: producing the image means
// calling the driver's own nvram_handler, and the emulated CPU must not be part
// way through writing NVRAM when that happens. So PinmameSaveNVRAM() posts a
// request and waits, and the emulation thread serves it from
// libpinmame_nvram_tick() between frames.
//
// The same reasoning is why change detection lives here rather than in the host.
// Noticing a change also means running the handler, so a host polling
// PinmameGetChangedNVRAM() for it would reintroduce exactly the race this avoids.
// Instead the host states a policy -- do not write unless NVRAM has been still
// for this long -- and this side decides whether it is met. A host can then ask
// on a plain timer: nothing is written while a game is being played, because
// NVRAM does not go quiet for long enough, and nothing is written at all when
// nothing has changed.

// Defined further down, with the other logging shims.
extern "C" void libpinmame_log_error(const char* format, ...);

namespace {

// Long enough that a frame or two of jitter never costs a save, short enough that
// a host asking on its way out is not left hanging on a wedged emulation thread.
constexpr uint32_t NVRAM_SAVE_DEFAULT_TIMEOUT_MS = 2000;

// How often the emulation thread looks at NVRAM. Each look runs the driver's
// nvram_handler, so it is not free; half a second is finer than any idle window a
// host will ask about and small enough to disappear beside a frame.
constexpr int NVRAM_SAMPLE_INTERVAL_FRAMES = 30;

struct NvramSaveState
{
   std::mutex mutex;
   std::condition_variable done;

   // The pending request, and the answer to it.
   bool requested = false;
   uint32_t minIdleMs = 0;
   bool completed = false;
   PINMAME_NVRAM_SAVE_RESULT result = PINMAME_NVRAM_NOT_RUNNING;

   // Emulation thread only, so deliberately unguarded.
   int framesUntilSample = 0;
   std::vector<uint8_t> lastSeen;
   std::vector<uint8_t> lastSaved;
   uint64_t changedAtMs = 0;
   bool haveSeen = false;
   bool haveSaved = false;
};

NvramSaveState _nvramSave;

uint64_t NvramNowMs()
{
   using namespace std::chrono;
   return (uint64_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// The NVRAM image, exactly as the driver would have written it on exit.
//
// The handler is given a RAM_FILE, so it writes into memory instead of to disk
// through the same mame_fwrite calls it would use either way. The bytes are
// therefore identical to what mame.c's on-exit save produces, which is what lets
// the write below bypass mame_fopen without changing the file's format.
bool ReadNvramImage(std::vector<uint8_t>& out)
{
   if (!(Machine && Machine->drv && Machine->drv->nvram_handler))
      return false;

   mame_file* nvram_file = (mame_file*)malloc(sizeof(mame_file));
   if (!nvram_file)
      return false;
   memset(nvram_file, 0, sizeof(mame_file));
   nvram_file->type = RAM_FILE;
   (*Machine->drv->nvram_handler)(nvram_file, 1);

   if (nvram_file->offset == 0 || nvram_file->data == NULL) {
      mame_fclose(nvram_file);
      return false;
   }

   out.assign(nvram_file->data, nvram_file->data + nvram_file->offset);
   mame_fclose(nvram_file);
   return true;
}

// Replace <nvram dir>/<game>.nv with these bytes, or leave it as it was.
//
// The replacing is fileio.c's job: it owns where files live, and it already has
// the platform's headers. All that is decided here is the name.
bool WriteNvramImage(const std::vector<uint8_t>& image)
{
   if (!(Machine && Machine->gamedrv && Machine->gamedrv->name))
      return false;

   const std::string name = std::string(Machine->gamedrv->name) + ".nv";
   if (libpinmame_write_file_atomically(FILETYPE_NVRAM, name.c_str(), image.data(), image.size()))
      return true;

   libpinmame_log_error("NVRAM save: could not write %s", name.c_str());
   return false;
}

// Emulation thread. Sample NVRAM, note when it last moved, and answer a caller.
void ServiceNvramSave()
{
   if (_nvramSave.framesUntilSample > 0)
      _nvramSave.framesUntilSample--;

   bool wanted;
   uint32_t minIdleMs;
   {
      const std::lock_guard lock(_nvramSave.mutex);
      wanted = _nvramSave.requested && !_nvramSave.completed;
      minIdleMs = _nvramSave.minIdleMs;
   }

   // Nothing to answer and not yet time to look: the common case, and it has to
   // cost nothing, because this runs on every frame of every game.
   if (!wanted && _nvramSave.framesUntilSample > 0)
      return;

   std::vector<uint8_t> image;
   const bool haveImage = ReadNvramImage(image);
   const uint64_t nowMs = NvramNowMs();

   if (haveImage) {
      _nvramSave.framesUntilSample = NVRAM_SAMPLE_INTERVAL_FRAMES;
      if (!_nvramSave.haveSeen || _nvramSave.lastSeen != image) {
         _nvramSave.lastSeen = image;
         _nvramSave.haveSeen = true;
         _nvramSave.changedAtMs = nowMs;
      }
   }

   if (!wanted)
      return;

   PINMAME_NVRAM_SAVE_RESULT result;
   if (!haveImage)
      result = PINMAME_NVRAM_NOT_RUNNING;
   else if (_nvramSave.haveSaved && _nvramSave.lastSaved == image)
      result = PINMAME_NVRAM_UNCHANGED;
   else if (minIdleMs != 0 && nowMs - _nvramSave.changedAtMs < minIdleMs)
      result = PINMAME_NVRAM_NOT_SETTLED;
   else if (!WriteNvramImage(image))
      result = PINMAME_NVRAM_WRITE_FAILED;
   else {
      _nvramSave.lastSaved = image;
      _nvramSave.haveSaved = true;
      result = PINMAME_NVRAM_SAVED;
   }

   {
      const std::lock_guard lock(_nvramSave.mutex);
      _nvramSave.completed = true;
      _nvramSave.result = result;
   }
   _nvramSave.done.notify_all();
}

// A machine is starting or stopping. Forget everything about the last one, and
// let go of anyone waiting -- after state 3 no frame will serve them.
void ResetNvramSave(bool cancelPending)
{
   {
      const std::lock_guard lock(_nvramSave.mutex);
      if (cancelPending && _nvramSave.requested && !_nvramSave.completed) {
         _nvramSave.completed = true;
         _nvramSave.result = PINMAME_NVRAM_NOT_RUNNING;
      }
   }
   _nvramSave.done.notify_all();

   _nvramSave.framesUntilSample = 0;
   _nvramSave.lastSeen.clear();
   _nvramSave.lastSaved.clear();
   _nvramSave.haveSeen = false;
   _nvramSave.haveSaved = false;
   _nvramSave.changedAtMs = 0;
}

}

// Called once per frame from osd_update_video_and_audio, on the emulation thread,
// which the pause loop in usrintrf.c keeps calling while paused -- so a request
// that arrives while an operator has the machine paused is served straight away,
// and with the CPU stopped that is the safest moment there is.
extern "C" void libpinmame_nvram_tick(void)
{
   ServiceNvramSave();
}

/******************************************************
 * PinmameSaveNVRAM
 ******************************************************/

PINMAMEAPI PINMAME_NVRAM_SAVE_RESULT PinmameSaveNVRAM(const uint32_t minIdleMs, const uint32_t timeoutMs)
{
   // The shared lock keeps the machine from tearing down underneath the request,
   // as every other API call does. The cost is that a stop arriving now waits for
   // this call to return, which is why the wait is bounded and why state 3
   // answers anyone still waiting rather than leaving them to time out.
   const std::shared_lock stateLock(_stateMutex);
   if (!IsEmulationRunning())
      return PINMAME_NVRAM_NOT_RUNNING;
   if (!(Machine && Machine->drv && Machine->drv->nvram_handler))
      return PINMAME_NVRAM_NOT_RUNNING;

   std::unique_lock lock(_nvramSave.mutex);
   // One at a time. A second caller would otherwise overwrite the first's policy
   // and both would read the same answer, which is not the answer either asked for.
   if (_nvramSave.requested)
      return PINMAME_NVRAM_TIMEOUT;

   _nvramSave.requested = true;
   _nvramSave.completed = false;
   _nvramSave.minIdleMs = minIdleMs;
   _nvramSave.result = PINMAME_NVRAM_TIMEOUT;

   const uint32_t waitMs = timeoutMs != 0 ? timeoutMs : NVRAM_SAVE_DEFAULT_TIMEOUT_MS;
   _nvramSave.done.wait_for(lock, std::chrono::milliseconds(waitMs), [] { return _nvramSave.completed; });

   const PINMAME_NVRAM_SAVE_RESULT result = _nvramSave.completed ? _nvramSave.result : PINMAME_NVRAM_TIMEOUT;
   _nvramSave.requested = false;
   _nvramSave.completed = false;
   return result;
}

/******************************************************
 * OnStateChange
 ******************************************************/
static void OnGameStart(void*);
static void OnGameEnd(void*);
extern "C" void OnStateChange(const int state)
{
   if (_isRunning == state)
      return;

   {
      // Not held for the callbacks below: they may call the API, or wait for the main thread
      const std::unique_lock lock(_stateMutex);
      _isRunning = state;
   }

   // A new machine must not inherit the last one's NVRAM baseline, or its first
   // save would be judged against another game's bytes. Stopping also answers
   // anyone waiting on a save: no further frame will come to serve them.
   if (state == 1 || state == 3)
      ResetNvramSave(state == 3);

   if (msgLocals.msgApi != NULL)
   {
      switch (state)
      {
      case 2: // Starting, just wait to be started, nothing to do
         break;
      case 1: // Running
         msgLocals.msgApi->RunOnMainThread(msgLocals.endpointId, 0, OnGameStart, nullptr);
         break;
      case 3: // Stopping, it is invalid to call PinMAME emulation state
      {
         // Stopping is supposed to happen as a consequence of a stop request, so we should never end here in a registered state
         assert(!msgLocals.registered);
         if (msgLocals.registered)
            msgLocals.msgApi->RunOnMainThread(msgLocals.endpointId, -1, [](void* userData) { OnGameEnd(nullptr); }, nullptr);
         break;
      }
      case 0: // Stopped
         break;
      }
   }
	if (_p_Config->cb_OnStateUpdated)
		(*(_p_Config->cb_OnStateUpdated))(state, _p_userData);

	if (state == 1)
	{
		int displayCount = 0;
		bool hasDMDOrVideo = false;
		for (const struct core_dispLayout * layout = core_gameData->lcdLayout, * parent_layout = nullptr; layout->length || (parent_layout && parent_layout->length); layout += 1) {
			if (layout->length == 0) { // Recursive import
				layout = parent_layout;
				parent_layout = nullptr;
			}
			if (layout->type == CORE_IMPORT) {
				assert(parent_layout == nullptr); // IMPORT of IMPORT is not currently supported as it is not used by any driver so far
				parent_layout = layout + 1;
				layout = layout->importedLayout - 1;
				continue;
			}
			hasDMDOrVideo |= (layout->type == CORE_VIDEO) || ((layout->type & CORE_DMD) == CORE_DMD);
			if (displayCount <= layout->index)
				displayCount = layout->index + 1;
		}
		// Reserve one extra slot unconditionally.
		// Using hasDMDOrVideo as the gate is wrong here: segment-only games also create an extra
		// synthetic 128x32 DMD below, so they need one additional display slot as well.
		displayCount++;
		_displays.resize(displayCount);

		for (const struct core_dispLayout* layout = core_gameData->lcdLayout, * parent_layout = nullptr; layout->length || (parent_layout && parent_layout->length); layout += 1) {
			if (layout->length == 0) { // Recursive import
				layout = parent_layout;
				parent_layout = nullptr;
			}
			if ((layout->type & CORE_SEGMASK) == CORE_IMPORT) {
				assert(parent_layout == nullptr); // IMPORT of IMPORT is not currently supported as it is not used by any driver so far
				parent_layout = layout + 1;
				layout = layout->importedLayout - 1;
				continue;
			}

			PinmameDisplay* pDisplay = new PinmameDisplay();
			memset(pDisplay, 0, sizeof(PinmameDisplay));
			pDisplay->layout.type = (PINMAME_DISPLAY_TYPE)layout->type;
			pDisplay->layout.top = layout->top;
			pDisplay->layout.left = layout->left;
			if ((layout->type & CORE_SEGMASK) == CORE_VIDEO) {
				const bool packed565 = IsPacked565Display(layout->type);
				const bool bgra = IsBGRADisplay(layout->type);
				pDisplay->layout.width = layout->length;
				pDisplay->layout.height = layout->start;
				/* Consumers of cb_OnDisplayUpdated have to read depth to know how the frame is packed: 16 is 5.6.5 in a UINT16 per pixel,
				   24 three bytes per pixel (r,g,b), 32 four (b,g,r,a) */
				pDisplay->layout.depth = packed565 ? 16 : bgra ? 32 : 24;
				pDisplay->size = pDisplay->layout.width * pDisplay->layout.height * (packed565 ? 2 : bgra ? 4 : 3);
			}
			else if ((layout->type & CORE_SEGMASK) == CORE_DMD) {
				pDisplay->layout.width = layout->length;
				pDisplay->layout.height = layout->start;
				const int shade_16_enabled = (core_gameData->gen & (GEN_SAM | GEN_SPA | GEN_ALVG | GEN_ALVG_DMD2 | GEN_GTS3 | GEN_PINHECK | GEN_SPIKE1)) != 0; // pinHeck: the raw DMD's 16 levels
				pDisplay->layout.depth = shade_16_enabled ? 4 : 2;
				pDisplay->size = pDisplay->layout.width * pDisplay->layout.height;
			}
			else {
				pDisplay->layout.length = layout->length;
				pDisplay->size = pDisplay->layout.length * sizeof(UINT16);
			}
			pDisplay->pData = malloc(pDisplay->size);
			memset(pDisplay->pData, 0, pDisplay->size);
			if (((layout->type & CORE_SEGMASK) == CORE_VIDEO) && (pDisplay->layout.depth == 32)) /* opaque black: the updates only write b,g,r */
				for (int i = 0; i < pDisplay->size / 4; i++)
					((UINT32*)pDisplay->pData)[i] = 0xFF000000u;

			_displays[layout->index] = pDisplay;

			if (_p_Config->cb_OnDisplayAvailable)
				(*(_p_Config->cb_OnDisplayAvailable))(layout->index, displayCount, &pDisplay->layout, _p_userData);
		}
		// Additional DMD generated from segment data
		if (!hasDMDOrVideo)
		{
			PinmameDisplay* pDisplay = new PinmameDisplay();
			memset(pDisplay, 0, sizeof(PinmameDisplay));
			pDisplay->layout.type = PINMAME_DISPLAY_TYPE_DMD;
			pDisplay->layout.top = 0;
			pDisplay->layout.left = 0;
			pDisplay->layout.width = 128;
			pDisplay->layout.height = 32;
			pDisplay->layout.depth = 2;
			pDisplay->size = pDisplay->layout.width * pDisplay->layout.height;
			pDisplay->pData = malloc(pDisplay->size);
			memset(pDisplay->pData, 0, pDisplay->size);
			_displays[displayCount - 1] = pDisplay;
			if (_p_Config->cb_OnDisplayAvailable)
				(*(_p_Config->cb_OnDisplayAvailable))(displayCount - 1, displayCount, &pDisplay->layout, _p_userData);
		}
	}
}

/******************************************************
 * OnSolenoid
 ******************************************************/

extern "C" void OnSolenoid(const int solenoid, const int state)
{
	if (!_p_Config->cb_OnSolenoidUpdated)
		return;

	PinmameSolenoidState solenoidState;
	solenoidState.solNo = solenoid;
	solenoidState.state = state;

	(*(_p_Config->cb_OnSolenoidUpdated))(&solenoidState, _p_userData);
}

/******************************************************
 * libpinmame_log_info
 ******************************************************/

extern "C" void libpinmame_log_info(const char* format, ...)
{
	if (!_p_Config || !_p_Config->cb_OnLogMessage)
		return;

	va_list args;
	va_start(args, format);
	(*(_p_Config->cb_OnLogMessage))(PINMAME_LOG_LEVEL_INFO, format, args, _p_userData);
	va_end(args);
}

/******************************************************
 * libpinmame_log_error
 ******************************************************/

extern "C" void libpinmame_log_error(const char* format, ...)
{
	if (!_p_Config || !_p_Config->cb_OnLogMessage)
		return;

	va_list args;
	va_start(args, format);
	(*(_p_Config->cb_OnLogMessage))(PINMAME_LOG_LEVEL_ERROR, format, args, _p_userData);
	va_end(args);
}

/******************************************************
 * libpinmame_update_mech
 ******************************************************/

extern "C" void libpinmame_update_mech(const int mechNo, mech_tMechData* p_mechData)
{
	int speed = p_mechData->speed / p_mechData->ret;

	if (_mechInit[mechNo]) {
		if (_mechInfo[mechNo].pos != p_mechData->pos || _mechInfo[mechNo].speed != speed) {
			_mechInfo[mechNo].pos = p_mechData->pos;
			_mechInfo[mechNo].speed = speed;

			if (!_p_Config->cb_OnMechUpdated)
				return;

			if (g_fHandleMechanics == 0)
				(*(_p_Config->cb_OnMechUpdated))(mechNo - (MECH_MAXMECH / 2) + 1, &_mechInfo[mechNo], _p_userData);
			else
				(*(_p_Config->cb_OnMechUpdated))(mechNo, &_mechInfo[mechNo], _p_userData);
		}
	}
	else {
		_mechInit[mechNo] = 1;

		_mechInfo[mechNo].type = p_mechData->type;
		_mechInfo[mechNo].length = p_mechData->length;
		_mechInfo[mechNo].steps = p_mechData->steps;
		
		_mechInfo[mechNo].pos = p_mechData->pos;
		_mechInfo[mechNo].speed = speed;

		if (!_p_Config->cb_OnMechAvailable)
			return;

		if (g_fHandleMechanics == 0)
			(*(_p_Config->cb_OnMechAvailable))(mechNo - (MECH_MAXMECH / 2) + 1, &_mechInfo[mechNo], _p_userData);
		else
			(*(_p_Config->cb_OnMechAvailable))(mechNo, &_mechInfo[mechNo], _p_userData);
	}
}

/******************************************************
 * StartGame
 ******************************************************/

static int StartGame(const int gameNum)
{
	memset(_mechInit, 0, sizeof(_mechInit));
	memset(_mechInfo, 0, sizeof(_mechInfo));

	_gameThreadId = std::this_thread::get_id();

	if (core_inputlog_open(gameNum, _recordName, _playbackName))
		libpinmame_log_error("StartGame(): cannot open %s.inp", _playbackName[0] ? _playbackName : _recordName);

	const int err = run_game(gameNum);

	core_inputlog_close();

	OnStateChange(0);

	_gameThreadId = std::thread::id();

	return err;
}

/******************************************************
 * PinmameGetGame
 ******************************************************/

PINMAMEAPI PINMAME_STATUS PinmameGetGame(const char* const p_name, PinmameGameCallback callback, void* const p_userData)
{
	if (!_p_Config)
		return PINMAME_STATUS_CONFIG_NOT_SET;

	const int gameNum = GetGameNumFromString(p_name);

	if (gameNum < 0)
		return PINMAME_STATUS_GAME_NOT_FOUND;

	PinmameGame game;
	memset(&game, 0, sizeof(PinmameGame));

	game.name = drivers[gameNum]->name;
	if (drivers[gameNum]->clone_of)
		game.clone_of = drivers[gameNum]->clone_of->name;
	game.description = drivers[gameNum]->description;
	game.year = drivers[gameNum]->year;
	game.manufacturer = drivers[gameNum]->manufacturer;
	game.flags = drivers[gameNum]->flags;
	game.found = RomsetMissing(gameNum) == 0;

	if (callback)
		(*callback)(&game, p_userData);

	return PINMAME_STATUS_OK;
}

/******************************************************
 * PinmameGetGames
 ******************************************************/

PINMAMEAPI PINMAME_STATUS PinmameGetGames(PinmameGameCallback callback, void* const p_userData)
{
	if (!_p_Config)
		return PINMAME_STATUS_CONFIG_NOT_SET;

	int gameNum = 0;

	while (drivers[gameNum]) {
		PinmameGame game;
		memset(&game, 0, sizeof(PinmameGame));

		game.name = drivers[gameNum]->name;
		if (drivers[gameNum]->clone_of)
			game.clone_of = drivers[gameNum]->clone_of->name;
		game.description = drivers[gameNum]->description;
		game.year = drivers[gameNum]->year;
		game.manufacturer = drivers[gameNum]->manufacturer;
		game.flags = drivers[gameNum]->flags;
		game.found = RomsetMissing(gameNum) == 0;

		if (callback)
			(*callback)(&game, p_userData);

		gameNum++;
	}

	return PINMAME_STATUS_OK;
}

/******************************************************
 * GetChecksumFromHash
 *
 * Extracts the CRC32 from a MAME hash data string
 * ("c:<crc32>#s:<sha1>#m:<md5>#f:<flags>"), 0 when it
 * doesn't hold one
 ******************************************************/

static uint32_t GetChecksumFromHash(const char* const p_hash)
{
	unsigned int checksum = 0;
	if (p_hash && *p_hash)
		sscanf(p_hash, "c:%x", &checksum);
	return checksum;
}

/******************************************************
 * FillExpectedRomData
 *
 * Fills a PinmameRom with the values a ROM file entry is
 * expected to have, mirroring VPinMAME's CRom::Init
 ******************************************************/

static void FillExpectedRomData(PinmameRom* const p_rom, const struct RomModule* const region, const struct RomModule* const rom)
{
	p_rom->name = ROM_GETNAME(rom);
	p_rom->flags = ROMREGION_GETFLAGS(region);
	p_rom->expLength = 0;
	for (const struct RomModule* chunk = rom_first_chunk(rom); chunk; chunk = rom_next_chunk(chunk))
		p_rom->expLength += ROM_GETLENGTH(chunk);
	p_rom->expChecksum = GetChecksumFromHash(ROM_GETHASHDATA(rom));
}

/******************************************************
 * PinmameGetGameRoms
 ******************************************************/

PINMAMEAPI PINMAME_STATUS PinmameGetGameRoms(const char* const p_name, PinmameRomCallback callback, void* const p_userData)
{
	if (!_p_Config)
		return PINMAME_STATUS_CONFIG_NOT_SET;

	const int gameNum = GetGameNumFromString(p_name);

	if (gameNum < 0)
		return PINMAME_STATUS_GAME_NOT_FOUND;

	for (const struct RomModule* region = rom_first_region(drivers[gameNum]); region; region = rom_next_region(region))
		for (const struct RomModule* rom = rom_first_file(region); rom; rom = rom_next_file(rom))
		{
			PinmameRom romInfo;
			memset(&romInfo, 0, sizeof(PinmameRom));
			FillExpectedRomData(&romInfo, region, rom);

			if (callback)
				(*callback)(&romInfo, p_userData);
		}

	return PINMAME_STATUS_OK;
}

/******************************************************
 * PinmameAuditGameRom
 ******************************************************/

PINMAMEAPI PINMAME_STATUS PinmameAuditGameRom(const char* const p_gameName, const char* const p_romName, const int strict, PinmameRom* const p_rom)
{
	if (!_p_Config)
		return PINMAME_STATUS_CONFIG_NOT_SET;

	if (!p_rom || !p_romName)
		return PINMAME_STATUS_ROM_NOT_FOUND;

	const int gameNum = GetGameNumFromString(p_gameName);

	if (gameNum < 0)
		return PINMAME_STATUS_GAME_NOT_FOUND;

	const struct GameDriver* const gamedrv = drivers[gameNum];

	const struct RomModule* region = nullptr;
	const struct RomModule* rom = nullptr;
	for (const struct RomModule* r = rom_first_region(gamedrv); r && !rom; r = rom_next_region(r))
		for (const struct RomModule* file = rom_first_file(r); file; file = rom_next_file(file))
			if (!strcasecmp(ROM_GETNAME(file), p_romName))
			{
				region = r;
				rom = file;
				break;
			}

	if (!rom)
		return PINMAME_STATUS_ROM_NOT_FOUND;

	// Keep the caller's checksum so it can be used to distinguish a never found ROM from a lost one
	const uint32_t previousChecksum = p_rom->checksum;
	FillExpectedRomData(p_rom, region, rom);

	// Locate and checksum the file, falling back on the clone's romset (same as VPinMAME's CRom::Audit)
	char hash[256];
	strncpy(hash, strict ? "" : ROM_GETHASHDATA(rom), sizeof(hash) - 1);
	hash[sizeof(hash) - 1] = 0;
	const struct GameDriver* drv = gamedrv;
	int err;
	do
	{
		err = mame_fchecksum(drv->name, p_rom->name, &p_rom->length, hash);
		drv = drv->clone_of;
	} while (err && drv);

	if (err)
	{
		/* not found, and it's not good anyway / not found while it was */
		p_rom->state = !previousChecksum ? PINMAME_ROM_STATE_NOT_AVAILABLE : PINMAME_ROM_STATE_NOT_FOUND;
	}
	else
	{
		p_rom->checksum = GetChecksumFromHash(hash);

		if (p_rom->expLength != p_rom->length)
			p_rom->state = PINMAME_ROM_STATE_LENGTH_MISMATCH;
		else if (p_rom->expChecksum != p_rom->checksum)
		{
			if (!p_rom->expChecksum)
				p_rom->state = PINMAME_ROM_STATE_NEED_DUMP; // found but not known to be dumped
			else if (p_rom->checksum == BADCRC(p_rom->expChecksum))
				p_rom->state = PINMAME_ROM_STATE_NEED_REDUMP;
			else
				p_rom->state = PINMAME_ROM_STATE_BAD_CHECKSUM;
		}
		else
			p_rom->state = PINMAME_ROM_STATE_OK;
	}

	return PINMAME_STATUS_OK;
}

/******************************************************
 * PinmameIsGameRomsetAvailable
 ******************************************************/

PINMAMEAPI int PinmameIsGameRomsetAvailable(const char* const p_name)
{
	if (!_p_Config)
		return 0;

	const int gameNum = GetGameNumFromString(p_name);

	if (gameNum < 0)
		return 0;

	const struct GameDriver* const gamedrv = drivers[gameNum];

	if (!mame_faccess(gamedrv->name, FILETYPE_ROM))
	{
		/* if the game is a clone, check for parent */
		if (!gamedrv->clone_of || !mame_faccess(gamedrv->clone_of->name, FILETYPE_ROM))
			return 0;
	}

	return 1;
}

/******************************************************
 * PinmameSetConfig
 ******************************************************/

PINMAMEAPI void PinmameSetConfig(const PinmameConfig* const p_config)
{
	if (!_p_Config)
		_p_Config = (PinmameConfig*)malloc(sizeof(PinmameConfig));

	memcpy(_p_Config, p_config, sizeof(PinmameConfig));

	libpinmame_log_info("PinmameSetConfig(): sampleRate=%d, vpmPath=%s", _p_Config->sampleRate, _p_Config->vpmPath);

	memset(&options, 0, sizeof(options));

	options.samplerate = _p_Config->sampleRate;
	options.skip_gameinfo = 1;
	options.skip_disclaimer = 1;
	// Enable the AT91 JIT (SAM games via sam.c, DE/Whitestar AT91 sound boards via desound.c;
	// 1 = default address range). Only effective in builds that compile a JIT in
	options.at91jit = 1;

	// keeps the paths set with PinmameSetPath()
	for (int fileType = 0; fileType < PINMAME_FILE_TYPE_COUNT; fileType++)
		ApplyPath((PINMAME_FILE_TYPE)fileType);
	setPath(FILETYPE_INPUTLOG, ComposePath(_p_Config->vpmPath, "inp"));
	setPath(FILETYPE_MEMCARD, ComposePath(_p_Config->vpmPath, "memcard"));
	setPath(FILETYPE_STATE, ComposePath(_p_Config->vpmPath, "sta"));

	throttle = 1;
	autoframeskip = 0;
	allow_sleep = 1;
}

/******************************************************
 * PinmameSetPath
 ******************************************************/

PINMAMEAPI PINMAME_STATUS PinmameSetPath(const PINMAME_FILE_TYPE fileType, const char* const p_path)
{
	if ((int)fileType < 0 || (int)fileType >= PINMAME_FILE_TYPE_COUNT) {
		libpinmame_log_error("PinmameSetPath(): unknown file type %d", (int)fileType);
		return PINMAME_STATUS_FILE_TYPE_INVALID;
	}

	// the game thread reads the paths whenever it opens a file
	if (_isRunning) {
		libpinmame_log_error("PinmameSetPath(): cannot change paths while a game is running");
		return PINMAME_STATUS_GAME_ALREADY_RUNNING;
	}

	free(_pathOverrides[fileType]);
	_pathOverrides[fileType] = (p_path && p_path[0]) ? CopyPath(p_path) : nullptr;

	ApplyPath(fileType);

	libpinmame_log_info("PinmameSetPath(): fileType=%d, path=%s", (int)fileType, getPath(_pathTypes[fileType].fileType));

	return PINMAME_STATUS_OK;
}

/******************************************************
 * PinmameGetPath
 ******************************************************/

PINMAMEAPI const char* PinmameGetPath(const PINMAME_FILE_TYPE fileType)
{
	if ((int)fileType < 0 || (int)fileType >= PINMAME_FILE_TYPE_COUNT)
		return nullptr;

	return getPath(_pathTypes[fileType].fileType);
}

/******************************************************
 * PinmameGetCheat
 ******************************************************/

PINMAMEAPI int PinmameGetCheat()
{
	return options.cheat;
}

/******************************************************
 * PinmameSetCheat
 ******************************************************/

PINMAMEAPI void PinmameSetCheat(const int cheat)
{
	options.cheat = cheat;
}

/******************************************************
 * PinmameSetRecord
 ******************************************************/

PINMAMEAPI PINMAME_STATUS PinmameSetRecord(const char* const p_name)
{
	if (_isRunning)
		return PINMAME_STATUS_GAME_ALREADY_RUNNING;

	snprintf(_recordName, sizeof(_recordName), "%s", p_name ? p_name : "");
	return PINMAME_STATUS_OK;
}

/******************************************************
 * PinmameSetPlayback
 ******************************************************/

PINMAMEAPI PINMAME_STATUS PinmameSetPlayback(const char* const p_name)
{
	if (_isRunning)
		return PINMAME_STATUS_GAME_ALREADY_RUNNING;

	snprintf(_playbackName, sizeof(_playbackName), "%s", p_name ? p_name : "");
	return PINMAME_STATUS_OK;
}

/******************************************************
 * PinmameGetHandleKeyboard
 ******************************************************/

PINMAMEAPI int PinmameGetHandleKeyboard()
{
	return g_fHandleKeyboard;
}

/******************************************************
 * PinmameSetHandleKeyboard
 ******************************************************/

PINMAMEAPI void PinmameSetHandleKeyboard(const int handleKeyboard)
{
	g_fHandleKeyboard = handleKeyboard ? 1 : 0;
}

/******************************************************
 * PinmameGetHandleMechanics
 ******************************************************/

PINMAMEAPI int PinmameGetHandleMechanics()
{
	return g_fHandleMechanics;
}

/******************************************************
 * PinmameSetHandleMechanics
 ******************************************************/

PINMAMEAPI void PinmameSetHandleMechanics(const int handleMechanics)
{
	g_fHandleMechanics = handleMechanics;
}

/******************************************************
 * PinmameSetDmdMode
 ******************************************************/

PINMAMEAPI void PinmameSetDmdMode(const PINMAME_DMD_MODE dmdMode)
{
	g_fDmdMode = dmdMode;
}

/******************************************************
 * PinmameGetDmdMode
 ******************************************************/

PINMAMEAPI PINMAME_DMD_MODE PinmameGetDmdMode()
{
	return g_fDmdMode;
}

/******************************************************
 * PinmameRun
 ******************************************************/

PINMAMEAPI PINMAME_STATUS PinmameRun(const char* const p_name)
{
	if (!_p_Config)
		return PINMAME_STATUS_CONFIG_NOT_SET;

	if (_isRunning)
		return PINMAME_STATUS_GAME_ALREADY_RUNNING;

	const int gameNum = GetGameNumFromString(p_name);

	if (gameNum < 0)
		return PINMAME_STATUS_GAME_NOT_FOUND;

	strncpy(g_szGameName, p_name, sizeof(g_szGameName) - 1);
	g_szGameName[sizeof(g_szGameName) - 1] = '\0';

	msgLocals.gameId = std::string("pinmame::") + p_name;

	OnStateChange(2); // Starting state (in between stopped and started)

	vp_init();
	_nvramInit = 0; // like VPM on a game change: the first PinmameGetChangedNVRAM only takes the new baseline

	_p_gameThread = new std::thread(StartGame, gameNum);

	return PINMAME_STATUS_OK;
}

/******************************************************
 * PinmameIsRunning
 ******************************************************/

PINMAMEAPI int PinmameIsRunning()
{
	return _isRunning;
}

/******************************************************
 * PinmameReset
 ******************************************************/

PINMAMEAPI PINMAME_STATUS PinmameReset()
{
	const std::shared_lock lock(_stateMutex);
	if (!IsEmulationRunning())
		return PINMAME_STATUS_EMULATOR_NOT_RUNNING;

	machine_reset();

	return PINMAME_STATUS_OK;
}

/******************************************************
 * PinmamePause
 ******************************************************/

PINMAMEAPI PINMAME_STATUS PinmamePause(const int pause)
{
	const std::shared_lock lock(_stateMutex);
	if (!IsEmulationRunning())
		return PINMAME_STATUS_EMULATOR_NOT_RUNNING;

	g_fPause = pause;

	return PINMAME_STATUS_OK;
}

/******************************************************
 * PinmameIsPaused
 ******************************************************/

PINMAMEAPI int PinmameIsPaused()
{
	return g_fPause;
}

/******************************************************
 * PinmameStop
 ******************************************************/

PINMAMEAPI void PinmameStop()
{
   OnGameEnd(nullptr);

	if (!_p_gameThread) {
		if (_isRunning) {
			libpinmame_log_error("PinmameStop(): run state is %d but game thread handle is null; forcing stopped state.", _isRunning.load());
			OnStateChange(0);
		}
		return;
	}

	g_fPause = 0;
	_timeToQuit = 1;

	_p_gameThread->join();

	delete _p_gameThread;
	_p_gameThread = nullptr;

	_timeToQuit = 0;

	for (PinmameDisplay* pDisplay : _displays) {
		if (pDisplay && pDisplay->pData)
			free(pDisplay->pData);
		if (pDisplay && pDisplay->xrgb)
			free(pDisplay->xrgb);

		delete pDisplay;
	}

	_displays.clear();

	if (_isRunning) {
		libpinmame_log_error("PinmameStop(): game thread joined but run state is %d; forcing stopped state.", _isRunning.load());
		OnStateChange(0);
	}
}

/******************************************************
 * PinmameGetHardwareGen
 ******************************************************/

PINMAMEAPI PINMAME_HARDWARE_GEN PinmameGetHardwareGen()
{
	const std::shared_lock lock(_stateMutex);
	const UINT64 hardwareGen = IsEmulationRunning() ? core_gameData->gen : 0;
	return (PINMAME_HARDWARE_GEN)hardwareGen;
}

/******************************************************
 * PinmameGetSwitch
 ******************************************************/

PINMAMEAPI int PinmameGetSwitch(const int swNo)
{
	const std::shared_lock lock(_stateMutex);
	return IsEmulationRunning() ? vp_getSwitch(swNo) : 0;
}

/******************************************************
 * PinmameSetSwitch
 ******************************************************/

PINMAMEAPI void PinmameSetSwitch(const int swNo, const int state)
{
	const std::shared_lock lock(_stateMutex);
	if (!IsEmulationRunning())
		return;

	vp_putSwitch(swNo, state ? 1 : 0);
}

/******************************************************
 * PinmameSetSwitches
 ******************************************************/

PINMAMEAPI void PinmameSetSwitches(const PinmameSwitchState* const p_states, const int numSwitches)
{
	const std::shared_lock lock(_stateMutex);
	if (!IsEmulationRunning())
		return;

	for (int i = 0; i < numSwitches; ++i)
		vp_putSwitch(p_states[i].swNo, p_states[i].state ? 1 : 0);
}

/******************************************************
 * PinmameGetSolenoidMask
 ******************************************************/

PINMAMEAPI uint32_t PinmameGetSolenoidMask(const int low)
{
	return vp_getSolMask(low);
}

/******************************************************
 * PinmameSetSolenoidMask
 ******************************************************/

PINMAMEAPI void PinmameSetSolenoidMask(const int low, const uint32_t mask)
{
	vp_setSolMask(low, mask);
}

/******************************************************
 * PinmameGetModOutputType
 ******************************************************/

PINMAMEAPI PINMAME_MOD_OUTPUT_TYPE PinmameGetModOutputType(const int output, const int no)
{
	return (PINMAME_MOD_OUTPUT_TYPE)vp_getModOutputType(output, no);
}

/******************************************************
 * PinmameSetModOutputType
 ******************************************************/

PINMAMEAPI void PinmameSetModOutputType(const int output, const int no, const PINMAME_MOD_OUTPUT_TYPE type)
{
	vp_setModOutputType(output, no, (int)type);
}

/******************************************************
 * PinmameSetTimeFence
 ******************************************************/

PINMAMEAPI void PinmameSetTimeFence(const double timeInS)
{
	vp_setTimeFence(timeInS);
}

/******************************************************
 * PinmameGetMaxSolenoids
 ******************************************************/

PINMAMEAPI int PinmameGetMaxSolenoids()
{
	return CORE_MODOUT_SOL_MAX;
}

/******************************************************
 * PinmameGetSolenoid
 ******************************************************/

PINMAMEAPI int PinmameGetSolenoid(const int solNo)
{
	const std::shared_lock lock(_stateMutex);
	if (!IsEmulationRunning() || solNo < 1 || solNo > CORE_MODOUT_SOL_MAX)
		return 0;

	// Like VPM: core_getSol may read other outputs than solNo - 1 (29-48, driver getSol like Tommy's blinder motor)
	core_update_pwm_solenoids();

	return vp_getSolenoid(solNo);
}

/******************************************************
 * PinmameGetChangedSolenoids
 ******************************************************/

PINMAMEAPI int PinmameGetChangedSolenoids(PinmameSolenoidState* const p_changedStates)
{
	const std::shared_lock lock(_stateMutex);
	if (!IsEmulationRunning())
		return -1;

	core_update_pwm_solenoids();

	vp_tChgSols chgSols;
	const int count = vp_getChangedSolenoids(chgSols);
	if (count > 0)
		memcpy(p_changedStates, chgSols, count * sizeof(PinmameSolenoidState));
	return count;
}

/******************************************************
 * PinmameGetMaxLamps
 ******************************************************/

PINMAMEAPI int PinmameGetMaxLamps()
{
	return CORE_MODOUT_LAMP_MAX;
}

/******************************************************
 * PinmameGetLamp
 ******************************************************/

PINMAMEAPI int PinmameGetLamp(const int lampNo)
{
	const std::shared_lock lock(_stateMutex);
	if (!IsEmulationRunning())
		return 0;

	core_update_pwm_lamps();

	return vp_getLamp(lampNo);
}

/******************************************************
 * PinmameGetChangedLamps
 ******************************************************/

PINMAMEAPI int PinmameGetChangedLamps(PinmameLampState* const p_changedStates)
{
	const std::shared_lock lock(_stateMutex);
	if (!IsEmulationRunning())
		return -1;

	core_update_pwm_lamps();

	vp_tChgLamps chgLamps;
	const int count = vp_getChangedLamps(chgLamps);
	if (count > 0)
		memcpy(p_changedStates, chgLamps, count * sizeof(PinmameLampState));
	return count;
}

/******************************************************
 * PinmameGetMaxGIs
 ******************************************************/

PINMAMEAPI int PinmameGetMaxGIs()
{
	return CORE_MODOUT_GI_MAX;
}

/******************************************************
 * PinmameGetGI
 ******************************************************/

PINMAMEAPI int PinmameGetGI(const int giNo)
{
	const std::shared_lock lock(_stateMutex);
	if (!IsEmulationRunning())
		return 0;

	core_update_pwm_gis();

	return vp_getGI(giNo);
}

/******************************************************
 * PinmameGetChangedGIs
 ******************************************************/

PINMAMEAPI int PinmameGetChangedGIs(PinmameGIState* const p_changedStates)
{
	const std::shared_lock lock(_stateMutex);
	if (!IsEmulationRunning())
		return -1;

	core_update_pwm_gis();

	vp_tChgGIs chgGIs;
	const int count = vp_getChangedGI(chgGIs);
	if (count > 0)
		memcpy(p_changedStates, chgGIs, count * sizeof(PinmameGIState));
	return count;
}

/******************************************************
 * PinmameGetMaxLEDs
 ******************************************************/

PINMAMEAPI int PinmameGetMaxLEDs()
{
	return CORE_MODOUT_SEG_MAX;
}

/******************************************************
 * PinmameGetChangedLEDs
 ******************************************************/

PINMAMEAPI int PinmameGetChangedLEDs(const uint64_t mask, const uint64_t mask2, PinmameLEDState* const p_changedStates)
{
	const std::shared_lock lock(_stateMutex);
	if (!IsEmulationRunning())
		return -1;

	core_update_pwm_segments();

	vp_tChgLED chgLEDs;
	const int count = vp_getChangedLEDs(chgLEDs, mask, mask2);
	if (count > 0)
		memcpy(p_changedStates, chgLEDs, count * sizeof(PinmameLEDState));
	return count;
}

/******************************************************
 * PinmameGetMaxMechs
 ******************************************************/

PINMAMEAPI int PinmameGetMaxMechs()
{
	return (MECH_MAXMECH / 2);
}

/******************************************************
 * PinmameGetMech
 ******************************************************/

PINMAMEAPI int PinmameGetMech(const int mechNo)
{
	const std::shared_lock lock(_stateMutex);
	return IsEmulationRunning() ? vp_getMech(mechNo) : 0;
}

/******************************************************
 * PinmameSetMech
 ******************************************************/

PINMAMEAPI PINMAME_STATUS PinmameSetMech(const int mechNo, const PinmameMechConfig* const p_mechConfig)
{
   // Note that g_fHandleMechanics is also used with negative value to request a reset that will turn back to 0 after the reset is done. So we only check for > 0 here (see BOP for example).
	if (g_fHandleMechanics > 0)
		return PINMAME_STATUS_MECH_HANDLE_MECHANICS;

	if (mechNo < 1 || mechNo > (MECH_MAXMECH / 2))
		return PINMAME_STATUS_MECH_NO_INVALID;

	mech_tInitData mechInitData;
	memset(&mechInitData, 0, sizeof(mech_tInitData));

	if (p_mechConfig) {
		mechInitData.type = p_mechConfig->type;

		mechInitData.sol1 = p_mechConfig->sol1;
		mechInitData.sol2 = p_mechConfig->sol2;

		mechInitData.length = p_mechConfig->length;
		mechInitData.steps = p_mechConfig->steps;
		mechInitData.initialpos = p_mechConfig->initialPos;

		mechInitData.type = (mechInitData.type & 0xff0001ff) | MECH_ACC(p_mechConfig->acc);
		mechInitData.type = (mechInitData.type & 0x00ffffff) | MECH_RET(p_mechConfig->ret);

		for (int index = 0; index < PINMAME_MAX_MECHSW; index++) {
			mechInitData.sw[index].swNo = p_mechConfig->sw[index].swNo;
			mechInitData.sw[index].startPos = p_mechConfig->sw[index].startPos;
			mechInitData.sw[index].endPos = p_mechConfig->sw[index].endPos;
			mechInitData.sw[index].pulse = p_mechConfig->sw[index].pulse;
		}
	}

	core_host_mech_add((MECH_MAXMECH / 2) + mechNo - 1, &mechInitData);

	return PINMAME_STATUS_OK;
}

/******************************************************
 * PinmameGetMaxSoundCommands
 ******************************************************/

PINMAMEAPI int PinmameGetMaxSoundCommands()
{
	return MAX_CMD_LOG;
}

/******************************************************
 * PinmameGetNewSoundCommands
 ******************************************************/

PINMAMEAPI int PinmameGetNewSoundCommands(PinmameSoundCommand* const p_newCommands)
{
	const std::shared_lock lock(_stateMutex);
	if (!IsEmulationRunning())
		return -1;

	vp_tChgSound chgSounds;
	const int count = vp_getNewSoundCommands(chgSounds);
	if (count > 0)
		memcpy(p_newCommands, chgSounds, count * sizeof(PinmameSoundCommand));
	return count;
}

/******************************************************
 * PinmameGetDIP
 ******************************************************/

PINMAMEAPI int PinmameGetDIP(const int dipBank)
{
	const std::shared_lock lock(_stateMutex);
	return IsEmulationRunning() ? vp_getDIP(dipBank) : 0;
}

/******************************************************
 * PinmameSetDIP
 ******************************************************/

PINMAMEAPI void PinmameSetDIP(const int dipBank, const int value)
{
	const std::shared_lock lock(_stateMutex);
	if (!IsEmulationRunning())
		return;

	vp_setDIP(dipBank, value);
}

/******************************************************
 * PinmameGetMaxNVRAM
 ******************************************************/

PINMAMEAPI int PinmameGetMaxNVRAM()
{
	return CORE_MAXNVRAM;
}

/******************************************************
 * PinmameGetNVRAM
 ******************************************************/

PINMAMEAPI int PinmameGetNVRAM(PinmameNVRAMState* const p_nvramStates)
{
	const std::shared_lock lock(_stateMutex);
	if (!IsEmulationRunning())
		return -1;

	if (!(Machine && Machine->drv && Machine->drv->nvram_handler))
		return -1;

	mame_file* nvram_file = (mame_file*)malloc(sizeof(mame_file));
	memset(nvram_file, 0, sizeof(mame_file));
	nvram_file->type = RAM_FILE;
	(*Machine->drv->nvram_handler)(nvram_file, 1);

	if (nvram_file->offset == 0) {
		mame_fclose(nvram_file);
		return -1;
	}

	int size = std::min((int)nvram_file->offset, (int)CORE_MAXNVRAM);
	for (int i = 0; i < size; ++i) {
		p_nvramStates[i].nvramNo = i;
		p_nvramStates[i].currStat = nvram_file->data[i];
		p_nvramStates[i].oldStat = 0;
	}

	mame_fclose(nvram_file);

	return size;
}

/******************************************************
 * PinmameGetChangedNVRAM
 ******************************************************/

PINMAMEAPI int PinmameGetChangedNVRAM(PinmameNVRAMState* const p_nvramStates)
{
	const std::shared_lock lock(_stateMutex);
	if (!IsEmulationRunning())
		return -1;

	if (!(Machine && Machine->drv && Machine->drv->nvram_handler))
		return -1;

	mame_file* nvram_file = (mame_file*)malloc(sizeof(mame_file));
	memset(nvram_file, 0, sizeof(mame_file));
	nvram_file->type = RAM_FILE;
	(*Machine->drv->nvram_handler)(nvram_file, 1);

	if (nvram_file->offset == 0) {
		mame_fclose(nvram_file);
		return -1;
	}

	int count = 0;
	int size = std::min((int)nvram_file->offset, (int)CORE_MAXNVRAM);

	if (_nvramInit == 0) {
		memcpy(_nvram, nvram_file->data, size);
		_nvramInit = 1;
	}
	else {
		for (int i = 0; i < size; ++i) {
			if (_nvram[i] != nvram_file->data[i]) {
				p_nvramStates[count].nvramNo = i;
				p_nvramStates[count].currStat = nvram_file->data[i];
				p_nvramStates[count].oldStat = _nvram[i];
				count++;

				_nvram[i] = nvram_file->data[i];
			}
		}
	}

	mame_fclose(nvram_file);

	return count;
}

/******************************************************
 * PinmameReadMainCPUByte
 ******************************************************/

PINMAMEAPI int PinmameReadMainCPUByte(const uint32_t address, uint8_t* const p_value)
{
	return PinmameReadMainCPUMemory(address, p_value, 1);
}

/* Where the main CPU reads an address from: the read table first, which follows banks (Williams
   System 7 reads 0x0000-0x00FF from a bank onto 0x1000, and the region image holds nothing there),
   then the region image, for RAM a handler serves. */
static const uint8_t* MainCPUReadBase(const uint32_t address)
{
	const uint8_t* const p_memory = static_cast<const uint8_t*>(memory_get_read_ptr(0, address));
	return p_memory ? p_memory : static_cast<const uint8_t*>(memory_find_base(0, address));
}

/* A NULL from memory_get_read_ptr() means the read table holds a handler rather than
   a direct pointer, not that the address is unreadable at all, se.c routes all of
   Whitestar/Sega main RAM through ram_r. memory_find_base() has no bounds check. */

static int ReadThroughRamBase(const uint32_t address, uint8_t* const p_buffer, const int size)
{
	const size_t regionLength = memory_region_length(REGION_CPU1);
	if (address >= regionLength)
	{
		return 0;
	}

	const uint8_t* const p_base = static_cast<const uint8_t*>(memory_find_base(0, address));
	if (p_base == nullptr)
	{
		return 0;
	}

	const int available = (int)std::min((size_t)size, regionLength - address);
	memcpy(p_buffer, p_base, available);

	return available;
}

/******************************************************
 * PinmameReadMainCPUMemory
 ******************************************************/

PINMAMEAPI int PinmameReadMainCPUMemory(const uint32_t address, uint8_t* const p_buffer, const int size)
{
	const std::shared_lock lock(_stateMutex);
	if (!IsEmulationRunning() || p_buffer == nullptr || size <= 0)
	{
		return 0;
	}

	for (int i = 0; i < size; i++)
	{
		uint8_t* p_memory = static_cast<uint8_t*>(memory_get_read_ptr(0, address + i));
		if (p_memory == nullptr)
		{
			return i > 0 ? i : ReadThroughRamBase(address, p_buffer, size);
		}

		p_buffer[i] = *p_memory;
	}

	return size;
}

/******************************************************
 * PinmameWriteMainCPUMemory
 ******************************************************/

extern "C" void time_fence_post(void);

namespace {

struct PendingWrite
{
	const PinMAMEWriteMemoryOp* ops;
	uint32_t count;
	bool done;
};

std::mutex g_writeMutex;
std::condition_variable g_writeCv;
std::vector<PendingWrite*> g_writeQueue;

} /* anonymous namespace */

/* Dispatched through the memory map rather than a pointer from memory_get_write_ptr(),
   because write handlers carry platform semantics a pointer write would bypass: WPC
   gates CMOS on a protection register, early Bally stores only the high nibble,
   Gottlieb System 80 mirrors each byte to 32 addresses. Applying a whole batch here
   means the machine cannot run between the ops of one request. The CPU context is
   installed once for the batch rather than per byte. */

static void ApplyWrites(const std::vector<PendingWrite*>& batch)
{
	cpuintrf_push_context(0);

	for (const PendingWrite* w : batch)
	{
		for (uint32_t op = 0; op < w->count; op++)
		{
			for (uint32_t i = 0; i < w->ops[op].size; i++)
			{
				cpunum_write_byte(0, w->ops[op].address + i, w->ops[op].data[i]);
			}
		}
	}

	cpuintrf_pop_context();
}

/* Called once per frame from osd_update_video_and_audio(), on the emulation thread. */
extern "C" void libpinmame_drain_pending_writes(void)
{
	static std::vector<PendingWrite*> batch;   /* static, so the queue keeps its capacity */

	{
		std::lock_guard<std::mutex> lock(g_writeMutex);
		if (g_writeQueue.empty())
		{
			return;
		}
		batch.swap(g_writeQueue);
	}

	ApplyWrites(batch);

	{
		std::lock_guard<std::mutex> lock(g_writeMutex);
		for (PendingWrite* w : batch)
		{
			w->done = true;
		}
	}

	batch.clear();
	g_writeCv.notify_all();
}

static bool SubmitWrite(const PinMAMEWriteMemoryOp* const ops, const uint32_t count)
{
	PendingWrite w { ops, count, false };

	/* Already on the emulation thread: apply directly rather than waiting for our own drain. */
	if (std::this_thread::get_id() == _gameThreadId.load())
	{
		ApplyWrites({ &w });
		return true;
	}

	std::unique_lock<std::mutex> lock(g_writeMutex);
	g_writeQueue.push_back(&w);

	/* The emulator may be parked at the time fence, which only this caller's thread advances:
	   wake it so it applies the write there instead of waiting for a fence that cannot come. */
	time_fence_post();

	/* Bounded, so a stalled or paused emulator cannot hang the caller. */
	if (g_writeCv.wait_for(lock, std::chrono::milliseconds(250), [&w] { return w.done; }))
		return true;

	/* Still queued: withdraw it, and nothing is applied. */
	if (std::erase(g_writeQueue, &w) != 0)
		return false;

	/* Already taken by the drain, which is applying it from w and the caller's ops on the
	   emulation thread: wait for it to finish, so neither is released while in use, and
	   report it applied, because it is. The drain is running, so this wait is short. */
	g_writeCv.wait(lock, [&w] { return w.done; });
	return true;
}

/* Like every other API call, only in run state 1 and under the shared lock: the game thread cannot leave state 1
   (and tear down) while a write is queued or applied, a state change waits at most for SubmitWrite's bounded wait.
   Nothing is applied unless all ops lie within the main CPU's address space (no wrapping through the address mask). */
static bool WriteMemory(const PinMAMEWriteMemoryOp* const ops, const uint32_t count)
{
	const std::shared_lock lock(_stateMutex);
	if (!IsEmulationRunning())
	{
		return false;
	}

	const uint64_t addressSpace = (uint64_t)cpunum_address_mask(0) + 1;
	for (uint32_t op = 0; op < count; op++)
	{
		if (ops[op].size && (ops[op].data == nullptr || (uint64_t)ops[op].address + ops[op].size > addressSpace))
		{
			return false;
		}
	}

	return SubmitWrite(ops, count);
}

PINMAMEAPI int PinmameWriteMainCPUMemory(const uint32_t address, const uint8_t* const p_buffer, const int size)
{
	if (p_buffer == nullptr || size <= 0)
	{
		return 0;
	}

	const PinMAMEWriteMemoryOp op { address, (uint32_t)size, p_buffer };

	return WriteMemory(&op, 1) ? size : 0;
}

/******************************************************
 * PinmameGetRawMemoryRegion
 ******************************************************/

PINMAMEAPI const uint8_t* PinmameGetRawMemoryRegion(const int region)
{
	const std::shared_lock lock(_stateMutex);
	return IsEmulationRunning() ? memory_region(region) : nullptr;
}

/******************************************************
 * PinmameGetRawMemoryRegionLength
 ******************************************************/

PINMAMEAPI size_t PinmameGetRawMemoryRegionLength(const int region)
{
	const std::shared_lock lock(_stateMutex);
	return IsEmulationRunning() ? memory_region_length(region) : 0;
}

/******************************************************
 * PinmameSetUserData
 ******************************************************/

PINMAMEAPI void PinmameSetUserData(void* const p_userData)
{
	_p_userData = (void*)p_userData;
}


///////////////////////////////////////////////////////////////////////////////////////////////////
//
// PinmameSetMsgAPI and Core MsgAPI implementation
//

static void OnGetMachineState(const unsigned int eventId, void* userData, void* msgData)
{
   const std::shared_lock lock(_stateMutex);
   if (!IsEmulationRunning())
      return;

   auto msg = static_cast<PinMAMEMachineStateMsg*>(msgData);
   msg->game = g_szGameName;
   msg->rom = Machine->gamedrv->name;
   msg->hardwareGen = core_gameData->gen;
}

static void OnReadMemory(const unsigned int eventId, void* userData, void* msgData)
{
   if (!IsEmulationRunning())
      return;

   auto msg = static_cast<PinMAMEReadMemoryMsg*>(msgData);
   if (msg->version != 1 || msg->data == nullptr || msg->size == 0)
      return;

   msg->read = PinmameReadMainCPUMemory(msg->address, msg->data, (int)msg->size);
}

static void OnSaveNVRAM(const unsigned int eventId, void* userData, void* msgData)
{
   auto msg = static_cast<PinMAMESaveNVRAMMsg*>(msgData);
   if (msg->version != 1)
      return;

   // Runs on the sender's thread, like every other message handler here. That is
   // exactly why it cannot write anything itself: PinmameSaveNVRAM hands the work
   // to the emulation thread and waits for it.
   msg->result = PinmameSaveNVRAM(msg->minIdleMs, msg->timeoutMs);
}

static void OnWriteMemory(const unsigned int eventId, void* userData, void* msgData)
{
   auto msg = static_cast<PinMAMEWriteMemoryMsg*>(msgData);
   if (msg->version != 1)
      return;

   msg->applied = 0;
   if (msg->ops == nullptr || msg->count == 0)
      return;

   msg->applied = WriteMemory(msg->ops, msg->count) ? msg->count : 0;
}

///////////////////////////////////////////////////////////////////////////////////////////////////
// Device states

INLINE uint8_t saturatedByte(float v) { return static_cast<uint8_t>(255.0f * (v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v)); }

// The getters read the outputs the emulation thread published (core_outputs), never the state the drivers are changing
static void GetSolenoid1State(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   *static_cast<float*>(pResult) = (core_outputs()->solenoids & srcId) != 0 ? 1.f : 0.f;
}
static void GetSolenoid1VPMState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   *static_cast<uint8_t*>(pResult) = (core_outputs()->solenoids & srcId) != 0 ? 1 : 0;
}
static void GetSolenoid2State(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   *static_cast<float*>(pResult) = (core_outputs()->solenoids2 & srcId) != 0 ? 1.f : 0.f;
}
static void GetSolenoid2VPMState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   *static_cast<uint8_t*>(pResult) = (core_outputs()->solenoids2 & srcId) != 0 ? 1 : 0;
}
static void GetFlipperSolenoid2VPMState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   *static_cast<uint8_t*>(pResult) = (core_outputs()->solenoids2 & srcId) != 0 ? 0xFF : 0;
}
static void GetCustomSolenoidState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   // TODO core_gameData->hw.getSol is supposed to return 0..255, but this would need to be checked on each driver
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   *static_cast<float*>(pResult) = (srcId <= CORE_MODOUT_SOL_MAX ? static_cast<float>(core_outputs()->custSol[srcId]) : 0.f) / 255.f;
}
static void GetCustomSolenoidVPMState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   *static_cast<uint8_t*>(pResult) = srcId <= CORE_MODOUT_SOL_MAX ? static_cast<uint8_t>(core_outputs()->custSol[srcId]) : 0;
}
static void GetLampState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   *static_cast<float*>(pResult) = ((core_outputs()->lampMatrix[srcId / 8] >> (srcId % 8)) & 0x01) != 0 ? 1.f : 0.f;
}
static void GetLampVPMState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   *static_cast<uint8_t*>(pResult) = ((core_outputs()->lampMatrix[srcId / 8] >> (srcId % 8)) & 0x01) != 0 ? 1 : 0;
}
static void GetGIState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   if (core_gameData->gen & GEN_ALLWPC) // WPC GI level is 0..8
      *static_cast<float*>(pResult) = static_cast<float>(core_outputs()->gi[srcId]) / 8.f;
   else // Whitestar and SAM GI levels are either 0 or 9
      *static_cast<float*>(pResult) = core_outputs()->gi[srcId] != 0 ? 1.f : 0.f;
}
static void GetGIVPMState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   *static_cast<uint8_t*>(pResult) = static_cast<uint8_t>(core_outputs()->gi[srcId]);
}
static void GetPhysOutState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   *static_cast<float*>(pResult) = core_get_pwm_output(srcId);
}
static void GetPhysOutVPMState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   *static_cast<uint8_t*>(pResult) = saturatedByte(core_get_pwm_output(srcId));
}
static void GetSwitchState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   *static_cast<uint8_t*>(pResult) = core_getSw(static_cast<int16_t>(srcId)) != 0 ? 0xFF : 0;
}
static void SetSwitchState(void* callContext, const void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   // Like PinmameSetSwitch / VPinMAME: through the switch log, so it is recorded (and played back) like the other host switches
   core_setHostSw(static_cast<int16_t>(srcId), *static_cast<const uint8_t*>(pResult) != 0);
}
static void GetDIPSwitchState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   const int bank = srcId / 8;
   const int mask = 1 << (srcId & 7);
   *static_cast<uint8_t*>(pResult) = (vp_getDIP(bank) & mask) != 0 ? 0xFF : 0;
}
static void SetDIPSwitchState(void* callContext, const void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   const int bank = srcId / 8;
   const int mask = 1 << (srcId & 7);
   if (*static_cast<const uint8_t*>(pResult) != 0)
      vp_setDIP(bank, vp_getDIP(bank) | mask);
   else
      vp_setDIP(bank, vp_getDIP(bank) & ~mask);
}
static void GetMemMapState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   msgLocals.memMapStates[srcId].getState(srcId, pResult);
}
static void GetCoreMechState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   *static_cast<int32_t*>(pResult) = core_gameData->hw.getMech ? core_gameData->hw.getMech(srcId) : 0;
}
static void GetCustomMechPosState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   *static_cast<float*>(pResult) = mech_getFloatPos(srcId);
}
static void GetCustomMechSpeedState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   *static_cast<float*>(pResult) = mech_getFloatSpeed(srcId);
}
static void GetCustomMechPosVPMState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   *static_cast<int32_t*>(pResult) = mech_getPos(srcId);
}
static void GetCustomMechSpeedVPMState(void* callContext, void* pResult)
{
   assert(_isRunning == 1);
   const int srcId = static_cast<StateMapping*>(callContext)->srcId;
   *static_cast<int32_t*>(pResult) = mech_getSpeed(srcId);
}

// The existing output layout is the result of years of evolution, starting with the WPC hardware (hence
// the dedicated GI outputs with 0..8 values), then adding different levels of device emulation (merging
// binary output states over a given period, some smoothing, physic model,...) and solving conflicts
// by moving the outputs to free slots. This 'legacy' mapping is preserved for backward compatibility:
// - state groups are defined for new (normalized physic states) and legacy (VPinMAME) outputs
// - mappingId correspond to 'legacy' mapping
//
// Existing solenoid access is implemented in core_getSol, core_getAllSol and core_getAllPhysicSols. Sadly,
// these functions do not always return the same value. When difference exists, the implementation of 
// core_getAllSol is taken as it is supposed to be the most widely used.
static void SetupMsgApiGameStates()
{
   for (uint32_t i = PMPI_GROUP_SOLENOID; i <= PMPI_GROUP_VPM_MECH; i++)
   {
      auto& group = msgLocals.stateGroups[i - PMPI_GROUP_SOLENOID];
      group.stateMap.clear();
      group.states.clear();
   }
   auto setupGroup = [](uint32_t groupId, const char* name, const char* desc)
      {
         auto& group = msgLocals.stateGroups[groupId - PMPI_GROUP_SOLENOID];
         group.groupDef = {
            .id = { msgLocals.endpointId, groupId },
            .name = name,
            .desc = desc,
            .nStates = static_cast<unsigned int>(group.states.size()),
            .stateDefs = group.states.data()
         };
      };
   auto addDevice = [](int groupId, const char* label, const char* desc, uint32_t mappingId, int format, int type, void(MSGPIAPI* get)(void*, void*), void(MSGPIAPI* set)(void*, const void*), int mappingSrc)
      {
         auto& group = msgLocals.stateGroups[groupId - PMPI_GROUP_SOLENOID];
         group.states.emplace_back(label, desc, mappingId, format, type, nullptr, get, set);
         group.stateMap.emplace_back(mappingSrc);
      };
   auto fmtString = [](const char* format, ...) {
      va_list args;

      va_start(args, format);
      int size = vsnprintf(NULL, 0, format, args) + 1; // +1 for the null terminator
      va_end(args);

      va_start(args, format);
      char* formatted_string = new char[size];
      vsnprintf(formatted_string, size, format, args);
      va_end(args);

      return formatted_string;
      };

   // 'Solenoid' outputs (in fact all sort of controlled or emulated outputs with a messy mapping)
   {
      const int nSols = coreGlobals.nSolenoids ? coreGlobals.nSolenoids : (CORE_FIRSTCUSTSOL - 1 + core_gameData->hw.custSol);
      const bool isPhysSol = (coreGlobals.nSolenoids > 0) && ((options.usemodsol & (CORE_MODOUT_ENABLE_PHYSOUT_SOLENOIDS | CORE_MODOUT_ENABLE_MODSOL)) != 0);
      auto addPhysSol = [&isPhysSol, &addDevice, &fmtString](const char* label, const char* desc, const char* descVPM, uint32_t mappingId, void(MSGPIAPI* get)(void*, void*), void(MSGPIAPI* getVPM)(void*, void*), int mappingSrc, int physSolIndex)
         {
            if (isPhysSol && physSolIndex < coreGlobals.nSolenoids)
            {
               addDevice(PMPI_GROUP_SOLENOID, label, desc, mappingId, CTLPI_STATE_FORMAT_FLOAT, core_get_pwm_output_type(CORE_MODOUT_SOL0 + physSolIndex) == 1 ? CTLPI_STATE_TYPE_RELATIVE_BRIGHTNESS : CTLPI_STATE_TYPE_CUSTOM, GetPhysOutState, nullptr, CORE_MODOUT_SOL0 + physSolIndex);
               addDevice(PMPI_GROUP_VPM_SOLENOID, fmtString("%s", label), descVPM, mappingId, CTLPI_STATE_FORMAT_UINT8, CTLPI_STATE_TYPE_CUSTOM, GetPhysOutVPMState, nullptr, CORE_MODOUT_SOL0 + physSolIndex);
            }
            else
            {
               addDevice(PMPI_GROUP_SOLENOID, label, desc, mappingId, CTLPI_STATE_FORMAT_FLOAT, CTLPI_STATE_TYPE_CUSTOM, get, nullptr, mappingSrc);
               addDevice(PMPI_GROUP_VPM_SOLENOID, fmtString("%s", label), descVPM, mappingId, CTLPI_STATE_FORMAT_UINT8, CTLPI_STATE_TYPE_CUSTOM, getVPM, nullptr, mappingSrc);
            }
         };
      // 1..28, solenoid/flasher outputs from driver board (pinHeck: 25..32 are GI 0..7)
      for (uint16_t i = 1; i <= 28; i++)
         addPhysSol(((core_gameData->gen & GEN_PINHECK) && i >= 25) ? fmtString("pinHeck GI #%d", i - 25) : fmtString("Output #%02d", i),
            nullptr, nullptr, i, GetSolenoid1State, GetSolenoid1VPMState, 1 << (i - 1), i - 1);
      // 29..32
      {
         // 29..31, WPC 29 & 30 are J111 GPIO, 31 is a fake GameOn solenoids for fast flip (not modulated, stored in 0x0F00 of solenoids2)
         if (core_gameData->gen & GEN_ALLWPC)
         {
            addPhysSol(fmtString("GPIO #1 (WPC J111.1)"), nullptr, nullptr, 29, GetSolenoid2State, GetSolenoid2VPMState, 0x0100, 28);
            addPhysSol(fmtString("GPIO #2 (WPC J111.2)"), nullptr, nullptr, 30, GetSolenoid2State, GetSolenoid2VPMState, 0x0200, 29);
            if (core_gameData->gen & (GEN_WPCALPHA_1 | GEN_WPCALPHA_2 | GEN_WPCDMD)) // Pre Fliptronic real GameOn
               addPhysSol(fmtString("WPC GameOn"), nullptr, nullptr, 31, GetSolenoid2State, GetSolenoid2VPMState, 0x0400, 30);
            else // Fliptronic ROM controlled flippers, with (sadly) an overlay of J111 third output and the fake GameOn (which is only available if fastflip is defined)
               addPhysSol(fmtString("GPIO #3 (WPC J111.3) overlayed with FastFlip Fake GameOn"), nullptr, nullptr, 31, GetSolenoid2State, GetSolenoid2VPMState, 0x0400, 30);
         }
         // 29..32, solenoid outputs from driver board
         // Used by many systems (S11, GTS3 relays, SAM, Capcom, ...), core_getSol and core_getAllSol report them for all systems but WPC
         else
         {
            for (uint16_t i = 29; i <= 32; i++)
               addPhysSol((core_gameData->gen & GEN_PINHECK) ? fmtString("pinHeck GI #%d", i - 25) : fmtString("Output #%02d", i),
                  nullptr, nullptr, i, GetSolenoid1State, GetSolenoid1VPMState, 1 << (i - 1), i - 1);
         }
      }
      // 33..36
      {
         // 33, SAM, SPIKE 1: fake GameOn solenoid for fast flip (SPIKE 1: the flippers' reflexes armed on the node boards)
         // Note: core_getSol returns it replicated 4 times for 33..36 while core_getAllSol only returns it as 33 (34..36 are unused)
         if (core_gameData->gen & (GEN_SAM | GEN_SPIKE1))
            addPhysSol(fmtString("%s Fake GameOn", (core_gameData->gen & GEN_SAM) ? "SAM" : "SPIKE 1"), nullptr, nullptr, 33, GetSolenoid2State, GetSolenoid2VPMState, 0x00000010, 32);
         // 33..36: Whitestar various extension boards (stored in 0x00F0 of solenoids2, which is upper flipper for other hardwares)
         else if (core_gameData->gen & GEN_ALLWS)
         {
            for (uint16_t i = 33; i <= 36; i++)
               addPhysSol(fmtString("Whitestar Ext Sol #%02d", i - 32), nullptr, nullptr, i, GetSolenoid2State, GetSolenoid2VPMState, 1 << (i - 33 + 4), i - 1);
         }
         // 33..36: upper flippers pinHeck and Capcom mirror from the game's coils (where FLIP_SOL declares them); read from
         // the integrated outputs like 45..48, so they switch with the coils and carry Capcom's flipper strength
         else if ((core_gameData->gen & (GEN_PINHECK | GEN_CAPCOM)) && coreGlobals.hasModulatedFlippers)
         {
            for (uint16_t i = 33; i < 37; i++)
               if (core_gameData->hw.flippers & FLIP_SOL((i < 35) ? FLIP_UR : FLIP_UL))
               {
                  const char* label = (core_gameData->gen & GEN_CAPCOM)
                     ? fmtString("Upper %s Flipper: %s solenoid (mirrored from solenoids 11/12)", (i < 35) ? "Right" : "Left", (i & 1) ? "Power" : "Hold")
                     : fmtString("Upper %s Flipper: %s solenoid (CPU controlled)", (i < 35) ? "Right" : "Left", (i & 1) ? "Power" : "Hold");
                  const int type = core_get_pwm_output_type(CORE_MODOUT_SOL0 + i - 1) == 1 ? CTLPI_STATE_TYPE_RELATIVE_BRIGHTNESS : CTLPI_STATE_TYPE_CUSTOM;
                  addDevice(PMPI_GROUP_SOLENOID, label, nullptr, i, CTLPI_STATE_FORMAT_FLOAT, type, GetPhysOutState, nullptr, CORE_MODOUT_SOL0 + i - 1);
                  addDevice(PMPI_GROUP_VPM_SOLENOID, fmtString("%s", label), nullptr, i, CTLPI_STATE_FORMAT_UINT8, type, GetPhysOutVPMState, nullptr, CORE_MODOUT_SOL0 + i - 1);
               }
         }
         // 33..36, WPC fliptronic board: upper flipper solenoids that may also be used as generic modulated outputs (Solenoids 29..32 in schematics)
         // Note: core_getSol returns each coil state while core_getAllSol will set hold coil if either of Hold/Power is set
         else if (core_gameData->gen & (GEN_WPCFLIPTRON | GEN_WPCDCS | GEN_WPCSECURITY | GEN_WPC95 | GEN_WPC95DCS))
         {
            // TODO Ensure earlier generation do not have ext board in this area (they do not have upper flipper)
            // GEN_WPCALPHA_1: dd / fh
            // GEN_WPCALPHA_2: fh / bop / hd
            // GEN_WPCDMD: t2 / gi / Slugfest
            for (uint16_t i = 33; i < 37; i++)
            {
               const bool isFlipperCoil = core_gameData->hw.flippers & FLIP_SOL((i < 35) ? FLIP_UR : FLIP_UL);
               const char* label;
               if (isFlipperCoil)
                  label = fmtString("Output #%02d - Upper %s Flipper %s solenoid (CPU controlled)", i, (i < 35) ? "Right" : "Left", (i & 1) ? "Power" : "Hold|Power");
               else if (core_gameData->gen & (GEN_WPC95 | GEN_WPC95DCS))
                  label = fmtString("Output #%02d (WPC95 J120)", i);
               else
                  label = fmtString("Output #%02d (Fliptronic)", i);
               if (coreGlobals.hasModulatedFlippers && (options.usemodsol & (CORE_MODOUT_ENABLE_PHYSOUT_SOLENOIDS | CORE_MODOUT_ENABLE_MODSOL | CORE_MODOUT_FORCE_ON)))
               {
                  int type = core_get_pwm_output_type(CORE_MODOUT_SOL0 + i - 1) == 1 ? CTLPI_STATE_TYPE_RELATIVE_BRIGHTNESS : CTLPI_STATE_TYPE_CUSTOM;
                  addDevice(PMPI_GROUP_SOLENOID, label, nullptr, i, CTLPI_STATE_FORMAT_FLOAT, type, GetPhysOutState, nullptr, CORE_MODOUT_SOL0 + i - 1);
                  addDevice(PMPI_GROUP_VPM_SOLENOID, fmtString("%s", label), nullptr, i, CTLPI_STATE_FORMAT_UINT8, type, GetPhysOutVPMState, nullptr, CORE_MODOUT_SOL0 + i - 1);
               }
               else
               {
                  int mask;
                  switch (i)
                  {
                  case 33:mask = isFlipperCoil ? 0x10 : 0x10; break; // Power bit
                  case 34:mask = isFlipperCoil ? CORE_URFLIPSOLBITS : 0x20; break; // Power|Hold bits
                  case 35:mask = isFlipperCoil ? 0x40 : 0x40; break; // Power bit
                  case 36:mask = isFlipperCoil ? CORE_ULFLIPSOLBITS : 0x80; break; // Power|Hold bits
                  }
                  const bool physOut = (options.usemodsol & (CORE_MODOUT_ENABLE_PHYSOUT_SOLENOIDS | CORE_MODOUT_ENABLE_MODSOL | CORE_MODOUT_FORCE_ON)) != 0;
                  addDevice(PMPI_GROUP_SOLENOID, label, nullptr, i, CTLPI_STATE_FORMAT_FLOAT, CTLPI_STATE_TYPE_CUSTOM, GetSolenoid2State, nullptr, mask);
                  addDevice(PMPI_GROUP_VPM_SOLENOID, fmtString("%s", label), nullptr, i, CTLPI_STATE_FORMAT_UINT8, CTLPI_STATE_TYPE_CUSTOM, (isFlipperCoil && physOut) ? GetFlipperSolenoid2VPMState : GetSolenoid2VPMState, nullptr, mask);
               }
            }
         }
      }
      // 37..44
      {
         // 37..44, WPC95: 4 low power digital outputs (duplicated 37..40 / 41..44, stored in 0xF0000000 of solenoids)
         if (core_gameData->gen & (GEN_WPC95 | GEN_WPC95DCS))
         {
            for (uint16_t i = 0; i < 8; i++)
               addPhysSol(fmtString("Output #%02d (WPC95 J110 LPDC)", 37 + (i & 3)),
                  nullptr, nullptr, 37 + i, GetSolenoid1State, GetSolenoid1VPMState, 1u << (28 + (i & 3)), 36 + (i & 3));
         }
         // 37..44, S11, SAM, SPA: extension board with 8 outputs; pinHeck: GI 8..15 (stored in 0xFF00 of solenoids2)
         else if (core_gameData->gen & (GEN_ALLS11 | GEN_SAM | GEN_SPA | GEN_PINHECK))
         {
            for (uint16_t i = 37; i <= 44; i++)
               addPhysSol(
                  (core_gameData->gen & GEN_PINHECK) ? fmtString("pinHeck GI #%d", i - 29)
                     : fmtString("%s Ext Output #%d", (core_gameData->gen & GEN_ALLS11) ? "S11" : (core_gameData->gen & GEN_SAM) ? "SAM" : "SPA", i - 36),
                  nullptr, nullptr, i, GetSolenoid2State, GetSolenoid2VPMState, 1 << (8 + i - 37), ((core_gameData->gen & GEN_PINHECK) ? 36 : 40) + i - 37);
         }
      }
      // 45..48, lower flipper solenoids
      // Note: core_getSol returns each coil state while core_getAllSol will set hold coil if either of Hold/Power coil is set
      for (uint16_t i = 45; i < 49; i++)
      {
         const bool isCPU = core_gameData->hw.flippers & FLIP_SOL((i < 47) ? FLIP_LR : FLIP_LL);
         const char* leftRight = (i < 47) ? "Right" : "Left";
         const char* bits = (i & 1) ? "Power" : "Hold|Power";
         const char* label;
         if (isCPU && (core_gameData->gen & GEN_ALLWPC))
            label = fmtString("Output #%02d - Lower %s Flipper %s solenoid (CPU controlled)", 29 + (i - 45), leftRight, bits);
         else if (isCPU)
            label = fmtString("Lower %s Flipper: %s solenoid (CPU controlled)", leftRight, bits);
         else
            label = fmtString("Lower %s Flipper: %s solenoid (emulated wired)", leftRight, bits);
         if (coreGlobals.hasModulatedFlippers && (options.usemodsol & (CORE_MODOUT_ENABLE_PHYSOUT_SOLENOIDS | CORE_MODOUT_ENABLE_MODSOL | CORE_MODOUT_FORCE_ON)))
         {
            int type = core_get_pwm_output_type(CORE_MODOUT_SOL0 + i - 1) == 1 ? CTLPI_STATE_TYPE_RELATIVE_BRIGHTNESS : CTLPI_STATE_TYPE_CUSTOM;
            addDevice(PMPI_GROUP_SOLENOID, label, nullptr, i, CTLPI_STATE_FORMAT_FLOAT, type, GetPhysOutState, nullptr, CORE_MODOUT_SOL0 + i - 1);
            addDevice(PMPI_GROUP_VPM_SOLENOID, fmtString("%s", label), nullptr, i, CTLPI_STATE_FORMAT_UINT8, type, GetPhysOutVPMState, nullptr, CORE_MODOUT_SOL0 + i - 1);
         }
         else
         {
            int mask;
            switch (i)
            {
            case 45:mask = 0x01; break; // Power bit
            case 46:mask = CORE_LRFLIPSOLBITS; break; // Power|Hold bits
            case 47:mask = 0x04; break; // Power bit
            case 48:mask = CORE_LLFLIPSOLBITS; break; // Power|Hold bits
            }
            const bool physOut = (options.usemodsol & (CORE_MODOUT_ENABLE_PHYSOUT_SOLENOIDS | CORE_MODOUT_ENABLE_MODSOL | CORE_MODOUT_FORCE_ON)) != 0;
            addDevice(PMPI_GROUP_SOLENOID, label, nullptr, i, CTLPI_STATE_FORMAT_FLOAT, CTLPI_STATE_TYPE_CUSTOM, GetSolenoid2State, nullptr, mask);
            addDevice(PMPI_GROUP_VPM_SOLENOID, fmtString("%s", label), nullptr, i, CTLPI_STATE_FORMAT_UINT8, CTLPI_STATE_TYPE_CUSTOM, physOut ? GetFlipperSolenoid2VPMState : GetSolenoid2VPMState, nullptr, mask);
         }
      }
      // 49, simulated fake plunger, not broadcasted
      // 50, unused, reserved
      // 51..66, custom through core_gameData->hw.getSol or physic model
      // Note for WPC except WPC95, the first 8 custom solenoids are actually the extension boards (report in group 0x0002 with an adapyted label ?)
      for (uint16_t i = CORE_FIRSTCUSTSOL - 1; i < nSols; i++)
         addPhysSol(fmtString("Custom Output #%02d", i), nullptr, nullptr, i + 1, GetCustomSolenoidState, GetCustomSolenoidVPMState, i + 1, i);

      setupGroup(PMPI_GROUP_SOLENOID, "Solenoids", "Generic high/low current outputs (solenoids & flashers but also auxiliary boards, custom driver outputs and PinMAME internal state)");
      setupGroup(PMPI_GROUP_VPM_SOLENOID, "VPinMAME Solenoids", "Backward compatible VPinMAME states (less precise, meaning depends on game driver)");
   }

   // GI dedicated drivers (WPC 0..8, Whitestar 0/9, SAM 0/9)
   {
      const bool isPhysGI = (coreGlobals.nGI > 0) && ((options.usemodsol & CORE_MODOUT_ENABLE_PHYSOUT_GI) != 0);
      for (uint16_t i = 0; i < coreGlobals.nGI; i++)
      {
         addDevice(PMPI_GROUP_GI, fmtString("GI #%d", i + 1), nullptr, i, CTLPI_STATE_FORMAT_FLOAT, CTLPI_STATE_TYPE_RELATIVE_BRIGHTNESS, isPhysGI ? GetPhysOutState : GetGIState, nullptr, isPhysGI ? (CORE_MODOUT_GI0 + i) : i);
         addDevice(PMPI_GROUP_VPM_GI, fmtString("GI #%d", i + 1), fmtString((core_gameData->gen & GEN_ALLWPC) ? "Value in 0..8 range" : "0 (off) or 9 (on)"), i, CTLPI_STATE_FORMAT_UINT8, CTLPI_STATE_TYPE_CUSTOM, isPhysGI ? GetPhysOutVPMState : GetGIVPMState, nullptr, isPhysGI ? (CORE_MODOUT_GI0 + i) : i);
      }
      setupGroup(PMPI_GROUP_GI, "GIs", "General Illumination strings (WPC, Whitestar & SAM are the only one with dedicated GI outputs, other hardwares use generic outputs to drive a GI relay/thyristor)");
      setupGroup(PMPI_GROUP_VPM_GI, "VPinMAME GIs", "Backward compatible VPinMAME states (less precise, meaning depends on game driver)");
   }

   // Lamp matrix
   {
      const int hasSAMModulatedLeds = (core_gameData->gen & GEN_SAM) && (core_gameData->hw.lampCol > 2);
      const int nLamps = (hasSAMModulatedLeds || coreGlobals.nLamps) ? coreGlobals.nLamps : (8 * (CORE_CUSTLAMPCOL + core_gameData->hw.lampCol));
      for (uint16_t i = 0; i < nLamps; i++)
      {
         const bool isPhysLamp = (hasSAMModulatedLeds && i >= 80) // SAM modulated LEDs are mapped to 80..127 and always reported as modulated outputs
            || ((coreGlobals.nLamps > 0) && ((options.usemodsol & CORE_MODOUT_ENABLE_PHYSOUT_LAMPS) != 0));
         uint16_t l = coreData->m2lamp ? static_cast<uint16_t>(coreData->m2lamp((i / 8) + 1, i & 7)) : i;
         addDevice(PMPI_GROUP_LAMP, fmtString("Lamp #%x%x", (i / 8) + 1, (i & 7) + 1), nullptr, l, CTLPI_STATE_FORMAT_FLOAT, CTLPI_STATE_TYPE_RELATIVE_BRIGHTNESS, isPhysLamp ? GetPhysOutState : GetLampState, nullptr, isPhysLamp ? (CORE_MODOUT_LAMP0 + i) : i);
         addDevice(PMPI_GROUP_VPM_LAMP, fmtString("Lamp #%x%x", (i / 8) + 1, (i & 7) + 1), fmtString("FIXME define value"), l, CTLPI_STATE_FORMAT_UINT8, CTLPI_STATE_TYPE_CUSTOM, isPhysLamp ? GetPhysOutVPMState : GetLampVPMState, nullptr, isPhysLamp ? (CORE_MODOUT_LAMP0 + i) : i);
      }
      setupGroup(PMPI_GROUP_LAMP, "Lamps", "Playfield, cabinet and backglass lamps (either matrix or directly controlled)");
      setupGroup(PMPI_GROUP_VPM_LAMP, "VPinMAME Lamps", "Backward compatible VPinMAME states (less precise, meaning depends on game driver)");
   }

   // Emulated mechanical devices (we don't know which ones are available so always declare all of them)
   // This is somewhat hacky as the definition depends on g_fHandleMechanics and we do not update if it changes (it must be defined before)
   for (uint16_t i = 0; i < MECH_MAXMECH; i++)
   {
      if (g_fHandleMechanics == 0)
      {
         if (i < MECH_MAXMECH / 2)
         {
            addDevice(PMPI_GROUP_MECH, fmtString("User Mech Pos #%02d", i), nullptr, i + 1, CTLPI_STATE_FORMAT_FLOAT, CTLPI_STATE_TYPE_CUSTOM, GetCustomMechPosState, nullptr, MECH_MAXMECH / 2 + i);
            addDevice(PMPI_GROUP_VPM_MECH, fmtString("User Mech Pos #%02d", i), nullptr, i + 1, CTLPI_STATE_FORMAT_INT32, CTLPI_STATE_TYPE_CUSTOM, GetCustomMechPosVPMState, nullptr, MECH_MAXMECH / 2 + i);
         }
         else
         {
            uint16_t j = i - MECH_MAXMECH / 2;
            addDevice(PMPI_GROUP_MECH, fmtString("User Mech Speed #%02d", j), nullptr, -(j + 1), CTLPI_STATE_FORMAT_FLOAT, CTLPI_STATE_TYPE_CUSTOM, GetCustomMechSpeedState, nullptr, MECH_MAXMECH / 2 + j);
            addDevice(PMPI_GROUP_VPM_MECH, fmtString("User Mech Speed #%02d", j), nullptr, -(j + 1), CTLPI_STATE_FORMAT_INT32, CTLPI_STATE_TYPE_CUSTOM, GetCustomMechSpeedVPMState, nullptr, MECH_MAXMECH / 2 + j);
         }
      }
      else
      {
         addDevice(PMPI_GROUP_MECH, fmtString("PinMame Mech #%02d", i), nullptr, i, CTLPI_STATE_FORMAT_INT32, CTLPI_STATE_TYPE_CUSTOM, GetCoreMechState, nullptr, i);
      }
   }
   setupGroup(PMPI_GROUP_MECH, "Mechs", "Emulated mechanical parts (driver or user defined)");
   setupGroup(PMPI_GROUP_VPM_MECH, "VPinMAME Mechs", "Backward compatible VPinMAME states (less precise data format)");

   // Playfield & cabinet switches
   for (uint16_t i = 0; i < (CORE_STDSWCOLS + core_gameData->hw.swCol) * 8; i++)
   {
      const int swNo = coreData->m2sw ? coreData->m2sw(i / 8, i & 7) : i; // Note that some hardware use negative switch indices to identify cabinet switches (for example Whitestar)
      assert(i == (coreData->sw2m ? coreData->sw2m(swNo) : ((swNo / 10) * 8 + (swNo % 10 - 1))));
      addDevice(PMPI_GROUP_SWITCH, swNo < 0 ? fmtString("Cabinet #%02x", 16 + swNo) : fmtString("Playfield #%02x", swNo), nullptr, static_cast<uint16_t>(swNo), CTLPI_STATE_FORMAT_UINT8, CTLPI_STATE_TYPE_SWITCH, GetSwitchState, SetSwitchState, swNo);
   }
   setupGroup(PMPI_GROUP_SWITCH, "Switches", "Playfield & cabinet switches");

   // DIP switches
   for (uint16_t i = 0; i < coreData->coreDips; i++)
   {
      addDevice(PMPI_GROUP_DIPSWITCH, fmtString("DIP #%02d", i + 1), nullptr, i + 1, CTLPI_STATE_FORMAT_UINT8, CTLPI_STATE_TYPE_SWITCH, GetDIPSwitchState, SetDIPSwitchState, i);
   }
   setupGroup(PMPI_GROUP_DIPSWITCH, "DIP Switches", "Hardware onboard DIP switches");

   // MemMap Game states
   for (uint16_t i = 0; i < msgLocals.memMapStates.size(); i++)
   {
      addDevice(PMPI_GROUP_GAMESTATE, fmtString("%s", msgLocals.memMapStates[i].name.c_str()), fmtString("%s", msgLocals.memMapStates[i].group.c_str()), i, msgLocals.memMapStates[i].type, CTLPI_STATE_TYPE_CUSTOM, GetMemMapState, nullptr, i);
   }
   setupGroup(PMPI_GROUP_GAMESTATE, "Game States", "Live game states gathered from internal machine memory");

   // Overlay the names of the I/O states with the ones from the machine definition provided through PinmameSetGameDef (if any)
   if (!msgLocals.gameDefStates.empty())
   {
      for (uint32_t groupId = PMPI_GROUP_SOLENOID; groupId <= PMPI_GROUP_VPM_MECH; groupId++)
      {
         // The VPinMAME backward compatible groups expose the same devices as the corresponding new groups
         uint32_t defGroupId = groupId;
         switch (groupId)
         {
         case PMPI_GROUP_VPM_SOLENOID: defGroupId = PMPI_GROUP_SOLENOID; break;
         case PMPI_GROUP_VPM_GI: defGroupId = PMPI_GROUP_GI; break;
         case PMPI_GROUP_VPM_LAMP: defGroupId = PMPI_GROUP_LAMP; break;
         }
         auto& group = msgLocals.stateGroups[groupId - PMPI_GROUP_SOLENOID];
         for (auto& state : group.states)
         {
            if (const auto it = msgLocals.gameDefStates.find(std::make_pair(defGroupId, state.mappingId)); it != msgLocals.gameDefStates.end())
            {
               char* name = new char[it->second.size() + 1];
               strcpy(name, it->second.c_str());
               delete[] state.name;
               state.name = name;
            }
         }
      }
   }

   msgLocals.stateProvider = std::make_unique<PinballPlugin::Controller::CtrlItemProvider<StateSrcId>>(msgLocals.msgApi, msgLocals.endpointId, CTLPI_STATE_GET_SRC_MSG, CTLPI_STATE_ON_SRC_CHG_MSG);
   std::vector<StateSrcId> stateGroups;
   for (uint32_t groupId = PMPI_GROUP_SOLENOID; groupId <= PMPI_GROUP_VPM_MECH; groupId++)
   {
      auto& group = msgLocals.stateGroups[groupId - PMPI_GROUP_SOLENOID];
      for (uint32_t stateIndex = 0; stateIndex < group.groupDef.nStates; stateIndex++)
         group.states[stateIndex].callContext = &group.stateMap[stateIndex];
      stateGroups.push_back(group.groupDef);
   }
   msgLocals.stateProvider->AddItems(stateGroups);
}


///////////////////////////////////////////////////////////////////////////////////////////////////
// Alphanumeric segment displays

static SegDisplayFrame GetSegDisplay(void* callContext)
{
   assert(_isRunning == 1);
   
   auto segDisplay = static_cast<MsgLocals::SegDisplay*>(callContext);
   const int startElement = segDisplay->sortedSegPos;
   const int nElements = segDisplay->srcId.nElements;
   
   static const int nSegments[] = { 16, 16, 10, 9, 8, 8, 7, 8, 7, 10, 9, 7, 8, 16, 0, 0, 15, 15 }; // Number of segments (including dot/comma) corresponding to CORE_SEGxx
   for (int i = startElement; i < startElement + nElements; i++)
   {
      const int type = msgLocals.sortedSegLayout[i].srcLayout->type & CORE_SEGALL;
      assert(type < sizeof(nSegments) / sizeof(nSegments[0]));
      const int nSegs = nSegments[type];
      if (coreGlobals.nAlphaSegs) // Always return modulated value if available
      {
         int pos = CORE_MODOUT_SEG0 + msgLocals.sortedSegLayout[i].statePos * 16;
         if (msgLocals.sortedSegLayout[i].srcLayout->type & CORE_SEGHIBIT) pos += 8;
         for (int j = 0; j < nSegs; j++, pos++) // Loop over each segments of the current character (up to 16)
         {
            msgLocals.segLuminances[i * 16 + j] = core_get_pwm_output(pos); // the published value (marks it wanted)
         }
      }
      else
      {
         UINT16 segs = coreGlobals.segments[msgLocals.sortedSegLayout[i].statePos].w;
         if (msgLocals.sortedSegLayout[i].srcLayout->type & CORE_SEGHIBIT) segs >>= 8;
         for (int j = 0; j < nSegs; j++, segs >>= 1) // Loop over each segments of the current character (up to 16)
            msgLocals.segLuminances[i * 16 + j] = (segs & 1) ? 1.f : 0.f;
      }
      
      if ((type == CORE_SEG9) || (type == CORE_SEG98) || (type == CORE_SEG98F)) {
         // Bottom half of vertical center is controlled by upper half
         msgLocals.segLuminances[i * 16 + 9] = msgLocals.segLuminances[i * 16 + 8];
      }
      if (type == CORE_SEG16R) {
         // Reverse comma / dot
         float v = msgLocals.segLuminances[i * 16 + 15];
         msgLocals.segLuminances[i * 16 + 15] = msgLocals.segLuminances[i * 16 + 7];
         msgLocals.segLuminances[i * 16 + 7] = v;
      }
      if ((type == CORE_SEG98F) || (type == CORE_SEG87F)) {
         // Comma is lit if at least one segment is on
         msgLocals.segLuminances[i * 16 + 7] = 0.f;
         for (int j = 0; j < nSegs; j++)
            if (msgLocals.segLuminances[i * 16 + j] > msgLocals.segLuminances[i * 16 + 7])
               msgLocals.segLuminances[i * 16 + 7] = msgLocals.segLuminances[i * 16 + j];
      }
   }
   
   if (memcmp(msgLocals.segPrevLuminances + (startElement * 16), msgLocals.segLuminances + (startElement * 16), nElements * (16 * sizeof(float))) != 0)
   {
      memcpy(msgLocals.segPrevLuminances + (startElement * 16), msgLocals.segLuminances + (startElement * 16), nElements * (16 * sizeof(float)));
      segDisplay->segFrameId++;
   }
   
   return { segDisplay->segFrameId, msgLocals.segLuminances + (startElement * 16) };
}

// Layout declaration in drivers were originaly made for rendering and are (sadly) also used to unswizzle alphanum segment data.
// We need to interpret them to build back the displays list with their individual components (for example see Space Gambler or WPC).
// The CORE_SEG mask also mix segment layouts (number of segment, with/without dot & comma, ...) with segment addressing (which output
// drive the segment, is the segment driven together with another segment, ...). The CORE_SEG mask can also include a comma every 
// three digit information, and the CORE_SEGREV flag which indicates that the memory position is in reversed order.
// We resolve all these to simply expose physical layouts, with stable output order. To do so, we convert them to individual 
// elements and group them based on their declaration order and render position, then process the additional flags at setup here,
// or when accessing data (for example, to process shared segment command).
static void SetupMsgApiSegDisplays()
{
   int nSegLayouts = 0;
   const core_tLCDLayout* segLayout[128] = { };
   for (const core_dispLayout* layout = core_gameData->lcdLayout, *parent_layout = NULL; layout->length || (parent_layout && parent_layout->length); layout++) {
      if (layout->length == 0) { layout = parent_layout; parent_layout = NULL; }
      switch (layout->type & CORE_SEGMASK)
      {
      case CORE_IMPORT: assert(parent_layout == NULL); parent_layout = layout + 1; layout = layout->importedLayout - 1; break;
      case CORE_DMD: // DMD displays and LED matrices (for example RBION,... search for CORE_NODISP to list them)
      case CORE_VIDEO: // Video displays (see SetupMsgApiVideoDisplays)
         break;
      default: // Alphanumeric segment displays
         segLayout[nSegLayouts] = layout;
         nSegLayouts++;
         break;
      }
   }

   msgLocals.nSortedSegLayout = 0;
   memset(msgLocals.sortedSegLayout, 0, sizeof(msgLocals.sortedSegLayout));
   for (int i = 0; i < nSegLayouts; i++)
   {
      // Split layout into individual components, converting type to the plugin API enum, eventually applying forced commas and reversed order
      for (int j = 0; j < segLayout[i]->length; j++)
      {
         assert(msgLocals.nSortedSegLayout < CORE_SEGCOUNT);
         msgLocals.sortedSegLayout[msgLocals.nSortedSegLayout].srcLayout = segLayout[i];
         msgLocals.sortedSegLayout[msgLocals.nSortedSegLayout].srcType = segLayout[i]->type;
         SegElementType type;
         int isThousands = ((segLayout[i]->length - 1 - j) > 0) && ((segLayout[i]->length - 1 - j) % 3 == 0);
         switch (segLayout[i]->type & CORE_SEGALL) {
         case CORE_SEG7:   type = CTLPI_SEG_LAYOUT_7; break;
         case CORE_SEG7S:  type = CTLPI_SEG_LAYOUT_7; break;
         case CORE_SEG7SC: type = CTLPI_SEG_LAYOUT_7; break;
         case CORE_SEG87F:
            type = isThousands ? CTLPI_SEG_LAYOUT_7C : CTLPI_SEG_LAYOUT_7;
            if (!isThousands)
               msgLocals.sortedSegLayout[msgLocals.nSortedSegLayout].srcType = CORE_SEG7 | (segLayout[i]->type & ~CORE_SEGALL);
            break;
         case CORE_SEG87:
            type = isThousands ? CTLPI_SEG_LAYOUT_7C : CTLPI_SEG_LAYOUT_7; break;
            if (!isThousands)
               msgLocals.sortedSegLayout[msgLocals.nSortedSegLayout].srcType = CORE_SEG7 | (segLayout[i]->type & ~CORE_SEGALL);
            else
               msgLocals.sortedSegLayout[msgLocals.nSortedSegLayout].srcType = CORE_SEG8 | (segLayout[i]->type & ~CORE_SEGALL);
            break;
         case CORE_SEG8:   type = CTLPI_SEG_LAYOUT_7C; break;
         case CORE_SEG8D:  type = CTLPI_SEG_LAYOUT_7D; break;
         case CORE_SEG9:   type = CTLPI_SEG_LAYOUT_9; break;
         case CORE_SEG10:  type = CTLPI_SEG_LAYOUT_9C; break;
         case CORE_SEG98F:
            type = isThousands ? CTLPI_SEG_LAYOUT_9C : CTLPI_SEG_LAYOUT_9;
            if (!isThousands)
               msgLocals.sortedSegLayout[msgLocals.nSortedSegLayout].srcType = CORE_SEG9 | (segLayout[i]->type & ~CORE_SEGALL);
            break;
         case CORE_SEG98:
            type = isThousands ? CTLPI_SEG_LAYOUT_9C : CTLPI_SEG_LAYOUT_9;
            if (!isThousands)
               msgLocals.sortedSegLayout[msgLocals.nSortedSegLayout].srcType = CORE_SEG9 | (segLayout[i]->type & ~CORE_SEGALL);
            else
               msgLocals.sortedSegLayout[msgLocals.nSortedSegLayout].srcType = CORE_SEG10 | (segLayout[i]->type & ~CORE_SEGALL);
            break;
         case CORE_SEG16N: type = CTLPI_SEG_LAYOUT_14; break;
         case CORE_SEG16D: type = CTLPI_SEG_LAYOUT_14D; break;
         case CORE_SEG16:  type = CTLPI_SEG_LAYOUT_14DC; break;
         case CORE_SEG16R: type = CTLPI_SEG_LAYOUT_14DC; break;
         case CORE_SEG16S: type = CTLPI_SEG_LAYOUT_16; break;
         }
         msgLocals.sortedSegLayout[msgLocals.nSortedSegLayout].segType = type;
         msgLocals.sortedSegLayout[msgLocals.nSortedSegLayout].displayIndex = segLayout[i]->left + j * 2;
         if (segLayout[i]->type & CORE_SEGREV)
            msgLocals.sortedSegLayout[msgLocals.nSortedSegLayout].statePos = segLayout[i]->start + segLayout[i]->length - 1 - j;
         else
            msgLocals.sortedSegLayout[msgLocals.nSortedSegLayout].statePos = segLayout[i]->start + j;
         msgLocals.nSortedSegLayout++;
      }
   }

   msgLocals.nSegDisplays = 0;
   int segDisplayStart = 0;
   memset(msgLocals.segDisplays, 0, sizeof(msgLocals.segDisplays));
   for (int i = 0; i < msgLocals.nSortedSegLayout; i++)
   {
      auto& def = msgLocals.segDisplays[msgLocals.nSegDisplays];
      if ((i == msgLocals.nSortedSegLayout - 1) // Last element
         || (msgLocals.sortedSegLayout[i].srcLayout->top != msgLocals.sortedSegLayout[i + 1].srcLayout->top) // Next element is on another line
         || (msgLocals.sortedSegLayout[i].displayIndex + 2 != msgLocals.sortedSegLayout[i + 1].displayIndex)) // There is gap before next element
         // end of block could also be a change of element size (based on element type) but does not seems to be used
      {
         def.sortedSegPos = segDisplayStart;
         def.srcId.id = { msgLocals.endpointId, static_cast<uint32_t>(msgLocals.nSegDisplays) };
         def.srcId.groupId = { msgLocals.endpointId, 0 };
         def.srcId.nElements = i + 1 - segDisplayStart;
         def.srcId.callContext = &msgLocals.segDisplays[msgLocals.nSegDisplays];
         def.srcId.GetState = &GetSegDisplay;
         switch (core_gameData->gen)
         { // TODO review and implement more hardware hints (and maybe move all hardware definitions to drivers)
         case GEN_BY17:
         case GEN_BY35:
         case GEN_BY6803:
         case GEN_BY6803A:
            def.srcId.hardware = CTLPI_SEG_HARDWARE_NEON_PLASMA;
            break;

         case GEN_S3:
         case GEN_S3C:
         case GEN_S4:
         case GEN_S6:
         case GEN_S7:
         case GEN_S9:
         case GEN_S11:
         case GEN_S11X: // GEN_S11A & GEN_S11B
         case GEN_S11B2:
         case GEN_S11C:
         case GEN_DE:
            def.srcId.hardware = CTLPI_SEG_HARDWARE_NEON_PLASMA;
            break;

         case GEN_WPCALPHA_1:
         case GEN_WPCALPHA_2:
            def.srcId.hardware = CTLPI_SEG_HARDWARE_NEON_PLASMA;
            break;

         case GEN_STMPU100:
         case GEN_STMPU200:
            def.srcId.hardware = CTLPI_SEG_HARDWARE_NEON_PLASMA;
            break;

         case GEN_GTS1:
         case GEN_GTS80:
         case GEN_GTS80B:
         case GEN_GTS3:
            def.srcId.hardware = def.srcId.nElements == 4 ? CTLPI_SEG_HARDWARE_GTS1_4DIGIT
               : def.srcId.nElements == 2 ? CTLPI_SEG_HARDWARE_GTS1_4DIGIT // Ball & Credit, reported as 2x2 (while hardware is 1x4 with a space in between)
               : def.srcId.nElements == 6 ? CTLPI_SEG_HARDWARE_GTS1_6DIGIT
               : def.srcId.nElements == 7 ? CTLPI_SEG_HARDWARE_GTS80A_7DIGIT
               : def.srcId.nElements == 20 ? CTLPI_SEG_HARDWARE_GTS80B_20DIGIT
               : CTLPI_SEG_HARDWARE_UNKNOWN; // This one should not happen but need to be checked (some playfield LED displays maybe ?)
            break;

         default:
            def.srcId.hardware = CTLPI_SEG_HARDWARE_UNKNOWN;
            break;
         }
         for (int j = segDisplayStart; j <= i; j++)
         {
            msgLocals.sortedSegLayout[j].displayIndex = msgLocals.nSegDisplays;
            msgLocals.sortedSegLayout[j].elementIndex = j - segDisplayStart;
            msgLocals.sortedSegLayout[j].nElements = msgLocals.segDisplays[msgLocals.nSegDisplays].srcId.nElements;
            def.srcId.elementType[j - segDisplayStart] = msgLocals.sortedSegLayout[j].segType;
         }
         segDisplayStart = i + 1;
         msgLocals.nSegDisplays++;
      }
   }

   if (msgLocals.nSegDisplays > 0)
   {
      msgLocals.segDisplayProvider = std::make_unique<PinballPlugin::Controller::CtrlItemProvider<SegSrcId>>(msgLocals.msgApi, msgLocals.endpointId, CTLPI_SEG_GET_SRC_MSG, CTLPI_SEG_ON_SRC_CHG_MSG);
      std::vector<SegSrcId> segSrcIds;
      for (int i = 0; i < msgLocals.nSegDisplays; i++)
         segSrcIds.push_back(msgLocals.segDisplays[i].srcId);
      msgLocals.segDisplayProvider->AddItems(segSrcIds);
   }
}


///////////////////////////////////////////////////////////////////////////////////////////////////
// Video & Dot Matrix Displays

static DisplayFrame GetDisplayFrame(void* callContext)
{
   assert(_isRunning == 1);
   auto layout = static_cast<const core_tLCDLayout*>(callContext);
   if ((layout->type & CORE_SEGMASK) == CORE_VIDEO) {
      const PinmameDisplay* pDisplay = _displays[layout->index];
      return { pDisplay->frameId, pDisplay->pData };
   }
   else {
      unsigned int frameId;
      const float* lumFrame = core_dmd_update_pwm(layout, &frameId);
      return { frameId, lumFrame };
   }
}

static DisplayFrame GetDisplayIdFrame(void* callContext)
{
   assert(_isRunning == 1);
   auto layout = static_cast<const core_tLCDLayout*>(callContext);
   unsigned int frameId;
   const UINT8* rawFrame = core_dmd_update_identify(layout, &frameId);
   return { frameId, rawFrame };
}

static void SetupMsgApiVideoDisplays()
{
   msgLocals.nDisplays = 0;
   memset(msgLocals.displays, 0, sizeof(msgLocals.displays));
   for (const core_dispLayout* layout = core_gameData->lcdLayout, *parent_layout = NULL; layout->length || (parent_layout && parent_layout->length); layout++) {
      auto& def = msgLocals.displays[msgLocals.nDisplays];
      if (layout->length == 0) { layout = parent_layout; parent_layout = NULL; }
      switch (layout->type & CORE_SEGMASK)
      {
      case CORE_IMPORT: assert(parent_layout == NULL); parent_layout = layout + 1; layout = layout->importedLayout - 1; break;
      case CORE_DMD: // DMD displays and LED matrices (for example RBION,... search for CORE_NODISP to list them)
      case CORE_VIDEO: // Video displays (Baby Pac-Man, Pinball 2000, Stern SPIKE 1's colour displays,...), see IsBGRADisplay
         if (msgLocals.nDisplays >= (int)(sizeof(msgLocals.displays) / sizeof(msgLocals.displays[0])))
         {
            libpinmame_log_error("SetupMsgApi: too many display layouts, ignoring extra display");
            break;
         }
         def.layout = layout;
         def.srcId.id = { msgLocals.endpointId, static_cast<uint32_t>(msgLocals.nDisplays) };
         def.srcId.width = layout->length;
         def.srcId.height = layout->start;
         if (((layout->type & CORE_SEGMASK) == CORE_VIDEO) && ((layout->type & CORE_VIDEO_ROT90) != 0))
         {
            def.srcId.width = layout->start;
            def.srcId.height = layout->length;
         }
         if ((layout->type & CORE_SEGMASK) == CORE_VIDEO)
            def.srcId.hardware = CTLPI_DISPLAY_HARDWARE_CRT_DISPLAY;
         else if ((layout->length < 128) || (layout->start < 16))
            def.srcId.hardware = CTLPI_DISPLAY_HARDWARE_UNKNOWN; // Mini display, usually LEDs
         else if (core_gameData->gen == GEN_SAM)
            // TODO return the right information:
            // - Before POTC, all tables used Neon Plasma display
            // - Then, due to RoHS, european versions of POTC to Family Guy use a modified PinLED display
            //   Then the 520-5052-05 red led matrix is used
            //   Then, starting with Tranformers, the 520-5052-15 orange/red led matrix is used
            // - All US Stern games before AC/DC use a 128 x 32 neon plasma (520-5052-00), then LED (520-5052-15)
            def.srcId.hardware = CTLPI_DISPLAY_HARDWARE_UNKNOWN;
         else if (core_gameData->gen == GEN_SPA || core_gameData->gen == GEN_SPIKE1) // SPIKE 1: an LED panel, its type not established
            def.srcId.hardware = CTLPI_DISPLAY_HARDWARE_UNKNOWN;
         else
            def.srcId.hardware = CTLPI_DISPLAY_HARDWARE_NEON_PLASMA;
         
         def.srcId.callContext = const_cast<core_tLCDLayout*>(def.layout);
         def.srcId.frameFormat = ((layout->type & CORE_SEGMASK) != CORE_VIDEO) ? CTLPI_DISPLAY_FORMAT_LUM32F
            : IsPacked565Display(layout->type) ? CTLPI_DISPLAY_FORMAT_SRGB565
            : IsBGRADisplay(layout->type) ? CTLPI_DISPLAY_FORMAT_SBGRA8888
            : CTLPI_DISPLAY_FORMAT_SRGB888;
         def.srcId.GetRenderFrame = &GetDisplayFrame;
         if ((layout->type & CORE_SEGMASK) != CORE_VIDEO)
         {
            def.srcId.identifyFormat = ((core_gameData->gen & (GEN_SAM | GEN_SPA | GEN_ALVG_DMD2 | GEN_PINHECK | GEN_SPIKE1)) || (strncasecmp(Machine->gamedrv->name, "smb", 3) == 0) || (strncasecmp(Machine->gamedrv->name, "cueball", 7) == 0)) ? CTLPI_DISPLAY_ID_FORMAT_BITPLANE4 : CTLPI_DISPLAY_ID_FORMAT_BITPLANE2; // pinHeck: the raw DMD's 16 levels
            def.srcId.GetIdentifyFrame = &GetDisplayIdFrame;
         }
         msgLocals.nDisplays++;
         break;
      default: // Alphanumeric segment displays
         break;
      }
   }

   if (msgLocals.nDisplays > 0)
   {
      msgLocals.displayProvider = std::make_unique<PinballPlugin::Controller::CtrlItemProvider<DisplaySrcId>>(msgLocals.msgApi, msgLocals.endpointId, CTLPI_DISPLAY_GET_SRC_MSG, CTLPI_DISPLAY_ON_SRC_CHG_MSG);
      std::vector<DisplaySrcId> displaySrcIds;
      for (int i = 0; i < msgLocals.nDisplays; i++)
         displaySrcIds.push_back(msgLocals.displays[i].srcId);
      msgLocals.displayProvider->AddItems(displaySrcIds);
   }
}


///////////////////////////////////////////////////////////////////////////////////////////////////
// Audio streaming

static void SetupMsgApiAudioStreaming()
{
   msgLocals.onAudioCmdId = msgLocals.msgApi->GetMsgID(PMPI_NAMESPACE, PMPI_EVT_ON_AUDIO_CMD);
   msgLocals.onAudioLegacyCmdId = msgLocals.msgApi->GetMsgID(PMPI_NAMESPACE, PMPI_EVT_ON_AUDIO_LEGACY_CMD);
   msgLocals.onAudioUpdateId = msgLocals.msgApi->GetMsgID(CTLPI_NAMESPACE, CTLPI_AUDIO_ON_UPDATE_MSG);

   msgLocals.audioProvider = std::make_unique<PinballPlugin::Controller::CtrlItemProvider<AudioSrcId>>(msgLocals.msgApi, msgLocals.endpointId, CTLPI_AUDIO_GET_SRC_MSG, CTLPI_AUDIO_ON_SRC_CHG_MSG);
   msgLocals.audioProvider->SetItem({ .id = { msgLocals.endpointId, 0 }, .overrideId = { 0, 0 }, .name = "PinMAME", .desc = "PinMAME audio stream", .target = CTLPI_AUDIO_TARGET_BACKGLASS });
}


///////////////////////////////////////////////////////////////////////////////////////////////////
// Overall game messages

static void SetupMsgApi()
{
   // The API only covers a running controller (the setup/info part is not exposed), so we do not have anything to register if we are not running
   assert(_isRunning == 1);
   assert(msgLocals.msgApi != nullptr);
   assert(!msgLocals.registered);
   msgLocals.registered = true;

   msgLocals.onDmdCmdId = msgLocals.msgApi->GetMsgID(PMPI_NAMESPACE, PMPI_EVT_ON_DISPLAY_CMD);
   msgLocals.onConsoleDataId = msgLocals.msgApi->GetMsgID(PMPI_NAMESPACE, PMPI_EVT_ON_CONSOLE_DATA);
   msgLocals.onGetMachineStateId = msgLocals.msgApi->GetMsgID(PMPI_NAMESPACE, PMPI_GET_MACHINE_STATE);
   msgLocals.msgApi->SubscribeMsg(msgLocals.endpointId, msgLocals.onGetMachineStateId, OnGetMachineState, nullptr);
   msgLocals.onReadMemoryId = msgLocals.msgApi->GetMsgID(PMPI_NAMESPACE, PMPI_READ_MEMORY);
   msgLocals.msgApi->SubscribeMsg(msgLocals.endpointId, msgLocals.onReadMemoryId, OnReadMemory, nullptr);
   msgLocals.onSaveNVRAMId = msgLocals.msgApi->GetMsgID(PMPI_NAMESPACE, PMPI_SAVE_NVRAM);
   msgLocals.msgApi->SubscribeMsg(msgLocals.endpointId, msgLocals.onSaveNVRAMId, OnSaveNVRAM, nullptr);
   msgLocals.onWriteMemoryId = msgLocals.msgApi->GetMsgID(PMPI_NAMESPACE, PMPI_WRITE_MEMORY);
   msgLocals.msgApi->SubscribeMsg(msgLocals.endpointId, msgLocals.onWriteMemoryId, OnWriteMemory, nullptr);

   msgLocals.controllerProvider = std::make_unique<PinballPlugin::Controller::CtrlItemProvider<ControllerDef>>(msgLocals.msgApi, msgLocals.endpointId, CTLPI_CONTROLLERS_GET_MSG, CTLPI_CONTROLLERS_ON_CHG_MSG);

   SetupMsgApiAudioStreaming();
   SetupMsgApiVideoDisplays();
   SetupMsgApiSegDisplays();
   SetupMsgApiGameStates();
}

static void ReleaseMsgApi()
{
   assert(msgLocals.msgApi != nullptr);

   // Only release if we actually registered (we had a running machine)
   if (!msgLocals.registered)
      return;
   msgLocals.registered = false;

   msgLocals.msgApi->UnsubscribeMsg(msgLocals.onGetMachineStateId, OnGetMachineState, nullptr);
   msgLocals.msgApi->UnsubscribeMsg(msgLocals.onReadMemoryId, OnReadMemory, nullptr);
   msgLocals.msgApi->UnsubscribeMsg(msgLocals.onSaveNVRAMId, OnSaveNVRAM, nullptr);
   msgLocals.msgApi->UnsubscribeMsg(msgLocals.onWriteMemoryId, OnWriteMemory, nullptr);
   msgLocals.msgApi->ReleaseMsgID(msgLocals.onDmdCmdId);
   msgLocals.msgApi->ReleaseMsgID(msgLocals.onConsoleDataId);
   msgLocals.msgApi->ReleaseMsgID(msgLocals.onGetMachineStateId);
   msgLocals.msgApi->ReleaseMsgID(msgLocals.onReadMemoryId);
   msgLocals.msgApi->ReleaseMsgID(msgLocals.onSaveNVRAMId);
   msgLocals.msgApi->ReleaseMsgID(msgLocals.onWriteMemoryId);

   msgLocals.controllerProvider = nullptr;

   AudioUpdateMsg audioStreamStop {};
   audioStreamStop.sourceId = { msgLocals.endpointId, 0 };
   audioStreamStop.streamId = { msgLocals.endpointId, 0 };
   msgLocals.msgApi->BroadcastMsg(msgLocals.endpointId, msgLocals.onAudioUpdateId, &audioStreamStop); // End of stream
   msgLocals.audioProvider = nullptr;
   msgLocals.msgApi->ReleaseMsgID(msgLocals.onAudioCmdId);
   msgLocals.msgApi->ReleaseMsgID(msgLocals.onAudioLegacyCmdId);
   msgLocals.msgApi->ReleaseMsgID(msgLocals.onAudioUpdateId);

   msgLocals.displayProvider = nullptr;
   memset(msgLocals.displays, 0, sizeof(msgLocals.displays));
   msgLocals.nDisplays = 0;
   
   msgLocals.segDisplayProvider = nullptr;
   msgLocals.nSegDisplays = 0;
   memset(&msgLocals.segDisplays, 0, sizeof(msgLocals.segDisplays));
   msgLocals.nSortedSegLayout = 0;
   memset(&msgLocals.sortedSegLayout, 0, sizeof(msgLocals.sortedSegLayout));
   memset(&msgLocals.segLuminances, 0, sizeof(msgLocals.segLuminances));
   memset(&msgLocals.segPrevLuminances, 0, sizeof(msgLocals.segPrevLuminances));

   if (msgLocals.stateProvider)
   {
      for (const auto& group : msgLocals.stateProvider->GetItems())
      {
         for (unsigned int i = 0; i < group.nStates; i++)
         {
            if (const char* name = group.stateDefs[i].name; name)
            {
               group.stateDefs[i].name = nullptr;
               delete[] name;
            }
            if (const char* desc = group.stateDefs[i].desc; desc)
            {
               group.stateDefs[i].desc = desc;
               delete[] desc;
            }
         }
      }
   }
   msgLocals.stateProvider = nullptr;
}

static void OnGameStart(void*)
{
   if (msgLocals.msgApi)
   {
      SetupMsgApi();
      msgLocals.controllerProvider->SetItem({ msgLocals.endpointId, msgLocals.gameId.c_str() });
   }
}

static void OnGameEnd(void*)
{
   if (msgLocals.msgApi)
   {
      ReleaseMsgApi();
   }
}

PINMAMEAPI void PinmameSetMsgAPI(MsgPluginAPI* msgApi, unsigned int endpointId)
{
   assert(!msgLocals.registered);
   msgLocals.msgApi = msgApi;
   msgLocals.endpointId = endpointId;
}

static void SetMemMapImpl(uint8_t* platform, size_t platformSize, uint8_t* game, size_t gameSize)
{
   const auto parseAddress = [](const json& node, unsigned int& value) -> bool
      {
         if (node.is_number_unsigned())
         {
            value = node.get<unsigned int>();
            return true;
         }
         if (node.is_string())
         {
            const std::string& s = node.get_ref<const std::string&>();
            try
            {
               size_t pos = 0;
               // base 0 lets std::stoll auto-detect "0x"/"0X" (hex), leading "0" (octal), or decimal
               value = (unsigned int)std::stoll(s, &pos, 0);
               if (pos != s.size())
                  return false; // trailing garbage after the number
               return true;
            }
            catch (const std::exception&)
            {
               return false;
            }
         }
         return false;
      };

   // Pinball Memory Maps write their boolean flags as JSON booleans -- "invert": true -- not as
   // quoted strings. Reading them with is_string() therefore never matches and the flag is silently
   // ignored. Both spellings are accepted here so the flag applies either way.
   const auto jsonFlagIsSet = [](const json& node) -> bool
      {
         if (node.is_boolean())
            return node.get<bool>();
         if (node.is_string())
            return node.get_ref<const std::string&>() == "true";
         return false;
      };
   const auto jsonFlagIsClear = [](const json& node) -> bool
      {
         if (node.is_boolean())
            return !node.get<bool>();
         if (node.is_string())
            return node.get_ref<const std::string&>() == "false";
         return false;
      };

   struct MemRegion { unsigned int start; unsigned int end; int nibble; };
   std::vector<MemRegion> memRegions;
   bool isLittleEndianPlatform = false;
   if (platform && platformSize)
   {
      std::string platformString(platform, platform + platformSize);
      json platformDef = json::parse(platformString);
      if (platformDef.is_object() && platformDef.contains("endian") && platformDef["endian"].is_string() && platformDef["endian"].get<std::string>() == "little")
         isLittleEndianPlatform = true;
      if (platformDef.is_object() && platformDef.contains("memory_layout") && platformDef["memory_layout"].is_array())
      {
         for (const auto& regionDef : platformDef["memory_layout"]) {
            int nibble = -1;
            if (!regionDef.contains("nibble") || !regionDef["nibble"].is_string())
               continue;
            if (regionDef["nibble"].get<std::string>() == "low")
               nibble = 1;
            else if (regionDef["nibble"].get<std::string>() == "high")
               nibble = 2;
            else
               continue;
            unsigned int address;
            if (!regionDef.contains("address") || !parseAddress(regionDef["address"], address))
               continue;
            unsigned int size;
            if (!regionDef.contains("size") || !parseAddress(regionDef["size"], size))
               continue;
            memRegions.emplace_back(address, address + size - 1, nibble);
         }
      }
   }

   std::string gameString(game, game + gameSize);
   json memMapDef = json::parse(gameString);

   // The 'ch' encoding decodes through the map's char_map when it declares one: per the format
   // spec, "if the map has char_map metadata, all bytes (including 0x00) are indexes into that
   // string". It lives in _metadata, which traverse_and_collect walks as a group rather than
   // inheriting as a field, so it is read here and captured.
   std::string charMap;
   if (memMapDef.is_object() && memMapDef.contains("_metadata") && memMapDef["_metadata"].is_object())
   {
      const json& metadata = memMapDef["_metadata"];
      if (metadata.contains("char_map") && metadata["char_map"].is_string())
         charMap = metadata["char_map"].get<std::string>();
   }


   // Shared value lists. Since _fileformat 0.5 an entry's "values" may be a string naming a list in
   // _metadata.values rather than carrying the array inline, which the pricing tables for DIP
   // switches use heavily. Resolved here so the enum decode below can take either form.
   json sharedValueLists = json::object();
   if (memMapDef.is_object() && memMapDef.contains("_metadata") && memMapDef["_metadata"].is_object())
   {
      const json& metadata = memMapDef["_metadata"];
      if (metadata.contains("values") && metadata["values"].is_object())
         sharedValueLists = metadata["values"];
   }
   std::function<void(const json&, const std::string&, std::map<std::string, json>)> traverse_and_collect;
   traverse_and_collect = [&traverse_and_collect, &parseAddress, &jsonFlagIsSet, &jsonFlagIsClear, &memRegions, &charMap, &sharedValueLists, isLittleEndianPlatform](const json& node, const std::string& group, const std::map<std::string, json>& inherited_fields) {
      if (!node.is_object())
         return;

      std::map<std::string, json> fields = inherited_fields;
      if (node.contains("offsets") || node.contains("start"))
      {
         // Game state node
         for (const auto& [key, value] : node.items())
            fields[key] = value;
         std::string stateGroup;
         std::string desc;
         if (fields.contains("short_label") && fields["short_label"].is_string())
         {
            desc = fields["short_label"].get<std::string>();
            stateGroup = group + '\\' + desc;
            if (fields.contains("label") && fields["label"].is_string())
               desc = fields["label"].get<std::string>();
         }
         else if (fields.contains("label") && fields["label"].is_string())
         {
            desc = fields["label"].get<std::string>();
            stateGroup = group + '\\' + desc;
         }
         else
         {
            stateGroup = group;
         }

         if (!fields.contains("encoding") || !fields["encoding"].is_string())
            return;
         const std::string encoding = fields["encoding"].get<std::string>();
         if (encoding == "dipsw")
            return; // Drop as DIP switches are already directly exposed

         // Data block is defined by either:
         // - start and end (byte at end is included)
         // - start and end = start + length - 1
         // - offsets (if there is a single one, then it is to be considered as 'start' like above)
         // 
         // Then bytes are processed:
         // - reversed if self.little_endian() and encoding in ['bcd', 'int', 'bits', 'bool']
         //   . it may be defined in the metadata with 'big_endian' => unused in latest maps
         //   . it may be defined at the entry level with 'endian' = 'little' or 'big'
         // - compacted by nibbles if it is not set to 'both' nibbles (4 high or 4 low bits)
         //   . if entry has 'packed=false', replace file's default with 'nibble=low' => unused in latest maps
         //   . if entry defines its own 'nibble', use it
         //   . if not, search in the platform memory_layout, the nibble that applies to the first address
         //   . if not defined, defaults to both nibbles
         // - masked if 'mask' is set
         //
         // For encoding, see https://github.com/tomlogic/py-pinmame-nvmaps/blob/00ea7847545c9edd84613db99c7dd54976ddf568/nvram_parser.py#L738
         std::vector<unsigned int> offsets;
         if (fields.contains("offsets") && fields["offsets"].is_array())
         {
            for (const auto& subNode : fields["offsets"]) {
               unsigned int offset;
               if (!parseAddress(subNode, offset))
                  return;
               offsets.push_back(offset);
            }
            if (unsigned int length; offsets.size() == 1 && fields.contains("length") && parseAddress(fields["length"], length))
            {
               for (unsigned int i = 1; i < length; i++)
                  offsets.push_back(offsets[0] + i);
            }
         }
         else if (unsigned int start; fields.contains("start") && parseAddress(fields["start"], start))
         {
            if (unsigned int end; fields.contains("end") && parseAddress(fields["end"], end))
            {
               if (end < start)
                  return;
               for (unsigned int i = start; i <= end; i++)
                  offsets.push_back(i);
            }
            else if (unsigned int length; fields.contains("length") && parseAddress(fields["length"], length))
            {
               for (unsigned int i = 0; i < length; i++)
                  offsets.push_back(start + i);
            }
            else
            {
               offsets.push_back(start);
            }
         }
         else
         {
            return;
         }
         if (offsets.empty())
            return;

         unsigned int type = 0;
         std::function<void(unsigned int index, void* pResult)> getter;
         if (encoding == "int" || encoding == "bcd" || encoding == "bits" || encoding == "bool" || encoding == "enum")
         {
            const bool isBCD = encoding == "bcd";
            const bool isBool = encoding == "bool";
            unsigned int byteMask = 0xFF;
            if (fields.contains("mask"))
               parseAddress(fields["mask"], byteMask);
            int nibble = 0;
            for (const auto& region : memRegions)
            {
               if (region.start <= offsets[0] && offsets[0] <= region.end)
               {
                  nibble = region.nibble;
                  break;
               }
            }
            if (fields.contains("packed") && jsonFlagIsClear(fields["packed"]))
               nibble = 1;
            else if (fields.contains("nibble") && fields["nibble"].is_string())
            {
               const std::string nibbleLiteral = fields["nibble"].get<std::string>();
               if (nibbleLiteral == "both")
                  nibble = 0;
               else if (nibbleLiteral == "low")
                  nibble = 1;
               else if (nibbleLiteral == "high")
                  nibble = 2;
            }
            const bool isReversed = fields.contains("invert") && jsonFlagIsSet(fields["invert"]);
            bool isLittleEndian = isLittleEndianPlatform;
            if (fields.contains("endian") && fields["endian"].is_string())
            {
               const std::string endian = fields["endian"].get<std::string>();
               if (endian == "little")
                  isLittleEndian = true;
               else if (endian == "big")
                  isLittleEndian = false;
            }
            const double valueScale = fields.contains("scale") && fields["scale"].is_number() ? fields["scale"].get<double>() : 1.0;
            const double valueOffset = fields.contains("offset") && fields["offset"].is_number() ? fields["offset"].get<double>() : 0.0;
            // An enum's decoded number is an index into "values", not the value itself. The parser
            // never read that array, so every enum state reported its raw index -- which is wrong
            // for any consumer, and actively harmful where the map uses the mapping to mark states
            // invalid. alpok_l6's game_over is the case that surfaced it: bit 1 is tilt, so the
            // 0xFF the status byte passes through at ball transitions masks to 0b11, an index the
            // map maps to false. Returning 3 instead made every ball change look like a game end.
            //
            // "values" may be the array itself or, since _fileformat 0.5, a string naming a list in
            // _metadata.values.
            std::vector<json> enumValues;
            if (encoding == "enum" && fields.contains("values"))
            {
               const json& declared = fields["values"];
               const json* resolved = nullptr;
               if (declared.is_array())
                  resolved = &declared;
               else if (declared.is_string())
               {
                  const std::string& key = declared.get_ref<const std::string&>();
                  if (sharedValueLists.contains(key) && sharedValueLists[key].is_array())
                     resolved = &sharedValueLists[key];
               }
               if (resolved != nullptr)
                  enumValues.assign(resolved->begin(), resolved->end());
            }

            // The mapped values decide what the state reports. Booleans and numbers stay numeric;
            // a list holding any string is reported as a string, since that is what the label is.
            // A list of anything else is left alone rather than guessed at, and decodes as before.
            bool enumIsString = false;
            bool enumUsable = !enumValues.empty();
            for (const json& value : enumValues)
            {
               if (value.is_string())
                  enumIsString = true;
               else if (!value.is_boolean() && !value.is_number())
                  enumUsable = false;
            }
            if (!enumUsable)
               enumValues.clear();

            type = enumIsString ? CTLPI_STATE_FORMAT_STRING : CTLPI_STATE_FORMAT_INT64;
            getter = [offsets, nibble, byteMask, isBCD, isBool, isReversed, isLittleEndian, valueScale, valueOffset, enumValues, enumIsString](unsigned int index, void* pResult)
               {
                  int64_t v = 0;

                  // Decode memory (as we are running asynchronously so we can't use cpunum_read_byte which would switch CPU context)
                  // FIXME We take for granted that we will read in a continuous block of RAM (dangerous)
                  // FIXME we consider that the map always apply to CPU #0 which should be true, but there may be exceptions to this
                  const unsigned int baseOffset = isLittleEndian ? offsets.back() : offsets.front();
                  const uint8_t* const ptr = MainCPUReadBase(baseOffset);
                  if (ptr == nullptr)
                     return;
                  // As the format's reference parser (py-pinmame-nvmaps nvram_parser.py, get_bytes) does: the bytes of the field
                  // in big endian order; for a 4-bit memory (nibble of the field, or of the platform region holding it), the
                  // selected nibble of each byte, packed two by two into bytes (a lone first nibble when their count is odd); then
                  // the mask, which applies to these packed bytes. A mask is authored against the value as the machine stores it:
                  // a lamp of a Bally 5101 RAM, kept by PinMAME in the high nibble of its byte with the low nibble set to 0xF, is
                  // 'mask 0x04' (bit 2 of the nibble), not 0x40, and a mask applied to the whole byte reads the 0xF.
                  uint8_t bytes[32];
                  size_t count = 0;
                  uint8_t packed = 0;
                  size_t remaining = std::min(offsets.size(), sizeof(bytes) * (nibble == 0 ? 1 : 2));
                  const auto push = [&](unsigned int offset)
                  {
                     if (remaining == 0)
                        return;
                     const uint8_t b = *(ptr + offset - baseOffset);
                     remaining--;
                     if (nibble == 0)
                        bytes[count++] = b & byteMask;
                     else
                     {
                        packed = static_cast<uint8_t>((packed << 4) | (nibble == 1 ? (b & 0x0F) : (b >> 4)));
                        if (remaining % 2 == 0)
                        {
                           bytes[count++] = packed & byteMask;
                           packed = 0;
                        }
                     }
                  };
                  if (isLittleEndian)
                     for (auto it = offsets.rbegin(); it != offsets.rend(); ++it)
                        push(*it);
                  else
                     for (const auto offset : offsets)
                        push(offset);
                  for (size_t i = 0; i < count; i++)
                  {
                     const uint8_t num = bytes[i];
                     if (isBCD)
                     {
                        const uint8_t dig1 = (num & 0x0F);
                        const uint8_t dig2 = (num >> 4);
                        v = (v * 100) + (dig2 > 9 ? 0 : dig2 * 10) + (dig1 > 9 ? 0 : dig1);
                     }
                     else
                        v = (v << 8) | num;
                  }

                  if (valueOffset != 0.0 || valueScale != 1.0)
                     v = static_cast<int64_t>(valueOffset + valueScale * static_cast<double>(v));

                  if (isBool)
                  {
                     if (isReversed)
                        v = v == 0 ? 1 : 0;
                     else
                        v = v == 0 ? 0 : 1;
                  }

                  // Map the decoded number through the enum's value list. An index the list does
                  // not cover cannot be a value, so it reports the format's default rather than the
                  // index itself, which is what the getters already do when a state is unavailable.
                  if (!enumValues.empty())
                  {
                     if (v < 0 || (size_t)v >= enumValues.size())
                     {
                        if (enumIsString)
                           *static_cast<const char**>(pResult) = "";
                        else
                           *static_cast<int64_t*>(pResult) = 0;
                        return;
                     }
                     const json& mapped = enumValues[(size_t)v];
                     if (enumIsString)
                     {
                        const std::string text = mapped.is_string() ? mapped.get<std::string>() : mapped.dump();
                        snprintf(msgLocals.memMapStringBuffer, sizeof(msgLocals.memMapStringBuffer), "%s", text.c_str());
                        *static_cast<const char**>(pResult) = msgLocals.memMapStringBuffer;
                        return;
                     }
                     v = mapped.is_boolean() ? (mapped.get<bool>() ? 1 : 0) : mapped.get<int64_t>();
                  }

                  *static_cast<int64_t*>(pResult) = v;
               };
         }
         else if (encoding == "ch")
         {
            // The cheat sheet in the map format spec marks mask as applying to ch, and the encoding
            // notes describe char_map and null for it. None of the three were implemented, so a map
            // that relies on them decoded to raw bytes: initials came back lowercase where a mask of
            // 0x5F was meant to upcase them, and came back as arbitrary bytes on the maps that index
            // a char_map rather than ASCII.
            unsigned int byteMask = 0xFF;
            if (fields.contains("mask"))
               parseAddress(fields["mask"], byteMask);
            std::string nullMode;
            if (fields.contains("null") && fields["null"].is_string())
               nullMode = fields["null"].get<std::string>();

            type = CTLPI_STATE_FORMAT_STRING;
            getter = [offsets, byteMask, nullMode, charMap](unsigned int index, void* pResult)
               {
                  const unsigned int baseOffset = offsets[0];
                  const uint8_t* const ptr = MainCPUReadBase(baseOffset);
                  if (ptr == nullptr)
                     return;

                  assert(offsets.size() < sizeof(msgLocals.memMapStringBuffer));
                  char* pStr = msgLocals.memMapStringBuffer;
                  for (auto offset : offsets)
                  {
                     const uint8_t byte = (*(ptr + (int)(offset - baseOffset))) & byteMask; // signed: "offsets" may list bytes in any order (initials kept back to front)

                     if (byte == 0)
                     {
                        if (nullMode == "terminate")
                           break;
                        if (nullMode == "ignore")
                           continue;
                     }

                     if (!charMap.empty())
                        *pStr = byte < charMap.length() ? charMap[byte] : '?';
                     else
                        *pStr = (byte >= 32 && byte <= 126) ? (char)byte : '?';
                     pStr++;
                  }

                  *pStr = 0;
              
                  *static_cast<const char**>(pResult) = msgLocals.memMapStringBuffer;
               };
         }
         else
            return;

         msgLocals.memMapStates.emplace_back(stateGroup, desc, type, getter);
      }
      else
      {
         // Other nodes: goes down the group hierarchy
         for (const auto& [key, value] : node.items())
            if (!value.is_object() && !value.is_array())
               fields[key] = value;

         std::string subGroup = group.empty() ? "" : (group + '\\');
         for (const auto& [key, value] : node.items()) {
            if (value.is_object()) {
               traverse_and_collect(value, subGroup + key, fields);
            }
            else if (value.is_array()) {
               for (const auto& subNode : value) {
                  traverse_and_collect(subNode, subGroup + key, fields);
               }
            }
         }
      }
      };

   msgLocals.memMapStates.clear();
   traverse_and_collect(memMapDef, "", {});
   std::stable_sort(msgLocals.memMapStates.begin(), msgLocals.memMapStates.end(), [](const auto& a, const auto& b) {
      if (int s = a.group.compare(b.group); s != 0)
         return s < 0;
      if (int s = a.name.compare(b.name); s != 0)
         return s < 0;
      return false;
      });
}

/******************************************************
 * PinmameSetMemMap
 ******************************************************/

PINMAMEAPI void PinmameSetMemMap(uint8_t* platform, size_t platformSize, uint8_t* game, size_t gameSize)
{
	// Map files are read from disk at a path the host chooses, so a truncated or hand-edited
	// file is reachable input rather than a build bug. nlohmann::json signals that by throwing,
	// which would cross this C boundary and terminate the host, so failure is contained here
	// and reported the same way an empty map is: no states.
	try {
		SetMemMapImpl(platform, platformSize, game, gameSize);
	}
	catch (const std::exception& e) {
		msgLocals.memMapStates.clear();
		libpinmame_log_error("PinmameSetMemMap(): failed to parse memory map: %s", e.what());
	}
}

static void SetGameDefImpl(const uint8_t* game, size_t gameSize)
{
   msgLocals.gameDefStates.clear();
   if (!game || gameSize == 0)
      return;

   // Machine definitions (see https://github.com/vpinball/pinmame-game-defs) declare their
   // I/O devices in 'inputs'/'outputs' arrays. Each item binds to a group identifying the
   // state group it belongs to and a device which is the public address reported as mappingId.
   const json gameDef = json::parse(std::string(reinterpret_cast<const char*>(game), gameSize));
   static const std::pair<const char*, uint32_t> groupMap[] = {
      { "pinmame.input.switch",    PMPI_GROUP_SWITCH },
      { "pinmame.input.dip",       PMPI_GROUP_DIPSWITCH },
      { "pinmame.output.solenoid", PMPI_GROUP_SOLENOID },
      { "pinmame.output.gi",       PMPI_GROUP_GI },
      { "pinmame.output.lamp",     PMPI_GROUP_LAMP },
   };
   for (const char* section : { "inputs", "outputs" })
   {
      if (!gameDef.contains(section) || !gameDef[section].is_array())
         continue;
      for (const json& item : gameDef[section])
      {
         if (!item.is_object() || !item.contains("label") || !item["label"].is_string()
            || !item.contains("binding") || !item["binding"].is_object()
            || !item["binding"].contains("group") || !item["binding"]["group"].is_string()
            || !item["binding"].contains("device") || !item["binding"]["device"].is_number_integer())
            continue;
         // mappingIds are 16 bit (negative switch numbers as their uint16 pattern), skip what doesn't fit instead of wrapping onto another device
         const long long device = item["binding"]["device"].get<long long>();
         if (device < -32768 || device > 65535)
            continue;
         for (const auto& [name, groupId] : groupMap)
            if (item["binding"]["group"] == name)
               msgLocals.gameDefStates[std::make_pair(groupId, static_cast<uint16_t>(device))] = item["label"].get<std::string>();
      }
   }
}

/******************************************************
 * PinmameSetGameDef
 ******************************************************/

PINMAMEAPI PINMAME_STATUS PinmameSetGameDef(const uint8_t* game, size_t gameSize)
{
	// the definition is applied when a game starts (SetupMsgApiGameStates), which reads it from the main thread
	if (_isRunning) {
		libpinmame_log_error("PinmameSetGameDef(): cannot change the game definition while a game is running");
		return PINMAME_STATUS_GAME_ALREADY_RUNNING;
	}

	// Same failure containment as PinmameSetMemMap: the definition file is host-provided
	// input that may be truncated or hand-edited, so parsing errors must not cross the C boundary.
	try {
		SetGameDefImpl(game, gameSize);
	}
	catch (const std::exception& e) {
		msgLocals.gameDefStates.clear();
		libpinmame_log_error("PinmameSetGameDef(): failed to parse game definition: %s", e.what());
	}
	return PINMAME_STATUS_OK;
}
