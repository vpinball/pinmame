// ---------------------------------------------------------------------------
// altsound_processor.cpp
//
// Encapsulates all specialized processing for the legacy Altsound
// CSV and PinSound format
// ---------------------------------------------------------------------------
// license:BSD-3-Clause
// copyright-holders: Dave Roscoe, Carsten Wächter
// ---------------------------------------------------------------------------

#define NOMINMAX

#include "altsound_processor.hpp"

// Std Library includes
#include <algorithm>
#include <string>

// Local includes
#include "osdepend.h"
#include "altsound_csv_parser.hpp"
#include "altsound_file_parser.hpp"
#include "altsound_logger.hpp"
#include "miniaudio_bass_compat.hpp"

#include <limits>
using std::string;

// NOTE:
// - SFX streams don't require tracking since multiple can play,
//   simultaneously, and other than adjusting ducking, have no other
//   impacts on active streams
//
static AltsoundStreamInfo* cur_mus_stream = nullptr;
static AltsoundStreamInfo* cur_jin_stream = nullptr;

// Instance of global thread synchronization mutex
extern std::mutex io_mutex;

// Instance of global array of channels 
extern StreamArray channel_stream;

// Reference to global logger instance
extern AltsoundLogger alog;

constexpr unsigned int UNSET_IDX = std::numeric_limits<unsigned int>::max();

// ---------------------------------------------------------------------------
// CTOR/DTOR
// ---------------------------------------------------------------------------

AltsoundProcessor::AltsoundProcessor(const std::string& game_name_in,
	                                 const std::string& vpm_path_in,
	                                 const string& format_in)
:AltsoundProcessorBase(game_name_in, vpm_path_in),
  format(format_in),
  is_initialized(false),
  is_stable(true) // future use
{
}

AltsoundProcessor::~AltsoundProcessor()
{
	// DAR@20230624
	// cur_mus_stream and cur_jin_stream are copies of pointers stored in
	// channel_stream[].  They cannot be deleted here, since they will be
	// deleted when the channel_stream[] is destroyed.  Just set to null
	// here
	//
	// clean up stream tracking
	cur_mus_stream = nullptr;
	cur_jin_stream = nullptr;

	// under io_mutex, as the stream end callbacks (miniaudio thread) free streams too
	std::lock_guard<std::mutex> guard(io_mutex);
	stopAllStreams();
}

// ---------------------------------------------------------------------------
// Function implementation
// ---------------------------------------------------------------------------

bool AltsoundProcessor::handleCmd(const unsigned int cmd_combined_in)
{
	ALT_DEBUG(0, "BEGIN AltsoundProcessor::handleCmd()");
	INDENT;

	ALT_DEBUG(0, "Acquiring mutex");
	std::lock_guard<std::mutex> guard(io_mutex);

	// Pass command to base class for processing
	AltsoundProcessorBase::handleCmd(cmd_combined_in);

	if (!is_initialized || !is_stable) {
		if (!is_initialized) {
			ALT_ERROR(0, "AltsoundProcessor is not initialized. Processing skipped");
		}
		else {
			ALT_ERROR(0, "AltsoundProcessor is unstable. Processing skipped");
		}

		OUTDENT;
		ALT_DEBUG(0, "END AltsoundProcessor::handleCmd()");
		return false;
	}

	// Skip this command?
	unsigned int skip_count = AltsoundProcessorBase::getSkipCount();
	if (skip_count > 0) {
		--skip_count;
		AltsoundProcessorBase::setSkipCount(skip_count);
		ALT_DEBUG(0, "Sound command skipped, (%d) remaining", skip_count);
		ALT_DEBUG(0, "END AltsoundProcessor::handleCmd()");
		return true;
	}

	// get sample for playback
	const unsigned int sample_idx = getSample(cmd_combined_in);

	if (sample_idx == UNSET_IDX) {
		// No matching command.  Clean up and exit
		ALT_ERROR(0, "FAILED AltsoundProcessor::get_sample(%u)", cmd_combined_in);

		OUTDENT;
		ALT_DEBUG(0, "END AltsoundProcessor::handleCmd()");
		return false;
	}

	const AltsoundSampleInfo& sample = samples[sample_idx];

	// Streams this command ends before its own sample starts: the STOPS column, and the sample's
	// own exclusive group (a new sound replaces the one on its DCS channel)
	AltsoundStops stops = sample.stops;
	if (sample.fname.empty() && sample.stop)
		stops.music = true; // STOP of a control row
	if (sample.group > 0)
		stops.groups.push_back(sample.group);
	if (stops.any())
		applyStops(stops);

	if (sample.fname.empty()) {
		// control row: nothing to play
		ALT_INFO(0, "Control row CMD(%04X): stops only", cmd_combined_in);
		updateDucking();

		OUTDENT;
		ALT_DEBUG(0, "END AltsoundProcessor::handleCmd()");
		return true;
	}

	bool play_music = false;
	bool play_jingle = false;
	bool play_sfx = false;

	AltsoundStreamInfo* new_stream = new AltsoundStreamInfo();
	unsigned int stream = MINIAUDIO_NO_STREAM;

	// pre-populate stream info
	new_stream->sample_path = samples[sample_idx].fname;
	new_stream->stop_music  = samples[sample_idx].stop;
	new_stream->ducking     = samples[sample_idx].ducking;
	new_stream->loop        = samples[sample_idx].loop;
	new_stream->gain        = samples[sample_idx].gain;
	new_stream->group       = samples[sample_idx].group;

	const int sample_channel = samples[sample_idx].channel;

	if (sample_channel == 1) {
		// Command is for playing Jingle/Single
		new_stream->stream_type = JINGLE;

		if (process_jingle(new_stream)) {
			ALT_INFO(0, "SUCCESS AltsoundProcessor::process_jingle()");

			// update stream storage
			channel_stream[new_stream->channel_idx] = new_stream;

			play_jingle = true; // Defer playback until the end
			cur_jin_stream = new_stream;
			stream = cur_jin_stream->hstream;
		}
		else {
			// An error occurred during processing
			ALT_ERROR(0, "FAILED AltsoundProcessor::process_jingle()");
		}
	}

	if (sample_channel == 0) {
		// Command is for playing music
		new_stream->stream_type = MUSIC;

		if (process_music(new_stream)) {
			ALT_INFO(0, "SUCCESS AltsoundProcessor::process_music()");

			// update stream storage
			channel_stream[new_stream->channel_idx] = new_stream;
		   
			play_music = true; // Defer playback until the end
			cur_mus_stream = new_stream;
			stream = cur_mus_stream->hstream;
		}
		else {
			// An error occurred during processing
			ALT_ERROR(0, "FAILED AltsoundProcessor::process_music()");
		}
	}

	if (sample_channel == -1) {
		// Command is for playing voice/sfx
		new_stream->stream_type = SFX;

		if (process_sfx(new_stream)) {
			ALT_INFO(0, "SUCCESS AltsoundProcessor::process_sfx()");

			// update stream storage
			channel_stream[new_stream->channel_idx] = new_stream;

			play_sfx = true;// Defer playback until the end
			stream = new_stream->hstream;
		}
		else {
			// An error occurred during processing
			ALT_ERROR(0, "FAILED AltsoundProcessor::process_sfx()");
		}
	}

	if (!play_music && !play_jingle && !play_sfx) {
		ALT_ERROR(0, "FAILED AltsoundProcessor::alt_sound_handle()");

		OUTDENT;
		ALT_DEBUG(0, "END AltsoundProcessor::process_cmd()");
		return false;
	}

	// Duck the music by the lowest ducking value of all channels (including music, jingle)
	updateDucking();

	// Play pending sound determined above, if any
	if (new_stream->hstream != MINIAUDIO_NO_STREAM) {
		if (!MiniAudio_ChannelPlay(stream, false)) {
			// Sound playback failed
			ALT_ERROR(0, "FAILED MiniAudio_ChannelPlay(%u): %s", new_stream->hstream,\
				  get_miniaudio_err());
		}
		else {
			ALT_INFO(0, "SUCCESS MiniAudio_ChannelPlay(%u): CH(%d) CMD(%04X) SAMPLE(%s)", \
				 new_stream->hstream, new_stream->channel_idx, cmd_combined_in, \
				 getShortPath(new_stream->sample_path).c_str());
		}
	}

	OUTDENT;
	ALT_DEBUG(0, "END AltsoundProcessor::handleCmd()");
	return true;
}

// ---------------------------------------------------------------------------

void AltsoundProcessor::init()
{
	ALT_DEBUG(0, "BEGIN AltsoundProcessor::init()");
	OUTDENT;

	// reset stream tracking
	cur_mus_stream = nullptr;
	cur_jin_stream = nullptr;

	if (!loadSamples()) {
		ALT_ERROR(0, "FAILED AltsoundProcessor::loadSamples()");
		is_initialized = false;

		OUTDENT;
		ALT_DEBUG(0, "END AltsoundProcessor::init()");
		return;
	}
	ALT_INFO(0, "SUCCESS AltsoundProcessor::loadSamples()");

	// if we are here, initialization succeeded
	is_initialized = true;

	// Initialize base class
	AltsoundProcessorBase::init();

	OUTDENT;
	ALT_DEBUG(0, "END AltsoundProcessor::init()");
}

// ----------------------------------------------------------------------------

void AltsoundProcessorBase::setGlobalVol(const float vol_in)
{
	// the streams that play keep their volume relative to the new global volume. Under io_mutex,
	// as the stream end callbacks (miniaudio thread) free streams
	std::lock_guard<std::mutex> guard(io_mutex);
	global_vol = vol_in;
	reapplyStreamVolumes();
}

// ---------------------------------------------------------------------------

bool AltsoundProcessor::loadSamples()
{
	ALT_DEBUG(0, "BEGIN AltsoundProcessor::loadSamples()");
	INDENT;

	string altsound_path = vpm_path; // in base class
	if (!altsound_path.empty()) {
		altsound_path += "/altsound/";
		altsound_path += game_name;
	}

	if (format == "altsound") {
		AltsoundCsvParser csv_parser(altsound_path);

		if (!csv_parser.parse(samples)) {
			ALT_ERROR(0, "FAILED AltsoundCsvParser::parse()");

			OUTDENT;
			ALT_DEBUG(0, "END AltsoundProcessor::loadSamples()");
			return false;
		}
		ALT_INFO(0, "SUCCESS AltsoundCsvParser::parse()");
	}
	else if (format == "legacy") {
		AltsoundFileParser file_parser(altsound_path);
		if (!file_parser.parse(samples)) {
			ALT_ERROR(0, "FAILED AltsoundFileParser::parse()");
			
			OUTDENT;
			ALT_DEBUG(0, "END AltsoundProcessor::loadSamples");
			return false;
		}
		ALT_INFO(0, "SUCCESS AltsoundFileParser::parse()");
	}

	OUTDENT;
	ALT_DEBUG(0, "END AltsoundProcessor::loadSamples");
	return true;
}

// ---------------------------------------------------------------------------

unsigned int AltsoundProcessor::getSample(const unsigned int cmd_combined_in)
{
	ALT_DEBUG(0, "BEGIN AltsoundProcessor::getSample()");
	INDENT;

	unsigned int sample_idx = UNSET_IDX;

	// Look for sample that matches the current command
	for (size_t i = 0; i < samples.size(); ++i) {
		if (samples[i].id == cmd_combined_in) {
			// Current ID matches the command. Check if there are more samples for this
			// command and randomly pick one
			unsigned int num_samples = 0;
			do {
				num_samples++;

				if (i + num_samples >= samples.size())
					// sample index exceeds the number of samples
					break;

				// Loop while the next sample ID matches the command
			} while (samples[i + num_samples].id == cmd_combined_in);
			ALT_INFO(0, "SUCCESS Found %d sample(s) for ID: %04X", num_samples, cmd_combined_in);

			// num_samples now contains the number of samples with the same ID
			// pick one to play at random
			sample_idx = static_cast<unsigned int>(i) + rand() % num_samples;
			break;
		}
	}

	if (sample_idx == UNSET_IDX) {
		ALT_WARNING(0, "FAILED No sample(s) found for ID: %04X", cmd_combined_in);
	}

	OUTDENT;
	ALT_DEBUG(0, "END AltsoundProcessor::getSample()");
	return sample_idx;
}

// ---------------------------------------------------------------------------

bool AltsoundProcessor::process_music(AltsoundStreamInfo* stream_out)
{
	ALT_DEBUG(0, "BEGIN AltsoundProcessor::process_music()");
	INDENT;

	bool success = false;

	// stop current music stream
	if (stopMusicStream()) {
		// DAR@20230703
		// If you set a callback for end-of-stream for MUSIC streams,
		// the looping behavior will not work.
		//
		// create new music stream
		if (createStream(nullptr, stream_out)) {
			// set music volume.  Will get ducked as needed later
			if (setStreamVolume(stream_out->hstream, stream_out->gain)) {
				success = true;
			}
			else {
				ALT_ERROR(0, "FAILED AltsoundProcessorBase::setStreamVolume()");
			}
		}
		else {
			ALT_ERROR(0, "FAILED AltsoundProcessorBase::createStream()");
		}
	}
	else {
		ALT_ERROR(0, "FAILED AltsoundProcessor::stopMusicStream()");
	}

	OUTDENT;
	ALT_DEBUG(0, "END AltsoundProcessor::process_music()");
	return success;
}

// ---------------------------------------------------------------------------

bool AltsoundProcessor::process_jingle(AltsoundStreamInfo* stream_out)
{
	ALT_DEBUG(0, "BEGIN AltsoundProcessor::process_jingle()");
	INDENT;

	bool success = true;

	// DAR@20230621
	// We are intentionally NOT setting "success" boolean here.  We
	// want to know if the operations below fails, but it doesn't affect
	// the ability to stop/create a jingle stream
	//
	// handle impact of jingle steam on current music stream
	if (cur_mus_stream) {
		if (stream_out->stop_music) {
			// STOP field set. Stop current music stream
			if (!stopMusicStream()) {
				ALT_WARNING(0, "FAILED AltsoundProcessor::stopMusicStream()");
			}
		}
		else if (stream_out->ducking < 0.0f) {
			// Pause current music stream
			if (!MiniAudio_ChannelPause(cur_mus_stream->hstream)) {
				ALT_WARNING(0, "FAILED MiniAudio_ChannelPause(): %s", get_miniaudio_err());
			}
		}
	}

	// handle jingle stream
	if (cur_jin_stream) {
		// stop current jingle stream
		success = stopJingleStream();
		if (!success) {
			ALT_ERROR(0, "FAILED AltsoundProcessor::stopJingleStream()");
		}
	}
	
	if (success) {
		success = createStream(&jingle_callback, stream_out);
		if (success) {
			success = setStreamVolume(stream_out->hstream, stream_out->gain);
			if (!success) {
				ALT_WARNING(0, "FAILED AltsoundProcessorBase::setStreamVolume()");
			}
		}
		else {
			ALT_ERROR(0, "FAILED AltsoundProcessorBase::create_stream(): %s", get_miniaudio_err());
		}
	}

	OUTDENT;
	ALT_DEBUG(0, "END AltsoundProcessor::process_jingle()");
	return success;
}

// ---------------------------------------------------------------------------

bool AltsoundProcessor::process_sfx(AltsoundStreamInfo* stream_out)
{
	ALT_DEBUG(0, "BEGIN AltsoundProcessor::process_sfx()");
	INDENT;

	// create new sfx stream
	bool success = createStream(&sfx_callback, stream_out);
	if (success && !setStreamVolume(stream_out->hstream, stream_out->gain)) {
		success = false;
		ALT_WARNING(0, "FAILED AltsoundProcessorBase::setStreamVolume()");
	}
	else if (!success) {
		ALT_ERROR(0, "FAILED AltsoundProcessorBase::createStream(): %s", get_miniaudio_err());
	}

	OUTDENT;
	ALT_DEBUG(0, "END AltsoundProcessor::process_sfx()");
	return success;
}

// ---------------------------------------------------------------------------
// This method should ONLY be called by snd_alt.cpp
// This method exists to provide an external interface to stop music
// streams.  Some derivations of the base class require post-processing
// after calling stopMusicStreams, which cannot be replicated if called
// directly by an external function
// ---------------------------------------------------------------------------

bool AltsoundProcessor::stopMusic()
{
	// under io_mutex, as the stream end callbacks (miniaudio thread) free streams too
	std::lock_guard<std::mutex> guard(io_mutex);
	if (!stopMusicStream()) {
		ALT_ERROR(0, "FAILED AltsoundProcessor::stopMusicStream()");
		return false;
	}
	return true;
}

// ---------------------------------------------------------------------------
bool AltsoundProcessor::stopMusicStream()
{
	ALT_DEBUG(0, "BEGIN AltsoundProcessor::stopMusicStream()");
	INDENT;

	bool success = true;

	if (cur_mus_stream) {
		unsigned int hstream = cur_mus_stream->hstream;
		const unsigned int ch_idx = cur_mus_stream->channel_idx;
		ALT_INFO(0, "Current MUSIC stream(%s): HSTREAM: %u  CH: %02d",
			  getShortPath(cur_mus_stream->sample_path).c_str(), hstream,
			  cur_mus_stream->channel_idx);

		if (stopStream(hstream)) {
			ALT_INFO(0, "Stopped MUSIC stream: %u  Chan: %02d", hstream, ch_idx);
			delete channel_stream[ch_idx];
			channel_stream[ch_idx] = nullptr;
			cur_mus_stream = nullptr;
		}
		else {
			success = false;
			ALT_ERROR(0, "FAILED AltsoundProcessorBase::stopStream(%u)", hstream);
		}
	}

	OUTDENT;
	ALT_DEBUG(0, "END AltsoundProcessor::stopMusicStream()");
	return success;
}

// ---------------------------------------------------------------------------

bool AltsoundProcessor::stopJingleStream()
{
	ALT_DEBUG(0, "BEGIN AltsoundProcessor::stopJingleStream()");
	INDENT;

	bool success = false;

	if (cur_jin_stream) {
		unsigned int hstream = cur_jin_stream->hstream;
		const unsigned int ch_idx = cur_jin_stream->channel_idx;

		if (stopStream(hstream)) {
			ALT_INFO(0, "Stopped JINGLE stream: %u  Chan: %02d", hstream, ch_idx);
			delete channel_stream[ch_idx];
			channel_stream[ch_idx] = nullptr;
			cur_jin_stream = nullptr;
			success = true;
		}
		else {
			ALT_ERROR(0, "FAILED AltsoundProcessorBase::stopStream(%u)", hstream);
		}
	}

	OUTDENT;
	ALT_DEBUG(0, "END AltsoundProcessor::stopJingleStream()");
	return success;
}

// ---------------------------------------------------------------------------

void ALTSOUNDCALLBACK AltsoundProcessor::jingle_callback(unsigned int handle, unsigned int channel, unsigned int data, void* user)
{
	// All SYNCPROC functions run on the same thread, and will block other
	// sync processes, so these should be fast.  The SYNCPROC thread is
	// separate from the main thread so thread safety should be considered
	ALT_DEBUG(0, "BEGIN AltsoundProcessor::jingle_callback()");
	INDENT;

	ALT_INFO(0, "HSYNC: %u  HSTREAM: %u", handle, channel);
	ALT_DEBUG(0, "Acquiring mutex");
	std::lock_guard<std::mutex> guard(io_mutex);

	unsigned int hstream_in = channel;
	const AltsoundStreamInfo* stream_inst = static_cast<AltsoundStreamInfo*>(user);

	// The stream may have been stopped (and its info deleted) after it ended and before this
	// callback got the mutex: nothing left to do then
	if (!isTrackedStream(stream_inst, hstream_in)) {
		ALT_INFO(0, "JINGLE stream(%u) was already stopped", hstream_in);

		OUTDENT;
		ALT_DEBUG(0, "END AltsoundProcessor::jingle_callback()");
		return;
	}

	// DAR@20230621
	// The following is not strictly necessary, but I'm keeping it here until
	// I'm comfortable these situations don't/can't happen
	if (!cur_jin_stream) {
		ALT_WARNING(0, "Jingle callback hit, but no jingle stream set");
	}
	else if (stream_inst->hstream != hstream_in) {
		ALT_WARNING(0, "Callback HSTREAM != instance HSTREAM");
	}
	else if (stream_inst->stream_type != JINGLE) {
		ALT_WARNING(0, "Instance HSTREAM is NOT a JINGLE stream");
	}

	unsigned int inst_hstream = stream_inst->hstream;
	const unsigned int inst_ch_idx = stream_inst->channel_idx;
	const bool paused_music = stream_inst->ducking < 0.0f; // stream_inst is deleted with the stream below

	ALT_INFO(0, "JINGLE stream(%u) finished on ch(%02d)", inst_hstream, inst_ch_idx);

	// free stream resources
	if (!freeStream(inst_hstream)) {
		ALT_ERROR(0, "FAILED AltsoundProcessorBase::free_stream(%u): %s", inst_hstream, get_miniaudio_err());
	}

	// reset tracking variables
	delete channel_stream[inst_ch_idx];
	channel_stream[inst_ch_idx] = nullptr;
	cur_jin_stream = nullptr;

	// re-calculate music ducking based on active channels.
	updateDucking();

	if (cur_mus_stream) {
		unsigned int mus_hstream = cur_mus_stream->hstream;

		// DAR@20230622
		// This is a kludgy way to make sure we only resume paused playback
		// when the stream that paused it ends
		if (paused_music && MiniAudio_ChannelIsActive(mus_hstream) == MINIAUDIO_ACTIVE_PAUSED) {
			ALT_INFO(0, "Resuming MUSIC playback");

			if (!MiniAudio_ChannelPlay(mus_hstream, false)) {
				ALT_ERROR(0, "FAILED MiniAudio_ChannelPlay(%u): %s", mus_hstream, get_miniaudio_err());
			}
		}
	}

	OUTDENT;
	ALT_DEBUG(0, "END AltsoundProcessor::jingle_callback()");
}

// ---------------------------------------------------------------------------

void ALTSOUNDCALLBACK AltsoundProcessor::sfx_callback(unsigned int handle, unsigned int channel, unsigned int data, void *user)
{
	// All SYNCPROC functions run on the same thread, and will block other
	// sync processes, so these should be fast.  The SYNCPROC thread is
	// separate from the main thread so thread safety should be considered
	ALT_DEBUG(0, "BEGIN: AltsoundProcessor::sfx_callback()");
	INDENT;

	ALT_INFO(0, "HSYNC: %u  HSTREAM: %u", handle, channel);
	ALT_DEBUG(0, "Acquiring mutex");
	std::lock_guard<std::mutex> guard(io_mutex);

	unsigned int hstream_in = channel;
	const AltsoundStreamInfo* stream_inst = static_cast<AltsoundStreamInfo*>(user);

	// The stream may have been stopped (and its info deleted) after it ended and before this
	// callback got the mutex: nothing left to do then
	if (!isTrackedStream(stream_inst, hstream_in)) {
		ALT_INFO(0, "SFX stream(%u) was already stopped", hstream_in);

		OUTDENT;
		ALT_DEBUG(0, "END AltsoundProcessor::sfx_callback()");
		return;
	}

	// DAR@20230621
	// The following is not strictly necessary, but I'm keeping it here until
	// I'm comfortable these situations don't/can't happen
	if (stream_inst->hstream != hstream_in) {
		ALT_WARNING(0, "Callback HSTREAM != instance HSTREAM");
	}
	else if (stream_inst->stream_type != SFX) {
		ALT_WARNING(0, "instance HSTREAM is NOT a SFX stream");
	}

	unsigned int inst_hstream = stream_inst->hstream;
	const unsigned int inst_ch_idx = stream_inst->channel_idx;

	ALT_INFO(0, "SFX stream(%u) finished on CH(%02d)", inst_hstream, inst_ch_idx);

	// free stream resources
	if (!freeStream(inst_hstream)) {
		ALT_ERROR(0, "FAILED AltsoundProcessorBase::free_stream(%u): %s", inst_hstream, get_miniaudio_err());
	}

	// reset tracking variables
	delete channel_stream[inst_ch_idx];
	channel_stream[inst_ch_idx] = nullptr;

	// re-calculate music ducking based on active channels.
	updateDucking();

	OUTDENT;
	ALT_DEBUG(0, "END: AltsoundProcessor::sfx_callback()");
}

// ---------------------------------------------------------------------------

void ALTSOUNDCALLBACK AltsoundProcessor::music_callback(unsigned int handle, unsigned int channel, unsigned int data, void *user)
{
	// All SYNCPROC functions run on the same thread, and will block other
	// sync processes, so these should be fast.  The SYNCPROC thread is
	// separate from the main thread so thread safety should be considered
	ALT_DEBUG(0, "BEGIN AltsoundProcessor::music_callback()");
	INDENT;

	ALT_INFO(0, "HSYNC: %u  HSTREAM: %u", handle, channel);
	ALT_DEBUG(0, "Acquiring mutex");
	std::lock_guard<std::mutex> guard(io_mutex);

	unsigned int hstream_in = channel;
	const AltsoundStreamInfo* stream_inst = static_cast<AltsoundStreamInfo*>(user);

	// The stream may have been stopped (and its info deleted) after it ended and before this
	// callback got the mutex: nothing left to do then
	if (!isTrackedStream(stream_inst, hstream_in)) {
		ALT_INFO(0, "MUSIC stream(%u) was already stopped", hstream_in);

		OUTDENT;
		ALT_DEBUG(0, "END AltsoundProcessor::music_callback()");
		return;
	}

	// DAR@20230621
	// The following is not strictly necessary, but I'm keeping it here until
	// I'm comfortable these situations don't/can't happen
	if (!cur_jin_stream) {
		ALT_WARNING(0, "MUSIC callback hit, but no MUSIC stream set");
	}
	else if (stream_inst->hstream != hstream_in) {
		ALT_WARNING(0, "callback HSTREAM != instance HSTREAM");
	}
	else if (stream_inst->stream_type != MUSIC) {
		ALT_WARNING(0, "instance HSTREAM is NOT a MUSIC stream");
	}

	unsigned int inst_hstream = stream_inst->hstream;
	const unsigned int inst_ch_idx = stream_inst->channel_idx;

	ALT_INFO(0, "MUSIC stream(%u) finished on ch(%02d)", inst_hstream, inst_ch_idx);

	// free stream resources
	if (!freeStream(inst_hstream)) {
		ALT_ERROR(0, "FAILED AltsoundProcessorBase::free_stream(%u): %s", inst_hstream, get_miniaudio_err());
	}

	// reset tracking variables
	delete channel_stream[inst_ch_idx];
	channel_stream[inst_ch_idx] = nullptr;
	cur_mus_stream = nullptr;

	OUTDENT;
	ALT_DEBUG(0, "END AltsoundProcessor::music_callback()");
}

// ---------------------------------------------------------------------------

void AltsoundProcessor::updateDucking()
{
	if (!cur_mus_stream) {
		// No music is currently playing.  If a music file starts later,
		// handleCmd will set its volume
		ALT_INFO(0, "No music stream. Skipping.");
		return;
	}

	ALT_INFO(0, "Adjusting MUSIC volume");
	const float min_ducking = getMinDucking();
	ALT_INFO(0, "Min ducking value: %.02f", min_ducking);

	// set new music volume
	const float adj_mus_vol = cur_mus_stream->gain * min_ducking;
	setStreamVolume(cur_mus_stream->hstream, adj_mus_vol);
}

// ---------------------------------------------------------------------------

void AltsoundProcessor::applyStops(const AltsoundStops& stops)
{
	ALT_DEBUG(0, "BEGIN AltsoundProcessor::applyStops()");
	INDENT;

	if (stops.music && cur_mus_stream) {
		ALT_INFO(0, "Stopping MUSIC stream");
		if (!stopMusicStream())
			ALT_WARNING(0, "FAILED AltsoundProcessor::stopMusicStream()");
	}

	if (stops.jingle && cur_jin_stream) {
		ALT_INFO(0, "Stopping JINGLE stream");
		const bool paused_music = cur_jin_stream->ducking < 0.0f;
		if (!stopJingleStream()) {
			ALT_WARNING(0, "FAILED AltsoundProcessor::stopJingleStream()");
		}
		else if (paused_music && cur_mus_stream && MiniAudio_ChannelIsActive(cur_mus_stream->hstream) == MINIAUDIO_ACTIVE_PAUSED) {
			// the jingle paused the music (DUCK < 0): resume it, as when the jingle ends
			if (!MiniAudio_ChannelPlay(cur_mus_stream->hstream, false))
				ALT_ERROR(0, "FAILED MiniAudio_ChannelPlay(%u): %s", cur_mus_stream->hstream, get_miniaudio_err());
		}
	}

	if (stops.sfx || !stops.groups.empty()) {
		for (size_t i = 0; i < channel_stream.size(); ++i) {
			const AltsoundStreamInfo* stream = channel_stream[i];
			if (!stream || stream->stream_type != SFX)
				continue;

			const bool in_group = stream->group > 0 &&
				std::find(stops.groups.begin(), stops.groups.end(), stream->group) != stops.groups.end();
			if (!stops.sfx && !in_group)
				continue;

			const unsigned int hstream = stream->hstream;
			ALT_INFO(0, "Stopping SFX stream(%u) on ch(%02u), group %d", hstream, (unsigned int)i, stream->group);

			// stopStream frees the stream, which also deletes its info in channel_stream[]
			if (!stopStream(hstream)) {
				ALT_WARNING(0, "FAILED AltsoundProcessorBase::stopStream(%u)", hstream);
			}
		}
	}

	OUTDENT;
	ALT_DEBUG(0, "END AltsoundProcessor::applyStops()");
}

// ---------------------------------------------------------------------------

float AltsoundProcessor::getMinDucking()
{
	ALT_DEBUG(0, "BEGIN: AltsoundProcessor::getMinDucking()");
	INDENT;

	float min_ducking = 1.0f;
	int num_x_streams = 0;

	for (size_t index = 0; index < channel_stream.size(); ++index) {
		const auto stream = channel_stream[index];
		if (stream) {
			// stream defined on the channel
			ALT_INFO(1, "Channel_stream[%u]: STREAM: %u  DUCKING: %0.02f", index, stream->hstream, stream->ducking);

			num_x_streams++;

			if (stream->ducking < 0) {
				// Special case. Jingle ducking < 0 pauses music stream in
				// traditional altsound packages. We don't want it to
				// influence actual ducking, since it would always be the
				// lowest value of all other samples.
				ALT_INFO(1, "Ducking value < 0. Skipping...");
				continue;
			}

			min_ducking = std::min(min_ducking, stream->ducking);
		}
	}
	ALT_INFO(0, "Num active streams: %d", num_x_streams);
	ALT_INFO(0, "Min ducking of all active channels: %.2f", min_ducking);

	OUTDENT;
	ALT_DEBUG(0, "END: AltsoundProcessor::getMinDucking()");
	return min_ducking;
}
