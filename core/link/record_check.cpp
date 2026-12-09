// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "record_check.h"

#include <cmath>

#if defined(_M_X64) || defined(__x86_64__)
#include <emmintrin.h>
#define MIXDOME_CHECK_SSE2 1
#endif

namespace MixDome {

namespace {

// false for a value that is not a number, as every comparison with one is
bool within (double v, double most) noexcept
{
    return std::fabs (v) <= most;
}

bool rateOk (double r) noexcept
{
    return r >= kRecordRateLeast && r <= kRecordRateMost;
}

bool timeOk (int64_t position, int64_t running) noexcept
{
    return position >= -kRecordPositionMost && position <= kRecordPositionMost && running >= 0 && running <= kRecordPositionMost;
}

} // namespace

bool numbersWithin (const float* v, size_t n, float most) noexcept
{
    size_t i = 0;
    bool ok = true;
#if MIXDOME_CHECK_SSE2
    // |v| <= most four at a time; the comparison is false for a value that is not a number
    const __m128 abs = _mm_castsi128_ps (_mm_set1_epi32 (0x7fffffff)), top = _mm_set1_ps (most);
    __m128 a = _mm_castsi128_ps (_mm_set1_epi32 (-1)), b = a;
    for (; i + 8 <= n; i += 8)
    {
        a = _mm_and_ps (a, _mm_cmple_ps (_mm_and_ps (_mm_loadu_ps (v + i), abs), top));
        b = _mm_and_ps (b, _mm_cmple_ps (_mm_and_ps (_mm_loadu_ps (v + i + 4), abs), top));
    }
    ok = _mm_movemask_ps (_mm_and_ps (a, b)) == 0xf;
#endif
    for (; i < n; ++i)
        ok = ok && std::fabs (v[i]) <= most;
    return ok;
}

bool usable (const HopRecord& hop) noexcept
{
    return rateOk (hop.sampleRate) && timeOk (hop.position, hop.running) && hop.frames >= 1 && hop.frames <= kRecordHopMost &&
           hop.sumLL >= 0.0 && hop.sumLL <= kRecordSumMost && hop.sumRR >= 0.0 && hop.sumRR <= kRecordSumMost &&
           within (hop.sumLR, kRecordSumMost) && hop.peakL >= 0.0f && hop.peakL <= kRecordBinMost && hop.peakR >= 0.0f &&
           hop.peakR <= kRecordBinMost;
}

bool usable (const FrameRecord& frame) noexcept
{
    const uint32_t n = frame.size, half = (frame.flags & kFlagOtherHalf) ? 1u : 0u;
    if (!rateOk (frame.sampleRate) || !timeOk (frame.position, frame.running))
        return false;
    // the shape: a power of two the measuring makes, every second bin, the bins sent within the
    // record and below the frame's middle, the even half's first bin at 1 or more
    if (n < kRecordSizeLeast || n > kRecordSizeMost || (n & (n - 1)) != 0 || frame.binStep != 2)
        return false;
    if (frame.binCount < 1 || frame.binCount > static_cast<uint32_t> (kMaxSentBins) || frame.firstBin < 1 + half)
        return false;
    if (static_cast<uint64_t> (frame.firstBin) + 2 * static_cast<uint64_t> (frame.binCount - 1) > n / 2)
        return false;
    for (const BandStats& b : frame.bands)
        if (!within (b.pL, kRecordSumMost) || !within (b.pR, kRecordSumMost) || !within (b.c, kRecordSumMost) ||
            !within (b.mL, kRecordSumMost) || !within (b.mR, kRecordSumMost) || !within (b.mC, kRecordSumMost) ||
            !within (b.kL, kRecordSumMost) || !within (b.kR, kRecordSumMost) || !within (b.kC, kRecordSumMost))
            return false;
    return numbersWithin (&frame.bins[0][0], static_cast<size_t> (frame.binCount) * 4, kRecordBinMost);
}

} // namespace MixDome
