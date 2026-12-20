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

#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <limits>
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
    // its blocks come this many samples after the others' (the tap, after the master's processing's
    // latency and a host that processes the tracks ahead of the master)
    int late = 0;
};

struct Rig
{
    std::shared_ptr<Link> link;
    std::vector<std::unique_ptr<Voice>> nodes;
    Voice mix;
    std::unique_ptr<Analyzer> analyzer;
    int fed = 0;
    bool offline = false; // the host rendering: every block flagged so
    int loopFrom = 0, loopTo = 0; // the song played round and round between the two (none: 0, 0)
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
        int at = fed - v.late;
        if (at < 0)
            return;
        if (loopTo > loopFrom && at >= loopTo)
            at = loopFrom + (at - loopFrom) % (loopTo - loopFrom);
        v.writer.beat ();
        ConfigBlock config;
        if (isNode && v.writer.takeConfig (config))
            v.measurer.setFrameOffset (config.frameOffset);
        Measurer::Block b;
        b.playing = true;
        b.position = static_cast<int64_t> (std::llround (at * v.rate));
        b.flags = offline ? static_cast<uint32_t> (kFlagOffline) : 0u;
        v.measurer.process (v.l.data () + at, v.r.data () + at, n, b, v.writer);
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

// A noise of the band from lo to hi Hz alone: `count` sines at random frequencies and phases
// within it, nothing outside it.
std::vector<float> bandOfSines (uint64_t seed, double lo, double hi, int count, double amplitude, int samples)
{
    Test::Noise g (seed);
    std::vector<double> y (static_cast<size_t> (samples), 0.0);
    for (int k = 0; k < count; ++k)
    {
        const double hz = lo + (hi - lo) * (0.5 + 0.5 * g.next ());
        const std::complex<double> turn = std::polar (1.0, 2.0 * Test::kPi * hz / 48000.0);
        std::complex<double> z = std::polar (amplitude, Test::kPi * g.next ());
        for (double& v : y)
        {
            v += z.real ();
            z *= turn;
        }
    }
    std::vector<float> out (y.size ());
    for (size_t i = 0; i < y.size (); ++i)
        out[i] = static_cast<float> (y[i]);
    return out;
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

TEST_CASE ("stage: Bus First and Bus Last are no parts of the mix, and change nothing in the scene")
{
    // the same music twice, the second time with a bus's two ends in the link, heard as any Node
    std::unique_ptr<Scene> seen[2];
    for (int with = 0; with < 2; ++with)
    {
        Rig rig ("buses");
        rig.add (Test::noise (42, 0.3, kLen), Test::noise (43, 0.3, kLen));
        rig.add (Test::noise (7, 0.2, kLen), Test::noise (8, 0.1, kLen));
        rig.stage ();
        if (with)
            for (SlotKind kind : {kSlotFirst, kSlotLast})
            {
                Voice& bus = rig.add (rig.mix.l, rig.mix.r); // it holds the whole mix, as a bus of both would
                rig.link->slot (static_cast<uint32_t> (bus.slot)).kind.store (kind);
            }
        rig.play (4.0);
        seen[with] = std::make_unique<Scene> ();
        REQUIRE (readScene (rig.link->scene (), *seen[with]));
    }
    REQUIRE (seen[0]->parts == 3);
    REQUIRE (seen[1]->parts == 3);
    CHECK (seen[0]->detector == seen[1]->detector);
    // what is heard is the same to the bit; what is solved ends when the computer has the time for
    // it, so that two runs on a busy one differ a little
    CHECK (seen[0]->unexplained == doctest::Approx (seen[1]->unexplained).epsilon (0.01));
    for (int k = 0; k < 3; ++k)
    {
        CAPTURE (k);
        const ScenePart &a = seen[0]->part[k], &b = seen[1]->part[k];
        CHECK (a.slot == b.slot);
        CHECK (a.flags == b.flags);
        CHECK (a.hopEnd == b.hopEnd);
        CHECK (a.frameEnd == b.frameEnd);
        CHECK (a.sumLL == b.sumLL);
        CHECK (a.sumRR == b.sumRR);
        CHECK (a.kL == b.kL);
        CHECK (a.x == b.x);
        CHECK (a.y == b.y);
        CHECK (a.z == b.z);
        CHECK (std::fabs (a.ex - b.ex) < 0.5f);
        CHECK (std::fabs (a.ez - b.ez) < 0.1f);
    }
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

TEST_CASE ("stage: a small lag moves a Node only on a firm peak while its fit is high")
{
    // the mix holds the Node's sound `delay` samples late and nine times its power of a sound from
    // no Node, so the part's fit is about a tenth: 3 samples is read and left (the filters take it
    // in, and a chain on the master reads its phase so), 100 moved as before
    for (int delay : {3, 100})
    {
        CAPTURE (delay);
        Rig rig ("lag-fit");
        const std::vector<float> noise = Test::noise (43, 0.3, kLen), other = Test::noise (44, 0.3, kLen);
        const std::vector<float> restL = Test::noise (51, 0.9, kLen), restR = Test::noise (52, 0.9, kLen);
        Voice& a = rig.add (noise, other);
        std::vector<float> ml = delayed (noise, delay), mr = delayed (other, delay);
        for (size_t i = 0; i < ml.size (); ++i)
        {
            ml[i] += restL[i];
            mr[i] += restR[i];
        }
        rig.stage (ml, mr);
        rig.play (10.0);
        const ScenePart& p = rig.part (a.slot);
        CHECK ((p.flags & kSceneEstimated) != 0);
        CHECK (p.fit < 0.2f);
        CHECK (rig.link->scene ().unexplained == doctest::Approx (0.9).epsilon (0.03)); // the sound from no Node
        CHECK ((p.flags & kSceneLagKnown) != 0);
        if (delay == 3)
        {
            CHECK (p.offset == 0);
            CHECK (p.lag == doctest::Approx (3.0).epsilon (0.03));
        }
        else
        {
            CHECK (p.offset == -100);
            CHECK (std::fabs (p.lag) < 0.05f);
        }
    }
}

TEST_CASE ("stage: a lag every part reads alike is left, and a part's own lag beyond it moves that part")
{
    // three Nodes, the mix hearing all of them 2 samples late (a chain on the master that delays
    // them alike): none moves; then the third 4 samples later still (its own lag on top): it
    // alone moves, by those 4
    for (int extra : {0, 4})
    {
        CAPTURE (extra);
        Rig rig ("lag-common");
        std::vector<float> ml (static_cast<size_t> (kLen), 0.0f), mr (static_cast<size_t> (kLen), 0.0f);
        std::vector<Voice*> v;
        for (int k = 0; k < 3; ++k)
        {
            const std::vector<float> l = Test::noise (61 + 2 * k, 0.3, kLen), r = Test::noise (62 + 2 * k, 0.3, kLen);
            v.push_back (&rig.add (l, r));
            const std::vector<float> dl = delayed (l, 2 + (k == 2 ? extra : 0)), dr = delayed (r, 2 + (k == 2 ? extra : 0));
            for (size_t i = 0; i < ml.size (); ++i)
            {
                ml[i] += dl[i];
                mr[i] += dr[i];
            }
        }
        rig.stage (ml, mr);
        rig.play (10.0);
        for (int k = 0; k < 3; ++k)
        {
            CAPTURE (k);
            const ScenePart& p = rig.part (v[static_cast<size_t> (k)]->slot);
            MESSAGE ("lag ", p.lag, " peak ", p.lagPeak, " fit ", p.fit, " offset ", p.offset);
            CHECK ((p.flags & kSceneLagKnown) != 0);
            CHECK (p.lag == doctest::Approx (2.0).epsilon (0.05));
            CHECK (p.offset == (k == 2 ? -extra : 0));
        }
    }
}

TEST_CASE ("stage: a lag a period away, read nearly as high as the present alignment, is left")
{
    // The mix hears the Node's sound by two paths 320 samples apart, the later a little louder
    // (0.6 against 0.5): the reading stands highest at 320 and about 0.6 as high at 0, as a bass's
    // does a period away from its place. It is read and left. With the later path much the
    // louder (0.7 against 0.3: at 0 about a quarter as high) the Node moves as before.
    for (double early : {0.5, 0.3})
    {
        CAPTURE (early);
        Rig rig ("lag-period");
        const double late = early == 0.5 ? 0.6 : 0.7;
        const std::vector<float> noise = Test::noise (43, 0.3, kLen), other = Test::noise (44, 0.3, kLen);
        Voice& a = rig.add (noise, other);
        const std::vector<float> dl = delayed (noise, 320), dr = delayed (other, 320);
        std::vector<float> ml (noise.size ()), mr (noise.size ());
        for (size_t i = 0; i < ml.size (); ++i)
        {
            ml[i] = static_cast<float> (early * noise[i] + late * dl[i]);
            mr[i] = static_cast<float> (early * other[i] + late * dr[i]);
        }
        rig.stage (ml, mr);
        rig.play (10.0);
        const ScenePart& p = rig.part (a.slot);
        MESSAGE ("lag ", p.lag, " peak ", p.lagPeak, " fit ", p.fit, " offset ", p.offset);
        CHECK ((p.flags & kSceneLagKnown) != 0);
        if (early == 0.5)
        {
            CHECK (p.offset == 0);
            CHECK (p.lag == doctest::Approx (320.0).epsilon (0.003));
        }
        else
        {
            CHECK (p.offset == -320);
            CHECK (std::fabs (p.lag) < 0.5f);
        }
    }
}

TEST_CASE ("stage: a move after which the part's fit falls is undone, and not made again")
{
    // The Node's sound is mostly a noise between 2 and 4 kHz, with a little noise across the band.
    // For the first 10 s the mix holds it as it is; then the little noise comes 400 samples late. Weighed bin by bin the reading stands at 400, far above the present alignment, and the
    // Node's frames move there; but most of its power then sits 400 samples off and its fit falls.
    // 12 s of its sound later the move is undone, and the reading's 400 is not taken again. With
    // the whole of its sound 400 samples late from 10 s on, the move stands.
    const int len = 50 * 48000, from = 10 * 48000;
    for (bool split : {true, false})
    {
        CAPTURE (split);
        Rig rig ("lag-undo");
        const std::vector<float> bl = bandOfSines (45, 2000.0, 4000.0, 60, 0.05, len), br = bandOfSines (46, 2000.0, 4000.0, 60, 0.05, len);
        const std::vector<float> wl = Test::noise (47, 0.01, len), wr = Test::noise (48, 0.01, len);
        std::vector<float> l (bl.size ()), r (bl.size ());
        for (size_t i = 0; i < l.size (); ++i)
        {
            l[i] = bl[i] + wl[i];
            r[i] = br[i] + wr[i];
        }
        Voice& a = rig.add (l, r);
        std::vector<float> ml (l.size ()), mr (l.size ());
        for (size_t i = 0; i < ml.size (); ++i)
        {
            const int k = static_cast<int> (i);
            if (k < from + 400)
            {
                ml[i] = l[i];
                mr[i] = r[i];
            }
            else if (split)
            {
                ml[i] = bl[i] + wl[i - 400];
                mr[i] = br[i] + wr[i - 400];
            }
            else
            {
                ml[i] = l[i - 400];
                mr[i] = r[i - 400];
            }
        }
        rig.stage (ml, mr);
        int64_t most = 0;
        double fitBefore = -1.0, fitMoved = 2.0;
        for (int t = 0; t < 50; ++t)
        {
            rig.play (1.0);
            const ScenePart& p = rig.part (a.slot);
            if (t == 9)
                fitBefore = p.fit;
            if (p.offset == -400)
                fitMoved = std::min (fitMoved, static_cast<double> (p.fit));
            most = std::min (most, p.offset);
            if (t % 5 == 4)
                MESSAGE ("at ", t + 1, " s: lag ", p.lag, " peak ", p.lagPeak, " fit ", p.fit, " offset ", p.offset);
        }
        const ScenePart& p = rig.part (a.slot);
        CHECK (most == -400); // it moved
        if (split)
        {
            CHECK (fitMoved < fitBefore - 0.1);
            CHECK (p.offset == 0);
            CHECK (p.fit > fitMoved + 0.1);
        }
        else
            CHECK (p.offset == -400);
    }
}

TEST_CASE ("stage: the tap's lag moves no part and is never the parts' common lag")
{
    // One Node, the mix its sound, and the tap the mix 2 samples late (the phase of a chain on the
    // master). The tap reads -2 on a firm peak; it is left out of the common lag, so the Node, at
    // 0 and alone among the parts, is not moved by 2; and the tap itself is never moved.
    Rig rig ("lag-tap");
    const std::vector<float> l = Test::noise (81, 0.3, kLen), r = Test::noise (82, 0.3, kLen);
    Voice& a = rig.add (l, r);
    Voice& t = rig.add (delayed (l, 2), delayed (r, 2));
    PartSettings ps {};
    REQUIRE (readSettings (*rig.link, static_cast<uint32_t> (t.slot), ps));
    ps.flags |= kSetRole;
    ps.role = kRoleAfter;
    REQUIRE (writeSettings (*rig.link, static_cast<uint32_t> (t.slot), ps));
    rig.stage (l, r);
    rig.play (11.5);
    const ScenePart& pa = rig.part (a.slot);
    const ScenePart& pt = rig.part (t.slot);
    MESSAGE ("part: lag ", pa.lag, " peak ", pa.lagPeak, " fit ", pa.fit, " offset ", pa.offset, "; tap: lag ", pt.lag, " peak ", pt.lagPeak, " offset ", pt.offset);
    CHECK (rig.link->scene ().tapSlot == static_cast<uint32_t> (t.slot));
    CHECK ((pt.flags & kSceneLagKnown) != 0);
    CHECK (pt.lag == doctest::Approx (-2.0).epsilon (0.05));
    CHECK (pt.offset == 0);
    CHECK ((pa.flags & kSceneLagKnown) != 0);
    CHECK (std::fabs (pa.lag) < 0.05f);
    CHECK (pa.fit > 0.9f);
    CHECK (pa.offset == 0);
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
        // two parts unlike each other: each stands on the data, sharing its sound with none
        CHECK (p.confidence > 0.95f);
        CHECK (p.sharesWith == kSceneNoSlot);
    }
    // the parts explain the mix, which no time shift moves
    const Scene& scene = rig.link->scene ();
    CHECK (scene.unexplained >= 0.0f);
    CHECK (scene.unexplained < 0.02f);
    CHECK (scene.shift < 0.05f);
}

TEST_CASE ("stage: the whole solve's share of a step grows with the parts past 64, up to 2 ms; the fast gain's with their square, up to 4 ms")
{
    CHECK (solveShareMicros (0) == 1000.0);
    CHECK (solveShareMicros (64) == 1000.0);
    CHECK (solveShareMicros (96) == doctest::Approx (1300.0));
    CHECK (solveShareMicros (128) == doctest::Approx (1600.0));
    CHECK (solveShareMicros (192) == doctest::Approx (2000.0)); // 2200 by the line
    CHECK (solveShareMicros (256) == 2000.0);
    CHECK (fastShareMicros (0) == 200.0);
    CHECK (fastShareMicros (64) == 200.0);
    CHECK (fastShareMicros (128) == doctest::Approx (800.0));
    CHECK (fastShareMicros (256) == doctest::Approx (3200.0));
    CHECK (fastShareMicros (512) == 4000.0);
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

namespace {

// every value of a part in the scene a number
bool allNumbers (const ScenePart& p)
{
    const double d[] = {p.sumLL, p.sumRR, p.sumLR, p.pL, p.pR, p.mL, p.mR, p.kL, p.kR, p.hpL, p.hpR, p.hpC, p.hkL, p.hkR};
    const float f[] = {p.x, p.y, p.z, p.width, p.lag, p.lagPeak, p.ex, p.ey, p.ez, p.ew, p.fit, p.hy, p.hyLow, p.hyHigh, p.sone};
    for (double v : d)
        if (!std::isfinite (v))
            return false;
    for (float v : f)
        if (!std::isfinite (v))
            return false;
    for (float v : p.octave)
        if (!std::isfinite (v))
            return false;
    return true;
}

void sceneAllNumbers (const Rig& rig)
{
    const Scene& s = rig.link->scene ();
    for (uint32_t i = 0; i < s.parts; ++i)
    {
        CAPTURE (s.part[i].slot);
        CHECK (allNumbers (s.part[i]));
    }
}

void randomBytes (void* to, size_t n, Test::Noise& g)
{
    auto* b = static_cast<uint8_t*> (to);
    for (size_t i = 0; i < n; ++i)
    {
        g.next ();
        b[i] = static_cast<uint8_t> (g.state >> 29);
    }
}

// three Nodes into a made mix through known gains (as "the Estimated layer" test)
struct ThreeInMix
{
    std::vector<float> na, nbL, nbR, nc, ml, mr;

    explicit ThreeInMix (int len, uint64_t seed)
        : na (Test::noise (seed, 0.25, len)), nbL (Test::noise (seed + 1, 0.25, len)), nbR (Test::noise (seed + 2, 0.25, len)),
          nc (Test::noise (seed + 3, 0.25, len)), ml (static_cast<size_t> (len)), mr (static_cast<size_t> (len))
    {
        for (size_t i = 0; i < ml.size (); ++i)
        {
            ml[i] = static_cast<float> (0.8 * na[i] + 0.6 * nbL[i] + 0.25 * nbR[i] + 0.5 * nc[i]);
            mr[i] = static_cast<float> (0.3 * na[i] + 0.15 * nbL[i] + 0.5 * nbR[i] + 0.5 * nc[i]);
        }
    }

    std::vector<Voice*> onto (Rig& rig) const
    {
        std::vector<Voice*> v = {&rig.add (na, na), &rig.add (nbL, nbR), &rig.add (nc, nc)};
        rig.stage (ml, mr);
        return v;
    }
};

} // namespace

TEST_CASE ("stage: a part whose audio is not a number for a while: its records left out, every value a number, the estimate as before")
{
    // a plug-in before a Node gone wrong for 0.2 s: before the first at 3 s, with a host that puts
    // silence in the mix for what is not a number; before the third at 5 s, with one that lets it
    // through into the mix
    const ThreeInMix made (kLen, 311);
    Rig rig ("nan");
    const std::vector<Voice*> v = made.onto (rig);
    const float nan = std::numeric_limits<float>::quiet_NaN ();
    for (size_t i = 3 * 48000; i < 3 * 48000 + 9600; ++i)
    {
        rig.mix.l[i] -= static_cast<float> (0.8 * v[0]->l[i]);
        rig.mix.r[i] -= static_cast<float> (0.3 * v[0]->l[i]);
        v[0]->l[i] = v[0]->r[i] = nan;
    }
    for (size_t i = 5 * 48000; i < 5 * 48000 + 9600; ++i)
        v[2]->l[i] = v[2]->r[i] = rig.mix.l[i] = rig.mix.r[i] = nan;
    rig.play (11.0);
    CHECK (rig.analyzer->recordsLeftOut () > 0);
    CHECK (rig.analyzer->startedOver () == 0);
    sceneAllNumbers (rig);
    for (const Voice* p : v)
    {
        CAPTURE (p->slot);
        CHECK ((rig.part (p->slot).flags & kSceneEstimated) != 0);
        CHECK (rig.part (p->slot).fit > 0.995f); // the frames on the edges of the first stretch left out whole
    }
    const ScenePart& pa = rig.part (v[0]->slot);
    CHECK (pa.ex == doctest::Approx (azimuthDegrees (0.64, 0.09)).epsilon (0.002));
    CHECK (pa.ez == doctest::Approx (pa.z + 10.0 * std::log10 ((0.64 + 0.09) / 2.0)).epsilon (0.002));
}

TEST_CASE ("stage: records of random bytes and a header of random values: left out, the analysis goes on")
{
    // another build, or a process that ended halfway, writing nonsense into a slot of its own and
    // into the header's fields that the window writes
    const ThreeInMix made (kLen, 321);
    Rig rig ("random");
    const std::vector<Voice*> v = made.onto (rig);
    rig.play (2.0);
    uint8_t id[16];
    Link::newId (id);
    const int bad = rig.link->claimNode (Link::newToken (), id);
    REQUIRE (bad > 0);
    SlotWriter w;
    w.bind (&rig.link->slot (static_cast<uint32_t> (bad)));
    Test::Noise g (99);
    auto frame = std::make_unique<FrameRecord> ();
    const FrameRecord sane = [&] {
        Measurer m;
        REQUIRE (m.prepare (48000.0));
        Test::KeepAll keep;
        Test::feed (m, keep, made.na, made.na, 4800);
        REQUIRE (keep.frames.size () > 2);
        return keep.frames[2];
    }();
    for (int round = 0; round < 60; ++round)
    {
        HopRecord hop;
        randomBytes (&hop, sizeof (hop), g);
        w.onHop (hop);
        if (round % 2 == 0)
            randomBytes (frame.get (), sizeof (FrameRecord), g); // the shape random too
        else
        {
            // a shape that passes, its bins' bits random (values that are not numbers, infinite,
            // denormal, huge) here and there
            *frame = sane;
            for (int k = 0; k < 8; ++k)
            {
                g.next ();
                randomBytes (&frame->bins[(g.state >> 20) % frame->binCount][(g.state >> 40) % 4], sizeof (float), g);
            }
        }
        w.onFrame (*frame);
        w.beat ();
        PartSettings ps;
        randomBytes (&ps, sizeof (ps), g);
        writeSettings (*rig.link, static_cast<uint32_t> (bad), ps);
        g.next ();
        rig.link->headerMut ().focus.store (static_cast<uint32_t> (g.state), std::memory_order_relaxed);
        g.next ();
        rig.link->headerMut ().response.store (static_cast<uint32_t> (g.state), std::memory_order_relaxed);
        g.next ();
        rig.link->headerMut ().listening.store (static_cast<uint32_t> (g.state), std::memory_order_relaxed);
        rig.play (0.05);
    }
    rig.link->headerMut ().focus.store (0, std::memory_order_relaxed);
    rig.link->headerMut ().response.store (kResponseNormal, std::memory_order_relaxed);
    rig.play (3.0);
    CHECK (rig.analyzer->recordsLeftOut () > 30);
    CHECK (rig.analyzer->startedOver () == 0);
    sceneAllNumbers (rig);
    for (const Voice* p : v)
    {
        CAPTURE (p->slot);
        CHECK ((rig.part (p->slot).flags & kSceneEstimated) != 0);
    }
}

TEST_CASE ("stage: memory refused at any point of a pass in which a part comes: the analysis lets go, and comes back")
{
    // each allocation of the pass in turn refused, as a computer out of memory would: the pass
    // lets go of what it had made (the estimate alone, or everything learnt), the next ones go on,
    // every value a number throughout (and, under the address sanitizer, nothing read or written
    // out of bounds). The passes are the same up to the one refused: the same records, read in the
    // same order.
#if defined(_ITERATOR_DEBUG_LEVEL) && _ITERATOR_DEBUG_LEVEL != 0
    // Not here: the checked containers of a debug build allocate in constructors that may not
    // throw (an empty vector's own record), so a refused allocation ends the program in the
    // library, not in the code under test.
    MESSAGE ("not run in a build with checked containers");
#else
    const int len = static_cast<int> (2.5 * 48000);
    const ThreeInMix made (len, 331);
    const std::vector<float> nd = Test::noise (335, 0.2, len);
    int refused = 0, startedOver = 0, estimateLetGo = 0;
    long long estimateK = 0;
    for (long long k = 1; k < 2000; ++k)
    {
        Rig rig (("refused" + std::to_string (k)).c_str ());
        made.onto (rig);
        rig.play (1.0);
        rig.add (nd, nd);
        // the passes in which it comes: its Own layer, Hearing and the lag in the first, the
        // estimate's place for it in the next
        const long long from = gAllocations.load ();
        gRefuseAt = from + k;
        rig.play (0.15);
        gRefuseAt = 0;
        if (gAllocations.load () < from + k)
            break; // the passes made fewer allocations: every one has been refused
        ++refused;
        startedOver += rig.analyzer->startedOver ();
        if (rig.analyzer->estimateWaiting ())
        {
            ++estimateLetGo;
            if (estimateK == 0)
                estimateK = k;
        }
        rig.play (0.5);
        CAPTURE (k);
        CHECK (rig.link->scene ().parts == 5);
        sceneAllNumbers (rig);
    }
    MESSAGE ("allocations refused: " << refused << "; passes that let everything go: " << startedOver
                                     << "; that let the estimate go: " << estimateLetGo);
    CHECK (refused > 5);
    CHECK (startedOver > 0);
    REQUIRE (estimateLetGo > 0);

    // the estimate let go: tried again after its wait, and back (the same pass, longer signals)
    const ThreeInMix longer (kLen, 331);
    const std::vector<float> ndLonger = Test::noise (335, 0.2, kLen);
    Rig rig ("refusedBack");
    const std::vector<Voice*> v = longer.onto (rig);
    rig.play (1.0);
    rig.add (ndLonger, ndLonger);
    // (the same records as in the loop up to here: the signals' first 2.5 s are the same)
    gRefuseAt = gAllocations.load () + estimateK;
    rig.play (0.15);
    gRefuseAt = 0;
    CHECK (rig.analyzer->estimateWaiting ());
    rig.play (9.0);
    CHECK (rig.analyzer->estimateWaiting ());
    sceneAllNumbers (rig);
    rig.play (1.7);
    CHECK_FALSE (rig.analyzer->estimateWaiting ());
    CHECK (rig.link->scene ().solves > 0);
    for (const Voice* p : v)
    {
        CAPTURE (p->slot);
        CHECK ((rig.part (p->slot).flags & kSceneInSolve) != 0);
    }
    sceneAllNumbers (rig);
#endif
}

TEST_CASE ("stage: stopped, the Stage hearing silence or a hiss of its own: the estimate kept as it was, and right when the song plays again")
{
    // REAPER stopped: the tracks' plug-ins no longer called, the master's called on, with silence
    // or with what its own plug-ins make (a tape emulation's hiss at -80 dBFS here); the song then
    // played again from where it stopped
    for (const double hissAmplitude : {0.0, 1.0e-4})
    {
        CAPTURE (hissAmplitude);
        const ThreeInMix made (kLen, 341);
        Rig rig (hissAmplitude > 0.0 ? "stopHiss" : "stopQuiet");
        const std::vector<Voice*> v = made.onto (rig);
        rig.play (4.0);
        std::vector<ScenePart> before;
        for (const Voice* p : v)
        {
            before.push_back (rig.part (p->slot));
            CHECK ((before.back ().flags & kSceneEstimated) != 0);
        }
        const uint64_t solves = rig.link->scene ().solves;

        const std::vector<float> hiss = Test::noise (349, hissAmplitude, 30 * 48000);
        double stepMicros = 0.0, stepMost = 0.0;
        int steps = 0;
        for (int block = 0; block < 3000; ++block) // 30 s of 10 ms blocks
        {
            rig.mix.writer.beat ();
            Measurer::Block b;
            b.playing = false;
            const float* h = hiss.data () + static_cast<size_t> (block) * 480;
            rig.mix.measurer.process (h, h, 480, b, rig.mix.writer);
            if ((block + 1) % 5 != 0)
                continue;
            const auto t0 = std::chrono::steady_clock::now ();
            rig.analyzer->step (0.05);
            const double us = std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now () - t0).count ();
            stepMicros += us;
            stepMost = std::max (stepMost, us);
            ++steps;
        }
        MESSAGE ("stopped, the Stage hearing ", std::string (hissAmplitude > 0.0 ? "a hiss" : "silence"), ": a step ", stepMicros / steps,
                 " us on average, ", stepMost, " us at most");
        CHECK (rig.link->scene ().solves == solves); // nothing went in
        for (const Voice* p : v)
        {
            CAPTURE (p->slot);
            CHECK ((rig.part (p->slot).flags & kSceneEstimated) != 0);
        }

        rig.play (0.25);
        for (size_t i = 0; i < v.size (); ++i)
        {
            CAPTURE (v[i]->slot);
            const ScenePart& p = rig.part (v[i]->slot);
            CHECK ((p.flags & kSceneEstimated) != 0);
            CHECK (p.fit > 0.999f);
            CHECK (p.ex == doctest::Approx (before[i].ex).scale (1.0).epsilon (0.01));
            CHECK (p.ez == doctest::Approx (before[i].ez).scale (1.0).epsilon (0.02));
        }
    }
}

TEST_CASE ("stage: a Node after the master's processing is the tap: out of the solve, the parts heard after it, sure once settled")
{
    // two Nodes into a made mix; a third carries the mix after the master's processing (half the
    // level, a little of each side into the other), its role set so
    Rig rig ("tap");
    const std::vector<float> na = Test::noise (71, 0.25, kLen), nbL = Test::noise (72, 0.25, kLen), nbR = Test::noise (73, 0.25, kLen);
    Voice& a = rig.add (na, na);
    Voice& b = rig.add (nbL, nbR);
    std::vector<float> ml (static_cast<size_t> (kLen)), mr (ml.size ()), tl (ml.size ()), tr (ml.size ());
    for (size_t i = 0; i < ml.size (); ++i)
    {
        ml[i] = static_cast<float> (0.8 * na[i] + 0.5 * nbL[i] + 0.1 * nbR[i]);
        mr[i] = static_cast<float> (0.3 * na[i] + 0.1 * nbL[i] + 0.6 * nbR[i]);
        tl[i] = static_cast<float> (0.5 * ml[i] + 0.05 * mr[i]);
        tr[i] = static_cast<float> (0.05 * ml[i] + 0.5 * mr[i]);
    }
    Voice& t = rig.add (tl, tr);
    PartSettings ps {};
    REQUIRE (readSettings (*rig.link, static_cast<uint32_t> (t.slot), ps));
    ps.flags |= kSetRole;
    ps.role = kRoleAfter;
    REQUIRE (writeSettings (*rig.link, static_cast<uint32_t> (t.slot), ps));
    rig.stage (ml, mr);

    rig.play (11.5);
    const Scene& s = rig.link->scene ();
    CHECK (s.tapSlot == static_cast<uint32_t> (t.slot));
    CHECK (s.detector == kDetectorQuiet);
    CHECK (s.added < 0.01f);
    // a steady processing: well under the movement that draws fewer bands as sure (0.8 dB); a
    // processing that mixes the sides moves the power per frame a little with each frame's stereo
    // content, most in the narrow low bands
    for (int k = 1; k < kBands; ++k)
        CHECK (s.movement[k] < 0.6f);
    const ScenePart& pt = rig.part (t.slot);
    CHECK ((pt.flags & kSceneTap) != 0);
    CHECK ((pt.flags & kSceneInSolve) == 0);
    // a: the same signal into both sides, after the processing at 0.415 and 0.19
    const double aL = 0.5 * 0.8 + 0.05 * 0.3, aR = 0.05 * 0.8 + 0.5 * 0.3;
    const ScenePart& pa = rig.part (a.slot);
    CHECK ((pa.flags & kSceneEstimated) != 0);
    CHECK (pa.ex == doctest::Approx (azimuthDegrees (aL * aL, aR * aR)).epsilon (0.02));
    CHECK (pa.hpL / pa.hpR == doctest::Approx (aL * aL / (aR * aR)).epsilon (0.02));
    // b: its two sides, each through the mix and the processing
    const double bLL = 0.5 * 0.5 + 0.05 * 0.1, bRL = 0.5 * 0.1 + 0.05 * 0.6, bLR = 0.05 * 0.5 + 0.5 * 0.1, bRR = 0.05 * 0.1 + 0.5 * 0.6;
    const ScenePart& pb = rig.part (b.slot);
    CHECK (pb.hpL / pb.hpR == doctest::Approx ((bLL * bLL + bRL * bRL) / (bLR * bLR + bRR * bRR)).epsilon (0.02));
    for (const Voice* v : {&a, &b})
    {
        const ScenePart& p = rig.part (v->slot);
        INFO ("slot " << v->slot << ", why " << p.why);
        CHECK ((p.flags & kSceneSure) != 0);
        CHECK (p.why == 0u);
        CHECK (p.sureBands != 0u);
    }
}

TEST_CASE ("stage: a part is drawn as sure only where the Nodes explain 99.5 % of the mix where it sounds")
{
    // two Nodes into a made mix with a steady noise from no Node: faint at about 20 % of the mix,
    // the parts' fit about 0.8 and nothing sure (the detector quiet: nothing moves); 35 dB under,
    // both sure
    for (const double k : {0.02, 0.4})
    {
        INFO ("the noise from no Node at " << k);
        Rig rig ("fit");
        const std::vector<float> na = Test::noise (81, 0.25, kLen), nbL = Test::noise (82, 0.25, kLen), nbR = Test::noise (83, 0.25, kLen);
        const std::vector<float> n1 = Test::noise (84, 0.25, kLen), n2 = Test::noise (85, 0.25, kLen);
        Voice& a = rig.add (na, na);
        Voice& b = rig.add (nbL, nbR);
        std::vector<float> ml (static_cast<size_t> (kLen)), mr (ml.size ());
        for (size_t i = 0; i < ml.size (); ++i)
        {
            ml[i] = static_cast<float> (0.8 * na[i] + 0.5 * nbL[i] + 0.1 * nbR[i] + k * n1[i]);
            mr[i] = static_cast<float> (0.3 * na[i] + 0.1 * nbL[i] + 0.6 * nbR[i] + k * n2[i]);
        }
        rig.stage (ml, mr);
        rig.play (11.5);
        const Scene& s = rig.link->scene ();
        CHECK (s.detector == kDetectorQuiet);
        for (const Voice* v : {&a, &b})
        {
            const ScenePart& p = rig.part (v->slot);
            INFO ("slot " << v->slot << ", why " << p.why << ", fit " << p.fit << ", confidence " << p.confidence);
            CHECK ((p.flags & kSceneEstimated) != 0);
            CHECK (p.confidence >= 0.95f);
            if (k < 0.1)
            {
                CHECK (p.fit > 0.99f);
                CHECK ((p.flags & kSceneSure) != 0);
                CHECK (p.why == 0u);
            }
            else
            {
                CHECK (p.fit < 0.9f);
                CHECK ((p.flags & kSceneSure) == 0);
                CHECK ((p.why & kWhyUnexplained) != 0u);
            }
        }
    }
}

TEST_CASE ("stage: the tap's frames come after the mix's: waited for up to a second, its values as on time; later, nothing sure")
{
    // as above, the tap's blocks coming 0.34 s after the others' (REAPER after a mastering chain of
    // 7566 samples, with its 0.2 s render-ahead), then 1.5 s after them
    for (const int late : {16320, 72000})
    {
        INFO ("the tap " << late << " samples late");
        Rig rig ("taplate");
        const std::vector<float> na = Test::noise (71, 0.25, kLen), nbL = Test::noise (72, 0.25, kLen), nbR = Test::noise (73, 0.25, kLen);
        Voice& a = rig.add (na, na);
        Voice& b = rig.add (nbL, nbR);
        std::vector<float> ml (static_cast<size_t> (kLen)), mr (ml.size ()), tl (ml.size ()), tr (ml.size ());
        for (size_t i = 0; i < ml.size (); ++i)
        {
            ml[i] = static_cast<float> (0.8 * na[i] + 0.5 * nbL[i] + 0.1 * nbR[i]);
            mr[i] = static_cast<float> (0.3 * na[i] + 0.1 * nbL[i] + 0.6 * nbR[i]);
            tl[i] = static_cast<float> (0.5 * ml[i] + 0.05 * mr[i]);
            tr[i] = static_cast<float> (0.05 * ml[i] + 0.5 * mr[i]);
        }
        Voice& t = rig.add (tl, tr);
        t.late = late;
        PartSettings ps {};
        REQUIRE (readSettings (*rig.link, static_cast<uint32_t> (t.slot), ps));
        ps.flags |= kSetRole;
        ps.role = kRoleAfter;
        REQUIRE (writeSettings (*rig.link, static_cast<uint32_t> (t.slot), ps));
        rig.stage (ml, mr);

        rig.play (11.5);
        const Scene& s = rig.link->scene ();
        CHECK (s.tapSlot == static_cast<uint32_t> (t.slot));
        CHECK (s.detector == kDetectorQuiet);
        const double aL = 0.5 * 0.8 + 0.05 * 0.3, aR = 0.05 * 0.8 + 0.5 * 0.3;
        const double bLL = 0.5 * 0.5 + 0.05 * 0.1, bRL = 0.5 * 0.1 + 0.05 * 0.6, bLR = 0.05 * 0.5 + 0.5 * 0.1, bRR = 0.05 * 0.1 + 0.5 * 0.6;
        const ScenePart& pa = rig.part (a.slot);
        const ScenePart& pb = rig.part (b.slot);
        if (late < 48000)
        {
            CHECK (s.added < 0.01f);
            CHECK (pa.ex == doctest::Approx (azimuthDegrees (aL * aL, aR * aR)).epsilon (0.02));
            CHECK (pa.hpL / pa.hpR == doctest::Approx (aL * aL / (aR * aR)).epsilon (0.02));
            CHECK (pb.hpL / pb.hpR == doctest::Approx ((bLL * bLL + bRL * bRL) / (bLR * bLR + bRR * bRR)).epsilon (0.02));
            for (const ScenePart* p : {&pa, &pb})
            {
                INFO ("why " << p->why);
                CHECK ((p->flags & kSceneSure) != 0);
                CHECK (p->why == 0u);
            }
        }
        else
        {
            // past the wait: the mix's frames go in without the tap's, and no part is drawn as sure
            for (const ScenePart* p : {&pa, &pb})
            {
                INFO ("why " << p->why);
                CHECK ((p->flags & kSceneSure) == 0);
                CHECK ((p->why & kWhyMeasuring) != 0u);
            }
        }
    }
}

TEST_CASE ("stage: the Nodes over a second ahead of the Stage: their frames are kept for it, and each is shown at the Stage's moment")
{
    // a chain with a long latency before the Stage, and a host that processes the tracks ahead of the
    // master: the mix comes 1.1 s after the Nodes. b stops for two seconds and comes back 12 dB louder
    // (its Node first, the mix after): its level against the mix must be the one of the same moment.
    // Then round a loop of 3 s.
    const int late = 52800, len = 24 * 48000;
    Rig rig ("ahead");
    const std::vector<float> na = Test::noise (171, 0.25, len);
    std::vector<float> nb = Test::noise (172, 0.1, len);
    for (int i = 0; i < len; ++i)
        nb[static_cast<size_t> (i)] *= i < 8 * 48000 ? 1.0f : i < 10 * 48000 ? 0.0f : 4.0f;
    Voice& a = rig.add (na, na);
    Voice& b = rig.add (nb, nb);
    std::vector<float> m (static_cast<size_t> (len));
    for (size_t i = 0; i < m.size (); ++i)
        m[i] = static_cast<float> (0.7 * na[i] + 0.5 * nb[i]);
    rig.stage (m, m);
    rig.mix.late = late;
    rig.play (7.5);
    CHECK (rig.link->scene ().unexplained < 0.01f);
    for (const Voice* v : {&a, &b})
    {
        CAPTURE (v->slot);
        CAPTURE (rig.part (v->slot).why);
        CHECK ((rig.part (v->slot).flags & kSceneSure) != 0);
    }
    // the windows end where the Stage is, whatever the Node has sent since
    CHECK (std::llabs (rig.part (a.slot).frameEnd - rig.part (0).frameEnd) <= 2048);
    // through b's rest and its return, each sure reading of a is right for the moment it is shown at
    const double quiet = 10.0 * std::log10 (0.49 * 0.0625 / (0.49 * 0.0625 + 0.25 * 0.01)), alone = 0.0;
    const double loud = 10.0 * std::log10 (0.49 * 0.0625 / (0.49 * 0.0625 + 0.25 * 0.16));
    int sure = 0;
    while (rig.fed < 16 * 48000)
    {
        rig.play (0.05);
        const ScenePart& p = rig.part (a.slot);
        const double at = static_cast<double> (rig.part (0).frameEnd) / 48000.0;
        if (!(p.flags & kSceneSure))
            continue;
        ++sure;
        CAPTURE (at);
        if (at < 7.9)
            CHECK (p.ez == doctest::Approx (quiet).scale (1.0).epsilon (0.15));
        else if (at > 9.2 && at < 9.9)
            CHECK (p.ez == doctest::Approx (alone).scale (1.0).epsilon (0.15));
        else if (at > 11.2)
            CHECK (p.ez == doctest::Approx (loud).scale (1.0).epsilon (0.15));
    }
    CHECK (sure > 60);
    rig.loopFrom = 12 * 48000;
    rig.loopTo = 15 * 48000;
    rig.play (6.0);
    CHECK (rig.part (a.slot).ez == doctest::Approx (loud).scale (1.0).epsilon (0.2));
    CHECK ((rig.part (a.slot).flags & kSceneSure) != 0);
    CHECK ((rig.part (b.slot).flags & kSceneSure) != 0);
    CHECK (rig.link->scene ().unexplained < 0.02f);
}

TEST_CASE ("stage: after the master's processing, a part that rests is shown at the tap's moment, as without a tap")
{
    // the tap the mix itself (nothing after the master): every value must be the one without a tap. b
    // sounds for 0.3 s and rests for 0.6, while c turns the mix up and down by 12 dB.
    struct Seen
    {
        float z;
        bool sure;
    };
    std::vector<Seen> seen[2];
    const std::vector<float> na = Test::noise (181, 0.1, kLen);
    std::vector<float> nb = Test::noise (182, 0.25, kLen), nc = Test::noise (183, 0.25, kLen);
    for (int i = 0; i < kLen; ++i)
    {
        if (i % 43200 >= 14400)
            nb[static_cast<size_t> (i)] = 0.0f;
        nc[static_cast<size_t> (i)] *= (i / 33600) % 2 == 0 ? 1.0f : 0.25f;
    }
    for (const bool tap : {false, true})
    {
        Rig rig ("tapsame");
        Voice& a = rig.add (na, na);
        Voice& b = rig.add (nb, nb);
        Voice& c = rig.add (nc, nc);
        std::vector<float> m (static_cast<size_t> (kLen));
        for (size_t i = 0; i < m.size (); ++i)
            m[i] = 0.5f * (na[i] + nb[i] + nc[i]);
        if (tap)
        {
            Voice& t = rig.add (m, m);
            PartSettings ps {};
            REQUIRE (readSettings (*rig.link, static_cast<uint32_t> (t.slot), ps));
            ps.flags |= kSetRole;
            ps.role = kRoleAfter;
            REQUIRE (writeSettings (*rig.link, static_cast<uint32_t> (t.slot), ps));
        }
        rig.stage (m, m);
        rig.play (6.0);
        for (int k = 0; k < 110; ++k)
        {
            rig.play (0.05);
            for (const Voice* v : {&a, &b, &c})
                seen[tap ? 1 : 0].push_back ({rig.part (v->slot).ez, (rig.part (v->slot).flags & kSceneSure) != 0});
        }
    }
    REQUIRE (seen[0].size () == seen[1].size ());
    int sure = 0;
    double most = 0.0;
    for (size_t k = 0; k < seen[0].size (); ++k)
        if (seen[0][k].sure && seen[1][k].sure)
        {
            ++sure;
            most = std::max (most, static_cast<double> (std::fabs (seen[0][k].z - seen[1][k].z)));
        }
    MESSAGE ("sure with and without the tap: " << sure << " of " << seen[0].size () << " readings, the most between them " << most << " dB");
    CHECK (sure > 100);
    CHECK (most < 0.6);
}

TEST_CASE ("stage: a part whose polarity is turned after its Node is lined up by what it is, not moved to a wrong peak")
{
    // a bass, turned: nothing to move; a wide noise, turned and 37 samples late: moved by those 37; and the
    // bass as it is: as before
    const std::vector<float> bass = bandOfSines (191, 60.0, 200.0, 24, 0.05, kLen), wide = Test::noise (192, 0.25, kLen), other = Test::noise (193, 0.05, kLen);
    for (const int what : {0, 1, 2})
    {
        CAPTURE (what);
        Rig rig ("turned");
        const std::vector<float>& x = what == 1 ? wide : bass;
        const std::vector<float> held = scaled (what == 1 ? delayed (wide, 37) : bass, what == 2 ? 0.8 : -0.8);
        Voice& a = rig.add (x, x);
        rig.add (other, other);
        std::vector<float> m (static_cast<size_t> (kLen));
        for (size_t i = 0; i < m.size (); ++i)
            m[i] = held[i] + other[i];
        rig.stage (m, m);
        rig.play (11.5);
        const ScenePart& p = rig.part (a.slot);
        CHECK (p.offset == (what == 1 ? -37 : 0));
        if (what == 1)
            CHECK (std::fabs (p.lag) < 1.0f);
    }
}

TEST_CASE ("stage: a role whose settings cannot be read for a moment stays as it was, and is read at the next step")
{
    Rig rig ("torn");
    const std::vector<float> na = Test::noise (201, 0.25, kLen), nb = Test::noise (202, 0.25, kLen);
    Voice& a = rig.add (na, nb);
    Voice& t = rig.add (scaled (na, 0.5), scaled (nb, 0.5));
    const auto role = [&] (uint32_t to) {
        PartSettings ps {};
        REQUIRE (readSettings (*rig.link, static_cast<uint32_t> (t.slot), ps));
        ps.flags |= kSetRole;
        ps.role = to;
        REQUIRE (writeSettings (*rig.link, static_cast<uint32_t> (t.slot), ps));
    };
    role (kRoleAfter);
    rig.stage (scaled (na, 0.8), scaled (nb, 0.8));
    rig.play (3.0);
    REQUIRE (rig.link->scene ().tapSlot == static_cast<uint32_t> (t.slot));
    role (kRolePart);
    Slot& s = rig.link->slot (static_cast<uint32_t> (t.slot));
    s.settingsSeq.fetch_add (1); // a writer halfway
    rig.play (0.5);
    CHECK (rig.link->scene ().tapSlot == static_cast<uint32_t> (t.slot));
    CHECK ((rig.part (a.slot).flags & kSceneEstimated) != 0);
    s.settingsSeq.fetch_add (1);
    rig.play (0.05);
    CHECK (rig.link->scene ().tapSlot == kSceneNoSlot);
}

TEST_CASE ("stage: a sure part whose double comes in is at no moment drawn as sure and wrong")
{
    Rig rig ("double");
    const std::vector<float> na = Test::noise (211, 0.25, kLen), nc = Test::noise (212, 0.25, kLen);
    std::vector<float> nb = Test::noise (213, 0.0025, kLen); // a again from 6 s on, with a little of its own
    for (int i = 0; i < kLen; ++i)
        nb[static_cast<size_t> (i)] = i < 6 * 48000 ? 0.0f : nb[static_cast<size_t> (i)] + 0.9f * na[static_cast<size_t> (i)];
    Voice& a = rig.add (na, na);
    Voice& b = rig.add (nb, nb);
    Voice& c = rig.add (nc, nc);
    std::vector<float> m (static_cast<size_t> (kLen));
    for (size_t i = 0; i < m.size (); ++i)
        m[i] = 0.5f * na[i] + 0.8f * nb[i] + 0.4f * nc[i];
    rig.stage (m, m);
    rig.play (5.9);
    REQUIRE ((rig.part (a.slot).flags & kSceneSure) != 0);
    int wrong = 0, sure = 0;
    while (rig.fed < kLen - 4800)
    {
        rig.play (0.05);
        for (const Voice* v : {&a, &b, &c})
        {
            const ScenePart& p = rig.part (v->slot);
            if (!(p.flags & kSceneSure) || !(p.pL > 0.0))
                continue;
            ++sure;
            const double k = v == &a ? 0.5 : v == &b ? 0.8 : 0.4;
            wrong += std::fabs (10.0 * std::log10 ((p.hpL + p.hpR) / (p.pL + p.pR)) - 20.0 * std::log10 (k)) > 1.0 ? 1 : 0;
        }
    }
    MESSAGE ("drawn as sure " << sure << " times, wrong " << wrong);
    CHECK (wrong == 0);
    CHECK (sure > 20);
}

TEST_CASE ("stage: what it takes to be drawn as sure, as it was measured")
{
    // the made cases the limits were measured on (core/stage/analyzer.h) are to be run again before any
    // of these is moved
    CHECK (kSureStays.offDb == 0.6);
    CHECK (kSureStays.moveDb == 1.0);
    CHECK (kSureStays.apartDb == 0.7);
    CHECK (kSureSpreads == 2.0);
    CHECK (kSureChances == 3.0);
    CHECK (kSureTapMoves == 0.2);
    CHECK (kSureFit == 0.995);
    CHECK (kSureSettleSeconds == 4.0);
    CHECK (kSureWayDb == 0.5);
    // it begins inside the limits it stays within
    CHECK (kSureBegins.offDb < kSureStays.offDb);
    CHECK (kSureBegins.moveDb < kSureStays.moveDb);
    CHECK (kSureBegins.apartDb < kSureStays.apartDb);
}

TEST_CASE ("stage: a gain that moves on some parts leaves those unsure, and not the others")
{
    // from 7 s on, what two low parts go through moves by 5 dB four times a second, as a compressor on
    // their bus would: not sure any more, while the two that sound far above them stay so
    Rig rig ("some");
    std::vector<std::vector<float>> n;
    const float k[4] = {0.5f, 0.4f, 0.6f, 0.45f};
    for (int i = 0; i < 4; ++i)
    {
        n.push_back (i < 2 ? bandOfSines (230 + static_cast<uint64_t> (i), 100.0, 600.0, 60, 0.02, kLen)
                           : bandOfSines (230 + static_cast<uint64_t> (i), 2600.0, 9000.0, 200, 0.01, kLen));
        rig.add (n.back (), n.back ());
    }
    std::vector<float> m (static_cast<size_t> (kLen));
    for (size_t i = 0; i < m.size (); ++i)
    {
        const double t = static_cast<double> (i) / 48000.0;
        const float g = t < 7.0 ? 1.0f : static_cast<float> (std::pow (10.0, -5.0 * (0.5 - 0.5 * std::cos (2.0 * Test::kPi * 4.0 * (t - 7.0))) / 20.0));
        m[i] = g * (k[0] * n[0][i] + k[1] * n[1][i]) + k[2] * n[2][i] + k[3] * n[3][i];
    }
    rig.stage (m, m);
    rig.play (6.9);
    for (const auto& v : rig.nodes)
    {
        const ScenePart& p = rig.part (v->slot);
        INFO ("why " << p.why << ", fit " << p.fit << ", doubt " << p.doubt);
        CHECK (p.doubt < 0.8f);
        CHECK ((p.why & kWhyDetector) == 0u);
    }
    rig.play (2.1);
    int moved = 0, still = 0, looks = 0;
    while (rig.fed < kLen - 4800)
    {
        rig.play (0.05);
        ++looks;
        for (int i = 0; i < 4; ++i)
        {
            const ScenePart& p = rig.part (rig.nodes[static_cast<size_t> (i)]->slot);
            if (i >= 2)
            {
                still += (p.flags & kSceneSure) ? 1 : 0;
                continue;
            }
            moved += (p.flags & kSceneSure) ? 1 : 0;
            CHECK ((p.why & kWhyDetector) != 0u);
            CHECK (p.doubt > 0.5f);
        }
    }
    MESSAGE ("looks " << looks << ": the moved drawn as sure " << moved << " times, the others " << still << " of " << 2 * looks);
    CHECK (moved == 0);
    CHECK (still > looks);
}

TEST_CASE ("stage: a part whose fader moves is measuring until it holds")
{
    // a fader that rises by 1.5 dB a second from 6 s to 9 s
    Rig rig ("fader");
    const std::vector<float> na = Test::noise (251, 0.1, kLen), nb = Test::noise (252, 0.1, kLen);
    Voice& a = rig.add (na, na);
    Voice& b = rig.add (nb, nb);
    std::vector<float> m (static_cast<size_t> (kLen));
    for (size_t i = 0; i < m.size (); ++i)
    {
        const double t = static_cast<double> (i) / 48000.0;
        m[i] = 0.5f * nb[i] + static_cast<float> (0.5 * std::pow (10.0, 1.5 * std::clamp (t - 6.0, 0.0, 3.0) / 20.0)) * na[i];
    }
    rig.stage (m, m);
    rig.play (5.9);
    CHECK ((rig.part (a.slot).flags & kSceneSure) != 0);
    CHECK ((rig.part (b.slot).flags & kSceneSure) != 0);
    rig.play (1.6);
    while (rig.fed < 9 * 48000)
    {
        rig.play (0.05);
        CHECK ((rig.part (a.slot).why & kWhyMeasuring) != 0u);
    }
}

TEST_CASE ("stage: a master's processing that moves its gain from frame to frame puts each part's level in doubt")
{
    Rig rig ("jumps");
    const std::vector<float> na = Test::noise (241, 0.2, kLen), nb = Test::noise (242, 0.2, kLen);
    Voice& a = rig.add (na, na);
    rig.add (nb, nb);
    std::vector<float> m (static_cast<size_t> (kLen)), after (m.size ());
    for (size_t i = 0; i < m.size (); ++i)
    {
        m[i] = 0.5f * (na[i] + nb[i]);
        after[i] = m[i] * ((i / 2048) % 2 == 0 ? 1.0f : 0.6f); // 4.4 dB from frame to frame
    }
    Voice& t = rig.add (after, after);
    PartSettings ps {};
    REQUIRE (readSettings (*rig.link, static_cast<uint32_t> (t.slot), ps));
    ps.flags |= kSetRole;
    ps.role = kRoleAfter;
    REQUIRE (writeSettings (*rig.link, static_cast<uint32_t> (t.slot), ps));
    rig.stage (m, m);
    rig.play (10.0);
    const ScenePart& p = rig.part (a.slot);
    CHECK ((p.flags & kSceneEstimated) != 0);
    CHECK (p.doubt > 0.7f); // the estimate before the processing is right: all of it is the moving gain
    CHECK (p.doubt < 1.2f);
    CHECK (p.why == kWhyDetector);
}

TEST_CASE ("stage: how far off a part can be, held to the limits")
{
    const auto why = [] (double off, double spread, double chance, double move, double apart, double tapMoves = 0.0, bool wasSure = false) {
        Estimator::Check c;
        c.ready = true;
        c.off = off;
        c.spread = spread;
        c.chance = chance;
        c.move = move;
        c.apart = apart;
        float doubt = 0.0f;
        return reasonsOff (c, tapMoves, wasSure, doubt);
    };
    const uint32_t off = kWhyDetector, others = kWhyConfidence;
    CHECK (why (0.1, 0.05, 0.05, 0.5, 0.2) == 0u);
    // each share alone, and the shares together
    CHECK (why (0.49, 0.0, 0.0, 0.0, 0.0) == 0u);
    CHECK (why (0.51, 0.0, 0.0, 0.0, 0.0) == off);
    CHECK (why (0.0, 0.24, 0.0, 0.0, 0.0) == 0u);
    CHECK (why (0.0, 0.26, 0.0, 0.0, 0.0) == off);
    CHECK (why (0.0, 0.0, 0.16, 0.0, 0.0) == 0u);
    CHECK (why (0.0, 0.0, 0.17, 0.0, 0.0) == others);
    CHECK (why (0.0, 0.0, 0.0, 0.0, 0.0, 2.4) == 0u);
    CHECK (why (0.0, 0.0, 0.0, 0.0, 0.0, 2.6) == off);
    CHECK (why (0.2, 0.05, 0.08, 0.0, 0.0) == off);
    CHECK (why (0.1, 0.05, 0.11, 0.0, 0.0) == others);
    CHECK (why (0.0, 0.0, 0.0, 0.89, 0.0) == 0u);
    CHECK (why (0.0, 0.0, 0.0, 0.91, 0.0) == off);
    CHECK (why (0.0, 0.0, 0.0, 0.0, 0.59) == 0u);
    CHECK (why (0.0, 0.0, 0.0, 0.0, 0.61) == others);
    // one that was sure stays so up to the wider limits, and no further
    CHECK (why (0.59, 0.0, 0.0, 0.99, 0.69, 0.0, true) == 0u);
    CHECK (why (0.61, 0.0, 0.0, 0.0, 0.0, 0.0, true) == off);
    CHECK (why (0.0, 0.0, 0.21, 0.0, 0.0, 0.0, true) == others);
    CHECK (why (0.0, 0.0, 0.0, 1.01, 0.0, 0.0, true) == off);
    CHECK (why (0.0, 0.0, 0.0, 0.0, 0.71, 0.0, true) == others);
    // not read, or not a number: never sure
    CHECK (why (std::nan (""), 0.0, 0.0, 0.0, 0.0) == kWhyMeasuring);
    CHECK (why (0.0, 0.0, 0.0, std::nan (""), 0.0) == kWhyMeasuring);
    CHECK (why (0.0, 0.0, 0.0, 0.0, std::nan (""), 0.0, true) == kWhyMeasuring);
    float doubt = 0.0f;
    CHECK (reasonsOff (Estimator::Check {}, 0.0, true, doubt) == kWhyMeasuring);
    CHECK (doubt == 99.0f);
    Estimator::Check c;
    c.ready = true;
    c.off = 0.1;
    c.spread = 0.05;
    c.chance = 0.1;
    CHECK (reasonsOff (c, 0.5, false, doubt) == others);
    CHECK (doubt == doctest::Approx (0.6));
    // past the limit of its movement, or of how far apart its two answers are, it can be as far off as that
    c.move = 2.5;
    CHECK (reasonsOff (c, 0.5, false, doubt) == off);
    CHECK (doubt == doctest::Approx (2.5));
    c.move = 0.5;
    c.apart = 1.5;
    CHECK (reasonsOff (c, 0.5, false, doubt) == others);
    CHECK (doubt == doctest::Approx (1.5));
}

TEST_CASE ("stage: every measurer started again and the song played from earlier, the tap late: its values come back")
{
    // a host that reopens its audio device (REAPER when it is in the background and stopped) starts
    // every plug-in again: each measurer counts its samples from 0 again, and the song is played
    // again from an earlier moment; the tap's blocks come 0.34 s after the others', as above. A third
    // part sounds only from 7 s on: silent where the song is played again, it makes no frames there,
    // and what it made before (in the count before) is no part of its windows.
    Rig rig ("taprestart");
    const std::vector<float> na = Test::noise (74, 0.25, kLen), nbL = Test::noise (75, 0.25, kLen), nbR = Test::noise (76, 0.25, kLen);
    std::vector<float> nc = Test::noise (77, 0.25, kLen);
    std::fill (nc.begin (), nc.begin () + 7 * 48000, 0.0f);
    Voice& a = rig.add (na, na);
    Voice& b = rig.add (nbL, nbR);
    Voice& c = rig.add (nc, nc);
    std::vector<float> ml (static_cast<size_t> (kLen)), mr (ml.size ()), tl (ml.size ()), tr (ml.size ());
    for (size_t i = 0; i < ml.size (); ++i)
    {
        ml[i] = static_cast<float> (0.8 * na[i] + 0.5 * nbL[i] + 0.1 * nbR[i] + 0.4 * nc[i]);
        mr[i] = static_cast<float> (0.3 * na[i] + 0.1 * nbL[i] + 0.6 * nbR[i] + 0.4 * nc[i]);
        tl[i] = static_cast<float> (0.5 * ml[i] + 0.05 * mr[i]);
        tr[i] = static_cast<float> (0.05 * ml[i] + 0.5 * mr[i]);
    }
    Voice& t = rig.add (tl, tr);
    t.late = 16320;
    PartSettings ps {};
    REQUIRE (readSettings (*rig.link, static_cast<uint32_t> (t.slot), ps));
    ps.flags |= kSetRole;
    ps.role = kRoleAfter;
    REQUIRE (writeSettings (*rig.link, static_cast<uint32_t> (t.slot), ps));
    rig.stage (ml, mr);
    rig.play (11.5);
    REQUIRE ((rig.part (a.slot).flags & kSceneSure) != 0);
    REQUIRE ((rig.part (c.slot).flags & kSceneSure) != 0);

    for (auto& v : rig.nodes)
        v->measurer.reset ();
    rig.mix.measurer.reset ();
    rig.fed = 48000;
    rig.play (5.0);
    const Scene& s = rig.link->scene ();
    CHECK (s.tapSlot == static_cast<uint32_t> (t.slot));
    const double aL = 0.5 * 0.8 + 0.05 * 0.3, aR = 0.05 * 0.8 + 0.5 * 0.3;
    const ScenePart& pa = rig.part (a.slot);
    CHECK (pa.ex == doctest::Approx (azimuthDegrees (aL * aL, aR * aR)).epsilon (0.02));
    CHECK (pa.hpL / pa.hpR == doctest::Approx (aL * aL / (aR * aR)).epsilon (0.02));
    for (const ScenePart* p : {&pa, &rig.part (b.slot)})
    {
        INFO ("why " << p->why);
        CHECK ((p->flags & kSceneSure) != 0);
        CHECK (p->why == 0u);
    }
    const ScenePart& pc = rig.part (c.slot);
    CHECK (pc.frames == 0u);
    CHECK ((pc.flags & kSceneSure) == 0);
}

TEST_CASE ("stage: parts that all sound the same are not taken for a Node after the master")
{
    // each is in step with the whole mix, and none of the others is a part of its own beside it
    Rig rig ("same");
    const std::vector<float> n = Test::noise (221, 0.2, kLen);
    for (int k = 0; k < 3; ++k)
        rig.add (n, n);
    rig.stage ();
    while (rig.fed < 6 * 48000)
    {
        rig.play (0.05);
        for (const auto& v : rig.nodes)
            if (rig.part (v->slot).flags & kSceneLooksAfter)
                FAIL ("taken for one at " << rig.fed / 48000.0 << " s");
    }
}

TEST_CASE ("stage: a Node that holds the whole mix, no role set, leaves the solve and is asked about")
{
    Rig rig ("looksafter");
    const std::vector<float> na = Test::noise (81, 0.25, kLen), nb = Test::noise (82, 0.25, kLen);
    Voice& a = rig.add (na, na);
    Voice& b = rig.add (nb, nb);
    std::vector<float> ml (static_cast<size_t> (kLen)), mr (ml.size ()), tl (ml.size ()), tr (ml.size ());
    for (size_t i = 0; i < ml.size (); ++i)
    {
        ml[i] = static_cast<float> (0.7 * na[i] + 0.3 * nb[i]);
        mr[i] = static_cast<float> (0.3 * na[i] + 0.7 * nb[i]);
        tl[i] = 0.6f * ml[i];
        tr[i] = 0.6f * mr[i];
    }
    Voice& t = rig.add (tl, tr);
    rig.stage (ml, mr);
    rig.play (8.0);
    const ScenePart& pt = rig.part (t.slot);
    CHECK ((pt.flags & kSceneLooksAfter) != 0);
    CHECK ((pt.flags & kSceneInSolve) == 0);
    CHECK (rig.link->scene ().tapSlot == kSceneNoSlot);
    for (const Voice* v : {&a, &b})
    {
        const ScenePart& p = rig.part (v->slot);
        CHECK ((p.flags & kSceneLooksAfter) == 0);
        CHECK ((p.flags & kSceneInSolve) != 0);
    }
    // the user says it is a part: back in the solve, never asked again
    PartSettings ps {};
    REQUIRE (readSettings (*rig.link, static_cast<uint32_t> (t.slot), ps));
    ps.flags |= kSetRole;
    ps.role = kRolePart;
    REQUIRE (writeSettings (*rig.link, static_cast<uint32_t> (t.slot), ps));
    rig.play (1.0);
    CHECK ((rig.part (t.slot).flags & kSceneLooksAfter) == 0);
    CHECK ((rig.part (t.slot).flags & kSceneInSolve) != 0);
}
