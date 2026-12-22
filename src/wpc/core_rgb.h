// license:BSD-3-Clause

#pragma once

/* Pixel format conversions for colour displays (drivers and libpinmame). SSE2 on x86/x64, NEON through sse2neon on ARM
   (as libpinmame's display code and the sound filter), plain C elsewhere; all give the same result */

#if (defined(_M_IX86_FP) && _M_IX86_FP >= 2) || defined(__SSE2__) || defined(_M_X64) || defined(_M_AMD64) || defined(__ia64__) || defined(__x86_64__)
 #define CORE_RGB_SIMD
 #include <emmintrin.h>
 #define CORE_RGB_SLLI16(v, n) _mm_slli_epi16(v, n)
 #define CORE_RGB_SRLI16(v, n) _mm_srli_epi16(v, n)
 #define CORE_RGB_SLLI32(v, n) _mm_slli_epi32(v, n)
 #define CORE_RGB_SRLI32(v, n) _mm_srli_epi32(v, n)
#elif (defined(_M_ARM) || defined(_M_ARM64) || defined(__arm__) || defined(__arm64__) || defined(__aarch64__)) && (!defined(__ARM_ARCH) || __ARM_ARCH >= 7)
 #define CORE_RGB_SIMD // uses sse2neon then
 #include "../../ext/sse2neon.h"
 /* Shifts by a constant as NEON's own immediate shifts: with MSVC, sse2neon builds its right shifts from C++ lambdas, which C
    files cannot use, and its left shifts shift by a vector */
 #define CORE_RGB_SLLI16(v, n) vreinterpretq_m128i_u16(vshlq_n_u16(vreinterpretq_u16_m128i(v), n))
 #define CORE_RGB_SRLI16(v, n) vreinterpretq_m128i_u16(vshrq_n_u16(vreinterpretq_u16_m128i(v), n))
 #define CORE_RGB_SLLI32(v, n) vreinterpretq_m128i_u32(vshlq_n_u32(vreinterpretq_u32_m128i(v), n))
 #define CORE_RGB_SRLI32(v, n) vreinterpretq_m128i_u32(vshrq_n_u32(vreinterpretq_u32_m128i(v), n))
#endif

/* x / 255 for 0 <= x <= 255 * 255, exactly (checked over the whole range), without a division */
#define CORE_RGB_DIV255(x) (((x) + 1 + ((x) >> 8)) >> 8)

/* Shared steps of core_rgb565_to_xrgb, as macros: MSVC on 32-bit x86 refuses __m128i parameters beyond the third (C2719).
   EXPAND: the 8 pixels at src + i as 16-bit lanes of 8-bit r, g, b; STORE: those lanes as 0x00RRGGBB at dst + i */
#define CORE_RGB565_EXPAND \
    const __m128i p = _mm_loadu_si128((const __m128i *)(src + i)); \
    __m128i r = CORE_RGB_SRLI16(p, 11); \
    __m128i g = _mm_and_si128(CORE_RGB_SRLI16(p, 5), m3f); \
    __m128i b = _mm_and_si128(p, m1f); \
    r = _mm_or_si128(CORE_RGB_SLLI16(r, 3), CORE_RGB_SRLI16(r, 2)); \
    g = _mm_or_si128(CORE_RGB_SLLI16(g, 2), CORE_RGB_SRLI16(g, 4)); \
    b = _mm_or_si128(CORE_RGB_SLLI16(b, 3), CORE_RGB_SRLI16(b, 2));
/* 16-bit lanes of g << 8 | b, interleaved with r: 32-bit lanes of r << 16 | g << 8 | b */
#define CORE_RGB565_STORE { \
    const __m128i gb = _mm_or_si128(CORE_RGB_SLLI16(g, 8), b); \
    _mm_storeu_si128((__m128i *)(dst + i), _mm_unpacklo_epi16(gb, r)); \
    _mm_storeu_si128((__m128i *)(dst + i + 4), _mm_unpackhi_epi16(gb, r)); }
#define CORE_RGB565_SCALAR_EXPAND \
    const UINT32 p = src[i]; \
    UINT32 r = p >> 11, g = (p >> 5) & 0x3f, b = p & 0x1f; \
    r = (r << 3) | (r >> 2); g = (g << 2) | (g >> 4); b = (b << 3) | (b >> 2);

/* n RGB565 pixels to 0x00RRGGBB, each channel's top bits repeated in its low ones (so 0x1f gives 0xff), then scaled by
   level / 255 (a backlight; 255 or more leaves them as they are, with no scaling work at all). src and dst may be unaligned */
INLINE void core_rgb565_to_xrgb(UINT32 *dst, const UINT16 *src, const int n, const unsigned level)
{
  int i = 0;
  if (level >= 255) {
#ifdef CORE_RGB_SIMD
    const __m128i m3f = _mm_set1_epi16(0x3f), m1f = _mm_set1_epi16(0x1f);
    for (; i + 8 <= n; i += 8) {
      CORE_RGB565_EXPAND
      CORE_RGB565_STORE
    }
#endif
    for (; i < n; i++) {
      CORE_RGB565_SCALAR_EXPAND
      dst[i] = (r << 16) | (g << 8) | b;
    }
  }
  else {
#ifdef CORE_RGB_SIMD
    const __m128i m3f = _mm_set1_epi16(0x3f), m1f = _mm_set1_epi16(0x1f), lvl = _mm_set1_epi16((short)level), one = _mm_set1_epi16(1);
    for (; i + 8 <= n; i += 8) {
      CORE_RGB565_EXPAND
      /* each lane at most 255 * 255, which fits 16 bits, as does the sum in CORE_RGB_DIV255 */
      r = _mm_mullo_epi16(r, lvl); g = _mm_mullo_epi16(g, lvl); b = _mm_mullo_epi16(b, lvl);
      r = CORE_RGB_SRLI16(_mm_add_epi16(_mm_add_epi16(r, one), CORE_RGB_SRLI16(r, 8)), 8);
      g = CORE_RGB_SRLI16(_mm_add_epi16(_mm_add_epi16(g, one), CORE_RGB_SRLI16(g, 8)), 8);
      b = CORE_RGB_SRLI16(_mm_add_epi16(_mm_add_epi16(b, one), CORE_RGB_SRLI16(b, 8)), 8);
      CORE_RGB565_STORE
    }
#endif
    for (; i < n; i++) {
      CORE_RGB565_SCALAR_EXPAND
      dst[i] = (CORE_RGB_DIV255(r * level) << 16) | (CORE_RGB_DIV255(g * level) << 8) | CORE_RGB_DIV255(b * level);
    }
  }
}

/* n pixels of r,g,b,a bytes (an OpenGL readback, say) to 0x00RRGGBB: red and blue swap places, alpha is dropped. src and dst may be unaligned */
INLINE void core_rgba_to_xrgb(UINT32 *dst, const UINT8 *src, const int n)
{
  int i = 0;
#ifdef CORE_RGB_SIMD
  /* read as little endian words, a pixel is 0xAABBGGRR */
  const __m128i mff = _mm_set1_epi32(0xff), mff00 = _mm_set1_epi32(0xff00);
  for (; i + 4 <= n; i += 4) {
    const __m128i p = _mm_loadu_si128((const __m128i *)(src + i * 4));
    _mm_storeu_si128((__m128i *)(dst + i), _mm_or_si128(_mm_and_si128(p, mff00),
      _mm_or_si128(CORE_RGB_SLLI32(_mm_and_si128(p, mff), 16), _mm_and_si128(CORE_RGB_SRLI32(p, 16), mff))));
  }
#endif
  for (; i < n; i++)
    dst[i] = ((UINT32)src[i * 4] << 16) | ((UINT32)src[i * 4 + 1] << 8) | src[i * 4 + 2];
}

#undef CORE_RGB565_EXPAND
#undef CORE_RGB565_STORE
#undef CORE_RGB565_SCALAR_EXPAND
