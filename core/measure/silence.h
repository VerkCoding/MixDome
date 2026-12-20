// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// Whether a block of sound is silence: every sample under 2^-24 (-144 dBFS, the step of 24 bit
// audio). Sound that is there is told by its first few samples, so that asking costs next to
// nothing but where it saves the rest of the work. NaN and infinity are not silence.

#pragma once

#include <cmath>
#include <cstdint>

#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#define MIXDOME_SILENCE_SSE2 1
#endif

namespace MixDome {

inline constexpr double kAsleepPeak = 1.0 / 16777216.0;

template <typename Sample>
bool isSilentPlain (const Sample* x, int32_t n) noexcept
{
    for (int32_t i = 0; i < n; ++i)
        if (!(std::fabs (static_cast<double> (x[i])) < kAsleepPeak))
            return false;
    return true;
}

inline bool isSilent (const double* x, int32_t n) noexcept
{
    return isSilentPlain (x, n);
}

inline bool isSilent (const float* x, int32_t n) noexcept
{
    int32_t i = 0;
#if MIXDOME_SILENCE_SSE2
    // without their signs, floats are in the order of their bits; NaN and infinity come last
    const __m128i sign = _mm_set1_epi32 (0x7fffffff), most = _mm_set1_epi32 (0x33800000 - 1);
    for (; i + 16 <= n; i += 16)
    {
        const auto over = [&] (int32_t at) { return _mm_cmpgt_epi32 (_mm_and_si128 (_mm_castps_si128 (_mm_loadu_ps (x + i + at)), sign), most); };
        if (_mm_movemask_epi8 (_mm_or_si128 (_mm_or_si128 (over (0), over (4)), _mm_or_si128 (over (8), over (12)))))
            return false;
    }
#endif
    return isSilentPlain (x + i, n - i);
}

} // namespace MixDome
