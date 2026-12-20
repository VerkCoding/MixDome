// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "doctest/doctest.h"

#include "core/measure/fft.h"
#include "core/stage/fast_fft.h"
#include "core/stage/gram.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <vector>

using MixDome::Fft;

namespace {

std::vector<double> randomSignal (uint64_t seed, int n)
{
    Test::Noise g (seed);
    std::vector<double> x (static_cast<size_t> (n));
    for (double& v : x)
        v = g.next ();
    return x;
}

} // namespace

TEST_CASE ("fft: sizes")
{
    Fft f;
    for (int n : {0, 1, 2, 4, 6, 100, 2047, 131072})
    {
        CHECK_FALSE (f.prepare (n));
        CHECK (f.size () == 0);
    }
    for (int n : {8, 16, 2048, 4096, 8192, 65536})
    {
        CHECK (f.prepare (n));
        CHECK (f.size () == n);
    }
}

TEST_CASE ("fft: an impulse")
{
    const int n = 2048;
    Fft f;
    REQUIRE (f.prepare (n));
    std::vector<double> re (n, 0.0), im (n, 0.0);

    re[0] = 1.0; // at sample 0: every bin is 1
    f.forward (re.data (), im.data ());
    double worst = 0.0;
    for (int k = 0; k < n; ++k)
        worst = std::max ({worst, std::fabs (re[k] - 1.0), std::fabs (im[k])});
    CHECK (worst < 1e-15);

    re.assign (n, 0.0);
    im.assign (n, 0.0);
    re[1] = 1.0; // at sample 1: bin k is exp(-2 pi i k / N)
    f.forward (re.data (), im.data ());
    worst = 0.0;
    for (int k = 0; k < n; ++k)
        worst = std::max ({worst, std::fabs (re[k] - std::cos (2.0 * Test::kPi * k / n)), std::fabs (im[k] + std::sin (2.0 * Test::kPi * k / n))});
    CHECK (worst < 1e-12);
}

TEST_CASE ("fft: equal to the definition")
{
    for (int n : {8, 16, 64, 256})
    {
        Fft f;
        REQUIRE (f.prepare (n));
        const std::vector<double> xr = randomSignal (1, n), xi = randomSignal (2, n);
        std::vector<double> re = xr, im = xi;
        f.forward (re.data (), im.data ());
        double worst = 0.0;
        for (int k = 0; k < n; ++k)
        {
            double sr = 0.0, si = 0.0;
            for (int t = 0; t < n; ++t)
            {
                const double a = -2.0 * Test::kPi * k * t / n, c = std::cos (a), s = std::sin (a);
                sr += xr[t] * c - xi[t] * s;
                si += xr[t] * s + xi[t] * c;
            }
            worst = std::max ({worst, std::fabs (re[k] - sr), std::fabs (im[k] - si)});
        }
        CHECK (worst < 1e-10);
    }
}

TEST_CASE ("fft: a complex tone on a bin")
{
    const int n = 2048, bin = 5;
    Fft f;
    REQUIRE (f.prepare (n));
    std::vector<double> re (n), im (n);
    for (int t = 0; t < n; ++t)
    {
        re[t] = std::cos (2.0 * Test::kPi * bin * t / n);
        im[t] = std::sin (2.0 * Test::kPi * bin * t / n);
    }
    f.forward (re.data (), im.data ());
    CHECK (re[bin] == doctest::Approx (n).epsilon (1e-12));
    double others = 0.0;
    for (int k = 0; k < n; ++k)
        if (k != bin)
            others = std::max ({others, std::fabs (re[k]), std::fabs (im[k])});
    CHECK (others < 1e-9);
    CHECK (std::fabs (im[bin]) < 1e-9);
}

TEST_CASE ("fft: Parseval's sum")
{
    for (int n : {2048, 4096, 8192})
    {
        Fft f;
        REQUIRE (f.prepare (n));
        std::vector<double> re = randomSignal (3, n), im = randomSignal (4, n);
        double before = 0.0;
        for (int t = 0; t < n; ++t)
            before += re[t] * re[t] + im[t] * im[t];
        f.forward (re.data (), im.data ());
        double after = 0.0;
        for (int k = 0; k < n; ++k)
            after += re[k] * re[k] + im[k] * im[k];
        CHECK (after / n == doctest::Approx (before).epsilon (1e-12));
    }
}

TEST_CASE ("fft: forward allocates nothing")
{
    Fft f;
    REQUIRE (f.prepare (2048));
    std::vector<double> re = randomSignal (5, 2048), im = randomSignal (6, 2048);
    const long long before = gAllocations.load ();
    for (int i = 0; i < 10; ++i)
        f.forward (re.data (), im.data ());
    CHECK (gAllocations.load () == before);
}

TEST_CASE_TEMPLATE ("fast fft: the same as the plain one, at every length and with every processor", Real, double, float)
{
    const double rounding = sizeof (Real) == 8 ? 1e-14 : 3e-6;
    for (const bool plain : {false, true})
        for (int n = 8; n <= 65536; n *= 2)
        {
            CAPTURE (n);
            Fft slow;
            MixDome::FastFftOf<Real> fast;
            REQUIRE (slow.prepare (n));
            REQUIRE (fast.prepare (n, plain));
            CHECK (fast.size () == n);
            CHECK (fast.fast () == (!plain && n >= 32 && MixDome::Gram::haveAvx2 ()));
            for (int again = 0; again < 2; ++again) // its own room is used over
            {
                std::vector<double> re = randomSignal (7 + again, n), im = randomSignal (8 + again, n);
                std::vector<Real> re2, im2;
                for (size_t k = 0; k < re.size (); ++k)
                {
                    re2.push_back (static_cast<Real> (re[k]));
                    im2.push_back (static_cast<Real> (im[k]));
                    re[k] = re2[k];
                    im[k] = im2[k];
                }
                slow.forward (re.data (), im.data ());
                fast.forward (re2.data (), im2.data ());
                double worst = 0.0, off = 0.0, all = 0.0;
                for (size_t k = 0; k < re.size (); ++k)
                {
                    const double a = re[k] - re2[k], b = im[k] - im2[k];
                    worst = std::max ({worst, std::fabs (a), std::fabs (b)});
                    off += a * a + b * b;
                    all += re[k] * re[k] + im[k] * im[k];
                }
                CHECK (worst < rounding * std::sqrt (all / n));
                CHECK (off < (sizeof (Real) == 8 ? 1e-29 : 1e-13) * all); // -130 dB in single precision
            }
        }
    MixDome::FastFftOf<Real> fast;
    for (int n : {0, 4, 100, 131072})
    {
        CHECK_FALSE (fast.prepare (n));
        CHECK (fast.size () == 0);
        CHECK_FALSE (fast.fast ());
    }
}
