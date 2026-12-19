// ---------------------------------------------------------------------------
// miniaudio_bass_compat.hpp
//
// BASS-style channel/stream API implemented on top of miniaudio
// ---------------------------------------------------------------------------
// license:BSD-3-Clause
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include <vector>
#include <mutex>
#include <string>
#include "altsound_data.hpp"

#define MINIAUDIO_SYNC_END 2
#define MINIAUDIO_SYNC_ONETIME 0x80000000

#define MINIAUDIO_ACTIVE_STOPPED 0
#define MINIAUDIO_ACTIVE_PLAYING 1
#define MINIAUDIO_ACTIVE_PAUSED 3

struct ma_decoder;
struct ma_sound;
typedef void (ALTSOUNDCALLBACK *SYNCPROC)(unsigned int hsync, unsigned int hstream, unsigned int data, void *user);

struct _internal_stream_data {
	ma_decoder* decoder = nullptr;
	ma_sound* sound = nullptr;
	bool playing = false;
	bool paused = false;
	bool looping = false;
	uint32_t sample_rate = 44100;
	uint32_t channels = 2;
	float volume = 1.0f;
	SYNCPROC sync_callback = nullptr;
	void* sync_userdata = nullptr;
	unsigned int hsync = 0;
};

// An ended (non-looping) stream queued by the miniAudio end callback (audio
// thread) to have its SYNCPROC fired from a safe point (the engine's onProcess,
// after the read), since the SYNCPROC frees the sound, which must not happen
// from within the end callback
struct EndedStream {
	SYNCPROC callback;
	unsigned int hsync;
	unsigned int hstream;
	void* userdata;
};

extern std::vector<EndedStream> g_endedStreams;
extern std::mutex g_endedMutex;

extern uint32_t g_sampleRate;
extern uint32_t g_channels;
extern int g_last_ma_err;

inline int MiniAudio_ErrorGetCode()
{
	return g_last_ma_err;
}

inline void MiniAudio_ErrorSetCode(int ma_err)
{
	g_last_ma_err = ma_err;
}

// use_loop_points: use the loop points stored in the file (altsound.ini use_loop_points)
// loop_start / loop_end: loop points of the row (altsound.csv LOOP_START / LOOP_END) in frames of
// the file, 0 / 0: none. They win over the file's own loop points. loop_end 0: the end of the file
unsigned int MiniAudio_StreamCreateFile(bool mem, const std::string& file, unsigned long long length, bool loop,
                                        bool use_loop_points = false, uint64_t loop_start = 0, uint64_t loop_end = 0);
bool MiniAudio_ChannelSetVolume(unsigned int hstream, float value);
bool MiniAudio_ChannelGetVolume(unsigned int hstream, float& value);
// ramps the stream's fader (applied on top of its volume) from its current level to `value` over
// `ms` milliseconds, 0 = at once
bool MiniAudio_ChannelSetFade(unsigned int hstream, float value, unsigned int ms);
unsigned int MiniAudio_ChannelSetSync(unsigned int hstream, unsigned int type, void* proc, void* user);
bool MiniAudio_ChannelPlay(unsigned int hstream, bool restart);
bool MiniAudio_ChannelPause(unsigned int hstream);
bool MiniAudio_ChannelStop(unsigned int hstream);
unsigned int MiniAudio_ChannelIsActive(unsigned int hstream);
bool MiniAudio_StreamFree(unsigned int hstream);
void MiniAudio_ClearLoopPointCache(); // forget the loop points looked up so far (sample files may have changed)
