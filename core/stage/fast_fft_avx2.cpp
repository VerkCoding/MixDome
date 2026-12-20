// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// fast_fft.h's AVX2 way, in a file of its own: only this file is built for AVX2
// (core/CMakeLists.txt), and it runs only where Gram::haveAvx2 () says the processor and the
// system have it.

#include "fast_fft.h"

#if defined(_M_X64) || defined(__x86_64__)

#include <immintrin.h>

#include <cstring>

namespace MixDome {

namespace {

// so many values worked on at once
struct D4
{
    using Real = double;
    using V = __m256d;
    static constexpr int kMany = 4;
    static V load (const double* p) noexcept { return _mm256_loadu_pd (p); }
    static void store (double* p, V v) noexcept { _mm256_storeu_pd (p, v); }
    static V all (double v) noexcept { return _mm256_set1_pd (v); }
    static V add (V a, V b) noexcept { return _mm256_add_pd (a, b); }
    static V sub (V a, V b) noexcept { return _mm256_sub_pd (a, b); }
    static V mul (V a, V b) noexcept { return _mm256_mul_pd (a, b); }
    static V mulAdd (V a, V b, V c) noexcept { return _mm256_fmadd_pd (a, b, c); }
    static V mulSub (V a, V b, V c) noexcept { return _mm256_fmsub_pd (a, b, c); }
    // a0 b0 c0 d0 a1 b1 c1 d1 ...
    static void weave (double* to, V a, V b, V c, V d) noexcept
    {
        const V ab0 = _mm256_unpacklo_pd (a, b), ab1 = _mm256_unpackhi_pd (a, b), cd0 = _mm256_unpacklo_pd (c, d), cd1 = _mm256_unpackhi_pd (c, d);
        store (to, _mm256_permute2f128_pd (ab0, cd0, 0x20));
        store (to + 4, _mm256_permute2f128_pd (ab1, cd1, 0x20));
        store (to + 8, _mm256_permute2f128_pd (ab0, cd0, 0x31));
        store (to + 12, _mm256_permute2f128_pd (ab1, cd1, 0x31));
    }
};

struct F8
{
    using Real = float;
    using V = __m256;
    static constexpr int kMany = 8;
    static V load (const float* p) noexcept { return _mm256_loadu_ps (p); }
    static void store (float* p, V v) noexcept { _mm256_storeu_ps (p, v); }
    static V all (float v) noexcept { return _mm256_set1_ps (v); }
    static V add (V a, V b) noexcept { return _mm256_add_ps (a, b); }
    static V sub (V a, V b) noexcept { return _mm256_sub_ps (a, b); }
    static V mul (V a, V b) noexcept { return _mm256_mul_ps (a, b); }
    static V mulAdd (V a, V b, V c) noexcept { return _mm256_fmadd_ps (a, b, c); }
    static V mulSub (V a, V b, V c) noexcept { return _mm256_fmsub_ps (a, b, c); }
    static void weave (float* to, V a, V b, V c, V d) noexcept
    {
        const V ab0 = _mm256_unpacklo_ps (a, b), ab1 = _mm256_unpackhi_ps (a, b), cd0 = _mm256_unpacklo_ps (c, d), cd1 = _mm256_unpackhi_ps (c, d);
        const V r0 = _mm256_shuffle_ps (ab0, cd0, 0x44), r1 = _mm256_shuffle_ps (ab0, cd0, 0xEE), r2 = _mm256_shuffle_ps (ab1, cd1, 0x44), r3 = _mm256_shuffle_ps (ab1, cd1, 0xEE);
        store (to, _mm256_permute2f128_ps (r0, r1, 0x20));
        store (to + 8, _mm256_permute2f128_ps (r2, r3, 0x20));
        store (to + 16, _mm256_permute2f128_ps (r0, r1, 0x31));
        store (to + 24, _mm256_permute2f128_ps (r2, r3, 0x31));
    }
};

struct F4 // for the pass whose runs are four long
{
    using Real = float;
    using V = __m128;
    static constexpr int kMany = 4;
    static V load (const float* p) noexcept { return _mm_loadu_ps (p); }
    static void store (float* p, V v) noexcept { _mm_storeu_ps (p, v); }
    static V all (float v) noexcept { return _mm_set1_ps (v); }
    static V add (V a, V b) noexcept { return _mm_add_ps (a, b); }
    static V sub (V a, V b) noexcept { return _mm_sub_ps (a, b); }
    static V mul (V a, V b) noexcept { return _mm_mul_ps (a, b); }
    static V mulAdd (V a, V b, V c) noexcept { return _mm_fmadd_ps (a, b, c); }
    static V mulSub (V a, V b, V c) noexcept { return _mm_fmsub_ps (a, b, c); }
};

template <typename M>
struct Cx // complex values
{
    typename M::V re, im;
};
template <typename M>
Cx<M> load (const typename M::Real* re, const typename M::Real* im) noexcept { return {M::load (re), M::load (im)}; }
template <typename M>
void store (typename M::Real* re, typename M::Real* im, Cx<M> v) noexcept
{
    M::store (re, v.re);
    M::store (im, v.im);
}
template <typename M>
Cx<M> times (Cx<M> a, typename M::V c, typename M::V s) noexcept { return {M::mulSub (a.re, c, M::mul (a.im, s)), M::mulAdd (a.re, s, M::mul (a.im, c))}; }

// one butterfly of radix 4, before its twiddles
template <typename M>
void turn (Cx<M> a, Cx<M> b, Cx<M> c, Cx<M> d, Cx<M> (&y)[4]) noexcept
{
    const Cx<M> ac {M::add (a.re, c.re), M::add (a.im, c.im)}, a_c {M::sub (a.re, c.re), M::sub (a.im, c.im)};
    const Cx<M> bd {M::add (b.re, d.re), M::add (b.im, d.im)}, b_d {M::sub (b.re, d.re), M::sub (b.im, d.im)};
    y[0] = {M::add (ac.re, bd.re), M::add (ac.im, bd.im)};
    y[1] = {M::add (a_c.re, b_d.im), M::sub (a_c.im, b_d.re)}; // less i times (b - d)
    y[2] = {M::sub (ac.re, bd.re), M::sub (ac.im, bd.im)};
    y[3] = {M::sub (a_c.re, b_d.im), M::add (a_c.im, b_d.re)};
}

// a pass whose runs are s long
template <typename M>
void pass (const typename M::Real* xr, const typename M::Real* xi, typename M::Real* yr, typename M::Real* yi, int s, int m, const typename M::Real* tw) noexcept
{
    const int apart = s * m;
    Cx<M> y[4];
    for (int p = 0; p < m; ++p)
    {
        const typename M::V c1 = M::all (tw[p]), s1 = M::all (tw[m + p]), c2 = M::all (tw[2 * m + p]), s2 = M::all (tw[3 * m + p]), c3 = M::all (tw[4 * m + p]), s3 = M::all (tw[5 * m + p]);
        const typename M::Real *ar = xr + s * p, *ai = xi + s * p;
        typename M::Real *br = yr + 4 * s * p, *bi = yi + 4 * s * p;
        for (int q = 0; q < s; q += M::kMany)
        {
            turn<M> (load<M> (ar + q, ai + q), load<M> (ar + apart + q, ai + apart + q), load<M> (ar + 2 * apart + q, ai + 2 * apart + q), load<M> (ar + 3 * apart + q, ai + 3 * apart + q), y);
            store<M> (br + q, bi + q, y[0]);
            store<M> (br + s + q, bi + s + q, times<M> (y[1], c1, s1));
            store<M> (br + 2 * s + q, bi + 2 * s + q, times<M> (y[2], c2, s2));
            store<M> (br + 3 * s + q, bi + 3 * s + q, times<M> (y[3], c3, s3));
        }
    }
}

// M: the widest; Narrow: for runs of four
template <typename M, typename Narrow>
void transform (typename M::Real* re, typename M::Real* im, typename M::Real* re2, typename M::Real* im2, int n, const typename M::Real* tw) noexcept
{
    using Real = typename M::Real;
    Real *xr = re, *xi = im, *yr = re2, *yi = im2;
    const auto over = [&] {
        Real *r = xr, *i = xi;
        xr = yr;
        xi = yi;
        yr = r;
        yi = i;
    };
    Cx<M> y[4];
    {
        // the first pass, its runs one long: several of its steps at once
        const int m = n / 4;
        for (int p = 0; p < m; p += M::kMany)
        {
            turn<M> (load<M> (xr + p, xi + p), load<M> (xr + p + m, xi + p + m), load<M> (xr + p + 2 * m, xi + p + 2 * m), load<M> (xr + p + 3 * m, xi + p + 3 * m), y);
            for (int k = 1; k < 4; ++k)
                y[k] = times<M> (y[k], M::load (tw + (2 * k - 2) * m + p), M::load (tw + (2 * k - 1) * m + p));
            M::weave (yr + 4 * p, y[0].re, y[1].re, y[2].re, y[3].re);
            M::weave (yi + 4 * p, y[0].im, y[1].im, y[2].im, y[3].im);
        }
        tw += 6 * static_cast<size_t> (m);
        over ();
    }
    int s = 4;
    for (int l = n / 4; l >= 4; l /= 4, s *= 4)
    {
        if (s < M::kMany)
            pass<Narrow> (xr, xi, yr, yi, s, l / 4, tw);
        else
            pass<M> (xr, xi, yr, yi, s, l / 4, tw);
        tw += 6 * static_cast<size_t> (l / 4);
        over ();
    }
    if (s < n) // a factor of two is left
    {
        for (int q = 0; q < s; q += M::kMany)
        {
            const Cx<M> a = load<M> (xr + q, xi + q), b = load<M> (xr + s + q, xi + s + q);
            store<M> (yr + q, yi + q, {M::add (a.re, b.re), M::add (a.im, b.im)});
            store<M> (yr + s + q, yi + s + q, {M::sub (a.re, b.re), M::sub (a.im, b.im)});
        }
        over ();
    }
    if (xr != re)
    {
        std::memcpy (re, xr, static_cast<size_t> (n) * sizeof (Real));
        std::memcpy (im, xi, static_cast<size_t> (n) * sizeof (Real));
    }
}

} // namespace

void fastFftAvx2 (double* re, double* im, double* re2, double* im2, int n, const double* tw) noexcept { transform<D4, D4> (re, im, re2, im2, n, tw); }
void fastFftAvx2 (float* re, float* im, float* re2, float* im2, int n, const float* tw) noexcept { transform<F8, F4> (re, im, re2, im2, n, tw); }

} // namespace MixDome

#else

namespace MixDome {
void fastFftAvx2 (double*, double*, double*, double*, int, const double*) noexcept {}
void fastFftAvx2 (float*, float*, float*, float*, int, const float*) noexcept {}
} // namespace MixDome

#endif
