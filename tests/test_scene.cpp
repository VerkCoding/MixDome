// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// What the work by the sound puts into the scene (core/stage/sound_scene), the pairs of a bus's two
// ends (core/stage/bus_pairs), and what a host says of a channel in several calls (core/link/labels).

#include "doctest/doctest.h"

#include "core/hearing/hearing.h"
#include "core/link/labels.h"
#include "core/link/slot_io.h"
#include "core/measure/measurer.h"
#include "core/stage/analyzer.h"
#include "core/stage/bus_pairs.h"
#include "core/stage/sound_scene.h"
#include "watched_host.h"

#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace MixDome;
using namespace Test;

namespace {

HostLabels host (const char* name, int index = -1)
{
    HostLabels h {};
    if (name)
    {
        h.flags |= kHostName;
        putName (h.name, name);
    }
    if (index >= 0)
    {
        h.flags |= kHostIndex;
        h.index = index;
    }
    return h;
}

uint32_t has (uint32_t flags, uint32_t which) { return flags & which; }

const SceneBus* busOf (const Scene& s, uint32_t first, uint32_t last)
{
    for (uint32_t k = 0; k < s.buses; ++k)
        if (s.bus[k].first == first && s.bus[k].last == last)
            return &s.bus[k];
    return nullptr;
}

const ScenePart* partOf (const Scene& s, uint32_t slot)
{
    for (uint32_t k = 0; k < s.parts; ++k)
        if (s.part[k].slot == slot)
            return &s.part[k];
    return nullptr;
}

// A Host with the analysis's side of it: each slot's entry as the analysis would hand it over.
struct Shown
{
    Host& host;
    SoundScene sound;
    std::unique_ptr<Scene> scene = std::make_unique<Scene> ();
    int64_t clock = soundNanos ();
    uint32_t given = 0;         // flags of each part's entry
    bool after = false, ticking = true, working = true;
    int sure = 0, wrong = 0, steps = 0;
    double worst = 0.0;
    std::map<uint32_t, int> sureOf;
    std::map<uint32_t, uint32_t> whyOf; // the last one's
    Test::Powers truth {48000.0};

    explicit Shown (Host& h) : host (h), sound (*h.link, 1000.0)
    {
        h.link->viewer ().opened.store (1);
    }
    void run (double seconds)
    {
        sure = wrong = steps = 0;
        worst = 0.0;
        sureOf.clear ();
        for (int k = 0; k < static_cast<int> (seconds * 20.0); ++k, ++steps)
        {
            host.write (clock += 50000000);
            if (ticking)
                host.link->viewer ().ticks.fetch_add (1);
            if (working)
                sound.watch ().step (clock);
            sound.step (clock, 0.05, 0.5, 1.0, after);
            Scene& s = *scene;
            s.parts = 0;
            for (uint32_t i = 0; i < Host::kSlots; ++i)
            {
                if (!host.writer[i] || !kindOnStage (host.link->slot (i).kind.load ()))
                    continue;
                ScenePart& p = s.part[s.parts++];
                p = ScenePart {};
                p.slot = i;
                p.flags = i == 0 ? kSceneStage : given;
                if (i != 0)
                    sound.put (p, SoundScene::Own {});
            }
            sound.finish (s);
            for (uint32_t i = 0; i < s.parts; ++i)
                check (s.part[i]);
        }
    }
    // the level drawn as sure against the truth over the same second
    void check (const ScenePart& p)
    {
        if (p.slot == 0)
            return;
        whyOf[p.slot] = p.why;
        wrong += sound.way () == kWayDecides && has (p.flags, kSceneSure | kSceneBySound) == kSceneSure; // the estimate's word has no say
        if (!(p.flags & kSceneSure) || !(p.flags & kSceneBySound))
            return;
        ++sure;
        ++sureOf[p.slot];
        const int64_t end = host.at - static_cast<int64_t> (sound.late () * 48000.0);
        const double its = truth.of (host.truth.at (static_cast<int> (p.slot)), end - 48000, end), all = truth.of (host.sound[0], end - 48000, end);
        const double off = std::fabs (p.ez - 10.0 * std::log10 (std::max (its, 1e-12) / all));
        worst = std::max (worst, off);
        wrong += off > 1.0;
    }
};

} // namespace

TEST_CASE ("bus pairs: by what the host says of the channel")
{
    const BusEnd stage {0, host ("MASTER", 0)};
    SUBCASE ("name and place")
    {
        const BusPairs p = pairBuses ({{5, host ("Drums", 3)}, {6, host ("Bass", 9)}, {7, host ("MASTER", 0)}}, {{8, host ("Bass", 9)}, {9, host ("Drums", 3)}}, &stage);
        CHECK (p.lastOfFirst == std::map<int, int> {{5, 9}, {6, 8}, {7, 0}});
        CHECK (p.firstsAlone.empty ());
        CHECK (p.lastsAlone.empty ());
    }
    SUBCASE ("two channels of one name are told apart by their places")
    {
        const BusPairs p = pairBuses ({{5, host ("Bus", 3)}, {6, host ("Bus", 4)}}, {{8, host ("Bus", 4)}, {9, host ("Bus", 3)}}, &stage);
        CHECK (p.lastOfFirst == std::map<int, int> {{5, 9}, {6, 8}});
    }
    SUBCASE ("the name alone, the place alone")
    {
        CHECK (pairBuses ({{5, host ("A")}}, {{8, host ("B")}, {9, host ("A")}}, &stage).lastOfFirst == std::map<int, int> {{5, 9}});
        CHECK (pairBuses ({{5, host (nullptr, 2)}}, {{8, host (nullptr, 1)}, {9, host (nullptr, 2)}}, &stage).lastOfFirst == std::map<int, int> {{5, 9}});
    }
    SUBCASE ("what is missing")
    {
        const BusPairs p = pairBuses ({{5, host ("Drums", 3)}}, {{9, host ("Bass", 9)}}, &stage);
        CHECK (p.lastOfFirst.empty ()); // both are named, and differ
        CHECK (p.firstsAlone == std::vector<int> {5});
        CHECK (p.lastsAlone == std::vector<int> {9});
    }
    SUBCASE ("a Bus Last of the master's own comes before the Stage, and the Stage has one Bus First")
    {
        CHECK (pairBuses ({{5, host ("MASTER", 0)}}, {{9, host ("MASTER", 0)}}, &stage).lastOfFirst.at (5) == 9);
        const BusPairs p = pairBuses ({{5, host ("MASTER", 0)}, {6, host ("MASTER", 0)}}, {}, &stage);
        CHECK (p.lastOfFirst == std::map<int, int> {{5, 0}});
        CHECK (p.firstsAlone == std::vector<int> {6});
    }
    SUBCASE ("a host that names nothing: only where there is nothing to choose")
    {
        CHECK (pairBuses ({{5, {}}}, {{9, {}}}, nullptr).lastOfFirst == std::map<int, int> {{5, 9}});
        CHECK (pairBuses ({{5, {}}, {6, {}}}, {{8, {}}, {9, {}}}, nullptr).lastOfFirst.empty ());
        CHECK (pairBuses ({{5, {}}}, {}, &stage).firstsAlone == std::vector<int> {5});
    }
}

TEST_CASE ("labels: what a host says in several calls")
{
    HostLabels name = host ("Drums", 3), colour {};
    colour.flags = kHostColour;
    colour.colour = 0xFF102030u;
    HostLabels now = labelsAfter (name, colour);
    CHECK (std::string (now.name) == "Drums");
    CHECK (now.index == 3);
    CHECK (now.colour == 0xFF102030u);
    CHECK (now.flags == (kHostName | kHostColour | kHostIndex));
    colour.flags |= kHostName; // with an empty name
    now = labelsAfter (now, colour);
    CHECK (std::string (now.name) == "Drums");
    now = labelsAfter (now, host ("Kick", 4)); // a whole call: no colour any more
    CHECK (std::string (now.name) == "Kick");
    CHECK (now.index == 4);
    CHECK (has (now.flags, kHostColour) == 0);
}

TEST_CASE ("sound scene: the parts as the mix has them, sure, and what is missing said")
{
    Host h (50);
    writeHostLabels (*h.link, 5, host ("Bus", 3));
    writeHostLabels (*h.link, 6, host ("Bus", 3));
    Shown s (h);
    s.given = kSceneSure | kSceneInSolve | kSceneEstimated;
    s.run (10.0);
    CHECK (s.wrong == 0);
    CHECK (s.sound.way () == kWayDecides);
    CHECK (s.scene->way == kWayDecides);
    CHECK (s.sound.late () > 1.0);
    CHECK (s.sound.late () <= 2.5);
    s.run (5.0);
    CAPTURE (s.worst);
    CHECK (s.wrong == 0);
    for (uint32_t k : {1u, 2u, 3u, 4u, 7u})
    {
        CAPTURE (k);
        CHECK (s.sureOf[k] >= s.steps - 2);
    }
    const Scene& scene = *s.scene;
    REQUIRE (partOf (scene, 1));
    CHECK (partOf (scene, 1)->bus == 5);
    CHECK (partOf (scene, 7)->bus == 0);
    CHECK (std::fabs (partOf (scene, 1)->ex) < 2.0);
    CHECK (scene.parts == 6); // no entry for a bus
    const SceneBus* bus = busOf (scene, 5, 6);
    REQUIRE (bus);
    CHECK (bus->into == 0);
    CHECK (bus->children == 4);
    CHECK (bus->flags == kBusHeard);
    REQUIRE (busOf (scene, 0, 0));
    CHECK (busOf (scene, 0, 0)->flags == (kBusHeard | kBusMaster));

    SUBCASE ("a part without its Node")
    {
        h.leave (2);
        s.run (4.0);
        CHECK (has (busOf (*s.scene, 5, 6)->flags, kBusOpen) == 0); // not at once: a moment without it says nothing
        s.run (8.0);
        CHECK (s.wrong == 0);
        CHECK (busOf (*s.scene, 5, 6)->flags == (kBusHeard | kBusOpen));
        CHECK (s.whyOf[1] == kWhyBusStart);
        CHECK (partOf (*s.scene, 1)->whyBus == 5);
        CHECK (s.sureOf[7] > 100);
        s.run (2.0);
        CHECK (s.sureOf[1] == 0);
    }
    SUBCASE ("a bus without its Bus Last")
    {
        h.leave (6);
        s.run (14.0);
        CHECK (s.wrong == 0);
        REQUIRE (busOf (*s.scene, 5, kSceneNoSlot));
        CHECK (has (busOf (*s.scene, 5, kSceneNoSlot)->flags, kBusNoLast) != 0);
        CHECK (s.whyOf[1] == kWhyNoLast);
        CHECK (partOf (*s.scene, 1)->whyBus == 5);
        CHECK (has (busOf (*s.scene, 0, 0)->flags, kBusOpen) != 0);
    }
    SUBCASE ("a bus without its Bus Last that does nothing: its parts are heard in the mix too")
    {
        h.leave (6);
        h.sound[0] = h.gained (5, 0.8);
        mixInto (h.sound[0], h.sound[7], 0.3, 0.3);
        s.run (20.0);
        CHECK (s.whyOf[1] == kWhyNoLast); // and not that it goes two ways
        CHECK (partOf (*s.scene, 1)->whyBus == 5);
    }
    SUBCASE ("a bus without its Bus First: its end is a part of its own")
    {
        h.leave (5);
        h.truth[6] = h.gained (6, 0.8);
        s.run (14.0);
        s.run (4.0);
        CHECK (s.wrong == 0);
        REQUIRE (busOf (*s.scene, kSceneNoSlot, 6));
        CHECK (has (busOf (*s.scene, kSceneNoSlot, 6)->flags, kBusNoFirst) != 0);
        REQUIRE (partOf (*s.scene, 6));
        CHECK (has (partOf (*s.scene, 6)->flags, kSceneWhole | kSceneSure) == (kSceneWhole | kSceneSure));
        CHECK (s.sureOf[6] >= s.steps - 2);
        CHECK (s.sureOf[1] == 0); // what its bus does is not known
    }
    SUBCASE ("all falls silent: the figures hold for a moment, and are let go")
    {
        for (Stereo& x : h.sound)
            std::fill (x.begin () + (h.at + 48000) * 2, x.end (), 0.0f);
        s.run (3.5);
        CHECK (s.sound.seen (7));
        s.run (4.0);
        CHECK_FALSE (s.sound.seen (7));
        CHECK_FALSE (s.sound.seen (1));
    }
    SUBCASE ("the work stands still, and goes on")
    {
        s.working = false;
        s.run (2.0);
        CHECK_FALSE (s.sound.seen (1)); // what is old is not shown as if it were now
        s.run (4.0);
        s.working = true;
        s.run (6.0);
        CAPTURE (s.worst);
        CHECK (s.wrong == 0);
        CHECK (s.sureOf[1] > 20);
    }
    SUBCASE ("a part that goes into more than one bus")
    {
        // part 1 besides straight into the mix, as a send before the fader
        mixInto (h.sound[0], h.sound[1], 0.3, 0.3);
        mixInto (h.truth[1], h.sound[1], 0.3, 0.3);
        s.run (3.0);
        s.run (12.0);
        CHECK (s.wrong == 0);
        CHECK (s.sureOf[1] == 0);
        CHECK (s.whyOf[1] == kWhyTwice);
        CHECK (partOf (*s.scene, 1)->whyBus == kSceneNoSlot);
    }
    SUBCASE ("a bus drawn as one shape")
    {
        h.truth[6] = h.gained (6, 0.8);
        PartSettings set {};
        set.flags = kSetWhole;
        REQUIRE (writeSettings (*h.link, 6, set));
        // its parts are drawn until the whole is worked out: at no moment is neither
        bool once = false;
        for (int i = 0; i < 25; ++i)
        {
            s.run (0.2);
            const bool whole = partOf (*s.scene, 6) != nullptr;
            CHECK (whole == (has (partOf (*s.scene, 1)->flags, kSceneFolded) != 0));
            if (whole)
                CHECK (has (partOf (*s.scene, 6)->flags, kSceneSilent) == 0);
            once = once || whole;
            CHECK (whole == once);
        }
        CHECK (once);
        s.run (4.0);
        CAPTURE (s.worst);
        CHECK (s.wrong == 0);
        REQUIRE (partOf (*s.scene, 6));
        CHECK (s.sureOf[6] >= s.steps - 2);
        CHECK (has (partOf (*s.scene, 6)->flags, kSceneFolded) == 0);
        CHECK (has (partOf (*s.scene, 1)->flags, kSceneFolded) != 0);
        CHECK (has (partOf (*s.scene, 7)->flags, kSceneFolded) == 0);
        CHECK (has (busOf (*s.scene, 5, 6)->flags, kBusWhole) != 0);
        set.flags = 0;
        REQUIRE (writeSettings (*h.link, 6, set));
        s.run (1.0);
        CHECK_FALSE (partOf (*s.scene, 6));
        CHECK (has (partOf (*s.scene, 1)->flags, kSceneFolded) == 0);
    }
    SUBCASE ("a Node after the master's processing: the estimate alone, as before")
    {
        s.after = true;
        s.given = kSceneSure | kSceneInSolve | kSceneEstimated;
        s.run (1.0);
        CHECK (s.scene->way == kWayEstimate);
        CHECK (s.scene->buses == 0);
        CHECK (partOf (*s.scene, 1)->flags == s.given);
        CHECK_FALSE (s.sound.watch ().newest ());
    }
    SUBCASE ("one shape of which nothing is known: its parts are drawn again")
    {
        h.sound[0] = h.gained (7, 0.3); // it goes to another output
        PartSettings set {};
        set.flags = kSetWhole;
        s.run (6.0);
        s.ticking = false;
        s.run (4.0);
        REQUIRE (writeSettings (*h.link, 6, set));
        s.ticking = true; // it is one shape as the window opens
        s.run (3.0);
        CHECK (has (partOf (*s.scene, 1)->flags, kSceneFolded) != 0);
        s.run (8.0);
        CHECK (has (partOf (*s.scene, 1)->flags, kSceneFolded) == 0);
        CHECK_FALSE (partOf (*s.scene, 6));
        CHECK (s.wrong == 0);
    }
    SUBCASE ("a Node marked as a bus is no part of one")
    {
        PartSettings set {};
        set.flags = kSetRole;
        set.role = kRoleBus;
        REQUIRE (writeSettings (*h.link, 4, set));
        s.run (3.0);
        REQUIRE (s.sound.watch ().newest ());
        CHECK (s.sound.watch ().newest ()->into.count (4) == 0);
        CHECK (s.sound.watch ().newest ()->into.count (3) == 1);
    }
    SUBCASE ("an instance whose process has ended is not read on")
    {
        s.sound.watch ().setGone ({3});
        for (int i = 0; i < 40; ++i)
        {
            h.write (s.clock += 50000000);
            s.sound.watch ().step (s.clock);
        }
        REQUIRE (s.sound.watch ().newest ());
        CHECK (s.sound.watch ().newest ()->into.count (3) == 0);
        CHECK (s.sound.watch ().newest ()->into.count (4) == 1);
    }
    SUBCASE ("nobody looks, and somebody does again")
    {
        s.ticking = false; // the window's process went away
        s.run (5.0);
        CHECK_FALSE (s.sound.watch ().newest ());
        CHECK (s.sureOf[1] < 80);
        s.ticking = true;
        s.run (2.0);
        CHECK (s.sureOf[1] > 0);
        CHECK (s.wrong == 0);
    }
}

TEST_CASE ("sound scene: without buses the estimate stands, and what is sure by the sound takes its place")
{
    Host h (50);
    h.leave (5);
    h.leave (6);
    h.sound[0] = h.gained (7, 0.3); // only part 7 reaches the Stage
    Shown s (h);
    s.given = kSceneInSolve;
    s.run (10.0);
    CHECK (s.sound.way () == kWayAdds);
    CHECK (s.wrong == 0);
    CHECK (s.sureOf[7] > 100);
    CHECK (s.sureOf[1] == 0);
    CHECK (partOf (*s.scene, 1)->why == 0); // the estimate's own say
    CHECK (busOf (*s.scene, 0, 0));
    s.given = kSceneInSolve | kSceneFoundBus;
    s.run (1.0);
    CHECK (s.sureOf[7] == 0);
    s.given = kSceneSure | kSceneInSolve;
    s.run (1.0);
    CHECK (has (partOf (*s.scene, 1)->flags, kSceneSure | kSceneBySound) == kSceneSure);
}

TEST_CASE ("sound scene: a move is followed and shown evenly, late by the same")
{
    Host h (30);
    Shown s (h);
    writeHostLabels (*h.link, 5, host ("Bus", 3));
    writeHostLabels (*h.link, 6, host ("Bus", 3));
    s.run (8.0);
    // what is drawn moves on with every step: no jump of a second's worth when an answer comes
    double most = 0.0, least = 99.0;
    float before = partOf (*s.scene, 7)->ez;
    double largest = 0.0;
    for (int k = 0; k < 100; ++k)
    {
        s.run (0.05);
        most = std::max (most, s.sound.late ());
        least = std::min (least, s.sound.late ());
        largest = std::max (largest, std::fabs (static_cast<double> (partOf (*s.scene, 7)->ez - before)));
        before = partOf (*s.scene, 7)->ez;
        CHECK (s.wrong == 0);
    }
    CHECK (most - least < 0.3);
    CHECK (largest < 0.8);
}

namespace {

// The analysis itself, with the records the Nodes and the Stage write beside their sound.
struct Analysed
{
    std::shared_ptr<Link> link;
    std::unique_ptr<SoundScene> sound;
    Analyzer analyzer;
    struct One
    {
        uint32_t slot;
        const Stereo* x;
        Measurer measurer;
        SlotWriter writer;
    };
    std::vector<std::unique_ptr<One>> all;
    int64_t at = 0;

    Analysed (std::shared_ptr<Link> l, bool bySound) : link (std::move (l)), analyzer (*link)
    {
        if (!bySound)
            return;
        sound = std::make_unique<SoundScene> (*link, 1000.0);
        analyzer.use (sound.get ());
        link->viewer ().opened.store (1);
    }
    void add (uint32_t slot, const Stereo& x)
    {
        all.push_back (std::make_unique<One> ());
        all.back ()->slot = slot;
        all.back ()->x = &x;
        all.back ()->writer.bind (&link->slot (slot));
        REQUIRE (all.back ()->measurer.prepare (48000.0));
    }
    void step (int64_t clock) // after 50 ms
    {
        float l[480], r[480];
        for (int b = 0; b < 5; ++b, at += 480)
            for (auto& one : all)
            {
                for (size_t j = 0; j < 480; ++j)
                {
                    l[j] = (*one->x)[2 * (static_cast<size_t> (at) + j)];
                    r[j] = (*one->x)[2 * (static_cast<size_t> (at) + j) + 1];
                }
                one->writer.beat ();
                ConfigBlock config;
                if (one->slot != 0 && one->writer.takeConfig (config))
                    one->measurer.setFrameOffset (config.frameOffset);
                Measurer::Block block;
                block.playing = true;
                block.position = at;
                one->measurer.process (l, r, 480, block, one->writer);
            }
        link->viewer ().ticks.fetch_add (1);
        if (sound)
            sound->watch ().step (clock);
        analyzer.step (0.05, clock);
    }
};

double octaves (double a, double b) { return std::fabs (std::log2 (a / b)); }

} // namespace

TEST_CASE ("sound scene: the analysis shows a part behind its bus's processing as it would show the part itself there")
{
    Host h (30);
    writeHostLabels (*h.link, 5, host ("Bus", 3));
    writeHostLabels (*h.link, 6, host ("Bus", 3));
    Analysed it (h.link, true);
    for (uint32_t k : {1u, 2u, 3u, 4u, 7u, 0u})
        it.add (k, h.sound[k]);
    // another link where each part is what arrives of it
    Host empty (30);
    for (int k = 0; k < Host::kSlots; ++k)
        empty.leave (k);
    uint8_t id[16];
    Link::newId (id);
    REQUIRE (empty.link->claimStage (Link::newToken (), id) == 0);
    Analysed truth (empty.link, false);
    std::map<uint32_t, uint32_t> slotOf;
    for (uint32_t k : {1u, 2u, 3u, 4u, 7u})
    {
        Link::newId (id);
        slotOf[k] = static_cast<uint32_t> (empty.link->claimNode (Link::newToken (), id));
        truth.add (slotOf[k], h.truth.at (static_cast<int> (k)));
    }
    truth.add (0, h.sound[0]);

    int64_t clock = soundNanos ();
    std::vector<std::unique_ptr<Scene>> later; // the truth's, for what is shown later
    int compared = 0;
    double level = 0.0, side = 0.0, height = 0.0, ear = 0.0, loud = 0.0;
    for (int step = 0; step < 20 * 20; ++step)
    {
        h.write (clock += 50000000);
        it.step (clock);
        truth.step (clock);
        later.push_back (std::make_unique<Scene> ());
        REQUIRE (readScene (empty.link->scene (), *later.back ()));
        auto now = std::make_unique<Scene> ();
        REQUIRE (readScene (h.link->scene (), *now));
        CHECK (now->way == kWayDecides);
        if (step < 10 * 20)
            continue;
        const Scene& then = *later[later.size () - 1 - static_cast<size_t> (std::lround (it.sound->late () * 20.0))];
        for (uint32_t k : {1u, 2u, 3u, 4u, 7u})
        {
            const ScenePart *a = partOf (*now, k), *b = partOf (then, slotOf[k]);
            REQUIRE (a);
            REQUIRE (b);
            CAPTURE (k);
            CHECK (has (a->flags, kSceneSure | kSceneBySound | kSceneEstimated) == (kSceneSure | kSceneBySound | kSceneEstimated));
            CHECK (a->why == 0);
            level = std::max (level, std::fabs (static_cast<double> (a->ez - b->z)));
            side = std::max (side, std::fabs (static_cast<double> (a->ex - b->x)));
            height = std::max (height, octaves (a->ey, b->y));
            if (step > 12 * 20)
            {
                ear = std::max (ear, octaves (a->hy, b->hy));
                loud = std::max (loud, std::fabs (a->sone / b->sone - 1.0));
            }
            ++compared;
        }
    }
    CHECK (compared == 1000);
    CAPTURE (level);
    CAPTURE (side);
    CAPTURE (height);
    CAPTURE (ear);
    CAPTURE (loud);
    CHECK (level < 1.0); // two grids of frames over the same noise
    CHECK (side < 1.0);
    CHECK (height < 0.25);
    CHECK (ear < 0.15);
    CHECK (loud < 0.15);

    // the whole bus as one part, its ear values as well
    PartSettings set {};
    set.flags = kSetWhole;
    REQUIRE (writeSettings (*h.link, 6, set));
    for (int step = 0; step < 5 * 20; ++step)
    {
        h.write (clock += 50000000);
        it.step (clock);
    }
    auto now = std::make_unique<Scene> ();
    REQUIRE (readScene (h.link->scene (), *now));
    const ScenePart* whole = partOf (*now, 6);
    REQUIRE (whole);
    CHECK (has (whole->flags, kSceneSure | kSceneWhole) == (kSceneSure | kSceneWhole));
    CHECK (whole->sone > partOf (*now, 1)->sone);
    CHECK (whole->hy > 0.0f);
    CHECK (has (partOf (*now, 1)->flags, kSceneFolded) != 0);
}

TEST_CASE ("sound scene: a bus told to move stays told while what moves is taken out, and is not once it is gone")
{
    // a tape's wow on a bus, followed well: its end leaves little, now and then looks as if it moves,
    // and a moving delay is taken out in some of the seconds (as J37 at its usual depth in REAPER)
    SoundScene::Moves m;
    for (int s = 0; s < 60; ++s)
        m.count (s % 6 == 0, s % 3 == 0, 0.0009, 1.0);
    CHECK (m.told ());
    // quiet stretches of up to the kept time do not take it away
    for (int s = 0; s < static_cast<int> (SoundScene::kStill); ++s)
    {
        m.count (false, false, 0.0009, 1.0);
        CHECK (m.told ());
    }
    m.count (false, true, 0.0009, 1.0);
    CHECK (m.told ());
    // the effect taken away: nothing left, nothing taken out; told no more within the kept time and five seconds
    int gone = -1;
    for (int s = 0; s < 60 && gone < 0; ++s)
    {
        m.count (false, false, 0.0, 1.0);
        if (!m.told ())
            gone = s + 1;
    }
    CAPTURE (gone);
    CHECK (gone > static_cast<int> (SoundScene::kStill));
    CHECK (gone <= static_cast<int> (SoundScene::kStill) + 6);
    // much left that does not look as if it moves takes it away at once, as before
    SoundScene::Moves n;
    for (int s = 0; s < 20; ++s)
        n.count (true, true, 0.05, 1.0);
    int down = 0;
    while (n.told () && down < 20)
    {
        n.count (false, true, 0.05, 1.0);
        ++down;
    }
    CHECK (down <= 6);
}
