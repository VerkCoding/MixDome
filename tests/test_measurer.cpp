// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The measurer on signals whose answers are known by arithmetic (the self-tests of the
// Python reference among them), and its behaviour as a host drives it.

#include "doctest/doctest.h"

#include "core/measure/measurer.h"
#include "core/measure/silence.h"
#include "record_ring.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

using namespace MixDome;

static_assert (sizeof (HopRecord) == 64, "HopRecord has no padding");
static_assert (sizeof (BandStats) == 72, "BandStats has no padding");
static_assert (sizeof (FrameRecord) == 48 + kBands * 72 + kMaxSentBins * 16, "FrameRecord has no padding");

namespace {

struct Totals
{
    double pL = 0, pR = 0, c = 0, mL = 0, mR = 0, mC = 0, kL = 0, kR = 0, kC = 0;
};

Totals totals (const FrameRecord& f)
{
    Totals t;
    for (const BandStats& s : f.bands)
    {
        t.pL += s.pL;
        t.pR += s.pR;
        t.c += s.c;
        t.mL += s.mL;
        t.mR += s.mR;
        t.mC += s.mC;
        t.kL += s.kL;
        t.kR += s.kR;
        t.kC += s.kC;
    }
    return t;
}

double azimuthDeg (double powerL, double powerR)
{
    const double l = std::sqrt (powerL), r = std::sqrt (powerR);
    return std::atan ((r - l) / (r + l) * std::tan (30.0 * Test::kPi / 180.0)) * 180.0 / Test::kPi;
}

} // namespace

TEST_CASE ("measurer: the frame length per sample rate")
{
    CHECK (frameSizeFor (44100) == 2048);
    CHECK (frameSizeFor (48000) == 2048);
    CHECK (frameSizeFor (88200) == 4096);
    CHECK (frameSizeFor (96000) == 4096);
    CHECK (frameSizeFor (192000) == 8192);
}

TEST_CASE ("measurer: the bins sent at every rate fit the record")
{
    Measurer m;
    CHECK_FALSE (m.prepare (0.0));
    CHECK_FALSE (m.prepare (-48000.0));
    CHECK_FALSE (m.prepared ());

    REQUIRE (m.prepare (48000.0));
    CHECK (m.frameSize () == 2048);
    CHECK (m.hopSize () == 960);
    CHECK (m.firstBin () == 1);
    CHECK (m.lastBin () == 853);
    CHECK (m.sentBins () == 427);

    REQUIRE (m.prepare (44100.0));
    CHECK (m.hopSize () == 882);
    CHECK (m.sentBins () == 464);

    for (double sr : {8000.0, 11025.0, 22050.0, 32000.0, 44100.0, 48000.0, 64000.0, 72000.0, 72001.0, 88200.0, 96000.0,
                      144001.0, 176400.0, 192000.0, 352800.0, 384000.0})
    {
        REQUIRE (m.prepare (sr));
        const double df = sr / m.frameSize ();
        CHECK (m.firstBin () * df >= 20.0);
        CHECK ((m.firstBin () - 1) * df < 20.0);
        CHECK (m.lastBin () * df < 20000.0);
        CHECK (m.lastBin () <= m.frameSize () / 2);
        CHECK (m.sentBins () == (m.lastBin () - m.firstBin ()) / 2 + 1); // nothing cut off
        CHECK (m.sentBins () <= kMaxSentBins);
    }
}

TEST_CASE ("measurer: K-weighting")
{
    // BS.1770: a 997 Hz sine at full scale reads -3.01 LKFS, so the curve is +0.691 dB there.
    CHECK (10.0 * std::log10 (kWeightPower (997.0)) == doctest::Approx (0.691).epsilon (0.01));
    CHECK (kWeightPower (30.0) < kWeightPower (100.0));     // the high-pass
    CHECK (kWeightPower (100.0) < kWeightPower (1000.0));
    CHECK (kWeightPower (1000.0) < kWeightPower (10000.0)); // the shelf
    CHECK (10.0 * std::log10 (kWeightPower (10000.0)) == doctest::Approx (4.0).epsilon (0.05));
}

TEST_CASE ("measurer: a 1 kHz sine")
{
    const double sr = 48000.0;
    const std::vector<float> s = Test::sine (sr, 1000.0, 0.5, 4 * 48000);
    Measurer m;
    REQUIRE (m.prepare (sr));
    Test::KeepAll out;
    Test::feed (m, out, s, s, 512);
    REQUIRE (out.frames.size () == 4 * 48000 / 2048);

    for (const FrameRecord& f : out.frames)
    {
        const Totals t = totals (f);
        // its centroid, through a Hann window, within 0.5 %
        const double centroid = std::pow (2.0, (t.mL + t.mR) / (t.pL + t.pR));
        CHECK (centroid == doctest::Approx (1000.0).epsilon (0.005));
        // all of it in the band 640 to 1280 Hz
        CHECK (f.bands[4].pL / t.pL > 0.9999);
        // left = right: equal powers, cross power equal to them
        CHECK (t.pR == doctest::Approx (t.pL).epsilon (1e-12));
        CHECK (t.c == doctest::Approx (t.pL).epsilon (1e-12));
        CHECK (t.mC == doctest::Approx (t.mL).epsilon (1e-12));
        CHECK (t.kC == doctest::Approx (t.kL).epsilon (1e-12));
        // K-weighted: the curve near 1 kHz
        CHECK (10.0 * std::log10 (t.kL / t.pL) == doctest::Approx (0.69).epsilon (0.03));
    }

    // Parseval: the bins from 20 Hz to 20 kHz hold the windowed frame's energy
    const FrameRecord& f = out.frames[1];
    double energy = 0.0;
    for (int i = 0; i < 2048; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * Test::kPi * i / 2047.0);
        const double v = w * s[static_cast<size_t> (2048 + i)];
        energy += v * v;
    }
    CHECK (totals (f).pL * 2.0 / 2048.0 == doctest::Approx (energy).epsilon (1e-6));
}

TEST_CASE ("measurer: the sent bins are the spectrum's, the two halves in turn")
{
    // A sine exactly on bin 65 of a 2048-sample frame at 48 kHz: an odd bin, sent as number 32 by
    // the even frames (bins 1, 3, ...); the odd frames send bins 2, 4, ... (its neighbours).
    const double sr = 48000.0, hz = 65.0 * 48000.0 / 2048.0;
    const std::vector<float> s = Test::sine (sr, hz, 0.25, 2 * 2048);
    const std::vector<float> zero (s.size (), 0.0f);
    Measurer m;
    REQUIRE (m.prepare (sr));
    Test::KeepAll out;
    Test::feed (m, out, s, zero, 256);
    REQUIRE (out.frames.size () == 2);
    const FrameRecord& f = out.frames[0];
    CHECK (f.firstBin == 1);
    CHECK (f.binStep == 2);
    CHECK (f.binCount == 427);
    // Hann: the bin holds amplitude x N / 4, its neighbours half of that, two bins away nothing
    const double peak = std::hypot (f.bins[32][0], f.bins[32][1]);
    CHECK (peak == doctest::Approx (0.25 * 2048.0 / 4.0).epsilon (2e-3));
    CHECK (std::hypot (f.bins[31][0], f.bins[31][1]) < peak * 1e-3);
    CHECK (std::hypot (f.bins[33][0], f.bins[33][1]) < peak * 1e-3);
    // the right channel is silent
    CHECK (std::hypot (f.bins[32][2], f.bins[32][3]) < peak * 1e-6);
    CHECK (totals (f).pR < totals (f).pL * 1e-12);
    CHECK ((f.flags & kFlagOtherHalf) == 0);

    // the next frame, odd on the grid: the other half, bins 64 and 66 (half the peak) as 31 and
    // 32; its last slot (bin 854, past 20 kHz) zero; the bands' sums from every bin, as before
    const FrameRecord& g = out.frames[1];
    CHECK ((g.flags & kFlagOtherHalf) != 0);
    CHECK (g.firstBin == 2);
    CHECK (g.binCount == 427);
    CHECK (std::hypot (g.bins[31][0], g.bins[31][1]) == doctest::Approx (peak / 2.0).epsilon (5e-3));
    CHECK (std::hypot (g.bins[32][0], g.bins[32][1]) == doctest::Approx (peak / 2.0).epsilon (5e-3));
    CHECK (std::hypot (g.bins[30][0], g.bins[30][1]) < peak * 1e-3);
    CHECK (g.bins[426][0] == 0.0f);
    CHECK (g.bins[426][3] == 0.0f);
    CHECK (totals (g).pL == doctest::Approx (totals (f).pL).epsilon (1e-6));
}

TEST_CASE ("measurer: the half follows the frame grid, the Node's offset taken off")
{
    // with an offset of -3 samples, the frame at position 2048 - 3 is index 1 on the grid: the
    // other half, as the mix's frame at 2048 (the same moment) is
    const double sr = 48000.0;
    const std::vector<float> s = Test::noise (7, 0.25, 4 * 2048);
    Measurer m;
    REQUIRE (m.prepare (sr));
    m.setFrameOffset (-3);
    Test::KeepAll out;
    Test::feed (m, out, s, s, 512);
    REQUIRE (out.frames.size () >= 3);
    for (const FrameRecord& f : out.frames)
    {
        CAPTURE (f.position);
        const int64_t index = (f.position + 3) / 2048;
        CHECK ((f.position + 3) % 2048 == 0);
        CHECK (((f.flags & kFlagOtherHalf) != 0) == ((index & 1) == 1));
        CHECK (f.firstBin == 1u + static_cast<uint32_t> (index & 1));
    }
}

TEST_CASE ("measurer: prepared again, the frame offset stays until the Stage moves it")
{
    // a host that sets processing up again (setupProcessing) while the Stage holds the offset it
    // last wrote: the frames stay on its grid, at the same rate and at another (the Stage sets
    // the offset to 0 itself when it sees the other rate's frames)
    const std::vector<float> s = Test::noise (8, 0.25, 6 * 4096);
    Measurer m;
    REQUIRE (m.prepare (48000.0));
    m.setFrameOffset (100);
    for (const double sr : {48000.0, 48000.0, 96000.0})
    {
        CAPTURE (sr);
        REQUIRE (m.prepare (sr));
        const int64_t n = m.frameSize ();
        Test::KeepAll out;
        Test::feed (m, out, s, s, 512, 7000);
        REQUIRE (out.frames.size () >= 3);
        for (const FrameRecord& f : out.frames)
        {
            CAPTURE (f.position);
            CHECK ((f.position - 100) % n == 0);
            CHECK (((f.flags & kFlagOtherHalf) != 0) == ((((f.position - 100) / n) & 1) == 1));
        }
    }
}

TEST_CASE ("measurer: panned noise and its azimuth")
{
    // REAPER's -3 dB balance law at pan +0.5
    const double t = (0.5 + 1.0) * Test::kPi / 4.0, gl = std::cos (t), gr = std::sin (t);
    const std::vector<float> w = Test::noise (1, 0.5, 4 * 48000);
    std::vector<float> l (w.size ()), r (w.size ());
    for (size_t i = 0; i < w.size (); ++i)
    {
        l[i] = static_cast<float> (w[i] * gl);
        r[i] = static_cast<float> (w[i] * gr);
    }
    Measurer m;
    REQUIRE (m.prepare (48000.0));
    Test::KeepAll out;
    Test::feed (m, out, l, r, 480);
    REQUIRE (out.hops.size () == 200);
    double sLL = 0, sRR = 0;
    for (const HopRecord& h : out.hops)
    {
        CHECK (h.frames == 960);
        sLL += h.sumLL;
        sRR += h.sumRR;
    }
    CHECK (azimuthDeg (sLL, sRR) == doctest::Approx (azimuthDeg (gl * gl, gr * gr)).epsilon (1e-4));
}

TEST_CASE ("measurer: L = -R")
{
    const std::vector<float> w = Test::noise (2, 0.5, 48000);
    std::vector<float> minus (w.size ());
    for (size_t i = 0; i < w.size (); ++i)
        minus[i] = -w[i];
    Measurer m;
    REQUIRE (m.prepare (48000.0));
    Test::KeepAll out;
    Test::feed (m, out, w, minus, 512);
    double sLL = 0, sRR = 0, sLR = 0;
    for (const HopRecord& h : out.hops)
    {
        sLL += h.sumLL;
        sRR += h.sumRR;
        sLR += h.sumLR;
    }
    CHECK (sLR / std::sqrt (sLL * sRR) == doctest::Approx (-1.0).epsilon (1e-12)); // width 200 %
    for (const FrameRecord& f : out.frames)
    {
        CHECK (totals (f).c == doctest::Approx (-totals (f).pL).epsilon (1e-9));
        CHECK (totals (f).kC == doctest::Approx (-totals (f).kL).epsilon (1e-9));
    }
}

TEST_CASE ("measurer: the same records whatever the block size")
{
    const int samples = 3 * 48000 + 777;
    std::vector<float> l = Test::noise (3, 0.3, samples), r = Test::noise (4, 0.2, samples);
    const std::vector<float> tone = Test::sine (48000.0, 220.0, 0.4, samples);
    for (int i = 0; i < samples; ++i)
        l[static_cast<size_t> (i)] += tone[static_cast<size_t> (i)];

    Measurer m;
    REQUIRE (m.prepare (48000.0));
    Test::KeepAll first;
    Test::feed (m, first, l, r, 512, 12345);
    REQUIRE (first.hops.size () > 100);
    REQUIRE (first.frames.size () > 60);

    for (int block : {1, 17, 32, 480, 1024, 4096})
    {
        REQUIRE (m.prepare (48000.0));
        Test::KeepAll again;
        Test::feed (m, again, l, r, block, 12345);
        CHECK_MESSAGE (again.sameAs (first), "block size ", block);
    }

    // block sizes that change from call to call
    REQUIRE (m.prepare (48000.0));
    Test::KeepAll ragged;
    Test::Noise g (9);
    for (int i = 0; i < samples;)
    {
        const int n = std::min (samples - i, 1 + static_cast<int> ((g.next () + 1.0f) * 1500.0f));
        Measurer::Block b;
        b.position = 12345 + i;
        b.playing = true;
        m.process (l.data () + i, r.data () + i, n, b, ragged);
        i += n;
    }
    CHECK (ragged.sameAs (first));
}

TEST_CASE ("measurer: float and double input give the same records")
{
    const std::vector<float> l = Test::noise (5, 0.5, 48000), r = Test::noise (6, 0.5, 48000);
    const std::vector<double> ld (l.begin (), l.end ()), rd (r.begin (), r.end ());
    Measurer m;
    REQUIRE (m.prepare (48000.0));
    Test::KeepAll a, b;
    Test::feed (m, a, l, r, 256);
    REQUIRE (m.prepare (48000.0));
    for (int i = 0; i < 48000; i += 256)
    {
        Measurer::Block blk;
        blk.position = i;
        blk.playing = true;
        m.process (ld.data () + i, rd.data () + i, std::min (256, 48000 - i), blk, b);
    }
    CHECK (a.sameAs (b));
}

TEST_CASE ("measurer: hops and frames sit on the timeline")
{
    const std::vector<float> w = Test::noise (7, 0.5, 20000);
    Measurer m;
    REQUIRE (m.prepare (48000.0));

    SUBCASE ("starting between grid points")
    {
        Test::KeepAll out;
        Test::feed (m, out, w, w, 300, 1000);
        REQUIRE (out.hops.size () >= 3);
        CHECK (out.hops[0].position == 1000);
        CHECK (out.hops[0].frames == 920); // up to 1920 = 2 x 960
        CHECK ((out.hops[0].flags & kFlagAfterJump) != 0);
        CHECK ((out.hops[0].flags & kFlagPlaying) != 0);
        CHECK (out.hops[1].position == 1920);
        CHECK (out.hops[1].frames == 960);
        CHECK ((out.hops[1].flags & kFlagAfterJump) == 0);
        REQUIRE (out.frames.size () >= 2);
        CHECK (out.frames[0].position == 2048); // the first frame boundary after 1000
        CHECK ((out.frames[0].flags & kFlagAfterJump) != 0);
        CHECK (out.frames[1].position == 4096);
        CHECK ((out.frames[1].flags & kFlagAfterJump) == 0);
        CHECK (out.frames[0].running == 1048);
    }
    SUBCASE ("starting before zero")
    {
        Test::KeepAll out;
        Test::feed (m, out, w, w, 300, -100);
        REQUIRE (out.hops.size () >= 2);
        CHECK (out.hops[0].position == -100);
        CHECK (out.hops[0].frames == 100);
        CHECK (out.hops[1].position == 0);
        REQUIRE (out.frames.size () >= 1);
        CHECK (out.frames[0].position == 0);
    }
    SUBCASE ("a jump drops the frame being gathered")
    {
        Test::KeepAll out;
        Measurer::Block b;
        b.playing = true;
        b.position = 0;
        m.process (w.data (), w.data (), 3000, b, out); // one frame done, 952 samples into the next
        CHECK (out.frames.size () == 1);
        CHECK (out.hops.size () == 3);
        b.position = 96000; // a seek
        m.process (w.data (), w.data (), 5000, b, out);
        // the hop cut short by the seek, then whole hops from 96000
        REQUIRE (out.hops.size () == 3 + 1 + 5);
        CHECK (out.hops[3].position == 2880);
        CHECK (out.hops[3].frames == 120);
        CHECK (out.hops[4].position == 96000);
        CHECK ((out.hops[4].flags & kFlagAfterJump) != 0);
        // 96000 is no multiple of 2048: the next frame starts at 96256
        REQUIRE (out.frames.size () == 3);
        CHECK (out.frames[1].position == 96256);
        CHECK ((out.frames[1].flags & kFlagAfterJump) != 0);
        CHECK (out.frames[2].position == 98304);
    }
    SUBCASE ("the transport stopped: the timeline runs on")
    {
        Test::KeepAll out;
        Test::feed (m, out, w, w, 512, 777, false); // a position that does not move
        REQUIRE (out.frames.size () == 20000 / 2048);
        CHECK (out.frames[0].position == 0);
        CHECK (out.frames[1].position == 2048);
        CHECK ((out.frames[0].flags & kFlagPlaying) == 0);
        CHECK (out.hops[0].frames == 960);
        // playing on from where the timeline is: no jump
        const size_t frames = out.frames.size (), hops = out.hops.size ();
        Measurer::Block b;
        b.playing = true;
        b.position = 20000;
        m.process (w.data (), w.data (), 2048, b, out);
        CHECK (out.frames.size () == frames + 1);
        CHECK (out.hops.size () == hops + 2);
        CHECK ((out.frames.back ().flags & kFlagAfterJump) == 0);
        CHECK ((out.frames.back ().flags & kFlagPlaying) != 0);
    }
    SUBCASE ("a frame offset moves the grid")
    {
        m.setFrameOffset (100);
        Test::KeepAll out;
        Test::feed (m, out, w, w, 512);
        REQUIRE (out.frames.size () >= 2);
        CHECK (out.frames[0].position == 100);
        CHECK (out.frames[1].position == 2148);
        m.setFrameOffset (-3);
        const size_t before = out.frames.size ();
        Measurer::Block b;
        b.playing = true;
        b.position = 20000;
        m.process (w.data (), w.data (), 8000, b, out);
        REQUIRE (out.frames.size () > before);
        CHECK ((out.frames[before].position + 3) % 2048 == 0);
    }
}

TEST_CASE ("measurer: a host whose position does not follow the audio")
{
    const std::vector<float> w = Test::noise (31, 0.5, 4 * 48000);
    Measurer m;
    REQUIRE (m.prepare (48000.0));
    Test::KeepAll out;
    Measurer::Block b;
    b.playing = true;
    // play rate 1.5: every 64-sample block moves the position by 96
    int64_t pos = 1000;
    int fed = 0;
    for (int k = 0; k < 1500; ++k, fed += 64, pos += 96)
    {
        b.position = pos;
        m.process (w.data () + fed, w.data () + fed, 64, b, out);
    }
    // the position was given up after 8 such blocks: frames are written again, on the Node's own count
    REQUIRE (out.frames.size () >= 40);
    CHECK ((out.frames.back ().flags & kFlagFreeTimeline) != 0);
    CHECK ((out.hops.back ().flags & kFlagFreeTimeline) != 0);
    CHECK (out.hops.back ().frames == 960);
    CHECK (out.frames[1].position - out.frames[0].position == 2048);
    // the first blocks were still taken as jumps
    CHECK ((out.hops[0].flags & kFlagFreeTimeline) == 0);

    // positions that follow each other again: trusted after one second of them
    const size_t before = out.frames.size ();
    pos = 480000;
    for (int k = 0; k < 900; ++k, fed += 64, pos += 64)
    {
        b.position = pos;
        m.process (w.data () + fed, w.data () + fed, 64, b, out);
    }
    REQUIRE (out.frames.size () > before);
    CHECK ((out.frames.back ().flags & kFlagFreeTimeline) == 0);
    CHECK (out.frames.back ().position % 2048 == 0);
    CHECK (out.frames.back ().position > 480000);

    // one jump alone (a seek) is a jump, not a reason to give the position up
    REQUIRE (m.prepare (48000.0));
    Test::KeepAll seek;
    b.position = 0;
    m.process (w.data (), w.data (), 4096, b, seek);
    b.position = 96000;
    m.process (w.data (), w.data (), 4096, b, seek);
    b.position = 96000 + 4096;
    m.process (w.data (), w.data (), 4096, b, seek);
    for (const HopRecord& h : seek.hops)
        CHECK ((h.flags & kFlagFreeTimeline) == 0);
    CHECK (seek.hops.back ().position >= 96000);
}

TEST_CASE ("measurer: silence, idle, empty blocks")
{
    Measurer m;
    REQUIRE (m.prepare (48000.0));
    const std::vector<float> zero (48000, 0.0f);
    const std::vector<float> w = Test::noise (8, 0.5, 48000);

    SUBCASE ("silence writes hops, flagged, and no frame")
    {
        Test::KeepAll out;
        Test::feed (m, out, zero, zero, 512);
        CHECK (out.frames.empty ());
        REQUIRE (out.hops.size () == 50);
        for (const HopRecord& h : out.hops)
            CHECK ((h.flags & kFlagSilent) != 0);
    }
    SUBCASE ("a frame under -100 dBFS is not written, one above is")
    {
        std::vector<float> quiet (4096, 0.0f);
        for (int i = 0; i < 2048; ++i)
            quiet[static_cast<size_t> (i)] = 0.5e-5f;           // first frame: under
        for (int i = 2048; i < 4096; ++i)
            quiet[static_cast<size_t> (i)] = (i & 1) ? 2.0e-5f : -2.0e-5f; // second: above
        Test::KeepAll out;
        Test::feed (m, out, quiet, quiet, 512);
        REQUIRE (out.frames.size () == 1);
        CHECK (out.frames[0].position == 2048);
    }
    SUBCASE ("idle: the same hops, no frame")
    {
        Test::KeepAll active, idle;
        Test::feed (m, active, w, w, 512);
        REQUIRE (m.prepare (48000.0));
        Test::feed (m, idle, w, w, 512, 0, true, true);
        CHECK (idle.frames.empty ());
        CHECK (active.frames.size () == 48000 / 2048);
        REQUIRE (idle.hops.size () == active.hops.size ());
        CHECK (std::memcmp (idle.hops.data (), active.hops.data (), idle.hops.size () * sizeof (HopRecord)) == 0);
    }
    SUBCASE ("blocks of no samples change nothing")
    {
        Test::KeepAll out;
        Measurer::Block b;
        b.playing = true;
        m.process (w.data (), w.data (), 0, b, out);
        m.process (w.data (), w.data (), -5, b, out);
        CHECK (out.hops.empty ());
        b.position = 0;
        m.process (w.data (), w.data (), 960, b, out);
        CHECK (out.hops.size () == 1);
        CHECK ((out.hops[0].flags & kFlagAfterJump) != 0);
    }
    SUBCASE ("a measurer that was never prepared does nothing")
    {
        Measurer raw;
        Test::KeepAll out;
        Measurer::Block b;
        raw.process (w.data (), w.data (), 512, b, out);
        CHECK (out.hops.empty ());
    }
    SUBCASE ("flags are carried")
    {
        Test::KeepAll out;
        Measurer::Block b;
        b.playing = true;
        b.flags = kFlagOffline | kFlagBypassed | kFlagMono | kFlagSilent; // the last is not the caller's to set
        m.process (w.data (), w.data (), 4096, b, out);
        REQUIRE (!out.hops.empty ());
        REQUIRE (!out.frames.empty ());
        const uint32_t want = kFlagOffline | kFlagBypassed | kFlagMono | kFlagPlaying | kFlagAfterJump;
        CHECK (out.hops[0].flags == want);
        CHECK (out.frames[0].flags == want);
        // a hop cut short by a jump keeps the flags of the blocks it was summed in
        const size_t hops = out.hops.size ();
        b.flags = 0;
        b.position = 600 * 960; // on the hop grid: these 64 samples close no hop
        m.process (w.data (), w.data (), 64, b, out);
        REQUIRE (out.hops.size () == hops + 1);
        CHECK (out.hops.back ().frames == 4096 % 960);
        CHECK ((out.hops.back ().flags & kFlagOffline) != 0);
    }
}

TEST_CASE ("measurer: processing allocates nothing")
{
    const std::vector<float> l = Test::noise (10, 0.5, 2 * 48000), r = Test::noise (11, 0.5, 2 * 48000);
    Measurer m;
    REQUIRE (m.prepare (48000.0));
    auto ring = std::make_unique<RecordRing> ();
    const long long before = gAllocations.load ();
    Test::feed (m, *ring, l, r, 64, 5000);
    Measurer::Block b;
    b.playing = true;
    b.position = 0; // a jump
    m.process (l.data (), r.data (), 4096, b, *ring);
    m.reset ();
    m.process (l.data (), r.data (), 4096, b, *ring);
    CHECK (gAllocations.load () == before);
    CHECK (ring->hopCount () > 100);
    CHECK (ring->frameCount () > 40);
}

TEST_CASE ("measurer: preparing for another rate leaves no bin behind")
{
    const std::vector<float> w = Test::noise (12, 0.5, 4096);
    Measurer m;
    REQUIRE (m.prepare (44100.0)); // 464 bins sent
    Test::KeepAll a;
    Test::feed (m, a, w, w, 512);
    REQUIRE (a.frames.size () == 2);
    CHECK (a.frames[0].binCount == 464);
    REQUIRE (m.prepare (48000.0)); // 427
    Test::KeepAll b;
    Test::feed (m, b, w, w, 512);
    REQUIRE (b.frames.size () == 2);
    CHECK (b.frames[0].binCount == 427);
    for (int i = 427; i < kMaxSentBins; ++i)
        for (int j = 0; j < 4; ++j)
            CHECK (b.frames[0].bins[i][j] == 0.0f);
}

TEST_CASE ("record ring: the newest records are held")
{
    auto ring = std::make_unique<RecordRing> ();
    HopRecord h {};
    for (int i = 0; i < 200; ++i)
    {
        h.position = i;
        ring->onHop (h);
    }
    CHECK (ring->hopCount () == 200);
    for (uint64_t i = 200 - RecordRing::kHops; i < 200; ++i)
        CHECK (ring->hop (i).position == static_cast<int64_t> (i));
    ring->clear ();
    CHECK (ring->hopCount () == 0);
    CHECK (ring->frameCount () == 0);
}

TEST_CASE ("silence: told from sound at every length and place")
{
    CHECK (isSilent (static_cast<const float*> (nullptr), 0));
    for (int n : {1, 2, 15, 16, 17, 31, 32, 33, 100, 512})
        for (int at = 0; at < n; ++at)
            for (const float v : {0.0f, -0.0f, 5.9e-8f, -5.9e-8f, 1e-40f, 5.9604645e-8f, -5.9604645e-8f, 1e-5f, -1.0f, std::numeric_limits<float>::infinity (), -std::numeric_limits<float>::infinity (),
                                  std::numeric_limits<float>::quiet_NaN (), -std::numeric_limits<float>::quiet_NaN ()})
            {
                std::vector<float> x (static_cast<size_t> (n), 0.0f);
                x[static_cast<size_t> (at)] = v;
                const bool quiet = std::fabs (v) < 1.0f / 16777216.0f; // no number is not
                const std::vector<double> wide (x.begin (), x.end ());
                if (isSilent (x.data (), n) != quiet || isSilentPlain (x.data (), n) != quiet || isSilent (wide.data (), n) != quiet)
                {
                    CAPTURE (n);
                    CAPTURE (at);
                    CAPTURE (v);
                    CHECK (false);
                }
            }
}

TEST_CASE ("measurer: asleep through silence, it writes what it would have written awake")
{
    // sound and zeros by turns, of lengths that end anywhere in a frame, a hop and a block
    const int total = 3 * 48000;
    std::vector<float> l = Test::noise (3, 0.4, total), r = Test::noise (4, 0.3, total);
    Test::Noise g (9);
    for (int i = 0; i < total;)
    {
        const int sound = 50 + static_cast<int> (2500.0 * (g.next () + 1.0)), none = 50 + static_cast<int> (4500.0 * (g.next () + 1.0));
        for (int k = i + sound; k < std::min (total, i + sound + none); ++k)
            l[static_cast<size_t> (k)] = r[static_cast<size_t> (k)] = 0.0f;
        i += sound + none;
    }
    const std::vector<double> l64 (l.begin (), l.end ()), r64 (r.begin (), r.end ());
    for (int block : {1, 32, 100, 512, 2048, 5000})
        for (const bool wide : {false, true})
        {
            CAPTURE (block);
            CAPTURE (wide);
            Test::KeepAll records[2];
            int slept = 0;
            for (const bool sleeps : {false, true})
            {
                Measurer m;
                REQUIRE (m.prepare (48000.0));
                int64_t jumped = 0;
                for (int i = 0, k = 0; i < total; i += block, ++k)
                {
                    const int n = std::min (block, total - i);
                    if (i / 20000 != (i - block) / 20000)
                        jumped += 777; // the host jumps
                    if (i / 33000 != (i - block) / 33000)
                        m.setFrameOffset (i % 1234);
                    Measurer::Block b;
                    b.position = i + jumped;
                    b.playing = i / 50000 != 1;
                    b.idle = i / 15000 == 5;
                    b.silent = sleeps && isSilent (l.data () + i, n) && isSilent (r.data () + i, n);
                    slept += b.silent;
                    if (wide)
                        m.process (l64.data () + i, r64.data () + i, n, b, records[sleeps]);
                    else
                        m.process (l.data () + i, r.data () + i, n, b, records[sleeps]);
                }
            }
            CHECK (slept > (block > 4000 ? 0 : 5));
            CHECK (records[0].frames.size () > 20);
            CHECK (records[0].sameAs (records[1])); // to the last bit
        }
}
