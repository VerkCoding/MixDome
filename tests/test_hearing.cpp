// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The Hearing model (core/hearing) on cases with known answers: the ERB scale, the sone, loudness
// growth, the equal-loudness contours of ISO 226:2003, partial loudness at its limits, and where
// a sound's loudness is centred.

#include "doctest/doctest.h"

#include "core/hearing/hearing.h"
#include "test_support.h"

#include <array>
#include <cmath>
#include <vector>

namespace H = MixDome::Hearing;

namespace {

using Pattern = std::array<double, H::kGrid>;

struct Tone
{
    double hz, db;
};

// specific loudness in quiet, and the excitation, of tones at the listener
struct Sound
{
    Pattern e {}, n {};
};

Sound hear (const std::vector<Tone>& tones)
{
    std::vector<double> hz, power;
    for (const Tone& t : tones)
    {
        hz.push_back (t.hz);
        power.push_back (std::pow (10.0, t.db / 10.0));
    }
    H::Ear ear;
    ear.setComponents (hz.data (), static_cast<int> (hz.size ()));
    std::vector<float> scratch (static_cast<size_t> (ear.scratchFloats ()));
    Sound s;
    ear.excitation (power.data (), scratch.data (), s.e.data ());
    H::specificLoudness (s.e.data (), s.n.data ());
    return s;
}

double sone (double hz, double db) { return H::loudness (hear ({{hz, db}}).n.data ()); }

// the level of a tone at hz as loud as a 1 kHz tone at `phon` dB
double equalLevel (double hz, double phon)
{
    const double want = sone (1000.0, phon);
    double lo = -20.0, hi = 140.0;
    for (int i = 0; i < 60; ++i)
    {
        const double mid = 0.5 * (lo + hi);
        (sone (hz, mid) < want ? lo : hi) = mid;
    }
    return 0.5 * (lo + hi);
}

// ISO 226:2003, its parameters as published (Suzuki and Takeshima 2004)
struct Iso226Row
{
    double hz, af, lu, tf;
};
constexpr Iso226Row kIso226[] = {
    {20, 0.532, -31.6, 78.5}, {25, 0.506, -27.2, 68.7}, {31.5, 0.480, -23.0, 59.5}, {40, 0.455, -19.1, 51.1},
    {50, 0.432, -15.9, 44.0}, {63, 0.409, -13.0, 37.5}, {80, 0.387, -10.3, 31.5}, {100, 0.367, -8.1, 26.5},
    {125, 0.349, -6.2, 22.1}, {160, 0.330, -4.5, 17.9}, {200, 0.315, -3.1, 14.4}, {250, 0.301, -2.0, 11.4},
    {315, 0.288, -1.1, 8.6}, {400, 0.276, -0.4, 6.2}, {500, 0.267, 0.0, 4.4}, {630, 0.259, 0.3, 3.0},
    {800, 0.253, 0.5, 2.2}, {1000, 0.250, 0.0, 2.4}, {1250, 0.246, -2.7, 3.5}, {1600, 0.244, -4.1, 1.7},
    {2000, 0.243, -1.0, -1.3}, {2500, 0.243, 1.7, -4.2}, {3150, 0.243, 2.5, -6.0}, {4000, 0.242, 1.2, -5.4},
    {5000, 0.242, -2.1, -1.5}, {6300, 0.245, -7.1, 6.0}, {8000, 0.254, -11.2, 12.6}, {10000, 0.271, -10.7, 13.9},
    {12500, 0.301, -3.1, 12.3}};

double iso226 (double hz, double phon)
{
    for (const Iso226Row& r : kIso226)
        if (r.hz == hz)
        {
            const double af = 4.47e-3 * (std::pow (10.0, 0.025 * phon) - 1.15) +
                              std::pow (0.4 * std::pow (10.0, (r.tf + r.lu) / 10.0 - 9.0), r.af);
            return 10.0 / r.af * std::log10 (af) - r.lu + 94.0;
        }
    FAIL ("no ISO 226 row for ", hz);
    return 0.0;
}

Pattern flat (double db)
{
    Pattern p;
    p.fill (std::pow (10.0, db / 10.0));
    return p;
}

} // namespace

TEST_CASE ("hearing: the ERB scale (ANSI S3.4-2007)")
{
    CHECK (H::erbHz (1000.0) == doctest::Approx (132.44).epsilon (1e-4));
    CHECK (H::camOf (1000.0) == doctest::Approx (15.593).epsilon (1e-4));
    for (double hz : {20.0, 100.0, 1000.0, 15000.0})
        CHECK (H::hzOf (H::camOf (hz)) == doctest::Approx (hz).epsilon (1e-9));
    CHECK (H::gridHz (0) == doctest::Approx (47.5).epsilon (0.01));
    CHECK (H::gridHz (H::kGrid - 1) == doctest::Approx (15083.0).epsilon (0.01));
    CHECK (H::earGainDb (1000.0) == doctest::Approx (0.0));
    CHECK (H::earGainDb (3000.0) == doctest::Approx (8.0));
}

TEST_CASE ("hearing: a 1 kHz tone at 40 dB SPL is 1 sone")
{
    CHECK (sone (1000.0, 40.0) == doctest::Approx (1.0).epsilon (0.05));
}

TEST_CASE ("hearing: each 10 dB about doubles the loudness from 40 to 90 dB SPL")
{
    for (double db = 40.0; db < 90.0; db += 10.0)
    {
        const double r = sone (1000.0, db + 10.0) / sone (1000.0, db);
        INFO ("from ", db, " dB: x", r);
        CHECK (r >= 1.8);
        CHECK (r <= 2.2);
    }
}

// The model's own equal-loudness levels, as the Python port of the Cambridge model gives them too
// (to 0.01 dB): within 4 dB of ISO 226:2003, except at 2 to 4 kHz, where the model keeps at every level
// the extra sensitivity the threshold has there (ISO 226's contours lose some of it): up to 5.6 dB at
// 4 kHz, 70 phon. The contours' own data scatter by 5 to 6 dB (Suzuki and others 2024).
TEST_CASE ("hearing: equal loudness within 6 dB of ISO 226:2003 from 50 Hz to 8 kHz")
{
    for (double phon : {40.0, 70.0})
        for (double hz : {50.0, 100.0, 200.0, 500.0, 2000.0, 4000.0, 8000.0})
        {
            const double model = equalLevel (hz, phon), iso = iso226 (hz, phon);
            INFO (hz, " Hz at ", phon, " phon: model ", model, " dB, ISO 226 ", iso, " dB");
            CHECK (std::abs (model - iso) <= 6.0);
        }
}

TEST_CASE ("hearing: the excitation, its weights in single precision, agrees with the exact filters")
{
    // components a sixth of an octave apart, at levels that make the lower slopes flatten
    std::vector<double> hz, power;
    Test::Noise g (7);
    for (double f = 40.0; f < 16000.0; f *= std::pow (2.0, 1.0 / 6.0))
    {
        hz.push_back (f);
        power.push_back (std::pow (10.0, (50.0 + 30.0 * g.next ()) / 10.0));
    }
    const int n = static_cast<int> (hz.size ());
    H::Ear ear;
    ear.setComponents (hz.data (), n);
    std::vector<float> scratch (static_cast<size_t> (ear.scratchFloats ()));
    Pattern e {};
    ear.excitation (power.data (), scratch.data (), e.data ());

    // the same, every weight from its formula
    auto p = [] (double f) { return 4.0 * f / H::erbHz (f); };
    auto w = [] (double u) { return (1.0 + u) * std::exp (-u); };
    std::vector<double> in (hz.size ()), x (hz.size ());
    for (int j = 0; j < n; ++j)
        in[static_cast<size_t> (j)] = power[static_cast<size_t> (j)] * std::pow (10.0, H::earGainDb (hz[static_cast<size_t> (j)]) / 10.0);
    for (int j = 0; j < n; ++j)
    {
        double sum = 0.0;
        for (int m = 0; m < n; ++m)
        {
            const double gg = (hz[static_cast<size_t> (m)] - hz[static_cast<size_t> (j)]) / hz[static_cast<size_t> (j)];
            if (gg <= 4.0)
                sum += w (p (hz[static_cast<size_t> (j)]) * std::abs (gg)) * in[static_cast<size_t> (m)];
        }
        x[static_cast<size_t> (j)] = 10.0 * std::log10 (sum);
    }
    double worst = 0.0;
    for (int i = 0; i < H::kGrid; ++i)
    {
        const double fc = H::gridHz (i), pu = p (fc);
        double sum = 0.0;
        for (int j = 0; j < n; ++j)
        {
            const double gg = (hz[static_cast<size_t> (j)] - fc) / fc;
            if (gg < 0.0)
            {
                const double pl = std::max (0.1, pu - 0.35 * (pu / p (1000.0)) * (x[static_cast<size_t> (j)] - 51.0));
                sum += w (pl * -gg) * in[static_cast<size_t> (j)];
            }
            else if (gg <= 4.0)
                sum += w (pu * gg) * in[static_cast<size_t> (j)];
        }
        worst = std::max (worst, std::abs (10.0 * std::log10 (e[static_cast<size_t> (i)] / sum)));
    }
    INFO ("worst difference ", worst, " dB");
    CHECK (worst < 0.01);
}

TEST_CASE ("hearing: partial loudness at its limits (Moore, Glasberg and Baer 1997)")
{
    Pattern quietAlone {}, part {};
    // from 500 Hz up, where the detection efficiency K is near its high-frequency value
    const int from = static_cast<int> (std::ceil ((H::camOf (500.0) - H::kCamLow) / H::kCamStep));
    for (double rest : {40.0, 60.0, 80.0})
    {
        for (double over : {-20.0, 20.0})
        {
            const Pattern sig = flat (rest + over);
            Pattern total = flat (rest);
            for (size_t i = 0; i < total.size (); ++i)
                total[i] += sig[i];
            H::specificLoudness (sig.data (), quietAlone.data ());
            H::partialSpecificLoudness (sig.data (), total.data (), part.data ());
            for (int i = from; i < H::kGrid; ++i)
            {
                const double share = part[static_cast<size_t> (i)] / quietAlone[static_cast<size_t> (i)];
                INFO ("rest ", rest, " dB, signal ", over, " dB from it, at ", H::gridHz (i), " Hz: ", share);
                if (over < 0.0)
                    CHECK (share < 0.05);
                else
                    CHECK (share > 0.9);
            }
        }
    }
    // a rest far under the threshold in quiet changes nothing
    const Pattern sig = flat (50.0), rest = flat (-30.0);
    Pattern total = sig;
    for (size_t i = 0; i < total.size (); ++i)
        total[i] += rest[i];
    H::specificLoudness (sig.data (), quietAlone.data ());
    H::partialSpecificLoudness (sig.data (), total.data (), part.data ());
    for (int i = 0; i < H::kGrid; ++i)
        CHECK (part[static_cast<size_t> (i)] == doctest::Approx (quietAlone[static_cast<size_t> (i)]).epsilon (0.01));
}

TEST_CASE ("hearing: partial loudness is continuous at the masked threshold")
{
    // just under and just over E_THRN = K E_rest + E_THRQ, 1 kHz up (K = -3 dB)
    const Pattern rest = flat (60.0);
    const double k = std::pow (10.0, -0.3);
    for (int i = static_cast<int> ((H::camOf (1000.0) - H::kCamLow) / H::kCamStep) + 1; i < H::kGrid; i += 10)
    {
        const double thr = std::pow (10.0, H::thresholdExcitationDb (H::gridHz (i)) / 10.0);
        const double at = k * rest[0] + thr;
        double v[2];
        for (int side = 0; side < 2; ++side)
        {
            Pattern sig {}, total = rest, n {};
            sig.fill (at * (side == 0 ? 0.999999 : 1.000001));
            for (size_t m = 0; m < total.size (); ++m)
                total[m] += sig[m];
            H::partialSpecificLoudness (sig.data (), total.data (), n.data ());
            v[side] = n[static_cast<size_t> (i)];
        }
        CHECK (v[0] == doctest::Approx (v[1]).epsilon (1e-3));
    }
}

TEST_CASE ("hearing: where a sound's loudness is centred")
{
    // a tone at 60 dB SPL: a little above its own frequency, as the excitation spreads upward
    // (0.75 Cam at 4 kHz, as the Python port of the Cambridge model has it too)
    for (double hz : {250.0, 1000.0, 4000.0})
    {
        const Sound s = hear ({{hz, 60.0}});
        const H::Heard h = H::summarise (s.n.data (), s.n.data ());
        INFO (hz, " Hz: centred at ", h.centreHz, " Hz, quarter points ", h.lowHz, " and ", h.highHz);
        CHECK (H::camOf (h.centreHz) - H::camOf (hz) >= 0.0);
        CHECK (H::camOf (h.centreHz) - H::camOf (hz) <= 1.0);
        CHECK (h.lowHz < h.centreHz);
        CHECK (h.highHz > h.centreHz);
        CHECK (h.sone == doctest::Approx (h.alone));
    }
    // two tones equally loud on their own: midway between them in Cams
    const double lowDb = 60.0;
    const double want = sone (250.0, lowDb);
    double lo = 20.0, hi = 100.0;
    for (int i = 0; i < 60; ++i)
    {
        const double mid = 0.5 * (lo + hi);
        (sone (4000.0, mid) < want ? lo : hi) = mid;
    }
    const Sound both = hear ({{250.0, lowDb}, {4000.0, 0.5 * (lo + hi)}});
    const H::Heard h = H::summarise (both.n.data (), both.n.data ());
    const double middle = 0.5 * (H::camOf (250.0) + H::camOf (4000.0));
    INFO ("centred at ", H::camOf (h.centreHz), " Cams, midway ", middle);
    CHECK (std::abs (H::camOf (h.centreHz) - middle) <= 0.5);
    // the octave strip holds the whole loudness
    double strip = 0.0;
    for (float v : h.octave)
        strip += v;
    CHECK (strip == doctest::Approx (h.sone).epsilon (1e-5));
}

TEST_CASE ("hearing: no sound, no centre")
{
    const Pattern none {};
    const H::Heard h = H::summarise (none.data (), none.data ());
    CHECK (h.sone == 0.0);
    CHECK (h.centreHz == 0.0);
}

TEST_CASE ("hearing: the listening level's calibration (K-20)")
{
    // pink noise at -20 dBFS RMS (a full-scale sine 0 dB): a mean square of 0.005, heard at 83 dB SPL
    CHECK (10.0 * std::log10 (H::powerAt (0.005, 83.0)) == doctest::Approx (83.0));
    CHECK (10.0 * std::log10 (H::powerAt (0.5, 73.0)) == doctest::Approx (93.0));
}

TEST_CASE ("hearing: no allocation once the components are set")
{
    std::vector<double> hz {100.0, 1000.0, 5000.0}, power {1e5, 1e6, 1e4};
    H::Ear ear;
    ear.setComponents (hz.data (), 3);
    std::vector<float> scratch (static_cast<size_t> (ear.scratchFloats ()));
    Pattern e {}, n {}, part {};
    ear.excitation (power.data (), scratch.data (), e.data ()); // the grid's values made once
    H::specificLoudness (e.data (), n.data ());
    const long long before = gAllocations.load ();
    for (int r = 0; r < 10; ++r)
    {
        ear.excitation (power.data (), scratch.data (), e.data ());
        H::specificLoudness (e.data (), n.data ());
        H::partialSpecificLoudness (e.data (), e.data (), part.data ());
        (void) H::summarise (part.data (), n.data ());
    }
    CHECK (gAllocations.load () == before);
}
