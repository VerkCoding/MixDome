// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The loops the work by the sound spends its time in (core/stage/sound_math): the plain ones
// against what they say they do, those with AVX2 against the plain ones, at every length that
// leaves something over, and nothing written past an end.

#include "doctest/doctest.h"

#include "core/stage/sound_math.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <vector>

using namespace MixDome;

namespace {

constexpr int kGuard = 8;
constexpr double kMark = 12345.0;

template <typename T> std::vector<T> noise (uint64_t seed, int n)
{
    Test::Noise g (seed);
    std::vector<T> x (static_cast<size_t> (n));
    for (T& v : x)
        v = static_cast<T> (g.next ());
    return x;
}

// with values after its end that must stay
template <typename T> std::vector<T> guarded (std::vector<T> x)
{
    x.insert (x.end (), kGuard, static_cast<T> (kMark));
    return x;
}

template <typename T> bool kept (const std::vector<T>& x)
{
    return std::all_of (x.end () - kGuard, x.end (), [] (T v) { return v == static_cast<T> (kMark); });
}

template <typename A, typename B> double furthest (const std::vector<A>& a, const std::vector<B>& b, int n)
{
    double worst = 0.0;
    for (int i = 0; i < n; ++i)
        worst = std::max (worst, std::fabs (static_cast<double> (a[static_cast<size_t> (i)]) - static_cast<double> (b[static_cast<size_t> (i)])));
    return worst;
}

const int kLengths[] = {0, 1, 2, 3, 4, 5, 7, 8, 9, 13, 15, 16, 17, 31, 32, 33, 100, 255, 1027};

} // namespace

TEST_CASE ("sound math: a spectrum times one filter, and its mirror times another")
{
    for (int n : {16, 32, 48, 64, 256, 4096})
        for (const bool both : {false, true})
            for (const bool plain : {true, false})
            {
                CAPTURE (n);
                CAPTURE (both);
                CAPTURE (plain);
                const auto xr = noise<float> (1, n), xi = noise<float> (2, n), pr = noise<float> (3, n), pi = noise<float> (4, n), qr = noise<float> (5, n), qi = noise<float> (6, n);
                auto re = guarded (xr), im = guarded (xi);
                SoundMath::mirrorTimes (re.data (), im.data (), n, pr.data (), pi.data (), both ? qr.data () : nullptr, both ? qi.data () : nullptr, plain);
                const auto at = [] (const std::vector<float>& a, const std::vector<float>& b, int k) { return std::complex<double> (a[static_cast<size_t> (k)], b[static_cast<size_t> (k)]); };
                double worst = 0.0;
                for (int k = 0; k < n; ++k)
                {
                    std::complex<double> want = at (pr, pi, k) * at (xr, xi, k);
                    if (both)
                        want += at (qr, qi, k) * std::conj (at (xr, xi, (n - k) % n));
                    worst = std::max (worst, std::abs (want - at (re, im, k)));
                }
                CHECK (worst < 1e-5);
                CHECK (kept (re));
                CHECK (kept (im));
            }
}

TEST_CASE ("sound math: pairs apart, weighed and through a fader that moves")
{
    for (int n : kLengths)
        for (const bool plain : {true, false})
        {
            CAPTURE (n);
            CAPTURE (plain);
            const auto x = noise<float> (1, 2 * n), w = noise<float> (2, n);
            const std::vector<float> none (static_cast<size_t> (n), 0.0f);
            auto left = guarded (none), right = guarded (none);
            std::vector<double> l (static_cast<size_t> (n)), r (l);
            SoundMath::spread (x.data (), w.data (), n, left.data (), right.data (), plain);
            for (size_t i = 0; i < l.size (); ++i)
            {
                l[i] = static_cast<double> (w[i]) * x[2 * i];
                r[i] = static_cast<double> (w[i]) * x[2 * i + 1];
            }
            CHECK (furthest (left, l, n) < 1e-6);
            CHECK (furthest (right, r, n) < 1e-6);
            const float g[4] = {0.5f, -0.1f, 0.2f, 0.9f}, d[4] = {1e-4f, 2e-4f, -1e-4f, -3e-4f};
            SoundMath::fade (x.data (), n, g, d, left.data (), right.data (), plain);
            for (size_t i = 0; i < l.size (); ++i)
            {
                const double t = static_cast<double> (i);
                l[i] = (g[0] + t * d[0]) * x[2 * i] + (g[1] + t * d[1]) * x[2 * i + 1];
                r[i] = (g[2] + t * d[2]) * x[2 * i] + (g[3] + t * d[3]) * x[2 * i + 1];
            }
            CHECK (furthest (left, l, n) < 2e-6);
            CHECK (furthest (right, r, n) < 2e-6);
            CHECK (kept (left));
            CHECK (kept (right));
        }
}

TEST_CASE ("sound math: two sounds of one FFT taken apart")
{
    const int n = 2048;
    const auto re = noise<float> (1, n), im = noise<float> (2, n);
    for (int k : {1, 2, 7, 500})
        for (int count : kLengths)
            for (const bool plain : {true, false})
            {
                if (k + count - 1 > n / 2)
                    count = n / 2 - k + 1; // the last bin there is
                CAPTURE (k);
                CAPTURE (count);
                CAPTURE (plain);
                const std::vector<double> none (static_cast<size_t> (count) * 2, 0.0);
                auto left = guarded (none), right = guarded (none);
                SoundMath::apart (re.data (), im.data (), n, k, count, left.data (), right.data (), plain);
                double worst = 0.0, sum[3] = {1.0, 2.0, 3.0}, power[3] = {1.0, 2.0, 3.0};
                for (int i = 0; i < count; ++i)
                {
                    const size_t a = static_cast<size_t> (k + i), m = static_cast<size_t> (n - k - i), at = static_cast<size_t> (i) * 2;
                    const std::complex<double> x (re[a], im[a]), y (re[m], -im[m]), l = 0.5 * (x + y), r = std::complex<double> (0.0, -0.5) * (x - y);
                    worst = std::max ({worst, std::abs (l - std::complex<double> (left[at], left[at + 1])), std::abs (r - std::complex<double> (right[at], right[at + 1]))});
                    sum[0] += std::norm (l);
                    sum[1] += std::norm (r);
                    sum[2] += (l * std::conj (r)).real ();
                }
                SoundMath::apartPowers (re.data (), im.data (), n, k, count, power, plain);
                CHECK (worst < 1e-12);
                for (int c = 0; c < 3; ++c)
                    CHECK (power[c] == doctest::Approx (sum[c]).epsilon (1e-6)); // added to what was there
                CHECK (kept (left));
                CHECK (kept (right));
            }
}

TEST_CASE ("sound math: energies, powers and a fader's sound taken away")
{
    for (int n : kLengths)
        for (const bool plain : {true, false})
        {
            CAPTURE (n);
            CAPTURE (plain);
            const auto a = noise<float> (1, n), b = noise<float> (2, n), c = noise<float> (3, n), d = noise<float> (4, n), g = noise<float> (5, n);
            double all = 0.0, less = 0.0, one = 0.0;
            for (size_t i = 0; i < a.size (); ++i)
            {
                const double A = a[i], B = b[i], C = c[i], D = d[i], G = g[i];
                all += A * A + B * B;
                less += (A - G * C) * (A - G * C) + (B - G * D) * (B - G * D);
                one += (A - C) * (A - C) + (B - D) * (B - D);
            }
            CHECK (SoundMath::energy (a.data (), b.data (), n, plain) == doctest::Approx (all).epsilon (1e-6));
            CHECK (SoundMath::energyLess (a.data (), b.data (), g.data (), c.data (), d.data (), n, plain) == doctest::Approx (less).epsilon (1e-6));
            CHECK (SoundMath::energyLess (a.data (), b.data (), nullptr, c.data (), d.data (), n, plain) == doctest::Approx (one).epsilon (1e-6));
            const auto l = noise<double> (6, n), r = noise<double> (7, n), x = noise<double> (8, n), y = noise<double> (9, n);
            double sum[3] = {1.0, 2.0, 3.0}, power[3] = {1.0, 2.0, 3.0}, again[3] = {1.0, 2.0, 3.0};
            const double f[4] = {0.5, -0.1, 0.2, 0.9};
            std::vector<double> wantLeft = x, wantRight = y;
            for (size_t i = 0; i < l.size (); ++i)
            {
                sum[0] += l[i] * l[i];
                sum[1] += r[i] * r[i];
                sum[2] += l[i] * r[i];
                wantLeft[i] -= f[0] * l[i] + f[1] * r[i];
                wantRight[i] -= f[2] * l[i] + f[3] * r[i];
            }
            auto left = guarded (x), right = guarded (y);
            SoundMath::powers (l.data (), r.data (), n, power, plain);
            SoundMath::fadeAndTake (l.data (), r.data (), n, f, left.data (), right.data (), again, plain);
            for (int k = 0; k < 3; ++k)
            {
                CHECK (power[k] == doctest::Approx (sum[k]).epsilon (1e-12));
                CHECK (again[k] == doctest::Approx (sum[k]).epsilon (1e-12));
            }
            CHECK (furthest (left, wantLeft, n) < 1e-14);
            CHECK (furthest (right, wantRight, n) < 1e-14);
            CHECK (kept (left));
            CHECK (kept (right));
        }
}
