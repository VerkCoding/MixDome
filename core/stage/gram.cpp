// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "gram.h"

#if defined(_M_X64) || defined(__x86_64__)
#define MIXDOME_GRAM_X86 1
#include <emmintrin.h>
#if defined(_MSC_VER)
#include <immintrin.h>
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#else
#define MIXDOME_GRAM_X86 0
#endif

namespace MixDome {
namespace Gram {

void dotsPlain (const float* y, int rows, int stride, float* out) noexcept
{
    for (int i = 0; i < rows; ++i)
        for (int j = i; j < rows; ++j)
        {
            const float* a = y + static_cast<size_t> (i) * stride;
            const float* b = y + static_cast<size_t> (j) * stride;
            float s = 0.0f;
            for (int k = 0; k < stride; ++k)
                s += a[k] * b[k];
            out[static_cast<size_t> (i) * rows + j] = s;
        }
}

#if MIXDOME_GRAM_X86

namespace {

inline float sum4 (__m128 v) noexcept
{
    const __m128 h = _mm_add_ps (v, _mm_movehl_ps (v, v));
    return _mm_cvtss_f32 (_mm_add_ss (h, _mm_shuffle_ps (h, h, 1)));
}

} // namespace

// two rows against four at a time, the four products of each kept in a register of four
void dotsSse2 (const float* y, int rows, int stride, float* out) noexcept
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
            __m128 c00 = _mm_setzero_ps (), c01 = c00, c02 = c00, c03 = c00, c10 = c00, c11 = c00, c12 = c00, c13 = c00;
            for (int k = 0; k < stride; k += 4)
            {
                const __m128 x0 = _mm_loadu_ps (a0 + k), x1 = _mm_loadu_ps (a1 + k);
                const __m128 y0 = _mm_loadu_ps (b0 + k), y1 = _mm_loadu_ps (b1 + k), y2 = _mm_loadu_ps (b2 + k), y3 = _mm_loadu_ps (b3 + k);
                c00 = _mm_add_ps (c00, _mm_mul_ps (x0, y0));
                c01 = _mm_add_ps (c01, _mm_mul_ps (x0, y1));
                c02 = _mm_add_ps (c02, _mm_mul_ps (x0, y2));
                c03 = _mm_add_ps (c03, _mm_mul_ps (x0, y3));
                c10 = _mm_add_ps (c10, _mm_mul_ps (x1, y0));
                c11 = _mm_add_ps (c11, _mm_mul_ps (x1, y1));
                c12 = _mm_add_ps (c12, _mm_mul_ps (x1, y2));
                c13 = _mm_add_ps (c13, _mm_mul_ps (x1, y3));
            }
            float* o0 = out + static_cast<size_t> (i) * rows + j;
            float* o1 = o0 + rows;
            o0[0] = sum4 (c00);
            o0[1] = sum4 (c01);
            o0[2] = sum4 (c02);
            o0[3] = sum4 (c03);
            o1[0] = sum4 (c10);
            o1[1] = sum4 (c11);
            o1[2] = sum4 (c12);
            o1[3] = sum4 (c13);
        }
    }
}

bool haveSse2 () noexcept
{
    return true; // part of x86-64
}

bool haveAvx2 () noexcept
{
#if defined(_MSC_VER)
    int r[4];
    __cpuid (r, 0);
    if (r[0] < 7)
        return false;
    __cpuid (r, 1);
    const bool fma = (r[2] >> 12) & 1, osxsave = (r[2] >> 27) & 1, avx = (r[2] >> 28) & 1;
    if (!(fma && osxsave && avx))
        return false;
    if ((_xgetbv (0) & 6) != 6) // the system saves the XMM and YMM state
        return false;
    __cpuidex (r, 7, 0);
    return (r[1] >> 5) & 1;
#else
    unsigned a, b, c, d;
    if (__get_cpuid_max (0, nullptr) < 7)
        return false;
    __cpuid (1, a, b, c, d);
    const bool fma = (c >> 12) & 1, osxsave = (c >> 27) & 1, avx = (c >> 28) & 1;
    if (!(fma && osxsave && avx))
        return false;
    unsigned lo, hi;
    __asm__ ("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
    if ((lo & 6) != 6)
        return false;
    __cpuid_count (7, 0, a, b, c, d);
    return (b >> 5) & 1;
#endif
}

#else

void dotsSse2 (const float* y, int rows, int stride, float* out) noexcept
{
    dotsPlain (y, rows, stride, out);
}

void dotsAvx2 (const float* y, int rows, int stride, float* out) noexcept
{
    dotsPlain (y, rows, stride, out);
}

bool haveSse2 () noexcept
{
    return false;
}

bool haveAvx2 () noexcept
{
    return false;
}

#endif

Kernel best () noexcept
{
    if (haveAvx2 ())
        return &dotsAvx2;
    if (haveSse2 ())
        return &dotsSse2;
    return &dotsPlain;
}

const char* name (Kernel k) noexcept
{
    if (k == &dotsAvx2)
        return "AVX2 with FMA";
    if (k == &dotsSse2)
        return "SSE2";
    return "plain";
}

} // namespace Gram
} // namespace MixDome
