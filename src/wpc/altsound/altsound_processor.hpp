// ---------------------------------------------------------------------------
// altsound_processor.hpp
//
// Encapsulates all specialized processing for the legacy Altsound
// CSV and PinSound format
// ---------------------------------------------------------------------------
// license:BSD-3-Clause
// copyright-holders: Dave Roscoe, Carsten Wächter
// ---------------------------------------------------------------------------
#pragma once

#if _MSC_VER >= 1700
 #ifdef inline
  #undef inline
 #endif
#endif

// Library includes
#include <string>
#include <array>

// Local includes
#include "altsound_processor_base.hpp"
#include "snd_alt.h"

// ---------------------------------------------------------------------------
// AltsoundProcessor class definition
// ---------------------------------------------------------------------------

class AltsoundProcessor final : public AltsoundProcessorBase
{
public:

	// Default constructor
	AltsoundProcessor() = delete;

	// Copy Constructor
	AltsoundProcessor(AltsoundProcessor&) = delete;

	// Standard constructor
	AltsoundProcessor(const std::string& game_name_in,
		              const std::string& vpm_path_in,
		              const std::string& format_in);

	// Destructor
	~AltsoundProcessor() override;

	// Process ROM commands to the sound board
	bool handleCmd(const unsigned int cmd_in) override;

	// External interface to stop currently-playing MUSIC stream
	bool stopMusic() override;

	// called from the audio thread for every mixed buffer: ends expired DUCK_HOLDs
	void tick() override;

protected:

private: // functions

	//
	void init() override;

	// parse CSV file and populate sample data
	bool loadSamples() override;

	// find sample matching provided command
	unsigned int getSample(const unsigned int cmd_combined_in) override;

	// 
	bool stopMusicStream();

	// Stop currently-playing MUSIC stream
	bool stopJingleStream();

	// get lowest ducking value of the active streams that duck the music (music = true) or the
	// jingle, except the target stream itself; by = the stream that sets it, if any
	static float getMinDucking(const AltsoundStreamInfo* target, const bool music, const AltsoundStreamInfo*& by);

	// with stack_ducking: product of the ducking values of the active streams that duck the music
	// (music = true) or the jingle, except the target stream itself; by = those streams
	static float getStackedDucking(const AltsoundStreamInfo* target, const bool music, std::vector<const AltsoundStreamInfo*>& by);

	// with stack_ducking: ramp the target stream to the product of its ducks
	static void duckStreamStacked(AltsoundStreamInfo* target, const bool music);

	// duck the music and the jingle by the active streams (io_mutex must be held)
	static void updateDucking();

	// ramp the target stream to its ducked level
	static void duckStream(AltsoundStreamInfo* target, const bool music);

	// stop the streams of a STOPS column / exclusive group (io_mutex must be held)
	void applyStops(const AltsoundStops& stops);

	// process music commands
	bool process_music(AltsoundStreamInfo* stream_out);

	// process jingle commands
	bool process_jingle(AltsoundStreamInfo* stream_out);

	// process sfx commands
	bool process_sfx(AltsoundStreamInfo* stream_out);

	// miniaudio SYNCPROC callback when jingle samples end
	static void ALTSOUNDCALLBACK jingle_callback(unsigned int handle, unsigned int channel, unsigned int data, void *user);

	// miniaudio SYNCPROC callback when sfx samples end
	static void ALTSOUNDCALLBACK sfx_callback(unsigned int handle, unsigned int channel, unsigned int data, void *user);

	// miniaudio SYNCPROC callback when music samples end
	static void ALTSOUNDCALLBACK music_callback(unsigned int handle, unsigned int channel, unsigned int data, void *user);

private: // data

	std::string format;
	bool is_initialized;
	bool is_stable; // future use
	std::vector<AltsoundSampleInfo> samples;
};
