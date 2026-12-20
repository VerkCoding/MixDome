// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// sound_math.h's AVX2 ways, in a file of their own: only this file is built for AVX2
// (core/CMakeLists.txt), and it runs only where Gram::haveAvx2 () says the processor and the
// system have it.

#include "sound_math.h"

#if defined(_M_X64) || defined(__x86_64__)

#include <immintrin.h>

namespace MixDome {
namespace SoundMath {

namespace {

struct Cx // eight complex values
{
    __m256 re, im;
};

inline Cx times (__m256 a, __m256 b, __m256 c, __m256 d) noexcept { return {_mm256_fmsub_ps (a, c, _mm256_mul_ps (b, d)), _mm256_fmadd_ps (a, d, _mm256_mul_ps (b, c))}; }
inline void store (float* re, float* im, Cx v) noexcept
{
    _mm256_storeu_ps (re, v.re);
    _mm256_storeu_ps (im, v.im);
}

inline double sum (__m256d v) noexcept
{
    const __m128d two = _mm_add_pd (_mm256_castpd256_pd128 (v), _mm256_extractf128_pd (v, 1));
    return _mm_cvtsd_f64 (_mm_add_sd (two, _mm_unpackhi_pd (two, two)));
}

} // namespace

void mirrorTimesAvx2 (float* re, float* im, int n, const float* pre, const float* pim, const float* qre, const float* qim) noexcept
{
    using V = __m256;
    const auto plain = [&] (int k, V a, V b) -> Cx { return times (a, b, _mm256_loadu_ps (pre + k), _mm256_loadu_ps (pim + k)); };
    if (!qre)
    {
        for (int k = 0; k < n; k += 8)
            store (re + k, im + k, plain (k, _mm256_loadu_ps (re + k), _mm256_loadu_ps (im + k)));
        return;
    }
    // 0 and the middle are their own mirrors: by hand; 1 to 7 and theirs too, so that the rest comes in eights
    const auto one = [&] (int k) {
        const int m = (n - k) % n;
        const float a = re[k], b = im[k], c = re[m], d = im[m];
        re[k] = a * pre[k] - b * pim[k] + c * qre[k] + d * qim[k];
        im[k] = a * pim[k] + b * pre[k] + c * qim[k] - d * qre[k];
        if (m != k)
        {
            re[m] = c * pre[m] - d * pim[m] + a * qre[m] + b * qim[m];
            im[m] = c * pim[m] + d * pre[m] + a * qim[m] - b * qre[m];
        }
    };
    for (int k = 0; k < 8; ++k)
        one (k);
    one (n / 2);
    const __m256i back = _mm256_setr_epi32 (7, 6, 5, 4, 3, 2, 1, 0);
    const auto turned = [&] (V v) { return _mm256_permutevar8x32_ps (v, back); };
    for (int k = 8; k < n / 2; k += 8)
    {
        const int m = n - k - 7; // k to k + 7 and, turned round, m to m + 7
        const V a = _mm256_loadu_ps (re + k), b = _mm256_loadu_ps (im + k), c = _mm256_loadu_ps (re + m), d = _mm256_loadu_ps (im + m);
        const V ar = turned (a), br = turned (b), cr = turned (c), dr = turned (d);
        Cx x = plain (k, a, b), y = plain (m, c, d);
        const V q0 = _mm256_loadu_ps (qre + k), q1 = _mm256_loadu_ps (qim + k), q2 = _mm256_loadu_ps (qre + m), q3 = _mm256_loadu_ps (qim + m);
        x.re = _mm256_fmadd_ps (cr, q0, _mm256_fmadd_ps (dr, q1, x.re));
        x.im = _mm256_add_ps (x.im, _mm256_fmsub_ps (cr, q1, _mm256_mul_ps (dr, q0)));
        y.re = _mm256_fmadd_ps (ar, q2, _mm256_fmadd_ps (br, q3, y.re));
        y.im = _mm256_add_ps (y.im, _mm256_fmsub_ps (ar, q3, _mm256_mul_ps (br, q2)));
        store (re + k, im + k, x);
        store (re + m, im + m, y);
    }
}

void spreadAvx2 (const float* pairs, const float* w, int n, float* left, float* right) noexcept
{
    const __m256i order = _mm256_setr_epi32 (0, 1, 4, 5, 2, 3, 6, 7);
    int i = 0;
    for (; i + 8 <= n; i += 8)
    {
        const __m256 a = _mm256_loadu_ps (pairs + 2 * i), b = _mm256_loadu_ps (pairs + 2 * i + 8), by = _mm256_loadu_ps (w + i);
        _mm256_storeu_ps (left + i, _mm256_mul_ps (by, _mm256_permutevar8x32_ps (_mm256_shuffle_ps (a, b, 0x88), order)));
        _mm256_storeu_ps (right + i, _mm256_mul_ps (by, _mm256_permutevar8x32_ps (_mm256_shuffle_ps (a, b, 0xDD), order)));
    }
    for (; i < n; ++i)
    {
        left[i] = w[i] * pairs[2 * i];
        right[i] = w[i] * pairs[2 * i + 1];
    }
}

void apartAvx2 (const float* re, const float* im, int n, int k, int count, double* left, double* right) noexcept
{
    const __m256d half = _mm256_set1_pd (0.5);
    const auto by = [] (double* to, __m256d a, __m256d b) { // a0 b0 a1 b1 ...
        const __m256d low = _mm256_unpacklo_pd (a, b), high = _mm256_unpackhi_pd (a, b);
        _mm256_storeu_pd (to, _mm256_permute2f128_pd (low, high, 0x20));
        _mm256_storeu_pd (to + 4, _mm256_permute2f128_pd (low, high, 0x31));
    };
    const auto back = [] (const float* p) { return _mm256_cvtps_pd (_mm_shuffle_ps (_mm_loadu_ps (p - 3), _mm_loadu_ps (p - 3), 0x1B)); }; // p[0], p[-1] ...
    int i = 0;
    for (; i + 4 <= count; i += 4)
    {
        const int at = k + i, m = n - at;
        const __m256d kr = _mm256_cvtps_pd (_mm_loadu_ps (re + at)), ki = _mm256_cvtps_pd (_mm_loadu_ps (im + at)), mr = back (re + m), mi = back (im + m);
        by (left + 2 * i, _mm256_mul_pd (half, _mm256_add_pd (kr, mr)), _mm256_mul_pd (half, _mm256_sub_pd (ki, mi)));
        by (right + 2 * i, _mm256_mul_pd (half, _mm256_add_pd (ki, mi)), _mm256_mul_pd (half, _mm256_sub_pd (mr, kr)));
    }
    for (; i < count; ++i)
    {
        const double kr = re[k + i], ki = im[k + i], mr = re[n - k - i], mi = im[n - k - i];
        left[2 * i] = 0.5 * (kr + mr);
        left[2 * i + 1] = 0.5 * (ki - mi);
        right[2 * i] = 0.5 * (ki + mi);
        right[2 * i + 1] = 0.5 * (mr - kr);
    }
}

void apartPowersAvx2 (const float* re, const float* im, int n, int k, int count, double (&power)[3]) noexcept
{
    const __m256d quarter = _mm256_set1_pd (0.25);
    const auto back = [] (const float* p) { return _mm256_cvtps_pd (_mm_shuffle_ps (_mm_loadu_ps (p - 3), _mm_loadu_ps (p - 3), 0x1B)); };
    __m256d ll = _mm256_setzero_pd (), rr = ll, lr = ll;
    int i = 0;
    for (; i + 4 <= count; i += 4)
    {
        const int at = k + i, m = n - at;
        const __m256d kr = _mm256_cvtps_pd (_mm_loadu_ps (re + at)), ki = _mm256_cvtps_pd (_mm_loadu_ps (im + at)), mr = back (re + m), mi = back (im + m);
        const __m256d a = _mm256_add_pd (kr, mr), b = _mm256_sub_pd (ki, mi), c = _mm256_add_pd (ki, mi), d = _mm256_sub_pd (mr, kr);
        ll = _mm256_fmadd_pd (a, a, _mm256_fmadd_pd (b, b, ll));
        rr = _mm256_fmadd_pd (c, c, _mm256_fmadd_pd (d, d, rr));
        lr = _mm256_fmadd_pd (a, c, _mm256_fmadd_pd (b, d, lr));
    }
    power[0] += sum (_mm256_mul_pd (quarter, ll));
    power[1] += sum (_mm256_mul_pd (quarter, rr));
    power[2] += sum (_mm256_mul_pd (quarter, lr));
    for (; i < count; ++i)
    {
        const double kr = re[k + i], ki = im[k + i], mr = re[n - k - i], mi = im[n - k - i];
        const double a = 0.5 * (kr + mr), b = 0.5 * (ki - mi), c = 0.5 * (ki + mi), d = 0.5 * (mr - kr);
        power[0] += a * a + b * b;
        power[1] += c * c + d * d;
        power[2] += a * c + b * d;
    }
}

namespace {

// squares added up in double precision, eight values at a time
inline __m256d plusSquares (__m256d to, __m256 v) noexcept
{
    const __m256d a = _mm256_cvtps_pd (_mm256_castps256_ps128 (v)), b = _mm256_cvtps_pd (_mm256_extractf128_ps (v, 1));
    return _mm256_fmadd_pd (a, a, _mm256_fmadd_pd (b, b, to));
}

} // namespace

double energyAvx2 (const float* a, const float* b, int n) noexcept
{
    __m256d one = _mm256_setzero_pd (), two = one;
    int i = 0;
    for (; i + 8 <= n; i += 8)
    {
        one = plusSquares (one, _mm256_loadu_ps (a + i));
        two = plusSquares (two, _mm256_loadu_ps (b + i));
    }
    double all = sum (one) + sum (two);
    for (; i < n; ++i)
        all += static_cast<double> (a[i]) * a[i] + static_cast<double> (b[i]) * b[i];
    return all;
}

double energyLessAvx2 (const float* a, const float* b, const float* g, const float* c, const float* d, int n) noexcept
{
    __m256d one = _mm256_setzero_pd (), two = one;
    __m256 by = _mm256_set1_ps (1.0f);
    int i = 0;
    for (; i + 8 <= n; i += 8)
    {
        if (g)
            by = _mm256_loadu_ps (g + i);
        one = plusSquares (one, _mm256_fnmadd_ps (by, _mm256_loadu_ps (c + i), _mm256_loadu_ps (a + i)));
        two = plusSquares (two, _mm256_fnmadd_ps (by, _mm256_loadu_ps (d + i), _mm256_loadu_ps (b + i)));
    }
    double all = sum (one) + sum (two);
    for (; i < n; ++i)
    {
        const double u = g ? g[i] : 1.0, x = a[i] - u * c[i], y = b[i] - u * d[i];
        all += x * x + y * y;
    }
    return all;
}

void fadeAvx2 (const float* pairs, int n, const float (&g)[4], const float (&d)[4], float* left, float* right) noexcept
{
    __m256 t = _mm256_setr_ps (0, 1, 2, 3, 4, 5, 6, 7);
    const __m256 eight = _mm256_set1_ps (8.0f);
    const auto gain = [&] (int k) { return _mm256_fmadd_ps (t, _mm256_set1_ps (d[k]), _mm256_set1_ps (g[k])); };
    const __m256i order = _mm256_setr_epi32 (0, 1, 4, 5, 2, 3, 6, 7);
    int i = 0;
    for (; i + 8 <= n; i += 8, t = _mm256_add_ps (t, eight))
    {
        const __m256 a = _mm256_loadu_ps (pairs + 2 * i), b = _mm256_loadu_ps (pairs + 2 * i + 8);
        const __m256 l = _mm256_permutevar8x32_ps (_mm256_shuffle_ps (a, b, 0x88), order), r = _mm256_permutevar8x32_ps (_mm256_shuffle_ps (a, b, 0xDD), order);
        _mm256_storeu_ps (left + i, _mm256_fmadd_ps (gain (0), l, _mm256_mul_ps (gain (1), r)));
        _mm256_storeu_ps (right + i, _mm256_fmadd_ps (gain (2), l, _mm256_mul_ps (gain (3), r)));
    }
    for (; i < n; ++i)
    {
        const float l = pairs[2 * i], r = pairs[2 * i + 1], u = static_cast<float> (i);
        left[i] = (g[0] + u * d[0]) * l + (g[1] + u * d[1]) * r;
        right[i] = (g[2] + u * d[2]) * l + (g[3] + u * d[3]) * r;
    }
}

void fadeAndTakeAvx2 (const double* left, const double* right, int n, const double (&g)[4], double* restLeft, double* restRight, double (&power)[3]) noexcept
{
    const __m256d a = _mm256_set1_pd (g[0]), b = _mm256_set1_pd (g[1]), c = _mm256_set1_pd (g[2]), d = _mm256_set1_pd (g[3]);
    __m256d ll = _mm256_setzero_pd (), rr = ll, lr = ll;
    int i = 0;
    for (; i + 4 <= n; i += 4)
    {
        const __m256d x = _mm256_loadu_pd (left + i), y = _mm256_loadu_pd (right + i);
        const __m256d l = _mm256_fmadd_pd (a, x, _mm256_mul_pd (b, y)), r = _mm256_fmadd_pd (c, x, _mm256_mul_pd (d, y));
        _mm256_storeu_pd (restLeft + i, _mm256_sub_pd (_mm256_loadu_pd (restLeft + i), l));
        _mm256_storeu_pd (restRight + i, _mm256_sub_pd (_mm256_loadu_pd (restRight + i), r));
        ll = _mm256_fmadd_pd (x, x, ll);
        rr = _mm256_fmadd_pd (y, y, rr);
        lr = _mm256_fmadd_pd (x, y, lr);
    }
    power[0] += sum (ll);
    power[1] += sum (rr);
    power[2] += sum (lr);
    for (; i < n; ++i)
    {
        const double l = g[0] * left[i] + g[1] * right[i], r = g[2] * left[i] + g[3] * right[i];
        restLeft[i] -= l;
        restRight[i] -= r;
        power[0] += left[i] * left[i];
        power[1] += right[i] * right[i];
        power[2] += left[i] * right[i];
    }
}

void powersAvx2 (const double* left, const double* right, int n, double (&power)[3]) noexcept
{
    __m256d ll = _mm256_setzero_pd (), rr = ll, lr = ll;
    int i = 0;
    for (; i + 4 <= n; i += 4)
    {
        const __m256d l = _mm256_loadu_pd (left + i), r = _mm256_loadu_pd (right + i);
        ll = _mm256_fmadd_pd (l, l, ll);
        rr = _mm256_fmadd_pd (r, r, rr);
        lr = _mm256_fmadd_pd (l, r, lr);
    }
    power[0] += sum (ll);
    power[1] += sum (rr);
    power[2] += sum (lr);
    for (; i < n; ++i)
    {
        power[0] += left[i] * left[i];
        power[1] += right[i] * right[i];
        power[2] += left[i] * right[i];
    }
}

} // namespace SoundMath
} // namespace MixDome

#else

namespace MixDome {
namespace SoundMath {
void mirrorTimesAvx2 (float*, float*, int, const float*, const float*, const float*, const float*) noexcept {}
void spreadAvx2 (const float*, const float*, int, float*, float*) noexcept {}
void apartAvx2 (const float*, const float*, int, int, int, double*, double*) noexcept {}
void apartPowersAvx2 (const float*, const float*, int, int, int, double (&)[3]) noexcept {}
double energyAvx2 (const float*, const float*, int) noexcept { return 0.0; }
double energyLessAvx2 (const float*, const float*, const float*, const float*, const float*, int) noexcept { return 0.0; }
void fadeAvx2 (const float*, int, const float (&)[4], const float (&)[4], float*, float*) noexcept {}
void fadeAndTakeAvx2 (const double*, const double*, int, const double (&)[4], double*, double*, double (&)[3]) noexcept {}
void powersAvx2 (const double*, const double*, int, double (&)[3]) noexcept {}
} // namespace SoundMath
} // namespace MixDome

#endif
