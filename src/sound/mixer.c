// license:BSD-3-Clause

/***************************************************************************

  mixer.c

  Manage audio channels allocation, with volume and panning control

***************************************************************************/

#include "driver.h"

#include <math.h>
#include <limits.h>
#include <assert.h>
#include <stdbool.h>

#ifndef FLT_MAX
 #define FLT_MAX         3.402823466e+38F        /* max value */
#endif

/***************************************************************************/
/* Options */

/* Undefine it to turn off clipping (helpful to find cases where we max out) */
#define MIXER_USE_CLIPPING

/* Define it to enable the logerror output */
/* #define MIXER_USE_LOGERROR */

/***************************************************************************/
/* Config */

#include "../../ext/libsamplerate/samplerate.h"
#include "../../ext/libsamplerate/samplerate.c"
#include "../../ext/libsamplerate/src_linear.c" //!! not really needed, but linking error otherwise
#include "../../ext/libsamplerate/src_sinc_opt.c"
#include "../../ext/libsamplerate/src_zoh.c" //!! not really needed, but linking error otherwise

/* Internal log */
#ifdef MIXER_USE_LOGERROR
#define mixerlogerror(a) logerror a
#else
#define mixerlogerror(a) do { } while (0)
#endif

#define ACCUMULATOR_MASK		(ACCUMULATOR_SAMPLES - 1)

/* fractional numbers have FRACTION_BITS bits of resolution */
#define FRACTION_BITS			16
#define FRACTION_ONE			(1 << FRACTION_BITS)
#define FRACTION_MASK			(FRACTION_ONE - 1)

#ifndef MIN
 #define MIN(x,y) ((x)<(y)?(x):(y))
#endif

/***************************************************************************/
/* Static data */

static UINT8 mixer_sound_enabled;

/* holds all the data for a mixer channel */
struct mixer_channel_data
{
	char name[40];

	/* current volume, gain and pan */
	int left_volume;
	int right_volume;
	int gain;
	int pan;
	float scale; /* a factor on top of the volume, see mixer_set_scale */

	/* mixing levels */
	unsigned mixing_level;
	unsigned default_mixing_level;
	unsigned config_mixing_level;
	unsigned config_default_mixing_level;

	/* current playback positions */
	unsigned samples_available;

	/* resample state */
	double from_frequency; // current source frequency
	double to_frequency;   // current destination frequency

	int lr_silent_value[2];// detect complete silence of a channel
	float lr_silent_value_f[2]; // detect complete silence of a float channel
	bool lr_silence[2];

	bool legacy_resample;  // fallback to old legacy samples playback

	bool is_reset_requested; // resample state reset requested

	/* state of non-streamed playback */
	bool is_stream;
	bool is_playing;
	bool is_looping;
	bool is_16bit;
	bool is_float;
	const void* data_start;
	const void* data_end;
	const void* data_current;

	int frac; // resample fixed point state (used if filter is not active or for the oldskool-path of samples playback)

	SRC_STATE* src_left;
	SRC_STATE* src_right;

	int reverbPos[2];
	float reverbDelay[2];
	float reverbForce[2];
#define REVERB_LENGTH 100000
	float reverbBuffer[2][REVERB_LENGTH];
};

/* channel data */
static struct mixer_channel_data mixer_channel[MIXER_MAX_CHANNELS];
static unsigned config_mixing_level[MIXER_MAX_CHANNELS];
static unsigned config_default_mixing_level[MIXER_MAX_CHANNELS];
static int first_free_channel = 0;
static UINT8 is_config_invalid;
static UINT8 is_stereo;

/* 32-bit accumulators */
static unsigned accum_base;

static float left_accum[ACCUMULATOR_SAMPLES];
static float right_accum[ACCUMULATOR_SAMPLES];
static float in_f[ACCUMULATOR_SAMPLES*25]; //!! 25=magic, should be able to handle all cases where src sample rate is far far larger than dst sample rate (e.g. 4x48000 -> 8000), if changing also change asserts and overflow check in below code (search for ACCUMULATOR_MASK*25)
static float out_f[ACCUMULATOR_SAMPLES];

/* 16-bit mix buffers */
static INT16 mix_buffer[ACCUMULATOR_SAMPLES*2];   /* *2 for stereo */
static float mix_buffer_f[ACCUMULATOR_SAMPLES*2]; /* the same as float, unclipped (1.0 = full scale), undithered, if mixer_float_output */
static int mixer_float_output;

/* global sample tracking */
static unsigned samples_this_frame;

static void mixer_apply_reverb_filter(struct mixer_channel_data* const channel, float * const __restrict buf, const int len, const unsigned left_right)
{
	if (channel->reverbDelay[left_right] != 0.f && len) {
		float * const __restrict rev_buf = channel->reverbBuffer[left_right];
		int i;
		const float rev_force = channel->reverbForce[left_right] * (left_right ? 1.f : 1.04f); // magic: slightly different parameters for left and right makes reverb sound a bit more natural
		int rev_pos = channel->reverbPos[left_right];
		int newPos = rev_pos - (int)(channel->reverbDelay[left_right] * channel->to_frequency * (left_right ? 1.04f : 1.f)); // magic: slightly different parameters for left and right makes reverb sound a bit more natural
		if (newPos < 0) newPos += REVERB_LENGTH;
		for (i = 0; i < len; i++) {
			buf[i] = buf[i] + (rev_buf[newPos] - buf[i]) * rev_force;
			rev_buf[rev_pos] = buf[i];
			rev_pos++; if (rev_pos >= REVERB_LENGTH) rev_pos = 0;
			newPos++;  if (newPos  >= REVERB_LENGTH) newPos = 0;
		}
		channel->reverbPos[left_right] = rev_pos;
	}
}

//

typedef struct { unsigned int x, y, z, w; } uint4;
INLINE float int_as_float(int x) { union { int i; float f; } fi; fi.i = x; return fi.f; }

#if 0
typedef struct { unsigned int x, y; } uint2;
INLINE uint4 make_uint4(unsigned int x, unsigned int y, unsigned int z, unsigned int w) { uint4 r; r.x = x; r.y = y; r.z = z; r.w = w; return r; }

static uint4 xorshift_init(const uint2 *const seed) // input simple 32/64bit seed, receive 128bit xorshift state
{
    const unsigned int t0 = 1099087573u * (seed->x ^ 0xaad26b49u);
    const unsigned int t1 = 2591861531u * (seed->y ^ 0xf7dcefddu);
    return make_uint4(
     123456789u + t0,
     362436069u ^ t0,
     521288629u + t1,
     88675123u ^ t1);
    //state.d = 6615241u + t1 + t0;
}
#endif

// 4 states, as we need 2(TPDF)*2(stereo) when dithering, init'ed with plain randomness
static uint4 xorshift_state[4] = { {1260868664u, 251862568u, 674858257u, 1214218489u}, {1131520192u, 4290450112u, 432448198u, 2826638483u}, {192412538u, 3450217573u, 3001734286u, 580418667u}, {200079512u, 80235087u, 3037801790u, 716526505u} };

INLINE unsigned int xorshiftu(uint4 *const __restrict state)
{
	const unsigned int t = state->x ^ (state->x << 11); //state.x ^ (state.x >> 2);
	state->x = state->y;
	state->y = state->z;
	state->z = state->w;
	state->w ^= (state->w >> 19) ^ t ^ (t >> 8); //(state.w << 4) ^ t ^ (t << 1);
	//state.d += 362437;
	return state->w; //+ state.d;
}

INLINE float xorshift(uint4 *const __restrict state)
{
	return int_as_float(0x3F800000 | (xorshiftu(state)>>9))-1.0f; //!! could use &8388607 instead of >>9
}

#if 0
INLINE float triangular(const float r) // from -1..1, c=0 (with random no r=0..1)
{
	const float p = 2.f*r;
	if (p <= 1.f)
		return -1.f + sqrtf(p); //!! able to use low precision intrinsic!?
	else
		return  1.f - sqrtf(2.f - p);
}
#endif

//!! for audio: maybe we could also simply use bit reversal (or another halton dim) to have kinda high frequency noise? (similar to noise shaping) 
//   -> exactly other way round as GFX (where low freq is best)! ear NOT sensitive to high frequencies that much!
//   -> but then also use triangular() instead of rand()-rand()!

/***************************************************************************
	I8051_SWEEP -- audio digest probe (compiled out unless -DI8051_SWEEP)

	Every mixed sample the emulator produces passes through the single call to
	osd_update_audio_stream() in mixer_sh_update(), so a checksum taken there
	is a checksum of the machine's entire audio output.  It exists to answer
	exactly one question: did a change to a shared CPU core alter what a game
	plays?  Identical digest before and after == provably no change.

	The digest is bounded by SAMPLE COUNT, never by wall clock, so two runs
	that are stopped at different moments still produce comparable numbers as
	long as both reached the cap (or both ran the same number of frames).

	A warning about "nonzero": mixer_sh_update() adds TPDF dither of +-1 LSB
	to every sample before quantising, and it does so whether or not anything
	is playing.  A perfectly silent machine therefore still emits a stream of
	0/+1/-1 values, and "nonzero" counts roughly half of them.  "nonzero" is
	NOT a silence test.  "loud" (|s| > 1) is: it is exactly zero for a machine
	that is producing no audio, because dither alone can never exceed 1 LSB.

	This probe never touches the buffer and never changes emulation state.
***************************************************************************/
#ifdef I8051_SWEEP

/* Bound the digest at this many INT16 values (stereo counts 2 per sample). */
#define SWEEP_AUDIO_MAX_VALUES	2000000u

/*
	2026-08-31 addendum: `loud` (|s|>1) tells you a stream left the dither floor, and
	nothing about *how*.  A DC rail leaves it on sample one and stays there, which is
	exactly what let a constant AY-3-8910 output score as "ok" upstream in
	scripts/i8051_sweep.sh -- see the adversarial review that caught it,
	.superpowers/i8051-fix-review.md section 1.  AC rms (stddev about the running mean)
	is the discriminator that review used to tell a rail from a varying signal: a rail's
	AC rms is at most the dither's own ~0.5 LSB, regardless of its DC offset, while every
	genuinely varying stream measured was two orders of magnitude higher.  Computed with
	Welford's online algorithm so it stays O(1) memory over a run.

	Skipped over the first SWEEP_AC_SKIP_VALUES values to sit past the boot transient.
	The review's own per-second breakdown (section 1.2, "per-second std (after boot
	second)") is the source for how long that transient actually lasts: every stream it
	measured is already representative from the *second* emulated second onward -- one
	second, not the 20-24 s window used elsewhere in that document for a more detailed
	presentation of four specific streams.  One second matters here: `pmv112`, the
	review's control for "a game genuinely playing something", has its whole burst in
	seconds 2-3 and is flat for the rest of the 60 s run, so a longer skip (20 s was tried
	first) throws the one real positive example away and mislabels it a rail.  At the
	sweep's fake 8 kHz mono rate one second is 8,000 values.
*/
#define SWEEP_AC_SKIP_VALUES	8000ull

static unsigned int       sweep_audio_hash	= 2166136261u;	/* FNV-1a offset basis */
static unsigned long long sweep_audio_seen	= 0;	/* INT16 values produced, unbounded */
static unsigned long long sweep_audio_n	= 0;	/* INT16 values actually digested   */
static unsigned long long sweep_audio_nonzero	= 0;	/* of those, != 0  (dither included) */
static unsigned long long sweep_audio_loud	= 0;	/* of those, |s|>1 (dither excluded) */

static double             sweep_ac_mean	= 0.0;	/* running mean, post-skip samples only */
static double             sweep_ac_m2		= 0.0;	/* Welford's M2 (sum of squared deviations) */
static unsigned long long sweep_ac_n		= 0;	/* samples folded into mean/m2 */
static unsigned long long sweep_ac_clip	= 0;	/* of those, at a full-scale rail */

static void sweep_audio_digest(const INT16 *buf, unsigned int count)
{
	unsigned int i;

	sweep_audio_seen += count;

	for (i = 0; i < count && sweep_audio_n < SWEEP_AUDIO_MAX_VALUES; i++)
	{
		const INT16 s = buf[i];
		const unsigned int u = (unsigned int)(unsigned short)s;

		sweep_audio_hash = (sweep_audio_hash ^ (u & 0xff)) * 16777619u;
		sweep_audio_hash = (sweep_audio_hash ^ (u >> 8))   * 16777619u;

		if (s != 0)			sweep_audio_nonzero++;
		if (s > 1 || s < -1)	sweep_audio_loud++;

		if (sweep_audio_n >= SWEEP_AC_SKIP_VALUES)
		{
			const double x = (double)s;
			const double delta = x - sweep_ac_mean;

			sweep_ac_n++;
			sweep_ac_mean += delta / (double)sweep_ac_n;
			sweep_ac_m2   += delta * (x - sweep_ac_mean);

			if (s == 32767 || s == -32768)	sweep_ac_clip++;
		}

		sweep_audio_n++;
	}
}

static void sweep_audio_report(void)
{
	static int reported = 0;
	double ac_rms, clip_pct;

	if (reported) return;
	reported = 1;

	ac_rms   = (sweep_ac_n > 0) ? sqrt(sweep_ac_m2 / (double)sweep_ac_n) : 0.0;
	clip_pct = (sweep_ac_n > 0) ? (100.0 * (double)sweep_ac_clip / (double)sweep_ac_n) : 0.0;

	printf("I8051_SWEEP AUDIO hash=%08x n=%llu seen=%llu nonzero=%llu loud=%llu "
		"ac_rms=%.3f clip_pct=%.3f ac_n=%llu\n",
		sweep_audio_hash,
		sweep_audio_n, sweep_audio_seen,
		sweep_audio_nonzero, sweep_audio_loud,
		ac_rms, clip_pct, sweep_ac_n);
	fflush(stdout);
}

#endif /* I8051_SWEEP */

/***************************************************************************
	mixer_channel_resample
***************************************************************************/

/* Setup the resample information
	from_frequency - input frequency
	restart - restart the resample state
*/
static void mixer_channel_resample_set(struct mixer_channel_data * const channel, const double from_frequency, const int restart)
{
	const double to_frequency = Machine->sample_rate;

	mixerlogerror(("Mixer:mixer_channel_resample_set(%s,%.2f,%d)\n", channel->name, from_frequency, restart));

	if (restart)
		channel->frac = 0;

	channel->from_frequency = from_frequency;
	channel->to_frequency = to_frequency;

	/* reset the filter state */
	if (channel->is_reset_requested)
	{
		mixerlogerror(("\tstate clear\n"));
		channel->is_reset_requested = 0;
		src_reset(channel->src_left);
		src_reset(channel->src_right);
	}
}

/* Resample a channel
	channel - channel info
	state - filter state
	volume - volume (0-1)
	dst - destination vector
	dst_len - max number of destination samples
	src - source vector, (updated at the exit)
	src_len - max number of source samples
*/
static unsigned mixer_channel_resample_16(struct mixer_channel_data* const channel, SRC_STATE* const src_state, const float volume, float* const __restrict dst, const unsigned dst_len, const INT16** psrc, unsigned src_len, unsigned left_right)
{
	const unsigned dst_base = (accum_base + channel->samples_available) & ACCUMULATOR_MASK;
	unsigned dst_pos = dst_base;

	const INT16* __restrict src = *psrc;
	const float* __restrict srcf = (const float*)*psrc;

	SRC_DATA data;
	long i;
	const float scale_copy = channel->is_float ? volume : (float)(volume / 0x8000);

	//limit src_len input length, roughly same as old code did basically:
	src_len = MIN(src_len, MAX((unsigned int)(dst_len*1.2*(channel->from_frequency / channel->to_frequency)),1)); //1.2=magic, limit incoming input, so that not all is immediately processed

	if (src_len == 0 || dst_len == 0)
		return 0;

	assert(src_len <= ACCUMULATOR_MASK*25); //!! magic see in_f

	src_len = MIN(src_len, ACCUMULATOR_MASK*25);

	assert( dst_len <= ACCUMULATOR_MASK );

	if (channel->from_frequency == channel->to_frequency) // raw copy, no filtering
	{
		const unsigned len = (src_len > dst_len) ? dst_len : src_len;
		if (channel->is_float)
		{
		const float* const __restrict src_end = srcf + len;
		while (srcf != src_end)
		{
			dst[dst_pos] += *srcf * scale_copy;
			dst_pos = (dst_pos + 1) & ACCUMULATOR_MASK;
			++srcf;
		}
		*psrc = (const INT16*)srcf;
		}
		else
		{
		const INT16* const __restrict src_end = src + len;
		while (src != src_end)
		{
			dst[dst_pos] += (float)*src * scale_copy;
			dst_pos = (dst_pos + 1) & ACCUMULATOR_MASK;
			++src;
		}
		*psrc = src;
		}

		return (dst_pos - dst_base) & ACCUMULATOR_MASK;
	}

	// Detect complete silence to skip the resampling of such an unused channel
	if (!channel->legacy_resample && channel->lr_silence[left_right])
	{
		if (channel->is_float)
		{
		// first sample? -> init
		if (channel->lr_silent_value_f[left_right] == FLT_MAX)
			channel->lr_silent_value_f[left_right] = srcf[0];

		for (i = 0; (unsigned int)i < src_len; ++i)
			if (srcf[i] != channel->lr_silent_value_f[left_right])
			{
				channel->lr_silence[left_right] = 0;
				break;
			}
		}
		else
		{
		// first sample? -> init
		if (channel->lr_silent_value[left_right] == INT_MAX)
			channel->lr_silent_value[left_right] = src[0];

		for (i = 0; (unsigned int)i < src_len; ++i)
			if (src[i] != channel->lr_silent_value[left_right])
			{
				channel->lr_silence[left_right] = 0;
				break;
			}
		}
	}

	// Special/Legacy samples playback code-path:

	if (channel->legacy_resample || channel->lr_silence[left_right] || scale_copy == 0.f)
	{
		const unsigned dst_pos_end = (dst_pos + dst_len) & ACCUMULATOR_MASK;
		const int step = (int)(((unsigned long long)(channel->from_frequency+0.5) << FRACTION_BITS) / (unsigned long long)(channel->to_frequency+0.5));
		int frac = channel->frac;

		if (channel->is_float)
		{
		/* end address */
		const float* const __restrict src_end = srcf + src_len;
		srcf += frac >> FRACTION_BITS;
		frac &= FRACTION_MASK;

		while (srcf < src_end && dst_pos != dst_pos_end)
		{
			dst[dst_pos] += *srcf * scale_copy;
			frac += step;
			dst_pos = (dst_pos + 1) & ACCUMULATOR_MASK;
			srcf += frac >> FRACTION_BITS;
			frac &= FRACTION_MASK;
		}

		/* adjust the end if it's too big */
		if (srcf > src_end) {
			frac += (int)(srcf - src_end) << FRACTION_BITS;
			srcf = src_end;
		}
		*psrc = (const INT16*)srcf;
		}
		else
		{
		/* end address */
		const INT16* const __restrict src_end = src + src_len;
		src += frac >> FRACTION_BITS;
		frac &= FRACTION_MASK;

		while (src < src_end && dst_pos != dst_pos_end)
		{
			dst[dst_pos] += (float)*src * scale_copy;
			frac += step;
			dst_pos = (dst_pos + 1) & ACCUMULATOR_MASK;
			src += frac >> FRACTION_BITS;
			frac &= FRACTION_MASK;
		}

		/* adjust the end if it's too big */
		if (src > src_end) {
			frac += (int)(src - src_end) << FRACTION_BITS;
			src = src_end;
		}
		*psrc = src;
		}

		channel->frac = frac;

		return (dst_pos - dst_base) & ACCUMULATOR_MASK;
	}

	// Normal libsamplerate code-path:

	if (!channel->is_float)
		src_short_to_float_array(src, in_f, src_len);

	data.data_in = channel->is_float ? srcf : in_f;
	data.data_out = out_f;
	data.input_frames = src_len;
	data.output_frames = dst_len;
	data.end_of_input = 0;
	data.src_ratio = channel->to_frequency / channel->from_frequency;

	// When using the src_process or src_callback_process APIs and updating the src_ratio field of the SRC_STATE struct,
	// the library will try to smoothly transition between the conversion ratio of the last call and the conversion ratio of the current call.
	// BUT we can disable this via:
	src_set_ratio(src_state, data.src_ratio);

	if (src_process(src_state, &data) != SRC_ERR_NO_ERROR)
	{
		assert(!"src_process");
		return (dst_pos - dst_base) & ACCUMULATOR_MASK;
	}

	mixer_apply_reverb_filter(channel, out_f, data.output_frames_gen, left_right);

	for (i = 0; i < data.output_frames_gen; ++i)
	{
		dst[dst_pos] += out_f[i] * volume;
		dst_pos = (dst_pos + 1) & ACCUMULATOR_MASK;
	}

	*psrc = channel->is_float ? (const INT16*)(srcf+data.input_frames_used) : (src+data.input_frames_used);
	return (dst_pos - dst_base) & ACCUMULATOR_MASK;
}

static unsigned mixer_channel_resample_8(struct mixer_channel_data * const channel, SRC_STATE* const src_state, const float volume, float* const __restrict dst, const unsigned dst_len, const INT8** psrc, unsigned src_len, const unsigned left_right)
{
	const unsigned dst_base = (accum_base + channel->samples_available) & ACCUMULATOR_MASK;
	unsigned dst_pos = dst_base;

	const INT8* __restrict src = *psrc;

	SRC_DATA data;
	long i;
	const float scale_copy = (float)(volume / 0x80);

	//limit src_len input length, roughly same as old code did basically:
	src_len = MIN(src_len, MAX((unsigned int)(dst_len*1.2*(channel->from_frequency / channel->to_frequency)),1)); //1.2=magic, limit incoming input, so that not all is immediately processed

	if (src_len == 0 || dst_len == 0)
		return 0;

	assert(src_len <= ACCUMULATOR_MASK*25); //!! magic see in_f

	src_len = MIN(src_len, ACCUMULATOR_MASK*25);

	assert( dst_len <= ACCUMULATOR_MASK );

	if (channel->from_frequency == channel->to_frequency) // raw copy, no filtering
	{
		/* copy */
		const unsigned len = (src_len > dst_len) ? dst_len : src_len;
		const INT8* const __restrict src_end = src + len;
		while (src != src_end)
		{
			dst[dst_pos] += (float)*src * scale_copy;
			dst_pos = (dst_pos + 1) & ACCUMULATOR_MASK;
			++src;
		}

		*psrc = src;
		return (dst_pos - dst_base) & ACCUMULATOR_MASK;
	}

	// Special/Legacy samples playback code-path:

	if (channel->legacy_resample || scale_copy == 0.f)
	{
		/* end address */
		const INT8* const __restrict src_end = src + src_len;
		const unsigned dst_pos_end = (dst_pos + dst_len) & ACCUMULATOR_MASK;

		const int step = (int)(((unsigned long long)(channel->from_frequency+0.5) << FRACTION_BITS) / (unsigned long long)(channel->to_frequency+0.5));
		int frac = channel->frac;
		src += frac >> FRACTION_BITS;
		frac &= FRACTION_MASK;

		while (src < src_end && dst_pos != dst_pos_end)
		{
			dst[dst_pos] += (float)*src * scale_copy;
			dst_pos = (dst_pos + 1) & ACCUMULATOR_MASK;
			frac += step;
			src += frac >> FRACTION_BITS;
			frac &= FRACTION_MASK;
		}

		/* adjust the end if it's too big */
		if (src > src_end) {
			frac += (int)(src - src_end) << FRACTION_BITS;
			src = src_end;
		}

		channel->frac = frac;

		*psrc = src;
		return (dst_pos - dst_base) & ACCUMULATOR_MASK;
	}

	// Normal libsamplerate code-path:
	
	src_char_to_float_array(src, in_f, src_len);

	data.data_in = in_f;
	data.data_out = out_f;
	data.input_frames = src_len;
	data.output_frames = dst_len;
	data.end_of_input = 0;
	data.src_ratio = channel->to_frequency / channel->from_frequency;

	// When using the src_process or src_callback_process APIs and updating the src_ratio field of the SRC_STATE struct,
	// the library will try to smoothly transition between the conversion ratio of the last call and the conversion ratio of the current call.
	// BUT we can disable this via:
	src_set_ratio(src_state, data.src_ratio);

	if (src_process(src_state, &data) != SRC_ERR_NO_ERROR)
	{
		assert(!"src_process");
		return (dst_pos - dst_base) & ACCUMULATOR_MASK;
	}

	mixer_apply_reverb_filter(channel, out_f, data.output_frames_gen, left_right);

	for (i = 0; i < data.output_frames_gen; ++i)
	{
		dst[dst_pos] += out_f[i] * volume;
		dst_pos = (dst_pos + 1) & ACCUMULATOR_MASK;
	}

	*psrc = src + data.input_frames_used;
	return (dst_pos - dst_base) & ACCUMULATOR_MASK;
}

/* Mix a 8 bit channel */
static unsigned mixer_channel_resample_8_pan(struct mixer_channel_data * const channel, const float* const volume, const unsigned dst_len, const INT8** src, const unsigned src_len)
{
	unsigned count;

	SRC_STATE * const cl = channel->src_left;
	SRC_STATE * const cr = channel->src_right;

	if (!is_stereo || channel->pan == MIXER_PAN_LEFT) {
		count = mixer_channel_resample_8(channel, cl, volume[0], left_accum, dst_len, src, src_len, 0);
	} else if (channel->pan == MIXER_PAN_RIGHT) {
		count = mixer_channel_resample_8(channel, cr, volume[1], right_accum, dst_len, src, src_len, 1);
	} else {
		/* save */
		const unsigned save_frac = channel->frac;
		const INT8* const save_src = *src;
		count = mixer_channel_resample_8(channel, cl, volume[0], left_accum, dst_len, src, src_len, 0);
		/* restore */
		channel->frac = save_frac;
		*src = save_src;
		mixer_channel_resample_8(channel, cr, volume[1], right_accum, dst_len, src, src_len, 1);
	}

	channel->samples_available += count;
	return count;
}

/* Mix a 16 bit channel */
static unsigned mixer_channel_resample_16_pan(struct mixer_channel_data * const channel, const float* const volume, const unsigned dst_len, const INT16** src, const unsigned src_len)
{
	unsigned count;

	SRC_STATE * const cl = channel->src_left;
	SRC_STATE * const cr = channel->src_right;

	if (!is_stereo || channel->pan == MIXER_PAN_LEFT) {
		count = mixer_channel_resample_16(channel, cl, volume[0], left_accum, dst_len, src, src_len, 0);
	} else if (channel->pan == MIXER_PAN_RIGHT) {
		count = mixer_channel_resample_16(channel, cr, volume[1], right_accum, dst_len, src, src_len, 1);
	} else {
		/* save */
		const unsigned save_frac = channel->frac;
		const INT16* const save_src = *src;
		count = mixer_channel_resample_16(channel, cl, volume[0], left_accum, dst_len, src, src_len, 0);
		/* restore */
		channel->frac = save_frac;
		*src = save_src;
		mixer_channel_resample_16(channel, cr, volume[1], right_accum, dst_len, src, src_len, 1);
	}

	channel->samples_available += count;
	return count;
}

/***************************************************************************
	mix_sample_8
***************************************************************************/

void mix_sample_8(struct mixer_channel_data * const channel, int samples_to_generate)
{
	/* get the initial state */
	const INT8* source = channel->data_current;
	const INT8* const source_end = channel->data_end;
	float mixing_volume[2];

	/* compute the overall mixing volume */
	if (mixer_sound_enabled)
	{
		mixing_volume[0] = (float)(((channel->left_volume  * channel->mixing_level) << channel->gain) / (double)(100*100) * channel->scale);
		mixing_volume[1] = (float)(((channel->right_volume * channel->mixing_level) << channel->gain) / (double)(100*100) * channel->scale);
	} else {
		mixing_volume[0] = 0.f;
		mixing_volume[1] = 0.f;
	}

	/* an outer loop to handle looping samples */
	while (samples_to_generate > 0)
	{
		samples_to_generate -= mixer_channel_resample_8_pan(channel,mixing_volume,samples_to_generate,&source,(unsigned int)(source_end - source));

		assert( source <= source_end );

		/* handle the end case */
		if (source >= source_end)
		{
			/* if we're done, stop playing */
			if (!channel->is_looping)
			{
				channel->is_playing = 0;
				break;
			}

			/* if we're looping, wrap to the beginning */
			else
				source -= (const INT8 *)source_end - (const INT8 *)channel->data_start;
		}
	}

	/* update the final positions */
	channel->data_current = source;
}

/***************************************************************************
	mix_sample_16
***************************************************************************/

void mix_sample_16(struct mixer_channel_data * const channel, int samples_to_generate)
{
	/* get the initial state */
	const INT16* source = channel->data_current;
	const INT16* const source_end = channel->data_end;
	float mixing_volume[2];

	/* compute the overall mixing volume */
	if (mixer_sound_enabled)
	{
		mixing_volume[0] = (float)(((channel->left_volume  * channel->mixing_level) << channel->gain) / (double)(100*100) * channel->scale);
		mixing_volume[1] = (float)(((channel->right_volume * channel->mixing_level) << channel->gain) / (double)(100*100) * channel->scale);
	} else {
		mixing_volume[0] = 0.f;
		mixing_volume[1] = 0.f;
	}

	/* an outer loop to handle looping samples */
	while (samples_to_generate > 0)
	{
		samples_to_generate -= mixer_channel_resample_16_pan(channel,mixing_volume,samples_to_generate,&source,(unsigned int)(source_end - source));

		assert( source <= source_end );

		/* handle the end case */
		if (source >= source_end)
		{
			/* if we're done, stop playing */
			if (!channel->is_looping)
			{
				channel->is_playing = 0;
				break;
			}

			/* if we're looping, wrap to the beginning */
			else
				source -= (const INT16 *)source_end - (const INT16 *)channel->data_start;
		}
	}

	/* update the final positions */
	channel->data_current = source;
}

/***************************************************************************
	mixer_flush
***************************************************************************/

/* Silence samples */
/* The number of samples that need to be played to flush the filter state */
/* For the FIR filters it's equal to the filter width */
#define FILTER_FLUSH 501 //!! this should use the SRC filter width nowadays
static INT8 silence_data[FILTER_FLUSH];

/* Flush the state of the filter playing some 0 samples */
static void mixer_flush(struct mixer_channel_data * const channel)
{
	/* null data */
	const INT8* source_begin = silence_data;
	const INT8* const source_end = silence_data + FILTER_FLUSH;
	float mixing_volume[2] = { 0.f,0.f };
	/* save the number of samples availables */
	const unsigned save_available = channel->samples_available;

	mixerlogerror(("Mixer:mixer_flush(%s)\n",channel->name));

	/* filter reset request */
	channel->is_reset_requested = 1;

	/* mix the silence */
	mixer_channel_resample_8_pan(channel,mixing_volume,ACCUMULATOR_MASK,&source_begin,(unsigned int)(source_end - source_begin));

	/* restore the number of samples available */
	channel->samples_available = save_available;
}

/***************************************************************************
	mixer_sh_start
***************************************************************************/

int mixer_sh_start()
{
	struct mixer_channel_data *channel;
	int i;
	int r;
	memset(silence_data, 0, sizeof(silence_data));

	/* reset all channels to their defaults */
	memset(mixer_channel, 0, sizeof(mixer_channel));
	for (i = 0, channel = mixer_channel; i < MIXER_MAX_CHANNELS; i++, channel++)
	{
		int error;
		channel->mixing_level 					= 0xff;
		channel->default_mixing_level 			= 0xff;
		channel->config_mixing_level 			= config_mixing_level[i];
		channel->config_default_mixing_level 	= config_default_mixing_level[i];

		channel->src_left  = src_new((pmoptions.resampling_quality == 0) ? SRC_SINC_FASTEST : SRC_SINC_MEDIUM_QUALITY, 1, &error); //!! if changing quality, change src_sinc_opt again to include the other table (search for //!! there)
		channel->src_right = src_new((pmoptions.resampling_quality == 0) ? SRC_SINC_FASTEST : SRC_SINC_MEDIUM_QUALITY, 1, &error);

		channel->lr_silent_value[0] = INT_MAX;
		channel->lr_silent_value_f[0] = FLT_MAX;
		channel->lr_silence[0] = 1;
		channel->lr_silent_value[1] = INT_MAX;
		channel->lr_silent_value_f[1] = FLT_MAX;
		channel->lr_silence[1] = 1;
	}

	/* determine if we're playing in stereo or not */
	first_free_channel = 0;
	is_stereo = ((Machine->drv->sound_attributes & SOUND_SUPPORTS_STEREO) != 0);

	/* clear the accumulators */
	accum_base = 0;
	memset(left_accum, 0, sizeof(left_accum));
	memset(right_accum, 0, sizeof(right_accum));

	mixer_float_output = 0; /* osd_start_audio_stream may enable it */
	r = osd_start_audio_stream(is_stereo);
	if (r < 0)
		return -1;

	samples_this_frame = r;

	mixer_sound_enabled = 1;

	return 0;
}


/***************************************************************************
	mixer_sh_stop
***************************************************************************/

void mixer_sh_stop()
{
	struct mixer_channel_data *channel;
	int i;

#ifdef I8051_SWEEP
	sweep_audio_report();
#endif

	osd_stop_audio_stream();

	for (i = 0, channel = mixer_channel; i < MIXER_MAX_CHANNELS; i++, channel++)
	{
		src_delete(channel->src_left);
		src_delete(channel->src_right);
	}
}

/***************************************************************************
	mixer_update_channel
***************************************************************************/

void mixer_update_channel(struct mixer_channel_data * const channel, const int total_sample_count)
{
	const int samples_to_generate = total_sample_count - channel->samples_available;

	/* don't do anything for streaming channels */
	if (channel->is_stream)
		return;

	/* if we're all caught up, just return */
	if (samples_to_generate <= 0)
		return;

	/* if we're playing, mix in the data */
	if (channel->is_playing)
	{
		if (channel->is_16bit)
			mix_sample_16(channel, samples_to_generate);
		else
			mix_sample_8(channel, samples_to_generate);

		if (!channel->is_playing)
			mixer_flush(channel);
	}
}

/***************************************************************************
	mixer_sh_update
***************************************************************************/

void mixer_sh_update()
{
	struct mixer_channel_data* channel;
	unsigned int accum_pos = accum_base;
	int i;

	profiler_mark(PROFILER_MIXER);

	/* update all channels (for streams this is a no-op) */
	for (i = 0, channel = mixer_channel; i < first_free_channel; i++, channel++)
	{
		mixer_update_channel(channel, samples_this_frame);

		/* if we needed more than they could give, adjust their pointers */
		if (samples_this_frame > channel->samples_available)
			channel->samples_available = 0;
		else
			channel->samples_available -= samples_this_frame;
	}

	/* copy the mono 32-bit data to a 16-bit buffer, clipping along the way */
	if (!is_stereo)
	{
		INT16* __restrict mix = mix_buffer;
		for (i = 0; (unsigned int)i < samples_this_frame; i++)
		{
			const float dither = xorshift(&xorshift_state[0]) - xorshift(&xorshift_state[1]); // add TPDF dither

			/* fetch and clip the sample */
			INT16 samplei;
#if defined(RESAMPLER_SSE_OPT) && defined(MIXER_USE_CLIPPING)
			samplei = (INT16)_mm_cvtss_si32(_mm_max_ss(_mm_min_ss(_mm_set_ss(left_accum[accum_pos]*32768.f + dither), _mm_set_ss(32767.f)), _mm_set_ss(-32768.f)));
#else
			const float sample = left_accum[accum_pos]*32768.f + dither;
#ifdef MIXER_USE_CLIPPING
			if (sample <= -32768.f)
				samplei = -32768;
			else if (sample >= 32767.f)
				samplei = 32767;
			else
#endif
			samplei = (INT16)(lrintf(sample));
#endif
			/* store and zero out behind us */
			*mix++ = samplei;
			if (mixer_float_output)
				mix_buffer_f[i] = left_accum[accum_pos];
			left_accum[accum_pos] = 0;

			/* advance to the next sample */
			accum_pos = (accum_pos + 1) & ACCUMULATOR_MASK;
		}
	}

	/* copy the stereo 32-bit data to a 16-bit buffer, clipping along the way */
	else
	{
		INT16* __restrict mix = mix_buffer;
		for (i = 0; (unsigned int)i < samples_this_frame; i++)
		{
			float dither = xorshift(&xorshift_state[0]) - xorshift(&xorshift_state[1]); // add TPDF dither

			/* fetch and clip the left sample */
			INT16 samplei;
#if defined(RESAMPLER_SSE_OPT) && defined(MIXER_USE_CLIPPING)
			samplei = (INT16)_mm_cvtss_si32(_mm_max_ss(_mm_min_ss(_mm_set_ss(left_accum[accum_pos]*32768.f + dither), _mm_set_ss(32767.f)), _mm_set_ss(-32768.f)));
#else
			float sample = left_accum[accum_pos]*32768.f + dither;
#ifdef MIXER_USE_CLIPPING
			if (sample <= -32768.f)
				samplei = -32768;
			else if (sample >= 32767.f)
				samplei = 32767;
			else
#endif
			samplei = (INT16)(lrintf(sample));
#endif
			/* store and zero out behind us */
			*mix++ = samplei;
			if (mixer_float_output)
				mix_buffer_f[i*2] = left_accum[accum_pos];
			left_accum[accum_pos] = 0;

			dither = xorshift(&xorshift_state[2]) - xorshift(&xorshift_state[3]); // add TPDF dither

			/* fetch and clip the right sample */
#if defined(RESAMPLER_SSE_OPT) && defined(MIXER_USE_CLIPPING)
			samplei = (INT16)_mm_cvtss_si32(_mm_max_ss(_mm_min_ss(_mm_set_ss(right_accum[accum_pos]*32768.f + dither), _mm_set_ss(32767.f)), _mm_set_ss(-32768.f)));
#else
			sample = right_accum[accum_pos]*32768.f + dither;
#ifdef MIXER_USE_CLIPPING
			if (sample <= -32768.f)
				samplei = -32768;
			else if (sample >= 32767.f)
				samplei = 32767;
			else
#endif
			samplei = (INT16)(lrintf(sample));
#endif
			/* store and zero out behind us */
			*mix++ = samplei;
			if (mixer_float_output)
				mix_buffer_f[i*2+1] = right_accum[accum_pos];
			right_accum[accum_pos] = 0;

			/* advance to the next sample */
			accum_pos = (accum_pos + 1) & ACCUMULATOR_MASK;
		}
	}

	/* play the result */
    {
    extern void pm_wave_record(INT16 *buffer, int samples);
    pm_wave_record(mix_buffer, samples_this_frame);
    }

#ifdef I8051_SWEEP
	sweep_audio_digest(mix_buffer, samples_this_frame * (is_stereo ? 2 : 1));
#endif

	samples_this_frame = osd_update_audio_stream(mix_buffer);

	accum_base = accum_pos;

	profiler_mark(PROFILER_END);
}


/***************************************************************************
	mixer_allocate_channel
***************************************************************************/

int mixer_allocate_channel_float(const int default_mixing_level,const UINT8 is_float)
{
	/* this is just a degenerate case of the multi-channel mixer allocate */
	return mixer_allocate_channels_float(1, &default_mixing_level, is_float);
}

int mixer_allocate_channel(const int default_mixing_level)
{
	/* this is just a degenerate case of the multi-channel mixer allocate */
	return mixer_allocate_channels_float(1, &default_mixing_level, 0);
}


/***************************************************************************
	mixer_allocate_channels
***************************************************************************/

int mixer_allocate_channels_float(const int channels, const int * const default_mixing_levels, const UINT8 is_float)
{
	int i;

	mixerlogerror(("Mixer:mixer_allocate_channels(%d)\n",channels));

	/* make sure we didn't overrun the number of available channels */
	if (first_free_channel + channels > MIXER_MAX_CHANNELS)
	{
		logerror("Too many mixer channels (requested %d, available %d)\n", first_free_channel + channels, MIXER_MAX_CHANNELS);
		exit(1);
	}

	/* loop over channels requested */
	for (i = 0; i < channels; i++)
	{
		struct mixer_channel_data *channel = &mixer_channel[first_free_channel + i];

		/* extract the basic data */
		channel->default_mixing_level 	= MIXER_GET_LEVEL(default_mixing_levels[i]);
		channel->pan 					= MIXER_GET_PAN(default_mixing_levels[i]);
		channel->gain 					= MIXER_GET_GAIN(default_mixing_levels[i]);
		/* add by hiro-shi */
		channel->left_volume			= 100;
		channel->scale				= 1.f;
		channel->right_volume 			= 100;

		/* backwards compatibility with old 0-255 volume range */
		if (channel->default_mixing_level > 100)
			channel->default_mixing_level = channel->default_mixing_level * 25 / 255;

		/* attempt to load in the configuration data for this channel */
		channel->mixing_level = channel->default_mixing_level;
		if (!is_config_invalid)
		{
			/* if the defaults match, set the mixing level from the config */
			if (channel->default_mixing_level == channel->config_default_mixing_level && channel->config_mixing_level <= 100)
				channel->mixing_level = channel->config_mixing_level;
			/* otherwise, invalidate all channels that have been created so far */
			else
			{
				int j;
				is_config_invalid = 1;
				for (j = 0; j < first_free_channel + i; j++)
					mixer_set_mixing_level(j, mixer_channel[j].default_mixing_level);
			}
		}

		channel->legacy_resample = 1;
		channel->is_float = is_float;

		/* set the default name */
		mixer_set_name(first_free_channel + i, 0);
	}

	/* increment the counter and return the first one */
	first_free_channel += channels;
	return first_free_channel - channels;
}

int mixer_allocate_channels(const int channels, const int * const default_mixing_levels)
{
	return mixer_allocate_channels_float(channels, default_mixing_levels, 0);
}

/***************************************************************************
	mixer_set_name
***************************************************************************/

void mixer_set_name(const int ch, const char *name)
{
	struct mixer_channel_data * const channel = &mixer_channel[ch];

	/* either copy the name or create a default one */
	if (name != NULL)
		strcpy(channel->name, name);
	else
		sprintf(channel->name, "<channel #%d>", ch);

	/* append left/right onto the channel as appropriate */
	if (channel->pan == MIXER_PAN_LEFT)
		strcat(channel->name, " (Lt)");
	else if (channel->pan == MIXER_PAN_RIGHT)
		strcat(channel->name, " (Rt)");
}


/***************************************************************************
	mixer_get_name
***************************************************************************/

const char *mixer_get_name(const int ch)
{
	struct mixer_channel_data *channel = &mixer_channel[ch];

	/* return a pointer to the name or a NULL for an unused channel */
	if (channel->name[0] != 0)
		return channel->name;
	else
		return NULL;
}


/***************************************************************************
	mixer_set_volume
***************************************************************************/

void mixer_set_volume(const int ch, const int volume)
{
	struct mixer_channel_data * const channel = &mixer_channel[ch];

	if (channel->left_volume == volume && channel->right_volume == volume)
		return;

	mixer_update_channel(channel, sound_scalebufferpos(samples_this_frame));
	channel->left_volume  = volume;
	channel->right_volume = volume;
}


/***************************************************************************
	mixer_set_scale
***************************************************************************/

void mixer_set_scale(const int ch, const float scale)
{
	struct mixer_channel_data * const channel = &mixer_channel[ch];

	if (channel->scale == scale)
		return;

	mixer_update_channel(channel, sound_scalebufferpos(samples_this_frame));
	channel->scale = scale;
}


/***************************************************************************
	mixer_set_mixing_level
***************************************************************************/

void mixer_set_mixing_level(const int ch, const int level)
{
	struct mixer_channel_data * const channel = &mixer_channel[ch];

	if (channel->mixing_level == level)
		return;

	mixer_update_channel(channel, sound_scalebufferpos(samples_this_frame));
	channel->mixing_level = level;
}


/***************************************************************************
	mixer_set_stereo_volume
***************************************************************************/
void mixer_set_stereo_volume(const int ch, const int l_vol, const int r_vol )
{
	struct mixer_channel_data * const channel = &mixer_channel[ch];

	if (channel->left_volume == l_vol && channel->right_volume == r_vol)
		return;

	mixer_update_channel(channel, sound_scalebufferpos(samples_this_frame));
	channel->left_volume  = l_vol;
	channel->right_volume = r_vol;
}

/***************************************************************************
	mixer_get_mixing_level
***************************************************************************/

int mixer_get_mixing_level(const int ch)
{
	struct mixer_channel_data * const channel = &mixer_channel[ch];
	return channel->mixing_level;
}


/***************************************************************************
	mixer_get_default_mixing_level
***************************************************************************/

int mixer_get_default_mixing_level(const int ch)
{
	struct mixer_channel_data * const channel = &mixer_channel[ch];
	return channel->default_mixing_level;
}


/***************************************************************************
	mixer_load_config
***************************************************************************/

void mixer_load_config(const struct mixer_config *config)
{
	int i;
	for (i = 0; i < MIXER_MAX_CHANNELS; i++)
	{
		config_default_mixing_level[i] = config->default_levels[i];
		config_mixing_level[i] = config->mixing_levels[i];
	}
	is_config_invalid = 0;
}


/***************************************************************************
	mixer_save_config
***************************************************************************/

void mixer_save_config(struct mixer_config *config)
{
	int i;
	for (i = 0; i < MIXER_MAX_CHANNELS; i++)
	{
		config->default_levels[i] = mixer_channel[i].default_mixing_level;
		config->mixing_levels[i] = mixer_channel[i].mixing_level;
	}
}


/***************************************************************************
	mixer_read_config
***************************************************************************/

void mixer_read_config(mame_file *f)
{
	struct mixer_config config;

	if (mame_fread(f, config.default_levels, MIXER_MAX_CHANNELS) < MIXER_MAX_CHANNELS ||
	    mame_fread(f, config.mixing_levels, MIXER_MAX_CHANNELS) < MIXER_MAX_CHANNELS)
	{
		memset(config.default_levels, 0xff, sizeof(config.default_levels));
		memset(config.mixing_levels, 0xff, sizeof(config.mixing_levels));
	}

	mixer_load_config(&config);
}


/***************************************************************************
	mixer_write_config
***************************************************************************/

void mixer_write_config(mame_file *f)
{
	struct mixer_config config;

	mixer_save_config(&config);
	mame_fwrite(f, config.default_levels, MIXER_MAX_CHANNELS);
	mame_fwrite(f, config.mixing_levels, MIXER_MAX_CHANNELS);
}


/***************************************************************************
	mixer_play_streamed_sample_16
***************************************************************************/

void mixer_play_streamed_sample_16(const int ch, const INT16 *data, int len, const double freq)
{
	struct mixer_channel_data * const channel = &mixer_channel[ch];
	float mixing_volume[2];

	mixerlogerror(("Mixer:mixer_play_streamed_sample_16(%s,%d,%.2f)\n",channel->name,len,freq));

	/* skip if sound is off */
	if (Machine->sample_rate == 0)
		return;
	channel->is_stream = 1;

	profiler_mark(PROFILER_MIXER);

	/* compute the overall mixing volume */
	if (mixer_sound_enabled) {
		mixing_volume[0] = (float)(((channel->left_volume  * channel->mixing_level) << channel->gain) / (double)(100*100) * channel->scale);
		mixing_volume[1] = (float)(((channel->right_volume * channel->mixing_level) << channel->gain) / (double)(100*100) * channel->scale);
	} else {
		mixing_volume[0] = 0.f;
		mixing_volume[1] = 0.f;
	}

	mixer_channel_resample_set(channel,freq,0);

	mixer_channel_resample_16_pan(channel,mixing_volume,ACCUMULATOR_MASK,&data,len);

	profiler_mark(PROFILER_END);
}


/***************************************************************************
	mixer_samples_this_frame
***************************************************************************/

int mixer_samples_this_frame()
{
	return samples_this_frame;
}



/***************************************************************************
	mixer_set_float_output / mixer_float_buffer
***************************************************************************/

/* Keep each frame also as float, unclipped and undithered (1.0 = full scale, interleaved if stereo), next to the
   INT16 buffer passed to osd_update_audio_stream.  Call it from osd_start_audio_stream (e.g. libpinmame) */
void mixer_set_float_output(int enable)
{
	mixer_float_output = enable;
}

/* that float frame, valid during the osd_update_audio_stream call */
const float *mixer_float_buffer(void)
{
	return mix_buffer_f;
}


/***************************************************************************
	mixer_need_samples_this_frame
***************************************************************************/
#define EXTRA_SAMPLES 1    // safety margin for sampling rate conversion
int mixer_need_samples_this_frame(const int channel,const double freq)
{
	if (mixer_channel[channel].samples_available > samples_this_frame) // check if still enough samples around
		return 0;

	return (int)((samples_this_frame - mixer_channel[channel].samples_available)
			* freq / Machine->sample_rate + EXTRA_SAMPLES);
}


/***************************************************************************
	mixer_play_sample
***************************************************************************/

void mixer_play_sample(const int ch, const INT8 * const data, const int len, const double freq, const UINT8 loop)
{
	struct mixer_channel_data * const channel = &mixer_channel[ch];

	mixerlogerror(("Mixer:mixer_play_sample_8(%s,%d,%.2f,%s)\n",channel->name,len,freq,loop ? "loop" : "single"));

	/* skip if sound is off, or if this channel is a stream */
	if (Machine->sample_rate == 0 || channel->is_stream)
		return;

	/* update the state of this channel */
	mixer_update_channel(channel, sound_scalebufferpos(samples_this_frame));

	mixer_channel_resample_set(channel,freq,1);

	/* now determine where to mix it */
	channel->data_start = data;
	channel->data_current = data;
	channel->data_end = (const UINT8 *)data + len;
	channel->is_playing = 1;
	channel->is_looping = loop;
	channel->is_16bit = 0;
}


/***************************************************************************
	mixer_play_sample_16
***************************************************************************/

void mixer_play_sample_16(const int ch, const INT16 * const data, const int len, const double freq, const UINT8 loop)
{
	struct mixer_channel_data * const channel = &mixer_channel[ch];

	mixerlogerror(("Mixer:mixer_play_sample_16(%s,%d,%.2f,%s)\n",channel->name,len/2,freq,loop ? "loop" : "single"));

	/* skip if sound is off, or if this channel is a stream */
	if (Machine->sample_rate == 0 || channel->is_stream)
		return;

	/* update the state of this channel */
	mixer_update_channel(channel, sound_scalebufferpos(samples_this_frame));

	mixer_channel_resample_set(channel,freq,1);

	/* now determine where to mix it */
	channel->data_start = data;
	channel->data_current = data;
	channel->data_end = (const UINT8 *)data + len;
	channel->is_playing = 1;
	channel->is_looping = loop;
	channel->is_16bit = 1;
}


/***************************************************************************
	mixer_stop_sample
***************************************************************************/

void mixer_stop_sample(const int ch)
{
	struct mixer_channel_data * const channel = &mixer_channel[ch];

	mixerlogerror(("Mixer:mixer_stop_sample(%s)\n",channel->name));

	mixer_update_channel(channel, sound_scalebufferpos(samples_this_frame));

	if (channel->is_playing) {
		channel->is_playing = 0;
		mixer_flush(channel);
	}
}

/***************************************************************************
	mixer_is_sample_playing
***************************************************************************/

int mixer_is_sample_playing(const int ch)
{
	struct mixer_channel_data * const channel = &mixer_channel[ch];

	mixer_update_channel(channel, sound_scalebufferpos(samples_this_frame));
	return channel->is_playing;
}


/***************************************************************************
	mixer_set_sample_frequency
***************************************************************************/

void mixer_set_sample_frequency(const int ch, const double freq)
{
	struct mixer_channel_data * const channel = &mixer_channel[ch];

	assert( !channel->is_stream );

	if (channel->is_playing) {
		mixerlogerror(("Mixer:mixer_set_sample_frequency(%s,%.2f)\n",channel->name,freq));

		if (channel->from_frequency == freq)
			return;

		mixer_update_channel(channel, sound_scalebufferpos(samples_this_frame));

		mixer_channel_resample_set(channel,freq,0);
	}
}

/***************************************************************************
	mixer_sound_enable_global_w
***************************************************************************/

void mixer_sound_enable_global_w(const UINT8 enable)
{
	int i;
	struct mixer_channel_data *channel;

	if (mixer_sound_enabled == enable)
		return;

	/* update all channels (for streams this is a no-op) */
	for (i = 0, channel = mixer_channel; i < first_free_channel; i++, channel++)
		mixer_update_channel(channel, sound_scalebufferpos(samples_this_frame));

	mixer_sound_enabled = enable;
}

void mixer_set_reverb_filter(const int ch, const float delay, const float force)
{
	struct mixer_channel_data * const channel = &mixer_channel[ch];

	channel->reverbPos[0] = channel->reverbPos[1] = 0;
	channel->reverbDelay[0] = channel->reverbDelay[1] = delay;
	channel->reverbForce[0] = channel->reverbForce[1] = force;
	memset(channel->reverbBuffer, 0, sizeof(channel->reverbBuffer[0][0])*2*REVERB_LENGTH);
}

/* nonzero when a streamed channel's samples go through the exact rate paths (raw copy or libsamplerate) on at
   least one side, zero when they all take the stepping path (silent so far, zero volume or legacy resampling),
   which takes a slightly different number of samples per frame than libsamplerate */
int mixer_channel_is_resampled(const int ch)
{
	const struct mixer_channel_data * const channel = &mixer_channel[ch];
	int side;

	if (!mixer_sound_enabled || channel->legacy_resample)
		return 0;
	if (channel->from_frequency == channel->to_frequency)
		return 1;

	for (side = 0; side < 2; side++)
	{
		if (side == 0 ? (is_stereo && channel->pan == MIXER_PAN_RIGHT) : (!is_stereo || channel->pan == MIXER_PAN_LEFT))
			continue; /* side not used by this channel */
		if (!channel->lr_silence[side] && (side == 0 ? channel->left_volume : channel->right_volume) * channel->mixing_level != 0)
			return 1;
	}
	return 0;
}

void mixer_set_channel_legacy_resample(const int ch, const UINT8 enable)
{
	struct mixer_channel_data * const channel = &mixer_channel[ch];

	channel->legacy_resample = enable;
}
