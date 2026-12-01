// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// gram.h's AVX2 way, in a file of its own: only this file is built for AVX2 (core/CMakeLists.txt),
// and it runs only where Gram::haveAvx2 () says the processor and the system have it.

#include "gram.h"

#if defined(_M_X64) || defined(__x86_64__)

#include <immintrin.h>

namespace MixDome {
namespace Gram {

namespace {

// the four sums of a, b, c and d, each over its eight lanes
inline __m128 sum8x4 (__m256 a, __m256 b, __m256 c, __m256 d) noexcept
{
    const __m256 ab = _mm256_hadd_ps (a, b);  // a01 a23 b01 b23 | a45 a67 b45 b67
    const __m256 cd = _mm256_hadd_ps (c, d);
    const __m256 abcd = _mm256_hadd_ps (ab, cd); // a0-3 b0-3 c0-3 d0-3 | a4-7 b4-7 c4-7 d4-7
    return _mm_add_ps (_mm256_castps256_ps128 (abcd), _mm256_extractf128_ps (abcd, 1));
}

} // namespace

// two rows against four at a time, eight products at once, multiplied and added in one step
void dotsAvx2 (const float* y, int rows, int stride, float* out) noexcept
{
    for (int i = 0; i < rows; i += 2)
    {
        const float* a0 = y + static_cast<size_t> (i) * stride;
        const float* a1 = a0 + stride;
        for (int j = (i / 4) * 4; j < rows; j += 4)
        {
            const float* b0 = y + static_cast<size_t> (j) * stride;
            const float* b1 = b0 + stride;
            const float* b2 = b1 + stride;
            const float* b3 = b2 + stride;
            __m256 c00 = _mm256_setzero_ps (), c01 = c00, c02 = c00, c03 = c00, c10 = c00, c11 = c00, c12 = c00, c13 = c00;
            for (int k = 0; k < stride; k += 8)
            {
                const __m256 x0 = _mm256_loadu_ps (a0 + k), x1 = _mm256_loadu_ps (a1 + k);
                const __m256 y0 = _mm256_loadu_ps (b0 + k), y1 = _mm256_loadu_ps (b1 + k);
                const __m256 y2 = _mm256_loadu_ps (b2 + k), y3 = _mm256_loadu_ps (b3 + k);
                c00 = _mm256_fmadd_ps (x0, y0, c00);
                c01 = _mm256_fmadd_ps (x0, y1, c01);
                c02 = _mm256_fmadd_ps (x0, y2, c02);
                c03 = _mm256_fmadd_ps (x0, y3, c03);
                c10 = _mm256_fmadd_ps (x1, y0, c10);
                c11 = _mm256_fmadd_ps (x1, y1, c11);
                c12 = _mm256_fmadd_ps (x1, y2, c12);
                c13 = _mm256_fmadd_ps (x1, y3, c13);
            }
            float* o0 = out + static_cast<size_t> (i) * rows + j;
            _mm_storeu_ps (o0, sum8x4 (c00, c01, c02, c03));
            _mm_storeu_ps (o0 + rows, sum8x4 (c10, c11, c12, c13));
        }
    }
    _mm256_zeroupper ();
}

} // namespace Gram
} // namespace MixDome

#endif
