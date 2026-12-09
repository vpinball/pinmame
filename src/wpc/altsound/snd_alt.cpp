// license:BSD-3-Clause
// copyright-holders:Carsten Wächter

#define NOMINMAX

#include "snd_alt.h"

// Std Library includes
#include <algorithm>
#include <ctime>
#include <cstring>
#include <ostream>
#include <sys/stat.h>

#ifdef __cplusplus
  extern "C" {
#endif
  #include "core.h"
  #include "osdepend.h"
  #include "snd_cmd.h"
#ifdef __cplusplus
  }
#endif

// local includes
#include "osdepend.h"
#include "gen.h"
#include "altsound_processor_base.hpp"
#include "altsound_processor.hpp"
#include "gsound_processor.hpp"
#include "altsound_file_parser.hpp"
#include "altsound_ini_processor.hpp"
#include "inipp.h"
#include "altsound_data.hpp"
#include "altsound_logger.hpp"
#include "miniaudio_bass_compat.hpp"
#include "miniaudio_private.h"

#include <miniaudio/miniaudio.h>

// namespace scope resolution
using std::string;
using std::endl;

// Global logging instance
AltsoundLogger alog("altsound.log");

// Data structure to hold sample behaviors
BehaviorInfo music_behavior;
BehaviorInfo callout_behavior;
BehaviorInfo sfx_behavior;
BehaviorInfo solo_behavior;
BehaviorInfo overlay_behavior;

// Instance of global thread synchronization mutex
std::mutex io_mutex;

// Instance of global array of miniaudio channels
StreamArray channel_stream;

// miniaudio engine instance (owned by the miniaudio_bass_compat layer)
extern ma_engine* g_engine;
extern uint32_t g_channels;
extern uint32_t g_sampleRate;

// ---------------------------------------------------------------------------
// Constants
// ---------------------------------------------------------------------------

#define FILTERED_INCOMPLETE 999

// ---------------------------------------------------------------------------
// Externals
// ---------------------------------------------------------------------------

extern "C" char g_szGameName[256];

// ---------------------------------------------------------------------------
// Globals
// ---------------------------------------------------------------------------

// Command storage and workspace
CmdData cmds;
static bool new_sound_commands = false; // "new_sound_commands" of the pack's altsound.ini, see preprocess_commands

// Initialization support
BOOL is_initialized = FALSE;
BOOL run_once = TRUE;
BOOL altsound_stable = TRUE;

// Processing instance to specialize command handling
AltsoundProcessorBase *processor = nullptr;

// Use ROM control commands to control master volume
bool use_rom_ctrl = true;

// ---------------------------------------------------------------------------
// Function prototypes
// ---------------------------------------------------------------------------

// get path to VPinMAME
std::string get_vpinmame_path();

// ---------------------------------------------------------------------------
// Audio mixing
//
// miniaudio owns the audio thread and mixes every playing ma_sound, then plays
// the result directly on the default output device.  onProcess is invoked from
// that thread after each mix; we use it to fire the SYNCPROCs of streams that
// just ended.  The end notifications are queued (not fired) by the miniaudio
// end callback, because firing a SYNCPROC frees its sound, which must not
// happen from within the end callback itself
// ---------------------------------------------------------------------------

static void AltsoundEngineProcess(void* pUserData, float* pFramesOut, ma_uint64 frameCount)
{
	std::vector<EndedStream> ended;
	{
		std::lock_guard<std::mutex> lock(g_endedMutex);
		ended.swap(g_endedStreams);
	}

	for (const auto& e : ended)
		e.callback(e.hsync, e.hstream, 0, e.userdata);
}

// ---------------------------------------------------------------------------
// Functional code
// ---------------------------------------------------------------------------

extern "C" void alt_sound_handle(int boardNo, int cmd, int src, int legacyBoard)
{
	ALT_DEBUG(0, "");
	ALT_DEBUG(0, "BEGIN alt_sound_handle()");
	INDENT;

	if (!is_initialized && altsound_stable) {
		is_initialized = alt_sound_init(&cmds);
		altsound_stable = is_initialized;
	}

	if (!is_initialized || !altsound_stable) {
		ALT_ERROR(0, "Altsound unstable. Processing skipped.");

		OUTDENT;
		ALT_DEBUG(0, "END alt_sound_handle()");
		return;
	}

	// The boards whose driver now logs the real sound commands in place of the data writes 3.6 and before
	// logged (SNDBRD_DATALOG_LEGACY) send both: the data writes (SND_CMD_LEGACY) for the packs made back then,
	// the driver's commands for the newer ones (new_sound_commands = 1). Take only the pack's
	if (src == SND_CMD_LEGACY ? new_sound_commands : (src == SND_CMD_DRIVER && legacyBoard && !new_sound_commands)) {
		ALT_DEBUG(0, "Command %04X not of the stream the pack was made for, skipped", cmd);

		OUTDENT;
		ALT_DEBUG(0, "END alt_sound_handle()");
		return;
	}

	// follow the master volume (-32..+32 dB, positive values are a gain), like the emulated sound
	const float master_vol = powf(10.f, (float)osd_get_mastervolume() / 20.f);
	processor->setMasterVol(master_vol);
	ALT_DEBUG(0, "Master Volume (Post Attenuation): %.02f", master_vol);

	cmds.cmd_counter++;

	//Shift all commands up to free up slot 0
	for (int i = ALT_MAX_CMDS - 1; i > 0; --i)
		cmds.cmd_buffer[i] = cmds.cmd_buffer[i - 1];

	cmds.cmd_buffer[0] = cmd; //add command to slot 0

	// pre-process commands based on ROM hardware platform
	preprocess_commands(&cmds, cmd, src);

	if (cmds.cmd_filter || (cmds.cmd_counter & 1) != 0) {
		// Some commands are 16-bits collected from two 8-bit commands.  If
		// the command is filtered or we have not received enough data yet,
		// try again on the next command
		//
		// NOTE:
		// Command size and filter requirements are ROM hardware platform
		// dependent.  The command preprocessor will take care of the
		// bookkeeping

		// Store the command for accumulation
		cmds.stored_command = cmd;

		if (cmds.cmd_filter) {
			ALT_DEBUG(0, "Command filtered: %04X", cmd);
		}

		if ((cmds.cmd_counter & 1) != 0) {
			ALT_DEBUG(0, "Command incomplete: %04X", cmd);
		}
		
		OUTDENT;
		ALT_DEBUG(0, "END alt_sound_handle");
		return;
	}
	ALT_DEBUG(0, "Command complete. Processing...");

	// combine stored command with the current
	unsigned int cmd_combined = (cmds.stored_command << 8) | cmd;

	// System 11 machines with two sound boards: both take bytes 01..FF, so the commands of
	// board 1 (the separate sound board) are 0x01xx when the pack has a sample for them (as libaltsound)
	if (boardNo == 1 && (core_gameData->gen == GEN_S11X || core_gameData->gen == GEN_S11B2)
		&& processor->hasSample(0x0100 | cmd_combined))
		cmd_combined |= 0x0100;

	// Handle the resulting command
	if (!ALT_CALL(processor->handleCmd(cmd_combined))) {
		ALT_WARNING(0, "FAILED processor::handleCmd()");

		postprocess_commands(cmd_combined);
		
		OUTDENT;
		ALT_DEBUG(0, "END alt_sound_handle()");
		return;
	}
	ALT_INFO(0, "SUCCESS processor::handleCmd()");

	//DAR@20230522 I don't know what this does yet
	postprocess_commands(cmd_combined);

	OUTDENT;
	ALT_DEBUG(0, "END alt_sound_handle()");
	ALT_DEBUG(0, "");
}

// ---------------------------------------------------------------------------

BOOL alt_sound_init(CmdData* cmds_out)
{
	ALT_DEBUG(0, "BEGIN alt_sound_init()");
	INDENT;

	// DAR@20230616
	// This shouldn't happen, so if it does, log it
	if (processor) {
		ALT_ERROR(0, "Processor already defined");
		delete processor;
		processor = nullptr;
	}

	// initialize channel_stream storage
	std::fill(channel_stream.begin(), channel_stream.end(), nullptr);

	// Seed random number generator
	srand(static_cast<unsigned int>(time(NULL)));

	// get path to altsound folder for the current game
	string altsound_path;
	const string vpm_path = get_vpinmame_path();
	if (!vpm_path.empty()) {
		altsound_path = vpm_path + "/altsound/" + g_szGameName;
		ALT_INFO(0, "Path to altsound: %s", altsound_path.c_str());
	}
	else {
		ALT_ERROR(0, "VPinMAME not found");

		OUTDENT;
		ALT_DEBUG(0, "END alt_sound_init()");
		return false;
	}

	// parse .ini file
	AltsoundIniProcessor ini_proc;

	if (!ini_proc.parse_altsound_ini(altsound_path)) {
		ALT_ERROR(0, "Failed to parse_altsound_ini(%s)", altsound_path.c_str());
		
		OUTDENT;
		ALT_DEBUG(0, "END alt_sound_init()");
		return FALSE;
	}

	const string format = ini_proc.getAltsoundFormat();

	const std::string game_name(g_szGameName);

	if (format == "g-sound") {
		// G-Sound only supports new CSV format. No need to specify format
		// in the constructor
		processor = new GSoundProcessor(game_name, vpm_path);
	}
	else if (format == "altsound" || format == "legacy") {
		// Traditional altsound processor handles existing CSV and legacy
		// PinSound format so it must be specified in the constructor
		processor = new AltsoundProcessor(game_name, vpm_path, format);
	}
	else {
		ALT_ERROR(0, "Unknown AltSound format: %s", format.c_str());

		OUTDENT;
		ALT_DEBUG(0, "END alt_sound_init()");
		return FALSE;
	}
	ALT_INFO(0, "%s processor created", format.c_str());

	processor->setMasterVol(1.0f);
	processor->setGlobalVol(1.0f);
	processor->romControlsVol(ini_proc.usingRomVolumeControl());
	processor->recordSoundCmds(ini_proc.recordSoundCmds());
	processor->setSkipCount(ini_proc.getSkipCount());
	processor->useLoopPoints(ini_proc.usingLoopPoints());
	new_sound_commands = ini_proc.newSoundCommands();

	// perform processor initialization (load samples, etc)
	processor->init();

	// initialize the command bookkeeping structure
	cmds_out->cmd_counter = 0;
	cmds_out->stored_command = -1;
	cmds_out->cmd_filter = 0;
	std::fill_n(cmds_out->cmd_buffer, ALT_MAX_CMDS, ~0);

	// Initialize the miniaudio engine on the default playback device.  The
	// engine mixes all altsound streams and plays them directly, the same way
	// the BASS backend used to
	g_sampleRate = 44100; //!! get sample rate from VPM?
	g_channels = 2;

	MiniAudio_ClearLoopPointCache(); // a new session may come with changed sample files

	g_engine = new ma_engine();
	const ma_result ma_res = altsound_ma_engine_init_device(g_channels, g_sampleRate,
		AltsoundEngineProcess, nullptr, g_engine);
	if (ma_res != MA_SUCCESS) {
		MiniAudio_ErrorSetCode(ma_res);
		ALT_ERROR(0, "miniaudio initialization error: %s", get_miniaudio_err());

		delete g_engine;
		g_engine = nullptr;

		delete processor;
		processor = nullptr;

		OUTDENT;
		ALT_DEBUG(0, "END alt_sound_init()");
		return FALSE;
	}
	altsound_ma_engine_start(g_engine);

	// disable the global mixer to mute ROM sounds in favor of altsound
	mixer_sound_enable_global_w(0);

	//DAR@20230520
	// This code does not appear to be necessary. The call above which sets the
	// global mixer status seems to do the trick. If it's really
	// required for WPC89 generation, there should be an explicit check for it and
	// this code should be executed in that case only
	//	int ch;
	//	// force internal PinMAME volume mixer to 0 to mute emulated sounds & musics
	//	// required for WPC89 sound board
	//	LOG(("MUTING INTERNAL PINMAME MIXER"));
	//	for (ch = 0; ch < MIXER_MAX_CHANNELS; ch++) {
	//		const char* mixer_name = mixer_get_name(ch);
	//		if (mixer_name != NULL)	{
	//			mixer_set_volume(ch, 0);
	//		}
	//		else {
	//			LOG(("MIXER_NAME (Channel %d) IS NULL", ch));
	//		}
	//	}

	OUTDENT;
	ALT_DEBUG(0, "END alt_sound_init()");
	return TRUE;
}

// ---------------------------------------------------------------------------

extern "C" void alt_sound_exit() {
	ALT_DEBUG(0, "BEGIN alt_sound_exit()");
	INDENT;

	// Initialization support
	is_initialized = FALSE;
	run_once = TRUE;
	altsound_stable = TRUE;
	use_rom_ctrl = true;

	// Stop miniaudio's audio thread first so no further mixing/onProcess callbacks run while streams and engine are ended
	if (g_engine)
		altsound_ma_engine_stop(g_engine);

	// Discard any end-of-stream notifications that were never drained, the streams they reference are about to be freed
	{
		std::lock_guard<std::mutex> lock(g_endedMutex);
		g_endedStreams.clear();
	}

	// clean up processor
	delete processor;
	processor = nullptr;

	// DAR@20230618
	// This needs to happen AFTER the processor is deleted.  Uninitializing the
	// engine cleans up resources that are still held by the processor.  If this
	// is called first, it will cause an error to be logged when shutting down
	if (g_engine) {
		altsound_ma_engine_uninit(g_engine);
		delete g_engine;
		g_engine = nullptr;
		ALT_INFO(0, "SUCCESS miniaudio engine uninit");
	}

	OUTDENT;
	ALT_DEBUG(0, "END alt_sound_exit()");
}

// ---------------------------------------------------------------------------

extern "C" void alt_sound_pause(BOOL pause) {
	ALT_DEBUG(0, "BEGIN alt_sound_pause()");
	INDENT;

	// under io_mutex, as the stream end callbacks (miniaudio thread) free streams too
	std::lock_guard<std::mutex> guard(io_mutex);

	if (pause) {
		ALT_INFO(0, "Pausing stream playback (ALL)");

		// Pause all channels
		for (int i = 0; i < ALT_MAX_CHANNELS; ++i) {
			if (!channel_stream[i])
				continue;

			const unsigned int stream = channel_stream[i]->hstream;
			if (MiniAudio_ChannelIsActive(stream) == MINIAUDIO_ACTIVE_PLAYING) {
				if (!MiniAudio_ChannelPause(stream)) {
					ALT_WARNING(0, "FAILED MiniAudio_ChannelPause(%u): %s", stream, get_miniaudio_err());
				}
				else {
					ALT_INFO(0, "SUCCESS MiniAudio_ChannelPause(%u)", stream);
				}
			}
		}
	}
	else {
		ALT_INFO(0, "Resuming stream playback (ALL)");

		// Resume all channels
		for (int i = 0; i < ALT_MAX_CHANNELS; ++i) {
			if (!channel_stream[i])
				continue;

			const unsigned int stream = channel_stream[i]->hstream;
			if (MiniAudio_ChannelIsActive(stream) == MINIAUDIO_ACTIVE_PAUSED) {
				if (!MiniAudio_ChannelPlay(stream, false)) {
					ALT_WARNING(0, "FAILED MiniAudio_ChannelPlay(%u): %s", stream, get_miniaudio_err());
				}
				else {
					ALT_INFO(0, "SUCCESS MiniAudio_ChannelPlay(%u)", stream);
				}
			}
		}
	}

	OUTDENT;
	ALT_DEBUG(0, "END alt_sound_pause()");
}

// ---------------------------------------------------------------------------

void preprocess_commands(CmdData* cmds_out, int cmd_in, int src)
{
	ALT_DEBUG(0, "BEGIN preprocess_commands()");
	INDENT;

	// Get hardware generation
	const UINT64 hardware_gen = core_gameData->gen;
	ALT_DEBUG(0, "MAME_GEN: 0x%llx", (unsigned long long)hardware_gen);

	// syntactic candy
	unsigned int* cmd_buffer = cmds_out->cmd_buffer;
	unsigned int* cmd_counter = &cmds_out->cmd_counter;
	unsigned int* cmd_filter = &cmds_out->cmd_filter;
	int* stored_command = &cmds_out->stored_command;

	if ((hardware_gen == GEN_WPCDCS) ||
		(hardware_gen == GEN_WPCSECURITY) ||
		(hardware_gen == GEN_WPC95DCS) ||
		(hardware_gen == GEN_WPC95))
	{
		// For future improvements, also check https://github.com/mjrgh/DCSExplorer/ for a lot of new info on the DCS inner workings

		// E.g.: One more note on command processing: each byte of a command sequence must be received on the DCS side within 100ms of the previous byte.
		//   The DCS software clears any buffered bytes if more than 100ms elapses between consecutive bytes.
		//   This implies that a sender can wait a little longer than 100ms before sending the first byte of a new command if it wants to essentially reset the network connection,
		//   ensuring that the DCS receiver doesn't think it's in the middle of some earlier partially-sent command sequence. 

		ALT_DEBUG(0, "Hardware Generation: GEN_WPCDCS, GEN_WPCSECURITY, GEN_WPC95DCS, GEN_WPC95");

		if ((cmd_buffer[3] == 0x55) && (cmd_buffer[2] >= 0xAB) && (cmd_buffer[2] <= 0xB0) && (cmd_buffer[1] == (cmd_buffer[0] ^ 0xFF))) // per-DCS-channel mixing level, but on our interpretation level we do not have any knowledge about the internal channel structures of DCS
		{
			ALT_DEBUG(0, "Change volume pc %u %u", cmd_buffer[2], cmd_buffer[1]);

			for (int i = 0; i < ALT_MAX_CMDS; ++i)
				cmd_buffer[i] = ~0;

			*cmd_counter = 0;
			*cmd_filter = 1;
		}
		else
		if ((cmd_buffer[3] == 0x55) && (cmd_buffer[2] == 0xC2)) // DCS software major version number
		{
			for (int i = 0; i < ALT_MAX_CMDS; ++i)
				cmd_buffer[i] = ~0;

			*cmd_counter = 0;
			*cmd_filter = 1;
		}
		else
		if ((cmd_buffer[3] == 0x55) && (cmd_buffer[2] == 0xC3)) // DCS software minor version number
		{
			for (int i = 0; i < ALT_MAX_CMDS; ++i)
				cmd_buffer[i] = ~0;

			*cmd_counter = 0;
			*cmd_filter = 1;
		}
		else
		if ((cmd_buffer[3] == 0x55) && (cmd_buffer[2] >= 0xBA) && (cmd_buffer[2] <= 0xC1) && (cmd_buffer[1] == (cmd_buffer[0] ^ 0xFF))) // mystery command, see http://mjrnet.org/pinscape/dcsref/DCS_format_reference.html#SpecialCommands
		{
			for (int i = 0; i < ALT_MAX_CMDS; ++i)
				cmd_buffer[i] = ~0;

			*cmd_counter = 0;
			*cmd_filter = 1;
		}
		else
		if (((cmd_buffer[3] == 0x55) && (cmd_buffer[2] == 0xAA))) // change master volume?
			// DAR@20240208 The check below is dangerous.  If this is still a 
			//              problem, it would be better to revisit it when it
			//              reappears to implement a more robust solution that
			//              works for all systems
			//              See https://github.com/vpinball/pinmame/issues/220
			// Maybe implementing the 'nothing happened in >100ms' reset queue (see above) would also resolve this??
			//||
			//((cmd_buffer[2] == 0x00) && (cmd_buffer[1] == 0x00) && (cmd_buffer[0] == 0x00))) // glitch in command buffer?
		{
			if ((cmd_buffer[3] == 0x55) && (cmd_buffer[2] == 0xAA) && (cmd_buffer[1] == (cmd_buffer[0] ^ 0xFF))) { // change volume op (following first byte = volume, second = ~volume, if these don't match: ignore)
				// DAR@20230518
				// I don't know why this is nerfing the volume.  It does not
				// appear to work correctly in all cases.
				// Answer: This is according to the DCS format reference, see e.g.
				// http://mjrnet.org/pinscape/dcsref/DCS_format_reference.html#SpecialCommands
				if (processor->romControlsVol()) {
					//processor->setGlobalVol(std::min((float)cmd_buffer[1] / 127.f, 1.0f)); //!! input is 0..255 (or ..248 in practice? BUT at least MM triggers 255 at max volume in the menu) though, not just 0..127!
					processor->setGlobalVol((cmd_buffer[1] == 0) ? 0.f : std::min(powf(0.981201f, (float)(255u - cmd_buffer[1])) * 4.0f,1.0f)); //!! *4 is magic, similar to the *2 above
					ALT_INFO(0, "Change volume %.02f (%u)", processor->getGlobalVol(), cmd_buffer[1]);
				}
			}
			else
				ALT_DEBUG(0, "Command filtered %02X %02X %02X %02X", cmd_buffer[3], cmd_buffer[2], cmd_buffer[1], cmd_buffer[0]);

			for (int i = 0; i < ALT_MAX_CMDS; ++i)
				cmd_buffer[i] = ~0;

			*cmd_counter = 0;
			*cmd_filter = 1;
		}
		else
			*cmd_filter = 0;
	}

	if ((hardware_gen == GEN_WPCALPHA_2) || //!! ?? test this gen actually
		(hardware_gen == GEN_WPCDMD) || // remaps everything to 16bit, a bit stupid maybe
		(hardware_gen == GEN_WPCFLIPTRON))
	{
		ALT_DEBUG(0, "Hardware Generation: GEN_WPCALPHA_2, GEN_WPCDMD, GEN_WPCFLIPTRON");

		*cmd_filter = 0;
		if ((cmd_buffer[2] == 0x79) && (cmd_buffer[1] == (cmd_buffer[0] ^ 0xFF))) // change volume op (following first byte = volume, second = ~volume, if these don't match: ignore)
		{
			// DAR@20230518
			// I don't know why this is nerfing the volume.  It does not
			// appear to work correctly in all cases. 
			if (processor->romControlsVol()) {
				processor->setGlobalVol(std::min((float)cmd_buffer[1] / 127.f, 1.0f));
				ALT_INFO(0, "Change volume %.02f", processor->getGlobalVol());
			}

			for (int i = 0; i < ALT_MAX_CMDS; ++i)
				cmd_buffer[i] = ~0;

			*cmd_counter = 0;
			*cmd_filter = 1;
		}
		else if (cmd_buffer[1] == 0x7A) // 16bit command second part //!! TZ triggers a 0xFF in the beginning -> check sequence and filter?
		{
			*stored_command = cmd_buffer[1];
			*cmd_counter = 0;
		}
		else if (cmd_in != 0x7A) // 8 bit command
		{
			*stored_command = 0;
			*cmd_counter = 0;
		}
		else // 16bit command first part
			*cmd_counter = 1;
	}

	if ((hardware_gen == GEN_WPCALPHA_1) || // remaps everything to 16bit, a bit stupid maybe //!! test all these generations!
		(hardware_gen == GEN_S11) ||
		(hardware_gen == GEN_S11X) ||
		(hardware_gen == GEN_S11B2) ||
		(hardware_gen == GEN_S11C))
	{
		ALT_DEBUG(0, "Hardware Generation: GEN_WPCALPHA_1, GEN_S11, GEN_S11X, GEN_S11B2, GEN_S11C");

		if (cmd_in != cmd_buffer[1]) //!! some stuff is doubled or tripled -> filter out?
		{
			*stored_command = 0; // 8 bit command //!! 7F & 7E opcodes?
			*cmd_counter = 0;
		}
		else // ignore
			*cmd_counter = 1;
	}

	if ((hardware_gen == GEN_DEDMD16) || // remaps everything to 16bit, a bit stupid maybe
		(hardware_gen == GEN_DEDMD32) ||
		(hardware_gen == GEN_DEDMD64) ||
		(hardware_gen == GEN_DE))        // this one just tested with BTTF so far
	{
		ALT_DEBUG(0, "Hardware Generation: GEN_DEDMD16, GEN_DEDMD32, GEN_DEDMD64, GEN_DE");

		if (cmd_in != 0xFF && cmd_in != 0x00) // 8 bit command
		{
			*stored_command = 0;
			*cmd_counter = 0;
		}
		else // ignore
			*cmd_counter = 1;

		if (cmd_buffer[1] == 0x00 && cmd_in == 0x00) // handle 0x0000 special //!! meh?
		{
			*stored_command = 0;
			*cmd_counter = 0;
		}
	}

	if ((hardware_gen == GEN_WS) ||
		(hardware_gen == GEN_WS_1) ||
		(hardware_gen == GEN_WS_2))
	{
		ALT_DEBUG(0, "Hardware Generation: GEN_WS, GEN_WS_1, GEN_WS_2");

		*cmd_filter = 0;
		if (cmd_buffer[1] == 0xFE)
		{
			if (cmd_in >= 0x10 && cmd_in <= 0x2F)
			{
				// DAR@20230518
				// I don't know why this is nerfing the volume.  It does not
				// appear to work correctly in all cases. 
				if (processor->romControlsVol()) {
					processor->setGlobalVol((float)(0x2F - cmd_in) / 31.f);
					ALT_INFO(0, "Change volume %.02f", processor->getGlobalVol());
				}

				for (int i = 0; i < ALT_MAX_CMDS; ++i)
					cmd_buffer[i] = ~0;

				*cmd_counter = 0;
				*cmd_filter = 1;
			}
			else if (cmd_in >= 0x01 && cmd_in <= 0x0F)	// ignore FE 01 ... FE 0F
			{
				*stored_command = 0;
				*cmd_counter = 0;
				*cmd_filter = 1;
			}
		}

		if ((cmd_in & 0xFC) == 0xFC) // start byte of a command will ALWAYS be FF, FE, FD, FC, and never the second byte!
			*cmd_counter = 1;
	}

	// DAR@20240207 Seems to be 8-bit commands
	if ((hardware_gen == GEN_GTS80A))  // Gottlieb System 80A
	{
		ALT_DEBUG(0, "Hardware Generation: GEN_GTS80A");

		// DAR@29249297 It appears that this system sends 0x00 commands as a clock
		//              signal, since we recieve a ridiculous number of them.
		//              Filter them out
		if (cmd_in == 0x00) // handle 0x00
		{
			*stored_command = 0;
			*cmd_counter = 0;
			*cmd_filter = 1;
		}
		else {
			*cmd_counter = 0;
			*stored_command = 0;
			*cmd_filter = 0;
		}
	}

	// Bally MPU-17/MPU-35 and every generation without a case above: one byte per sound command for the packs
	// made for the real sound commands (new_sound_commands = 1), and always for the commands a driver logs
	// itself (3.6 and before logged only data writes, so no older pack is keyed on these). The data writes
	// are paired two by two for the older packs, as before
	if (!(hardware_gen & (GEN_ALLWPC | GEN_S11 | GEN_S11X | GEN_S11B2 | GEN_S11C |
		GEN_DE | GEN_DEDMD16 | GEN_DEDMD32 | GEN_DEDMD64 | GEN_ALLWS | GEN_GTS80A)))
	{
		if (new_sound_commands || src == SND_CMD_DRIVER) {
			ALT_DEBUG(0, "Hardware Generation: GEN_BY17, GEN_BY35 or other (one byte per command)");

			*stored_command = 0;
			*cmd_counter = 0;
			*cmd_filter = 0;
		}
		else {
			ALT_DEBUG(0, "Hardware Generation: GEN_BY17, GEN_BY35 or other (bytes paired)");
		}
	}

	OUTDENT;
	ALT_DEBUG(0, "END preprocess_commands()");
}

// ---------------------------------------------------------------------------

void postprocess_commands(const unsigned int combined_cmd) {
	ALT_DEBUG(0, "BEGIN postprocess_commands()");
	INDENT;

	// Get hardware generation
	const UINT64 hardware_gen = core_gameData->gen;
	ALT_DEBUG(0, "MAME_GEN: 0x%llx", (unsigned long long)hardware_gen);

	if (hardware_gen == GEN_WPCDCS
		|| hardware_gen == GEN_WPCSECURITY
		|| hardware_gen == GEN_WPC95DCS
		|| hardware_gen == GEN_WPC95)
	{
		if (combined_cmd == 0x03E3) // stop music
		{
			ALT_INFO(0, "Stopping MUSIC(2)");
			processor->stopMusic();
		}
	}

	//!! old WPC machines music stop? -> 0x00 for SYS11?

	if (hardware_gen == GEN_DEDMD32)
	{
		if ((combined_cmd == 0x0018 || combined_cmd == 0x0023)) // stop music //!! ???? 0x0019??
		{
			ALT_INFO(0, "Stopping MUSIC(3)");
			processor->stopMusic();
		}
	}

	if (hardware_gen == GEN_WS
		|| hardware_gen == GEN_WS_1
		|| hardware_gen == GEN_WS_2)
	{
		if (((combined_cmd == 0x0000 || (combined_cmd & 0xf0ff) == 0xf000))) // stop music
		{
			ALT_INFO(0, "Stopping MUSIC(4)");
			processor->stopMusic();
		}
	}

	// Stern SPIKE 1: calls 3 to 10 are the game's se_quiet_track_0 to _7, which stop what plays on a
	// track; the driver also reports the game's quiet and kill functions as these. Track 0 is the music's
	if (hardware_gen == GEN_SPIKE1 && combined_cmd == 0x0003) // se_quiet_track_0: stop music
	{
		ALT_INFO(0, "Stopping MUSIC(5)");
		processor->stopMusic();
	}

	OUTDENT;
	ALT_DEBUG(0, "END postprocess_commands()");
}

// ---------------------------------------------------------------------------
// Helper function to get path to VPinMAME
// ---------------------------------------------------------------------------

std::string get_vpinmame_path()
{
	ALT_DEBUG(0, "BEGIN get_vpinmame_path");
	INDENT;

	HMODULE hModule = nullptr;

#ifdef _WIN64
	hModule = GetModuleHandleA("VPinMAME64.dll");
#else
	hModule = GetModuleHandleA("VPinMAME.dll");
#endif

	if (hModule != nullptr)
	{
		char cvpmd[MAX_PATH];
		GetModuleFileNameA(hModule, cvpmd, sizeof(cvpmd));
		std::string vpm_path = cvpmd;

		// Normalize slashes
		std::replace(vpm_path.begin(), vpm_path.end(), '\\', '/');

		OUTDENT;
		ALT_DEBUG(0, "END get_vpinmame_path()");
		return vpm_path.substr(0, vpm_path.rfind('/'));
	}
	else
	{
		ALT_ERROR(0, "Module not found: VPinMAME.dll or VPinMAME64.dll");
	}

	OUTDENT;
	ALT_DEBUG(0, "END get_vpinmame_path()");
	return string();
}
