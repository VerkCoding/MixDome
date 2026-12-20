// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// gram.h's AVX2 ways, in a file of its own: only this file is built for AVX2 (core/CMakeLists.txt),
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
void dotsAvx2 (const float* y, int rows, int stride, int len, float* out) noexcept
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
            for (int k = 0; k < len; k += 8)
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

// two rows against two at a time: four real products and four turned ones (turned as they are
// read), eight at once each
void hermAvx2 (const float* y, int rows, int stride, int len, float* re, float* im) noexcept
{
    const __m256 odd = _mm256_castsi256_ps (_mm256_setr_epi32 (0, static_cast<int> (0x80000000u), 0, static_cast<int> (0x80000000u), 0,
                                                               static_cast<int> (0x80000000u), 0, static_cast<int> (0x80000000u)));
    for (int i = 0; i < rows; i += 2)
    {
        const float* a0 = y + static_cast<size_t> (i) * stride;
        const float* a1 = a0 + stride;
        for (int j = i; j < rows; j += 2)
        {
            const float* b0 = y + static_cast<size_t> (j) * stride;
            const float* b1 = b0 + stride;
            __m256 r00 = _mm256_setzero_ps (), r01 = r00, r10 = r00, r11 = r00, m00 = r00, m01 = r00, m10 = r00, m11 = r00;
            for (int k = 0; k < len; k += 8)
            {
                const __m256 x0 = _mm256_loadu_ps (a0 + k), x1 = _mm256_loadu_ps (a1 + k);
                const __m256 y0 = _mm256_loadu_ps (b0 + k), y1 = _mm256_loadu_ps (b1 + k);
                // turned: (Re, Im) to (Im, -Re)
                const __m256 w0 = _mm256_xor_ps (_mm256_permute_ps (y0, _MM_SHUFFLE (2, 3, 0, 1)), odd);
                const __m256 w1 = _mm256_xor_ps (_mm256_permute_ps (y1, _MM_SHUFFLE (2, 3, 0, 1)), odd);
                r00 = _mm256_fmadd_ps (x0, y0, r00);
                r01 = _mm256_fmadd_ps (x0, y1, r01);
                r10 = _mm256_fmadd_ps (x1, y0, r10);
                r11 = _mm256_fmadd_ps (x1, y1, r11);
                m00 = _mm256_fmadd_ps (x0, w0, m00);
                m01 = _mm256_fmadd_ps (x0, w1, m01);
                m10 = _mm256_fmadd_ps (x1, w0, m10);
                m11 = _mm256_fmadd_ps (x1, w1, m11);
            }
            const __m128 r = sum8x4 (r00, r01, r10, r11), m = sum8x4 (m00, m01, m10, m11);
            float* p0 = re + static_cast<size_t> (i) * rows + j;
            float* q0 = im + static_cast<size_t> (i) * rows + j;
            _mm_storel_pi (reinterpret_cast<__m64*> (p0), r);
            _mm_storeh_pi (reinterpret_cast<__m64*> (p0 + rows), r);
            _mm_storel_pi (reinterpret_cast<__m64*> (q0), m);
            _mm_storeh_pi (reinterpret_cast<__m64*> (q0 + rows), m);
        }
    }
    _mm256_zeroupper ();
}

void cdotAvx2 (const double* ar, const double* ai, const double* br, const double* bi, int n, double* re, double* im) noexcept
{
    __m256d rr0 = _mm256_setzero_pd (), ii0 = rr0, ir0 = rr0, ri0 = rr0, rr1 = rr0, ii1 = rr0, ir1 = rr0, ri1 = rr0;
    int k = 0;
    for (; k + 8 <= n; k += 8)
    {
        const __m256d xr0 = _mm256_loadu_pd (ar + k), xi0 = _mm256_loadu_pd (ai + k);
        const __m256d yr0 = _mm256_loadu_pd (br + k), yi0 = _mm256_loadu_pd (bi + k);
        const __m256d xr1 = _mm256_loadu_pd (ar + k + 4), xi1 = _mm256_loadu_pd (ai + k + 4);
        const __m256d yr1 = _mm256_loadu_pd (br + k + 4), yi1 = _mm256_loadu_pd (bi + k + 4);
        rr0 = _mm256_fmadd_pd (xr0, yr0, rr0);
        ii0 = _mm256_fmadd_pd (xi0, yi0, ii0);
        ir0 = _mm256_fmadd_pd (xi0, yr0, ir0);
        ri0 = _mm256_fmadd_pd (xr0, yi0, ri0);
        rr1 = _mm256_fmadd_pd (xr1, yr1, rr1);
        ii1 = _mm256_fmadd_pd (xi1, yi1, ii1);
        ir1 = _mm256_fmadd_pd (xi1, yr1, ir1);
        ri1 = _mm256_fmadd_pd (xr1, yi1, ri1);
    }
    for (; k + 4 <= n; k += 4)
    {
        const __m256d xr = _mm256_loadu_pd (ar + k), xi = _mm256_loadu_pd (ai + k);
        const __m256d yr = _mm256_loadu_pd (br + k), yi = _mm256_loadu_pd (bi + k);
        rr0 = _mm256_fmadd_pd (xr, yr, rr0);
        ii0 = _mm256_fmadd_pd (xi, yi, ii0);
        ir0 = _mm256_fmadd_pd (xi, yr, ir0);
        ri0 = _mm256_fmadd_pd (xr, yi, ri0);
    }
    const __m256d r4 = _mm256_add_pd (_mm256_add_pd (rr0, ii0), _mm256_add_pd (rr1, ii1));
    const __m256d m4 = _mm256_sub_pd (_mm256_add_pd (ir0, ir1), _mm256_add_pd (ri0, ri1));
    const __m128d r2 = _mm_add_pd (_mm256_castpd256_pd128 (r4), _mm256_extractf128_pd (r4, 1));
    const __m128d m2 = _mm_add_pd (_mm256_castpd256_pd128 (m4), _mm256_extractf128_pd (m4, 1));
    double r = _mm_cvtsd_f64 (_mm_add_sd (r2, _mm_unpackhi_pd (r2, r2)));
    double m = _mm_cvtsd_f64 (_mm_add_sd (m2, _mm_unpackhi_pd (m2, m2)));
    for (; k < n; ++k)
    {
        r += ar[k] * br[k] + ai[k] * bi[k];
        m += ai[k] * br[k] - ar[k] * bi[k];
    }
    _mm256_zeroupper ();
    *re = r;
    *im = m;
}

// sixteen products at once, in four sums of four
double ddotAvx2 (const double* a, const double* b, int n) noexcept
{
    __m256d s0 = _mm256_setzero_pd (), s1 = s0, s2 = s0, s3 = s0;
    int k = 0;
    for (; k + 16 <= n; k += 16)
    {
        s0 = _mm256_fmadd_pd (_mm256_loadu_pd (a + k), _mm256_loadu_pd (b + k), s0);
        s1 = _mm256_fmadd_pd (_mm256_loadu_pd (a + k + 4), _mm256_loadu_pd (b + k + 4), s1);
        s2 = _mm256_fmadd_pd (_mm256_loadu_pd (a + k + 8), _mm256_loadu_pd (b + k + 8), s2);
        s3 = _mm256_fmadd_pd (_mm256_loadu_pd (a + k + 12), _mm256_loadu_pd (b + k + 12), s3);
    }
    for (; k + 4 <= n; k += 4)
        s0 = _mm256_fmadd_pd (_mm256_loadu_pd (a + k), _mm256_loadu_pd (b + k), s0);
    const __m256d s4 = _mm256_add_pd (_mm256_add_pd (s0, s1), _mm256_add_pd (s2, s3));
    const __m128d s2v = _mm_add_pd (_mm256_castpd256_pd128 (s4), _mm256_extractf128_pd (s4, 1));
    double s = _mm_cvtsd_f64 (_mm_add_sd (s2v, _mm_unpackhi_pd (s2v, s2v)));
    for (; k < n; ++k)
        s += a[k] * b[k];
    _mm256_zeroupper ();
    return s;
}

// eight entries at a time: the products gathered by their places, s's product in double (four at
// a time) and back to float, then the sums forgotten and the products added, as foldPlain does
void foldAvx2 (float* re, float* im, int count, const float* dre, const float* dim, const int* idx, const int* neg, float ln, double s) noexcept
{
    const __m256 lv = _mm256_set1_ps (ln);
    const __m256d sv = _mm256_set1_pd (s);
    auto times = [&] (__m256 x) {
        const __m256d lo = _mm256_mul_pd (sv, _mm256_cvtps_pd (_mm256_castps256_ps128 (x)));
        const __m256d hi = _mm256_mul_pd (sv, _mm256_cvtps_pd (_mm256_extractf128_ps (x, 1)));
        return _mm256_insertf128_ps (_mm256_castps128_ps256 (_mm256_cvtpd_ps (lo)), _mm256_cvtpd_ps (hi), 1);
    };
    int k = 0;
    for (; k + 8 <= count; k += 8)
    {
        const __m256i at = _mm256_loadu_si256 (reinterpret_cast<const __m256i*> (idx + k));
        const __m256 xr = _mm256_i32gather_ps (dre, at, 4);
        const __m256 xi = _mm256_xor_ps (_mm256_i32gather_ps (dim, at, 4),
                                         _mm256_castsi256_ps (_mm256_loadu_si256 (reinterpret_cast<const __m256i*> (neg + k))));
        _mm256_storeu_ps (re + k, _mm256_add_ps (_mm256_mul_ps (lv, _mm256_loadu_ps (re + k)), times (xr)));
        _mm256_storeu_ps (im + k, _mm256_add_ps (_mm256_mul_ps (lv, _mm256_loadu_ps (im + k)), times (xi)));
    }
    _mm256_zeroupper ();
    if (k < count)
        foldPlain (re + k, im + k, count - k, dre, dim, idx + k, neg + k, ln, s);
}

// four complex values at a time: x by the real part, and x with its parts changed over by the
// imaginary one (its sign turned for the real parts)
void lessAvx2 (float* a, float* b, const float* x, int len, const float* p, const float* q) noexcept
{
    const __m256 pr = _mm256_set1_ps (p[0]), qr = _mm256_set1_ps (q[0]);
    const __m256 pi = _mm256_setr_ps (-p[1], p[1], -p[1], p[1], -p[1], p[1], -p[1], p[1]);
    const __m256 qi = _mm256_setr_ps (-q[1], q[1], -q[1], q[1], -q[1], q[1], -q[1], q[1]);
    for (int k = 0; k < len; k += 8)
    {
        const __m256 v = _mm256_loadu_ps (x + k), w = _mm256_permute_ps (v, _MM_SHUFFLE (2, 3, 0, 1));
        _mm256_storeu_ps (a + k, _mm256_fnmadd_ps (pi, w, _mm256_fnmadd_ps (pr, v, _mm256_loadu_ps (a + k))));
        _mm256_storeu_ps (b + k, _mm256_fnmadd_ps (qi, w, _mm256_fnmadd_ps (qr, v, _mm256_loadu_ps (b + k))));
    }
    _mm256_zeroupper ();
}

void leftAvx2 (const float* a, const float* b, int len, double* out) noexcept
{
    __m256 aa = _mm256_setzero_ps (), bb = aa, ab = aa;
    for (int k = 0; k < len; k += 8)
    {
        const __m256 x = _mm256_loadu_ps (a + k), y = _mm256_loadu_ps (b + k);
        aa = _mm256_fmadd_ps (x, x, aa);
        bb = _mm256_fmadd_ps (y, y, bb);
        ab = _mm256_fmadd_ps (x, y, ab);
    }
    const __m128 s = sum8x4 (aa, bb, ab, ab);
    _mm256_zeroupper ();
    float v[4];
    _mm_storeu_ps (v, s);
    for (int k = 0; k < 3; ++k)
        out[k] = v[k];
}

} // namespace Gram
} // namespace MixDome

#endif
