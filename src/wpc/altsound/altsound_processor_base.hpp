// ---------------------------------------------------------------------------
// altsound_processor_base.hpp
//
// Base class implementation for AltsoundProcessor, which encapsulates
// command execution, and specialization in support of all AltSound formats
// ---------------------------------------------------------------------------
// license:BSD-3-Clause
// copyright-holders: Dave Roscoe
// ---------------------------------------------------------------------------
#pragma once

#if _MSC_VER >= 1700
 #ifdef inline
  #undef inline
 #endif
#endif

// Library includes
#include <mutex>

// Local includes
#include "altsound_data.hpp"
#include "miniaudio_private.h"

// ---------------------------------------------------------------------------
// AltsoundProcessorBase class definition
// ---------------------------------------------------------------------------

class AltsoundProcessorBase {
public:

	// Default constructor
	AltsoundProcessorBase() = delete;

	// Copy constructor
	AltsoundProcessorBase(AltsoundProcessorBase&) = delete;

	// Standard constructor
	AltsoundProcessorBase(const std::string& game_name, const std::string& vpm_path);

	// Destructor
	virtual ~AltsoundProcessorBase();

	// Process ROM commands to the sound board
	virtual bool handleCmd(const unsigned int cmd_in);

	// external interface to stop playback of the current music stream
	virtual bool stopMusic() = 0;

	// ROM volume control accessor/mutator
	void romControlsVol(const bool use_rom_vol);
	bool romControlsVol();

	// command recording flag mutator
	void recordSoundCmds(const bool rec_sound_cmds);

	// loop points flag mutator
	void useLoopPoints(const bool use_loop_points_in);

	// initialize processing state
	virtual void init();

	// master volume accessor/mutator
	void setMasterVol(const float vol_in);
	static float getMasterVol();

	// global accessor/mutator
	void setGlobalVol(const float vol_in);
	static float getGlobalVol();

	// duck release time accessor/mutator
	static void setDuckReleaseMs(const unsigned int release_ms_in);
	static unsigned int getDuckReleaseMs();

	// command skip count accessor/mutator
	void setSkipCount(const unsigned int skip_count_in);
	unsigned int getSkipCount() const;

	// whether the pack has a sample for this command
	bool hasSample(const unsigned int cmd_combined_in) { return getSample(cmd_combined_in) != ~0u; }

public: // data

protected: // functions

	// populate sample data
	virtual bool loadSamples() = 0;

	// find sample matching provided command
	virtual unsigned int getSample(const unsigned int cmd_combined_in) = 0;

	// Create stream for miniaudio playback
	bool createStream(void* syncproc_in, AltsoundStreamInfo* stream_out);

	// get short path of current game <gamename>/subpath/filename
	std::string getShortPath(const std::string& path_in);

	// stop playback on all active streams
	bool stopAllStreams();

	// stop playback of provided stream handle
	static bool stopStream(unsigned int hstream_in);

	// free miniaudio resources of provided stream handle
	static bool freeStream(const unsigned int stream_in);

	// find available sound channel for sample playback
	static bool findFreeChannel(unsigned int& channel_out);

	// set volume on provided stream. A higher volume is reached over
	// fade_ms when fade_ms > 0
	static bool setStreamVolume(unsigned int stream_in, const float vol_in, const unsigned int fade_ms = 0);

	// get volume on provided stream (as last set with setStreamVolume, before the global and master
	// volume), -FLT_MAX on error
	static float getStreamVolume(unsigned int stream_in);

	// Return ROM shortname
	const std::string& getGameName();

	// Return path to VPinMAME
	const std::string& getVpmPath();

	// Initialize log file
	bool startLogging(const std::string& gameName);

protected: // data
	
	std::string game_name;
	std::string vpm_path;

private: // functions

	// set the volume of all playing streams again, after a change of the global or master volume
	// (io_mutex must be held)
	static void reapplyStreamVolumes();

private: // data

	bool rec_snd_cmds = false;
	bool use_rom_ctrl = true;
	bool use_loop_points = false;
	static float global_vol;
	static float master_vol;
	static std::unordered_map<unsigned int, float> stream_vol; // per stream volume, before the global and master volume
	static unsigned int duck_release_ms;
	unsigned int skip_count;
};

// ----------------------------------------------------------------------------
// Inline functions
// ----------------------------------------------------------------------------

inline const std::string& AltsoundProcessorBase::getGameName() {
	return game_name;
}

// ----------------------------------------------------------------------------

inline const std::string& AltsoundProcessorBase::getVpmPath() {
	return vpm_path;
}

// ----------------------------------------------------------------------------

inline void AltsoundProcessorBase::romControlsVol(const bool use_rom_vol) {
	use_rom_ctrl = use_rom_vol;
}

// ----------------------------------------------------------------------------

inline bool AltsoundProcessorBase::romControlsVol() {
	return use_rom_ctrl;
}

// ----------------------------------------------------------------------------

inline void AltsoundProcessorBase::recordSoundCmds(const bool rec_sound_cmds) {
	rec_snd_cmds = rec_sound_cmds;
}

// ----------------------------------------------------------------------------

inline void AltsoundProcessorBase::useLoopPoints(const bool use_loop_points_in) {
	use_loop_points = use_loop_points_in;
}

// ----------------------------------------------------------------------------

inline float AltsoundProcessorBase::getMasterVol() {
	return master_vol;
}

// ----------------------------------------------------------------------------

inline float AltsoundProcessorBase::getGlobalVol() {
	return global_vol;
}

// ----------------------------------------------------------------------------

inline void AltsoundProcessorBase::setDuckReleaseMs(const unsigned int release_ms_in) {
	duck_release_ms = release_ms_in;
}

// ----------------------------------------------------------------------------

inline unsigned int AltsoundProcessorBase::getDuckReleaseMs() {
	return duck_release_ms;
}

// ----------------------------------------------------------------------------

inline unsigned int AltsoundProcessorBase::getSkipCount() const {
	return skip_count;
}

// ----------------------------------------------------------------------------

inline void AltsoundProcessorBase::setSkipCount(const unsigned int skip_count_in) {
	skip_count = skip_count_in;
}
