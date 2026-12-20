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

void dotsPlain (const float* y, int rows, int stride, int len, float* out) noexcept
{
    for (int i = 0; i < rows; ++i)
        for (int j = i; j < rows; ++j)
        {
            const float* a = y + static_cast<size_t> (i) * stride;
            const float* b = y + static_cast<size_t> (j) * stride;
            float s = 0.0f;
            for (int k = 0; k < len; ++k)
                s += a[k] * b[k];
            out[static_cast<size_t> (i) * rows + j] = s;
        }
}

void hermPlain (const float* y, int rows, int stride, int len, float* re, float* im) noexcept
{
    for (int i = 0; i < rows; ++i)
        for (int j = i; j < rows; ++j)
        {
            const float* a = y + static_cast<size_t> (i) * stride;
            const float* b = y + static_cast<size_t> (j) * stride;
            float r = 0.0f, m = 0.0f;
            for (int k = 0; k < len; k += 2)
            {
                // b turned: (Re, Im) to (Im, -Re)
                r += a[k] * b[k];
                m += a[k] * b[k + 1];
                r += a[k + 1] * b[k + 1];
                m += a[k + 1] * -b[k];
            }
            re[static_cast<size_t> (i) * rows + j] = r;
            im[static_cast<size_t> (i) * rows + j] = m;
        }
}

void cdotPlain (const double* ar, const double* ai, const double* br, const double* bi, int n, double* re, double* im) noexcept
{
    double r0 = 0.0, r1 = 0.0, m0 = 0.0, m1 = 0.0;
    int k = 0;
    for (; k + 2 <= n; k += 2)
    {
        r0 += ar[k] * br[k] + ai[k] * bi[k];
        m0 += ai[k] * br[k] - ar[k] * bi[k];
        r1 += ar[k + 1] * br[k + 1] + ai[k + 1] * bi[k + 1];
        m1 += ai[k + 1] * br[k + 1] - ar[k + 1] * bi[k + 1];
    }
    for (; k < n; ++k)
    {
        r0 += ar[k] * br[k] + ai[k] * bi[k];
        m0 += ai[k] * br[k] - ar[k] * bi[k];
    }
    *re = r0 + r1;
    *im = m0 + m1;
}

double ddotPlain (const double* a, const double* b, int n) noexcept
{
    double s0 = 0.0, s1 = 0.0, s2 = 0.0, s3 = 0.0;
    int k = 0;
    for (; k + 4 <= n; k += 4)
    {
        s0 += a[k] * b[k];
        s1 += a[k + 1] * b[k + 1];
        s2 += a[k + 2] * b[k + 2];
        s3 += a[k + 3] * b[k + 3];
    }
    for (; k < n; ++k)
        s0 += a[k] * b[k];
    return (s0 + s1) + (s2 + s3);
}

void foldPlain (float* re, float* im, int count, const float* dre, const float* dim, const int* idx, const int* neg, float ln, double s) noexcept
{
    for (int k = 0; k < count; ++k)
    {
        const double x = dre[idx[k]];
        const double y = neg[k] ? -static_cast<double> (dim[idx[k]]) : static_cast<double> (dim[idx[k]]);
        re[k] = ln * re[k] + static_cast<float> (s * x);
        im[k] = ln * im[k] + static_cast<float> (s * y);
    }
}

void lessPlain (float* a, float* b, const float* x, int len, const float* p, const float* q) noexcept
{
    for (int k = 0; k + 1 < len; k += 2)
    {
        const float xr = x[k], xi = x[k + 1];
        a[k] -= p[0] * xr - p[1] * xi;
        a[k + 1] -= p[0] * xi + p[1] * xr;
        b[k] -= q[0] * xr - q[1] * xi;
        b[k + 1] -= q[0] * xi + q[1] * xr;
    }
}

void leftPlain (const float* a, const float* b, int len, double* out) noexcept
{
    double aa = 0.0, bb = 0.0, ab = 0.0;
    for (int k = 0; k < len; ++k)
    {
        aa += static_cast<double> (a[k]) * a[k];
        bb += static_cast<double> (b[k]) * b[k];
        ab += static_cast<double> (a[k]) * b[k];
    }
    out[0] = aa;
    out[1] = bb;
    out[2] = ab;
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
void dotsSse2 (const float* y, int rows, int stride, int len, float* out) noexcept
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
            for (int k = 0; k < len; k += 4)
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

// two rows against two at a time: four real products and four turned ones, each kept in a register
void hermSse2 (const float* y, int rows, int stride, int len, float* re, float* im) noexcept
{
    const __m128 odd = _mm_castsi128_ps (_mm_setr_epi32 (0, static_cast<int> (0x80000000u), 0, static_cast<int> (0x80000000u)));
    for (int i = 0; i < rows; i += 2)
    {
        const float* a0 = y + static_cast<size_t> (i) * stride;
        const float* a1 = a0 + stride;
        for (int j = i; j < rows; j += 2)
        {
            const float* b0 = y + static_cast<size_t> (j) * stride;
            const float* b1 = b0 + stride;
            __m128 r00 = _mm_setzero_ps (), r01 = r00, r10 = r00, r11 = r00, m00 = r00, m01 = r00, m10 = r00, m11 = r00;
            for (int k = 0; k < len; k += 4)
            {
                const __m128 x0 = _mm_loadu_ps (a0 + k), x1 = _mm_loadu_ps (a1 + k);
                const __m128 y0 = _mm_loadu_ps (b0 + k), y1 = _mm_loadu_ps (b1 + k);
                // turned: (Re, Im) to (Im, -Re)
                const __m128 w0 = _mm_xor_ps (_mm_shuffle_ps (y0, y0, _MM_SHUFFLE (2, 3, 0, 1)), odd);
                const __m128 w1 = _mm_xor_ps (_mm_shuffle_ps (y1, y1, _MM_SHUFFLE (2, 3, 0, 1)), odd);
                r00 = _mm_add_ps (r00, _mm_mul_ps (x0, y0));
                r01 = _mm_add_ps (r01, _mm_mul_ps (x0, y1));
                r10 = _mm_add_ps (r10, _mm_mul_ps (x1, y0));
                r11 = _mm_add_ps (r11, _mm_mul_ps (x1, y1));
                m00 = _mm_add_ps (m00, _mm_mul_ps (x0, w0));
                m01 = _mm_add_ps (m01, _mm_mul_ps (x0, w1));
                m10 = _mm_add_ps (m10, _mm_mul_ps (x1, w0));
                m11 = _mm_add_ps (m11, _mm_mul_ps (x1, w1));
            }
            float* p0 = re + static_cast<size_t> (i) * rows + j;
            float* p1 = p0 + rows;
            float* q0 = im + static_cast<size_t> (i) * rows + j;
            float* q1 = q0 + rows;
            p0[0] = sum4 (r00);
            p0[1] = sum4 (r01);
            p1[0] = sum4 (r10);
            p1[1] = sum4 (r11);
            q0[0] = sum4 (m00);
            q0[1] = sum4 (m01);
            q1[0] = sum4 (m10);
            q1[1] = sum4 (m11);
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

void dotsSse2 (const float* y, int rows, int stride, int len, float* out) noexcept
{
    dotsPlain (y, rows, stride, len, out);
}

void dotsAvx2 (const float* y, int rows, int stride, int len, float* out) noexcept
{
    dotsPlain (y, rows, stride, len, out);
}

void hermSse2 (const float* y, int rows, int stride, int len, float* re, float* im) noexcept
{
    hermPlain (y, rows, stride, len, re, im);
}

void hermAvx2 (const float* y, int rows, int stride, int len, float* re, float* im) noexcept
{
    hermPlain (y, rows, stride, len, re, im);
}

void cdotAvx2 (const double* ar, const double* ai, const double* br, const double* bi, int n, double* re, double* im) noexcept
{
    cdotPlain (ar, ai, br, bi, n, re, im);
}

double ddotAvx2 (const double* a, const double* b, int n) noexcept
{
    return ddotPlain (a, b, n);
}

void foldAvx2 (float* re, float* im, int count, const float* dre, const float* dim, const int* idx, const int* neg, float ln, double s) noexcept
{
    foldPlain (re, im, count, dre, dim, idx, neg, ln, s);
}

void lessAvx2 (float* a, float* b, const float* x, int len, const float* p, const float* q) noexcept
{
    lessPlain (a, b, x, len, p, q);
}

void leftAvx2 (const float* a, const float* b, int len, double* out) noexcept
{
    leftPlain (a, b, len, out);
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

HermKernel bestHerm () noexcept
{
    if (haveAvx2 ())
        return &hermAvx2;
    if (haveSse2 ())
        return &hermSse2;
    return &hermPlain;
}

const char* name (HermKernel k) noexcept
{
    if (k == &hermAvx2)
        return "AVX2 with FMA";
    if (k == &hermSse2)
        return "SSE2";
    return "plain";
}

CdotKernel bestCdot () noexcept
{
    return haveAvx2 () ? &cdotAvx2 : &cdotPlain;
}

LessKernel bestLess () noexcept
{
    return haveAvx2 () ? &lessAvx2 : &lessPlain;
}

LeftKernel bestLeft () noexcept
{
    return haveAvx2 () ? &leftAvx2 : &leftPlain;
}

DdotKernel bestDdot () noexcept
{
    return haveAvx2 () ? &ddotAvx2 : &ddotPlain;
}

FoldKernel bestFold () noexcept
{
    return haveAvx2 () ? &foldAvx2 : &foldPlain;
}

} // namespace Gram
} // namespace MixDome
