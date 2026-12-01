// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The Stage's analysis on made signals: Nodes and a Stage write into a link as the plug-ins
// do (measurer, heartbeat, config), the analyzer steps every 50 ms of audio, and the scene is
// held against answers known by arithmetic.

#include "doctest/doctest.h"

#include "core/hearing/hearing.h"
#include "core/link/labels.h"
#include "core/link/link.h"
#include "core/link/slot_io.h"
#include "core/measure/measurer.h"
#include "core/stage/analyzer.h"
#include "test_support.h"

#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace MixDome;

namespace {

struct Voice
{
    std::vector<float> l, r;
    Measurer measurer;
    SlotWriter writer;
    int slot = -1;
    double rate = 1.0; // how fast the host's position runs against the audio
};

struct Rig
{
    std::shared_ptr<Link> link;
    std::vector<std::unique_ptr<Voice>> nodes;
    Voice mix;
    std::unique_ptr<Analyzer> analyzer;
    int fed = 0;
    bool offline = false; // the host rendering: every block flagged so
    int stepEvery = 2400; // samples between the analyzer's steps (2400: as fast as playing)
    uint64_t stageToken = 0;

    explicit Rig (const char* what)
    {
        static int count = 0;
        std::string error;
        link = Link::open ("Local\\MixDome-test-stage-" + std::to_string (Os::currentProcessId ()) + "-" + what + "-" + std::to_string (++count), true, &error);
        REQUIRE_MESSAGE ((link != nullptr), error);
        analyzer = std::make_unique<Analyzer> (*link);
    }

    Voice& add (std::vector<float> l, std::vector<float> r)
    {
        nodes.push_back (std::make_unique<Voice> ());
        Voice& v = *nodes.back ();
        v.l = std::move (l);
        v.r = std::move (r);
        uint8_t id[16];
        Link::newId (id);
        v.slot = link->claimNode (Link::newToken (), id);
        REQUIRE (v.slot > 0);
        v.writer.bind (&link->slot (static_cast<uint32_t> (v.slot)));
        REQUIRE (v.measurer.prepare (48000.0));
        return v;
    }

    // The mix: the sum of the Nodes, or what the test gives.
    void stage (std::vector<float> l = {}, std::vector<float> r = {})
    {
        if (l.empty ())
        {
            l.assign (nodes[0]->l.size (), 0.0f);
            r.assign (nodes[0]->l.size (), 0.0f);
            for (const auto& v : nodes)
                for (size_t i = 0; i < l.size (); ++i)
                {
                    l[i] += v->l[i];
                    r[i] += v->r[i];
                }
        }
        mix.l = std::move (l);
        mix.r = std::move (r);
        uint8_t id[16];
        Link::newId (id);
        stageToken = Link::newToken ();
        mix.slot = link->claimStage (stageToken, id);
        REQUIRE (mix.slot == 0);
        mix.writer.bind (&link->slot (0));
        REQUIRE (mix.measurer.prepare (48000.0));
    }

    // The Stage removed and another added where the song is: slot 0 given back and claimed
    // again, a measurer started again and a new analyzer. The Nodes keep what they hold.
    void stageAgain ()
    {
        analyzer.reset ();
        link->release (0, stageToken);
        uint8_t id[16];
        Link::newId (id);
        stageToken = Link::newToken ();
        REQUIRE (link->claimStage (stageToken, id) == 0);
        mix.writer.bind (&link->slot (0));
        REQUIRE (mix.measurer.prepare (48000.0));
        analyzer = std::make_unique<Analyzer> (*link);
    }

    void feedOne (Voice& v, int n, bool isNode)
    {
        v.writer.beat ();
        ConfigBlock config;
        if (isNode && v.writer.takeConfig (config))
            v.measurer.setFrameOffset (config.frameOffset);
        Measurer::Block b;
        b.playing = true;
        b.position = static_cast<int64_t> (std::llround (fed * v.rate));
        b.flags = offline ? static_cast<uint32_t> (kFlagOffline) : 0u;
        v.measurer.process (v.l.data () + fed, v.r.data () + fed, n, b, v.writer);
    }

    // Plays `seconds` more of the signals in 480-sample blocks, the analyzer stepping every 50 ms
    // (every stepEvery samples).
    void play (double seconds)
    {
        const int end = std::min (static_cast<int> (mix.l.size ()), fed + static_cast<int> (seconds * 48000.0));
        while (fed + 480 <= end)
        {
            for (auto& v : nodes)
                feedOne (*v, 480, true);
            feedOne (mix, 480, false);
            fed += 480;
            if (fed % stepEvery == 0)
                analyzer->step (0.05);
        }
    }

    const ScenePart& part (int slot) const
    {
        const Scene& s = link->scene ();
        for (uint32_t i = 0; i < s.parts; ++i)
            if (static_cast<int> (s.part[i].slot) == slot)
                return s.part[i];
        FAIL ("slot not in the scene");
        return s.part[0];
    }
};

std::vector<float> scaled (const std::vector<float>& x, double g)
{
    std::vector<float> y (x.size ());
    for (size_t i = 0; i < x.size (); ++i)
        y[i] = static_cast<float> (x[i] * g);
    return y;
}

std::vector<float> delayed (const std::vector<float>& x, int by)
{
    std::vector<float> y (x.size (), 0.0f);
    for (size_t i = static_cast<size_t> (by); i < x.size (); ++i)
        y[i] = x[i - static_cast<size_t> (by)];
    return y;
}

const int kLen = 12 * 48000;

// What the ear makes of a tone of this power at the listener (core/hearing), as a single component.
Hearing::Heard toneHeard (double hz, double power)
{
    Hearing::Ear ear;
    ear.setComponents (&hz, 1);
    std::vector<float> scratch (static_cast<size_t> (ear.scratchFloats ()));
    std::vector<double> e (Hearing::kGrid), n (Hearing::kGrid);
    ear.excitation (&power, scratch.data (), e.data ());
    Hearing::specificLoudness (e.data (), n.data ());
    return Hearing::summarise (n.data (), n.data ());
}

} // namespace

TEST_CASE ("stage: the Own layer on signals with known answers")
{
    Rig rig ("own");
    const std::vector<float> sine = Test::sine (48000.0, 1000.0, 0.25, kLen);
    const std::vector<float> noise = Test::noise (41, 0.3, kLen);
    const double t = (0.5 + 1.0) * Test::kPi / 4.0, gl = std::cos (t), gr = std::sin (t); // pan +0.5
    Voice& a = rig.add (sine, sine);
    Voice& b = rig.add (scaled (noise, gl), scaled (noise, gr));
    Voice& c = rig.add (noise, scaled (noise, -1.0));
    Voice& quiet = rig.add (std::vector<float> (kLen, 0.0f), std::vector<float> (kLen, 0.0f));
    rig.stage ();
    rig.play (3.0);

    const Scene& scene = rig.link->scene ();
    CHECK (scene.seq.load () % 2 == 0);
    CHECK (scene.parts == 5);
    CHECK (scene.number == 60);

    const ScenePart& pa = rig.part (a.slot);
    CHECK ((pa.flags & (kSceneRunning | kSceneSilent | kSceneStage)) == kSceneRunning);
    CHECK (pa.hops == 25);  // 0.5 s of 20 ms hops
    CHECK (pa.frames >= 22); // 1 s of 2048-sample frames at 48 kHz: 23, give or take the grid
    CHECK (pa.x == doctest::Approx (0.0).scale (1.0).epsilon (1e-4));
    CHECK (pa.y == doctest::Approx (1000.0).epsilon (0.005));
    CHECK (pa.width == doctest::Approx (0.0).scale (1.0).epsilon (1e-4));

    const ScenePart& pb = rig.part (b.slot);
    CHECK (pb.x == doctest::Approx (azimuthDegrees (gl * gl, gr * gr)).epsilon (1e-4));
    CHECK (pb.x > 0.0f);
    CHECK (pb.width == doctest::Approx (0.0).scale (1.0).epsilon (1e-3));

    CHECK (rig.part (c.slot).width == doctest::Approx (200.0).epsilon (1e-4)); // L = -R

    const ScenePart& pq = rig.part (quiet.slot);
    CHECK ((pq.flags & kSceneSilent) != 0);
    CHECK ((pq.flags & kSceneRunning) != 0);
    CHECK (pq.frames == 0);

    const ScenePart& pm = rig.part (0);
    CHECK ((pm.flags & kSceneStage) != 0);
    CHECK (pm.z == 0.0f);
    // every part's level is under the mix's, and the parts' K-weighted powers stay under the mix's
    CHECK (pa.z < 0.0f);
    CHECK (pb.z < 0.0f);
}

TEST_CASE ("stage: Z is the part's K-weighted level against the mix")
{
    Rig rig ("z");
    const std::vector<float> sine = Test::sine (48000.0, 997.0, 0.2, kLen);
    Voice& a = rig.add (sine, sine);
    Voice& b = rig.add (sine, sine);
    rig.stage (); // the mix is twice either part
    rig.play (3.0);
    CHECK (rig.part (a.slot).z == doctest::Approx (-6.0206).epsilon (1e-3));
    CHECK (rig.part (b.slot).z == doctest::Approx (-6.0206).epsilon (1e-3));

    // a low tone at the same level sits lower: the K-weighting takes bass down
    Rig low ("zlow");
    Voice& bass = low.add (Test::sine (48000.0, 60.0, 0.2, kLen), Test::sine (48000.0, 60.0, 0.2, kLen));
    Voice& mid = low.add (sine, sine);
    low.stage ();
    low.play (3.0);
    CHECK (low.part (bass.slot).z < low.part (mid.slot).z - 3.0f);
}

TEST_CASE ("stage: a Node that stops being processed is not running; one that is removed leaves the scene")
{
    Rig rig ("running");
    const std::vector<float> noise = Test::noise (42, 0.3, kLen);
    Voice& a = rig.add (noise, noise);
    rig.stage ();
    rig.play (1.0);
    CHECK ((rig.part (a.slot).flags & kSceneRunning) != 0);
    for (int i = 0; i < 120; ++i)
        rig.analyzer->step (0.05); // 6 s with no heartbeat from anyone
    CHECK ((rig.part (a.slot).flags & kSceneRunning) == 0);
    rig.link->slot (static_cast<uint32_t> (a.slot)).kind.store (kSlotNone);
    rig.link->slot (static_cast<uint32_t> (a.slot)).owner.store (0);
    rig.analyzer->step (0.05);
    CHECK (rig.link->scene ().parts == 1);
}

TEST_CASE ("stage: a Node whose process has gone leaves the scene; one not running in a living process stays")
{
    Rig rig ("gone");
    Voice& a = rig.add (Test::noise (42, 0.3, kLen), Test::noise (43, 0.3, kLen));
    Voice& b = rig.add (Test::noise (7, 0.3, kLen), Test::noise (8, 0.3, kLen));
    rig.stage ();
    rig.play (1.0);
    REQUIRE (rig.link->scene ().parts == 3);
    // a's owner now looks like a helper process that died (REAPER's separate process killed)
    Slot& s = rig.link->slot (static_cast<uint32_t> (a.slot));
    s.pid.store (0xFFFFFFF0u);
    s.processStart.store (1);
    for (int i = 0; i < 80; ++i)
        rig.analyzer->step (0.05); // 4 s with no heartbeat: still running as far as is known
    CHECK (rig.link->scene ().parts == 3);
    for (int i = 0; i < 80; ++i)
        rig.analyzer->step (0.05); // 8 s: not running, and its process looked at
    CHECK (rig.link->scene ().parts == 2);
    CHECK ((rig.part (b.slot).flags & kSceneRunning) == 0); // b's process (this one) is there
    // the next Node takes a's slot, and is on the stage again
    uint8_t id[16];
    Link::newId (id);
    CHECK (rig.link->claimNode (Link::newToken (), id) == a.slot);
    rig.analyzer->step (0.05);
    CHECK (rig.link->scene ().parts == 3);
}

TEST_CASE ("stage: a host that stops calling the Nodes but not the Stage (REAPER paused): the parts fall silent at their true level")
{
    // Seen in REAPER: paused or stopped, REAPER stops calling the tracks' plug-ins but
    // goes on calling the master's with silence. The Nodes' last hops stood still, so they kept
    // "sounding" until not running (5 s), while the mix's frames ran out after a second: their
    // level against the mix fell to 0.0 dB, and the page kept that as "when last heard".
    Rig rig ("paused");
    const std::vector<float> sine = Test::sine (48000.0, 997.0, 0.2, kLen);
    Voice& a = rig.add (sine, sine);
    rig.add (sine, sine);
    rig.stage (); // the mix is twice either part: -6.02 dB each
    rig.play (3.0);
    REQUIRE (rig.part (a.slot).z == doctest::Approx (-6.0206).epsilon (1e-3));

    const std::vector<float> zeros (480, 0.0f);
    int heard = 0, wrong = 0;
    double silentAfter = -1.0;
    for (int block = 1; block <= 600; ++block) // 6 s of 10 ms blocks: only the Stage is called
    {
        rig.mix.writer.beat ();
        Measurer::Block b;
        b.playing = false;
        rig.mix.measurer.process (zeros.data (), zeros.data (), 480, b, rig.mix.writer);
        if (block % 5 != 0)
            continue;
        rig.analyzer->step (0.05);
        const ScenePart& p = rig.part (a.slot);
        const bool quiet = (p.flags & kSceneSilent) != 0 || (p.flags & kSceneRunning) == 0;
        if (quiet)
        {
            if (silentAfter < 0.0)
                silentAfter = block * 0.01;
            continue;
        }
        ++heard;
        if (std::fabs (p.z + 6.0206f) > 0.5f)
            ++wrong; // heard, at a level that is not its own
    }
    CHECK (wrong == 0);
    CHECK (silentAfter > 0.0);
    CHECK (silentAfter <= 0.6); // within the short window (0.5 s) and a step
    MESSAGE ("paused: heard in ", heard, " scenes, silent after ", silentAfter, " s");
}

TEST_CASE ("stage: the lag of a Node against the mix, and the offset that removes it")
{
    for (int delay : {0, 1, 3, 100})
    {
        CAPTURE (delay);
        Rig rig ("lag");
        const std::vector<float> noise = Test::noise (43, 0.3, kLen), other = Test::noise (44, 0.3, kLen);
        Voice& a = rig.add (noise, other);
        // the mix hears this Node `delay` samples late (a host that does not line them up)
        rig.stage (delayed (noise, delay), delayed (other, delay));
        rig.play (10.0);
        const ScenePart& p = rig.part (a.slot);
        CHECK (p.offset == -delay);
        CHECK ((p.flags & kSceneLagKnown) != 0);
        CHECK (std::fabs (p.lag) < 0.05f);
        CHECK (p.lagPeak > 50.0f);
        // the Node took the offset: its frames now start `delay` samples before the mix's
        auto f = std::make_unique<FrameRecord> ();
        const Slot& s = rig.link->slot (static_cast<uint32_t> (a.slot));
        REQUIRE (readFrame (s, s.frameCount.load () - 1, *f) == ReadResult::ok);
        CHECK ((f->position + delay) % 2048 == 0);
    }
}

TEST_CASE ("stage: a Node set up again keeps its offset, and at another rate both start again from 0")
{
    // A host sets processing up again (setupProcessing) while the Stage holds the offset it wrote:
    // first at the same rate, with the mix hearing the Node 3 samples later from then on (a
    // latency moved, as it often is when a host does this); then the Node and the Stage both at
    // another rate.
    const int len = 36 * 48000, at = 10 * 48000;
    const std::vector<float> noise = Test::noise (47, 0.3, len), other = Test::noise (48, 0.3, len);
    std::vector<float> ml (static_cast<size_t> (len), 0.0f), mr (static_cast<size_t> (len), 0.0f);
    for (int i = 103; i < len; ++i)
    {
        const size_t from = static_cast<size_t> (i - (i < at ? 100 : 103));
        ml[static_cast<size_t> (i)] = noise[from];
        mr[static_cast<size_t> (i)] = other[from];
    }
    Rig rig ("again");
    Voice& a = rig.add (noise, other);
    rig.stage (ml, mr);
    const Slot& s = rig.link->slot (static_cast<uint32_t> (a.slot));
    auto newestFrame = [&s] {
        auto f = std::make_unique<FrameRecord> ();
        REQUIRE (readFrame (s, s.frameCount.load () - 1, *f) == ReadResult::ok);
        return f->position;
    };
    rig.play (10.0);
    REQUIRE (rig.part (a.slot).offset == -100);

    // the same rate: the Node's frames stay on the grid the Stage set and are still paired, so the
    // 3 samples more are found and taken off; the long window (1 s) holds only the frames measured
    // since (the measurer's running count went back to 0)
    REQUIRE (a.measurer.prepare (48000.0));
    rig.play (0.5);
    CHECK ((newestFrame () + 100) % 2048 == 0);
    CHECK (rig.part (a.slot).frames <= 13);
    rig.play (11.5);
    CHECK (rig.part (a.slot).offset == -103);
    CHECK ((newestFrame () + 103) % 2048 == 0);

    // another rate: the Stage sets the offset to 0 when it sees the new frames, and finds it again
    REQUIRE (a.measurer.prepare (96000.0));
    REQUIRE (rig.mix.measurer.prepare (96000.0));
    rig.play (0.5);
    CHECK (rig.part (a.slot).offset == 0);
    CHECK (s.config.frameOffset == 0);
    rig.play (10.0);
    CHECK (rig.part (a.slot).offset == -103);
    CHECK ((newestFrame () + 103) % 4096 == 0);
}

TEST_CASE ("stage: a Stage added again starts from the offsets the Nodes hold")
{
    // The Stage removed and another added while a Node holds the offset the first one set
    // (without this, the new Stage started every part at 0, so that Node's frames, on the grid
    // it holds, never met a mix frame: never lined up, never Estimated).
    const int len = 24 * 48000;
    const std::vector<float> na = Test::noise (49, 0.3, len), nb = Test::noise (50, 0.3, len);
    const std::vector<float> da = delayed (na, 100);
    std::vector<float> ml (static_cast<size_t> (len)), mr (static_cast<size_t> (len));
    for (size_t i = 0; i < ml.size (); ++i)
    {
        ml[i] = static_cast<float> (0.7 * da[i] + 0.3 * nb[i]);
        mr[i] = static_cast<float> (0.3 * da[i] + 0.7 * nb[i]);
    }
    Rig rig ("added-again");
    Voice& a = rig.add (na, na); // the mix hears it 100 samples late
    Voice& b = rig.add (nb, nb);
    rig.stage (ml, mr);
    rig.play (10.0);
    REQUIRE (rig.part (a.slot).offset == -100);
    REQUIRE (rig.part (b.slot).offset == 0);
    REQUIRE ((rig.part (a.slot).flags & kSceneEstimated) != 0);

    rig.stageAgain ();
    rig.play (0.5);
    CHECK (rig.part (a.slot).offset == -100);
    CHECK (rig.part (b.slot).offset == 0);
    CHECK (rig.link->slot (static_cast<uint32_t> (a.slot)).config.frameOffset == -100);
    rig.play (5.0);
    for (const Voice* v : {&a, &b})
    {
        const ScenePart& p = rig.part (v->slot);
        CAPTURE (v->slot);
        CHECK (p.offset == (v == &a ? -100 : 0));
        CHECK ((p.flags & kSceneLagKnown) != 0);
        CHECK (std::fabs (p.lag) < 0.05f);
        CHECK ((p.flags & kSceneEstimated) != 0);
        CHECK (p.fit > 0.99f);
    }
}

TEST_CASE ("stage: the solves' share of a step grows with the square of the parts past 64, up to 2 ms")
{
    CHECK (solveShareMicros (0) == 400.0);
    CHECK (solveShareMicros (64) == 400.0);
    CHECK (solveShareMicros (96) == doctest::Approx (900.0));
    CHECK (solveShareMicros (128) == doctest::Approx (1600.0));
    CHECK (solveShareMicros (144) == 2000.0); // 2025 by the square
    CHECK (solveShareMicros (256) == 2000.0);
}

TEST_CASE ("stage: each part is heard four times a second up to 65 parts, then 13 parts a step")
{
    CHECK (hearingTurns (0) == 5);
    CHECK (hearingTurns (65) == 5); // 64 Nodes and the Stage
    CHECK (hearingTurns (66) == 6);
    CHECK (hearingTurns (129) == 10); // twice a second
    CHECK (hearingTurns (257) == 20); // once
}

TEST_CASE ("stage: a lag under a whole sample is read, and left alone")
{
    // noise made at four times the rate and band-limited, taken at every fourth sample and
    // at the samples `quarters` before them: the same signal, the second quarters / 4 of a
    // sample late (half a sample; three quarters, as a bus EQ's phase read on a guitar)
    const std::vector<float> fine = Test::noise (46, 0.5, 4 * kLen + 256);
    std::vector<double> taps (127);
    for (int k = 0; k < 127; ++k)
    {
        const double x = k - 63.0;
        const double sinc = x == 0.0 ? 0.2 : std::sin (0.2 * Test::kPi * x) / (Test::kPi * x); // cutoff 0.1 of the fine rate
        taps[static_cast<size_t> (k)] = sinc * (0.5 - 0.5 * std::cos (2.0 * Test::kPi * (k + 1) / 128.0));
    }
    std::vector<double> smooth (fine.size (), 0.0);
    for (size_t n = 127; n < fine.size (); ++n)
        for (size_t k = 0; k < 127; ++k)
            smooth[n] += taps[k] * fine[n - k];
    for (int quarters : {2, 3})
    {
        CAPTURE (quarters);
        Rig rig ("fraction");
        std::vector<float> a (kLen), late (kLen);
        for (int i = 0; i < kLen; ++i)
        {
            a[static_cast<size_t> (i)] = static_cast<float> (2.0 * smooth[static_cast<size_t> (4 * i + 200)]);
            late[static_cast<size_t> (i)] = static_cast<float> (2.0 * smooth[static_cast<size_t> (4 * i + 200 - quarters)]);
        }
        Voice& v = rig.add (a, a);
        rig.stage (late, late);
        rig.play (10.0);
        const ScenePart& p = rig.part (v.slot);
        CHECK (p.offset == 0);
        CHECK ((p.flags & kSceneLagKnown) != 0);
        CHECK (p.lag == doctest::Approx (quarters / 4.0).epsilon (0.05));
    }
}

TEST_CASE ("stage: a Node on its own timeline keeps its Own values and is left out of alignment")
{
    Rig rig ("free");
    const std::vector<float> noise = Test::noise (45, 0.3, kLen);
    Voice& a = rig.add (noise, noise);
    a.rate = 1.5; // the host's position runs half again as fast as the audio
    rig.stage (noise, noise);
    rig.play (6.0);
    const ScenePart& p = rig.part (a.slot);
    CHECK ((p.flags & kSceneFree) != 0);
    CHECK ((p.flags & kSceneLagKnown) == 0);
    CHECK ((p.flags & kSceneSilent) == 0);
    CHECK (p.offset == 0);
    CHECK (p.frames >= 22);
    CHECK (p.z == doctest::Approx (0.0).scale (1.0).epsilon (0.2)); // the same noise as the mix, over a second that is not the same second
}

TEST_CASE ("stage: the Estimated layer, from the mix the Nodes go into")
{
    // three Nodes into a made mix through known gains: a and c mono (a to the left, c in the
    // middle), b stereo through crossfeed (a width and a pan); then c marked a bus
    Rig rig ("estimate");
    const std::vector<float> na = Test::noise (51, 0.25, kLen), nbL = Test::noise (52, 0.25, kLen), nbR = Test::noise (53, 0.25, kLen),
                             nc = Test::noise (54, 0.25, kLen);
    Voice& a = rig.add (na, na);
    Voice& b = rig.add (nbL, nbR);
    Voice& c = rig.add (nc, nc);
    std::vector<float> ml (static_cast<size_t> (kLen)), mr (static_cast<size_t> (kLen));
    for (size_t i = 0; i < ml.size (); ++i)
    {
        ml[i] = static_cast<float> (0.8 * na[i] + 0.6 * nbL[i] + 0.25 * nbR[i] + 0.5 * nc[i]);
        mr[i] = static_cast<float> (0.3 * na[i] + 0.15 * nbL[i] + 0.5 * nbR[i] + 0.5 * nc[i]);
    }
    rig.stage (ml, mr);

    rig.play (0.6);
    for (const Voice* v : {&a, &b, &c})
    {
        const ScenePart& p = rig.part (v->slot);
        CHECK ((p.flags & kSceneInSolve) != 0);
        CHECK ((p.flags & kSceneEstimated) == 0); // not a second of its sound yet
    }
    rig.play (3.4);
    CHECK (rig.link->scene ().solves >= 6);
    for (const Voice* v : {&a, &b, &c})
    {
        const ScenePart& p = rig.part (v->slot);
        CAPTURE (v->slot);
        CHECK ((p.flags & kSceneEstimated) != 0);
        CHECK ((p.flags & kSceneFoundBus) == 0);
        CHECK (p.fit > 0.999f);
    }
    // a: the same signal into both sides at 0.8 and 0.3
    const ScenePart& pa = rig.part (a.slot);
    CHECK (pa.ex == doctest::Approx (azimuthDegrees (0.64, 0.09)).epsilon (0.002));
    CHECK (pa.ez == doctest::Approx (pa.z + 10.0 * std::log10 ((0.64 + 0.09) / 2.0)).epsilon (0.002));
    CHECK (pa.ew == doctest::Approx (pa.width).scale (1.0).epsilon (1e-6)); // a mono part's width is its own
    // b: its heard powers against what the matrix makes of its own (left and right alike loud, unrelated)
    const ScenePart& pb = rig.part (b.slot);
    const double wantL = 0.6 * 0.6 + 0.25 * 0.25, wantR = 0.15 * 0.15 + 0.5 * 0.5;
    CHECK (pb.ex == doctest::Approx (azimuthDegrees (wantL, wantR)).epsilon (0.02));
    CHECK (pb.hpL / pb.hpR == doctest::Approx (wantL / wantR).epsilon (0.02));
    // c: the middle
    const ScenePart& pc = rig.part (c.slot);
    CHECK (pc.ex == doctest::Approx (0.0).scale (1.0).epsilon (0.02));

    // c marked a bus by the user: out of the solve, its layer its own
    PartSettings ps {};
    REQUIRE (readSettings (*rig.link, static_cast<uint32_t> (c.slot), ps));
    ps.flags |= kSetRole;
    ps.role = kRoleBus;
    REQUIRE (writeSettings (*rig.link, static_cast<uint32_t> (c.slot), ps));
    rig.play (1.0);
    {
        const ScenePart& p = rig.part (c.slot);
        CHECK ((p.flags & kSceneInSolve) == 0);
        CHECK ((p.flags & kSceneEstimated) == 0);
    }
    // and back
    ps.flags &= ~static_cast<uint32_t> (kSetRole);
    ps.role = kRolePart;
    REQUIRE (writeSettings (*rig.link, static_cast<uint32_t> (c.slot), ps));
    rig.play (1.0);
    CHECK ((rig.part (c.slot).flags & kSceneInSolve) != 0);
}

TEST_CASE ("stage: a bus Node is found by the look for buses beside the solves")
{
    // a and b into a bus with a Node on it, the bus and c into the mix: the look (after 2 s) goes
    // on beside the solves, and the next solve after it leaves the bus out
    Rig rig ("bus");
    const std::vector<float> na = Test::noise (61, 0.25, kLen), nb = Test::noise (62, 0.25, kLen), nc = Test::noise (63, 0.25, kLen);
    std::vector<float> bus (static_cast<size_t> (kLen)), ml (static_cast<size_t> (kLen)), mr (static_cast<size_t> (kLen));
    for (size_t i = 0; i < bus.size (); ++i)
    {
        bus[i] = static_cast<float> (0.7 * na[i] + 0.5 * nb[i]);
        ml[i] = static_cast<float> (0.8 * bus[i] + 0.6 * nc[i]);
        mr[i] = static_cast<float> (0.8 * bus[i] + 0.4 * nc[i]);
    }
    Voice& a = rig.add (na, na);
    Voice& b = rig.add (nb, nb);
    Voice& c = rig.add (nc, nc);
    Voice& onBus = rig.add (bus, bus);
    rig.stage (ml, mr);
    rig.play (1.9);
    CHECK ((rig.part (onBus.slot).flags & kSceneFoundBus) == 0);
    rig.play (2.1);
    CHECK ((rig.part (onBus.slot).flags & kSceneFoundBus) != 0);
    CHECK ((rig.part (onBus.slot).flags & kSceneInSolve) == 0);
    for (const Voice* v : {&a, &b, &c})
    {
        CAPTURE (v->slot);
        const ScenePart& p = rig.part (v->slot);
        CHECK ((p.flags & kSceneFoundBus) == 0);
        CHECK ((p.flags & kSceneEstimated) != 0);
        CHECK (p.fit > 0.999f);
    }
}

TEST_CASE ("stage: a host rendering offline: its records passed over, the parts silent, the estimate kept")
{
    Rig rig ("render");
    const std::vector<float> na = Test::noise (71, 0.25, kLen), nb = Test::noise (72, 0.25, kLen), nc = Test::noise (73, 0.25, kLen);
    Voice& a = rig.add (na, na);
    Voice& b = rig.add (nb, nb);
    Voice& c = rig.add (nc, nc);
    std::vector<float> ml (static_cast<size_t> (kLen)), mr (static_cast<size_t> (kLen));
    for (size_t i = 0; i < ml.size (); ++i)
    {
        ml[i] = static_cast<float> (0.8 * na[i] + 0.2 * nb[i] + 0.5 * nc[i]);
        mr[i] = static_cast<float> (0.3 * na[i] + 0.7 * nb[i] + 0.5 * nc[i]);
    }
    rig.stage (ml, mr);
    rig.play (3.0);
    const uint64_t solves = rig.link->scene ().solves;
    const float ex = rig.part (a.slot).ex;
    for (const Voice* v : {&a, &b, &c})
    {
        CAPTURE (v->slot);
        CHECK ((rig.part (v->slot).flags & (kSceneSilent | kSceneOffline)) == 0);
        CHECK ((rig.part (v->slot).flags & kSceneEstimated) != 0);
    }

    // the render: twenty times as fast as playing, so that the rings are lapped
    rig.offline = true;
    rig.stepEvery = 48000;
    rig.play (6.0);
    CHECK (rig.link->scene ().solves <= solves + 1); // no frame goes in: at most the solve under way ends
    for (const int slot : {0, a.slot, b.slot, c.slot})
    {
        CAPTURE (slot);
        const ScenePart& p = rig.part (slot);
        CHECK ((p.flags & kSceneOffline) != 0);
        CHECK ((p.flags & kSceneSilent) != 0);
        CHECK ((p.flags & kSceneRunning) != 0);
    }

    // playing again: back within a second, the estimate as it was
    rig.offline = false;
    rig.stepEvery = 2400;
    rig.play (1.0);
    CHECK (rig.link->scene ().solves > solves + 1);
    for (const Voice* v : {&a, &b, &c})
    {
        CAPTURE (v->slot);
        const ScenePart& p = rig.part (v->slot);
        CHECK ((p.flags & (kSceneSilent | kSceneOffline)) == 0);
        CHECK ((p.flags & kSceneEstimated) != 0);
    }
    CHECK (rig.part (a.slot).ex == doctest::Approx (ex).epsilon (0.01));
}

TEST_CASE ("stage: the response setting sets the Own windows and the Estimated layer's, at the next step")
{
    // two mono Nodes into a made mix; the response written into the link's header as the Stage's
    // window writes it (or link_dump --response), and read back from the scene of the next step
    Rig rig ("response");
    const std::vector<float> na = Test::noise (61, 0.25, kLen), nb = Test::noise (62, 0.25, kLen);
    Voice& a = rig.add (na, na);
    rig.add (nb, nb);
    std::vector<float> ml (static_cast<size_t> (kLen)), mr (static_cast<size_t> (kLen));
    for (size_t i = 0; i < ml.size (); ++i)
    {
        ml[i] = static_cast<float> (0.8 * na[i] + 0.5 * nb[i]);
        mr[i] = static_cast<float> (0.3 * na[i] + 0.5 * nb[i]);
    }
    rig.stage (ml, mr);
    rig.play (4.0);
    CHECK (rig.link->scene ().response == kResponseNormal); // a fresh link: normal

    struct Want
    {
        uint32_t written, used;
        // 20 ms hops, back to the window's length; the 2048-sample frames (at 48 kHz) wholly in it,
        // one fewer or not as the grid falls
        uint32_t hops, framesFrom, framesTo;
    };
    for (const Want w : {Want {kResponseFast, kResponseFast, 13, 10, 11}, Want {kResponseSlow, kResponseSlow, 50, 45, 46},
                         Want {kResponseNormal, kResponseNormal, 25, 22, 23}, Want {7, kResponseNormal, 25, 22, 23}})
    {
        CAPTURE (w.written);
        rig.link->headerMut ().response.store (w.written);
        rig.play (0.05); // one step
        CHECK (rig.link->scene ().response == w.used);
        const ScenePart& pa = rig.part (a.slot);
        CHECK (pa.hops == w.hops);
        CHECK (pa.frames >= w.framesFrom);
        CHECK (pa.frames <= w.framesTo);
        REQUIRE ((pa.flags & kSceneEstimated) != 0);
        // the Estimated layer over the same windows: its heard powers are the Own ones through the
        // gains (a sum over another window would be off by the ratio of the frames' counts)
        CHECK (pa.hpL == doctest::Approx (0.64 * pa.pL).epsilon (0.003));
        CHECK (pa.hpR == doctest::Approx (0.09 * pa.pR).epsilon (0.003));
        CHECK (pa.ex == doctest::Approx (azimuthDegrees (0.64, 0.09)).epsilon (0.002));
        CHECK (pa.ez == doctest::Approx (pa.z + 10.0 * std::log10 ((0.64 + 0.09) / 2.0)).epsilon (0.002));
    }
}

TEST_CASE ("stage: a faster response follows a move sooner")
{
    // a part heard hard left for 4 s, then hard right: 0.3 s after the move, the fast short window
    // (0.25 s) holds only the right, normal's (0.5 s) both, slow's (1 s) the left more than the right
    const size_t at = 4 * 48000;
    const std::vector<float> noise = Test::noise (63, 0.3, kLen);
    std::vector<float> l (noise), r (static_cast<size_t> (kLen), 0.0f);
    for (size_t i = at; i < l.size (); ++i)
    {
        r[i] = l[i];
        l[i] = 0.0f;
    }
    float x[3] {};
    for (const uint32_t response : {kResponseNormal, kResponseFast, kResponseSlow})
    {
        CAPTURE (response);
        Rig rig ("follow");
        Voice& a = rig.add (l, r);
        rig.stage ();
        rig.link->headerMut ().response.store (response);
        rig.play (4.3);
        CHECK (rig.link->scene ().response == response);
        x[response] = rig.part (a.slot).x;
    }
    MESSAGE ("0.3 s after the move: fast ", x[kResponseFast], ", normal ", x[kResponseNormal], ", slow ", x[kResponseSlow], " degrees");
    CHECK (x[kResponseFast] == doctest::Approx (30.0).epsilon (1e-4));
    CHECK (x[kResponseNormal] > 0.0f); // 0.3 s of the right against 0.2 s of the left
    CHECK (x[kResponseNormal] < 29.0f);
    CHECK (x[kResponseSlow] < 0.0f);   // 0.3 s against 0.7 s
}

TEST_CASE ("stage: the long window's sums as it slides and changes its length")
{
    // a steady tone: every frame holds the same power, so the window's sum is its frames' count
    // times one frame's, at every step, through the sums made again and the running ones, and
    // through windows that grow and shrink with the response
    Rig rig ("slide");
    const std::vector<float> sine = Test::sine (48000.0, 1000.0, 0.25, kLen);
    Voice& a = rig.add (sine, sine);
    rig.stage ();
    rig.play (1.5);
    auto f = std::make_unique<FrameRecord> ();
    const Slot& s = rig.link->slot (static_cast<uint32_t> (a.slot));
    REQUIRE (readFrame (s, s.frameCount.load () - 1, *f) == ReadResult::ok);
    double one = 0.0;
    for (const BandStats& b : f->bands)
        one += b.pL;
    REQUIRE (one > 0.0);
    const uint32_t order[] = {kResponseNormal, kResponseSlow, kResponseFast, kResponseNormal, kResponseFast, kResponseSlow};
    int wrong = 0;
    for (int k = 0; k < 120; ++k) // 6 s of steps, another response every second
    {
        if (k % 20 == 0)
            rig.link->headerMut ().response.store (order[k / 20]);
        rig.play (0.05);
        const ScenePart& p = rig.part (a.slot);
        const ScenePart& m = rig.part (0);
        if (std::fabs (p.pL / (p.frames * one) - 1.0) > 1e-3 || std::fabs (m.pR / (m.frames * one) - 1.0) > 1e-3)
            ++wrong;
    }
    CHECK (wrong == 0);
}

TEST_CASE ("stage: Hearing, each part on its own: at its own level until Estimated, then at its level in the mix")
{
    // a 1 kHz tone and a quieter noise, both mono, into a mix that has the tone at half its level;
    // a silent Node
    Rig rig ("hearing");
    const std::vector<float> tone = Test::sine (48000.0, 1000.0, 0.25, kLen), hiss = Test::noise (71, 0.05, kLen);
    Voice& a = rig.add (tone, tone);
    Voice& b = rig.add (hiss, hiss);
    Voice& quiet = rig.add (std::vector<float> (kLen, 0.0f), std::vector<float> (kLen, 0.0f));
    std::vector<float> m (static_cast<size_t> (kLen));
    for (size_t i = 0; i < m.size (); ++i)
        m[i] = 0.5f * tone[i] + hiss[i];
    rig.stage (m, m);
    // the tone at the listener: each side's mean square at the calibration's level, both summed
    auto toneAt = [] (double db) { return 2.0 * Hearing::powerAt (0.25 * 0.25 / 2.0, db); };
    const Hearing::Heard sent = toneHeard (1000.0, toneAt (83.0));            // 94 dB SPL
    const Hearing::Heard inMix = toneHeard (1000.0, 0.25 * toneAt (83.0));    // 88 dB SPL

    rig.play (0.6); // not a second of its sound yet: its own level, as sent
    {
        const ScenePart& p = rig.part (a.slot);
        REQUIRE ((p.flags & kSceneEstimated) == 0);
        CHECK (p.sone == doctest::Approx (sent.sone).epsilon (0.03));
        // where the model hears the tone: at this level well above it (the excitation spreads
        // upward), within a quarter Cam (the window's spread of the tone over its bins)
        CHECK (std::abs (Hearing::camOf (p.hy) - Hearing::camOf (sent.centreHz)) < 0.25);
    }

    rig.play (2.4);
    const ScenePart pa = rig.part (a.slot), pb = rig.part (b.slot), pm = rig.part (0), pq = rig.part (quiet.slot);
    REQUIRE ((pa.flags & kSceneEstimated) != 0);
    // at its level in the mix, 6 dB under what it sends; nothing masking it
    CHECK (pa.sone == doctest::Approx (inMix.sone).epsilon (0.03));
    CHECK (std::abs (Hearing::camOf (pa.hy) - Hearing::camOf (inMix.centreHz)) < 0.25);
    CHECK (pa.hyLow <= pa.hy);
    CHECK (pa.hy <= pa.hyHigh);
    // the octave strip: its 1 kHz band the largest, the bands summing to the whole
    double sum = 0.0;
    int largest = 0;
    for (int o = 0; o < kSceneOctaves; ++o)
    {
        sum += pa.octave[o];
        if (pa.octave[o] > pa.octave[largest])
            largest = o;
    }
    CHECK (largest == 5);
    CHECK (sum == doctest::Approx (pa.sone).epsilon (1e-3));
    // the noise: heard high
    CHECK (pb.hy > 2000.0f);
    // the mix: louder than the tone in it
    CHECK (pm.sone > pa.sone);
    // nothing heard of a silent part
    CHECK (pq.hy == 0.0f);
    CHECK (pq.sone == 0.0f);

    // the listening level, from the header as the Stage's window writes it, within a turn (5 steps)
    struct Want
    {
        uint32_t written;
        double db;
    };
    for (const Want w : {Want {kListeningLoud, 93.0}, Want {kListeningQuiet, 73.0}, Want {9, 83.0}, Want {kListeningNormal, 83.0}})
    {
        CAPTURE (w.written);
        rig.link->headerMut ().listening.store (w.written);
        rig.play (0.25);
        CHECK (rig.part (a.slot).sone == doctest::Approx (toneHeard (1000.0, 0.25 * toneAt (w.db)).sone).epsilon (0.03));
    }
}

namespace {

// The masking of a 1 kHz tone (amplitude given) within a noise, the tone the window's focus
// from the start, after `seconds`
SceneMasking toneInNoise (double amplitude, double seconds, const char* name, ScenePart* tonePart = nullptr)
{
    Rig rig (name);
    const std::vector<float> tone = Test::sine (48000.0, 1000.0, amplitude, kLen), hiss = Test::noise (81, 0.2, kLen);
    Voice& a = rig.add (tone, tone);
    rig.add (hiss, hiss);
    rig.stage ();
    rig.link->headerMut ().focus.store (static_cast<uint32_t> (a.slot) + 1);
    rig.play (seconds);
    if (tonePart)
        *tonePart = rig.part (a.slot);
    return rig.link->scene ().masking;
}

} // namespace

TEST_CASE ("stage: masking of the part the window points at: none, not yet, then over the rest's threshold")
{
    Rig rig ("masking");
    const std::vector<float> tone = Test::sine (48000.0, 1000.0, 0.05, kLen), hiss = Test::noise (81, 0.2, kLen);
    Voice& a = rig.add (tone, tone);
    Voice& b = rig.add (hiss, hiss);
    rig.stage ();

    rig.play (0.5); // no focus
    CHECK (rig.link->scene ().masking.slot == kSceneNoSlot);
    CHECK (rig.link->scene ().masking.flags == 0u);

    rig.link->headerMut ().focus.store (static_cast<uint32_t> (a.slot) + 1);
    rig.play (0.25); // too few of its frames since it became the focus: no values yet
    {
        const SceneMasking& m = rig.link->scene ().masking;
        CHECK (m.slot == static_cast<uint32_t> (a.slot));
        CHECK (m.flags == 0u);
    }
    rig.play (2.25);
    const SceneMasking ma = rig.link->scene ().masking;
    REQUIRE (ma.flags == static_cast<uint32_t> (kMaskingReady));
    CHECK (ma.slot == static_cast<uint32_t> (a.slot));
    // the tone stands over the noise's threshold in its octave and has nothing in most others
    CHECK (ma.marginDb[5] > 0.0f);
    CHECK (ma.marginDb[5] < 40.0f);
    CHECK (ma.marginDb[0] == kSceneNoMargin);
    CHECK (ma.marginDb[9] == kSceneNoMargin);
    CHECK (ma.heardOutDb != kSceneNoMargin);
    // the noise covers it, and nothing else is there to
    CHECK (ma.coverSlot[0] == static_cast<uint32_t> (b.slot));
    CHECK (ma.coverShare[0] > 0.85f);
    CHECK (ma.coverShare[0] <= 1.0f);
    CHECK (ma.coverSlot[1] == kSceneNoSlot);

    // the noise within the tone: over its threshold everywhere it has something, least so where
    // the tone is
    rig.link->headerMut ().focus.store (static_cast<uint32_t> (b.slot) + 1);
    rig.play (1.5);
    const SceneMasking mb = rig.link->scene ().masking;
    REQUIRE (mb.flags == static_cast<uint32_t> (kMaskingReady));
    CHECK (mb.slot == static_cast<uint32_t> (b.slot));
    CHECK (mb.marginDb[5] < mb.marginDb[7]);
    CHECK (mb.marginDb[5] < mb.marginDb[3]);
    CHECK (mb.coverSlot[0] == static_cast<uint32_t> (a.slot));

    // the mix has no place in itself; and no focus again
    rig.link->headerMut ().focus.store (1);
    rig.play (0.25);
    CHECK (rig.link->scene ().masking.slot == 0u);
    CHECK (rig.link->scene ().masking.flags == static_cast<uint32_t> (kMaskingNoPlace));
    rig.link->headerMut ().focus.store (0);
    rig.play (0.25);
    CHECK (rig.link->scene ().masking.slot == kSceneNoSlot);
}

TEST_CASE ("stage: heard out moves with the part's level against the same rest")
{
    // the same noise, the tone 6 dB lower: it is picked out 6 dB less readily
    ScenePart loud {}, soft {};
    const SceneMasking a = toneInNoise (0.05, 3.0, "heard-out-a", &loud), b = toneInNoise (0.025, 3.0, "heard-out-b", &soft);
    REQUIRE (a.flags == static_cast<uint32_t> (kMaskingReady));
    REQUIRE (b.flags == static_cast<uint32_t> (kMaskingReady));
    CHECK (a.heardOutDb - b.heardOutDb == doctest::Approx (20.0 * std::log10 (2.0)).epsilon (0.05));
    CHECK (a.marginDb[5] - b.marginDb[5] == doctest::Approx (20.0 * std::log10 (2.0)).epsilon (0.12));
    // and where the model alone would say: the threshold of its partial loudness, here below the
    // listeners' by the offset (kHeardOutListenerDb)
    CHECK (a.heardOutDb < a.marginDb[5]);
}

TEST_CASE ("stage: what goes with the part does not cover it")
{
    // a noise, another microphone of it (the same noise, filtered: coherent with it), and an
    // unrelated noise as loud, all into the mix
    Rig rig ("masking-coherent");
    const std::vector<float> na = Test::noise (91, 0.1, kLen), nb = Test::noise (92, 0.1, kLen);
    std::vector<float> nc (static_cast<size_t> (kLen), 0.0f);
    for (size_t i = 1; i < nc.size (); ++i)
        nc[i] = 0.5f * (na[i] + na[i - 1]);
    Voice& a = rig.add (na, na);
    Voice& b = rig.add (nb, nb);
    Voice& c = rig.add (nc, nc);
    rig.stage ();
    rig.link->headerMut ().focus.store (static_cast<uint32_t> (a.slot) + 1);
    rig.play (3.0);
    const SceneMasking m = rig.link->scene ().masking;
    REQUIRE (m.flags == static_cast<uint32_t> (kMaskingReady));
    CHECK (m.coverSlot[0] == static_cast<uint32_t> (b.slot));
    CHECK (m.coverShare[0] > 0.8f);
    for (int i = 0; i < kSceneCovers; ++i)
        CHECK (m.coverSlot[i] != static_cast<uint32_t> (c.slot));
}

TEST_CASE ("stage: what goes with the part is heard with it")
{
    // a noise with another microphone of it, against an unrelated noise; and the two microphones
    // summed into one part: the same sound in the mix, so the same heard out
    const std::vector<float> na = Test::noise (91, 0.1, kLen), nb = Test::noise (92, 0.15, kLen);
    std::vector<float> nc (static_cast<size_t> (kLen), 0.0f), sum (static_cast<size_t> (kLen), 0.0f);
    for (size_t i = 1; i < nc.size (); ++i)
    {
        nc[i] = 0.5f * (na[i] + na[i - 1]);
        sum[i] = na[i] + nc[i];
    }
    float apart = 0.0f, together = 0.0f;
    {
        Rig rig ("with-apart");
        Voice& a = rig.add (na, na);
        rig.add (nb, nb);
        rig.add (nc, nc);
        rig.stage ();
        rig.link->headerMut ().focus.store (static_cast<uint32_t> (a.slot) + 1);
        rig.play (3.0);
        REQUIRE (rig.link->scene ().masking.flags == static_cast<uint32_t> (kMaskingReady));
        apart = rig.link->scene ().masking.heardOutDb;
    }
    {
        Rig rig ("with-together");
        Voice& d = rig.add (sum, sum);
        rig.add (nb, nb);
        rig.stage ();
        rig.link->headerMut ().focus.store (static_cast<uint32_t> (d.slot) + 1);
        rig.play (3.0);
        REQUIRE (rig.link->scene ().masking.flags == static_cast<uint32_t> (kMaskingReady));
        together = rig.link->scene ().masking.heardOutDb;
    }
    CHECK (apart == doctest::Approx (together).scale (1.0).epsilon (1.0));
}

TEST_CASE ("stage: a part that sounds in bursts is masked at its bursts")
{
    // in the same steady noise: a steady part, and the same power in bursts, 50 ms in every 400 ms
    auto heardOut = [] (bool bursts, const char* name) {
        Rig rig (name);
        std::vector<float> x = Test::noise (101, 0.05, kLen);
        if (bursts)
            for (size_t i = 0; i < x.size (); ++i)
                x[i] = i % 19200 < 2400 ? x[i] * std::sqrt (8.0f) : 0.0f;
        const std::vector<float> rest = Test::noise (102, 0.2, kLen);
        Voice& a = rig.add (x, x);
        rig.add (rest, rest);
        rig.stage ();
        rig.link->headerMut ().focus.store (static_cast<uint32_t> (a.slot) + 1);
        rig.play (9.0);
        const SceneMasking m = rig.link->scene ().masking;
        REQUIRE (m.flags == static_cast<uint32_t> (kMaskingReady));
        return m.heardOutDb;
    };
    const float steady = heardOut (false, "bursts-steady"), bursts = heardOut (true, "bursts-bursts");
    CAPTURE (steady);
    CAPTURE (bursts);
    // its bursts stand 9 dB over its mean; frames that take a burst's edge take less
    CHECK (bursts > steady + 5.0f);
    CHECK (bursts < steady + 10.0f);
}

TEST_CASE ("stage: a part partly the same sound is named so among the covers")
{
    // a noise; an unrelated one as loud; and one that is mostly the first (as another microphone
    // of the same instrument with a sound of its own): it covers only with what is its own
    Rig rig ("masking-partly");
    const std::vector<float> na = Test::noise (111, 0.1, kLen), nb = Test::noise (112, 0.1, kLen), nn = Test::noise (113, 0.1, kLen);
    std::vector<float> nc (static_cast<size_t> (kLen));
    for (size_t i = 0; i < nc.size (); ++i)
        nc[i] = 0.8f * na[i] + 0.6f * nn[i];
    Voice& a = rig.add (na, na);
    Voice& b = rig.add (nb, nb);
    Voice& c = rig.add (nc, nc);
    rig.stage ();
    rig.link->headerMut ().focus.store (static_cast<uint32_t> (a.slot) + 1);
    rig.play (3.0);
    const SceneMasking m = rig.link->scene ().masking;
    REQUIRE (m.flags == static_cast<uint32_t> (kMaskingReady));
    REQUIRE (m.coverSlot[0] == static_cast<uint32_t> (b.slot));
    REQUIRE (m.coverSlot[1] == static_cast<uint32_t> (c.slot));
    CHECK ((m.coverWith & 1u) == 0u);
    CHECK ((m.coverWith & 2u) != 0u);
    // its own sound is 0.36 of its power: against b's, about a quarter of what covers a
    CHECK (m.coverShare[1] / (m.coverShare[0] + m.coverShare[1]) == doctest::Approx (0.36 / 1.36).epsilon (0.25));
}
