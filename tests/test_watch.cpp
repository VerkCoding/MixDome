// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The work by the sound beside the audio (core/stage/sound_watch): how much is worked out in the
// time there is, the instances read through a link, and what is said when there is too little time.

#include "doctest/doctest.h"

#include "core/link/labels.h"
#include "core/stage/sound_watch.h"
#include "watched_host.h"

#include <chrono>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace MixDome;
using namespace Test;

namespace {

struct Seen
{
    int answers = 0, wrong = 0, left = 0;
    std::map<int, int> sure;
};

// clock: goes on with the sound, 50 ms a step, where the watch's own time matters; null: the computer's
Seen run (Host& host, SoundWatch& watch, double seconds, int64_t* clock = nullptr)
{
    Seen seen;
    SoundRuler ruler;
    ruler.prepare (48000.0);
    uint64_t last = watch.newest () ? watch.newest ()->serial : 0;
    for (int k = 0; k < static_cast<int> (seconds * 20.0); ++k)
    {
        host.write ();
        watch.step (clock ? *clock += 50000000 : soundNanos ());
        const auto found = watch.newest ();
        if (!found || found->serial == last)
            continue;
        last = found->serial;
        ++seen.answers;
        seen.left += static_cast<int> (found->shares.leftOut.size ());
        for (const Share& one : found->shares.parts)
        {
            if (!watch.sure (*found, one))
                continue;
            ++seen.sure[one.number];
            double sum = 0.0;
            for (const BandPower& p : one.power)
                sum += p.sum ();
            const double its = total (ruler, host.truth.at (one.number), found->shares.position, found->shares.frames);
            seen.wrong += std::fabs (10.0 * std::log10 (std::max (sum, 1e-9) / std::max (its, 1e-9))) > 1.0;
        }
    }
    return seen;
}

} // namespace

TEST_CASE ("work budget: as many parts as there is time for, and a rest where even few are too many")
{
    // a computer on which every window costs something, and every part worked out something more
    const auto runs = [] (double base, double each, int parts, double seconds, int& changes, int& rests) {
        WorkBudget b;
        int most = b.most ();
        double worked = 0.0, resting = 0.0, time = 0.0;
        changes = rests = 0;
        while (time < seconds)
        {
            if (resting > 0.0)
            {
                resting -= 0.1;
                time += 0.1;
                continue;
            }
            const double w = 0.1 * (base + each * (b.most () < 0 ? parts : std::min (parts, b.most ())));
            b.took (w, 0.1, parts, true);
            time += 0.1;
            if (time > seconds / 2.0)
            {
                worked += w;
                changes += b.most () != most;
            }
            most = b.most ();
            if (const double r = b.rest (); r > 0.0)
            {
                CHECK (r >= WorkBudget::kRest);
                resting = r;
                ++rests;
            }
        }
        struct { double load; int most; } out {worked / (seconds / 2.0), b.most ()};
        return out;
    };
    int changes = 0, rests = 0;
    auto easy = runs (0.02, 0.001, 64, 200.0, changes, rests);
    CHECK (easy.most == -1);
    CHECK (changes == 0);
    CHECK (rests == 0);
    auto slow = runs (0.06, 0.01, 64, 400.0, changes, rests); // 70 % for all of them
    CHECK (slow.load <= WorkBudget::kShare);
    CHECK (slow.most >= 8);
    CHECK (slow.most <= 14);
    CHECK (changes <= 1); // found, and kept
    CHECK (rests == 0);
    auto hopeless = runs (0.5, 0.05, 64, 2000.0, changes, rests);
    CHECK (hopeless.most == WorkBudget::kFewest);
    CHECK (rests > 5);
    CHECK (hopeless.load <= WorkBudget::kShare * 1.15);
    SUBCASE ("what is no time changes nothing, and there is time again")
    {
        WorkBudget b;
        for (int k = 0; k < 40; ++k)
            b.took (0.5, 1.0, 64, true);
        const int few = b.most ();
        CHECK (few >= 0);
        b.took (1.0, 0.0, 64, true);
        b.took (1.0, -1.0, 64, true);
        b.took (1.0, std::nan (""), 64, true);
        CHECK (b.most () == few);
        for (int k = 0; k < 200; ++k)
            b.took (0.01, 1.0, 64, true);
        CHECK (b.most () == -1);
    }
    SUBCASE ("time with nothing to work on is not counted, and takes nothing back")
    {
        WorkBudget b; // a short loop: at each turn nothing for longer than between two windows
        for (int k = 0; k < 200; ++k)
            b.took (k % 30 < 15 ? 0.05 : 0.0, 0.1, 64, k % 30 < 15);
        CHECK (b.most () >= 0);
        CHECK (b.load () > 0.25); // about 2 s in 3 counted, not the whole loop's mean
        const int few = b.most ();
        for (int k = 0; k < 600; ++k) // the host is stopped
            b.took (0.0, 0.1, 64, false);
        CHECK (b.most () == few); // a stop does not make the computer faster
        CHECK (b.load () == 0.0);
    }
}

TEST_CASE ("sound watch: a session read through a link, instances that come and go")
{
    Host host;
    int64_t clock = soundNanos ();
    SoundWatch watch (*host.link);
    watch.step (soundNanos ());
    CHECK_FALSE (watch.newest ());
    watch.setPairs ({{5, 6}});
    Seen seen = run (host, watch, 8.0, &clock);
    CHECK (seen.answers >= 6);
    CHECK (seen.wrong == 0);
    CHECK (seen.left == 0);
    for (int k : {1, 2, 3, 4, 7})
    {
        CAPTURE (k);
        CHECK (seen.sure[k] >= seen.answers - 3);
    }
    const auto found = watch.newest ();
    CHECK (found->into.at (1).bus == 5);
    CHECK (found->into.at (6).bus == 0);
    CHECK (found->buses.at (5).children == 4);
    CHECK (found->to > found->from);
    SUBCASE ("a part leaves")
    {
        host.leave (2);
        run (host, watch, 2.0, &clock);
        seen = run (host, watch, 4.0, &clock);
        CHECK (seen.answers > 0);
        CHECK (seen.wrong == 0);
        CHECK (seen.sure[1] == 0); // its bus lacks a sound now
        CHECK (seen.sure[7] > 0);
        CHECK (watch.newest ()->into.count (2) == 0);
    }
    SUBCASE ("an instance after the master is no part of the mix")
    {
        PartSettings set {};
        set.flags = kSetRole;
        set.role = kRoleAfter;
        REQUIRE (writeSettings (*host.link, 7, set));
        run (host, watch, 2.0, &clock);
        seen = run (host, watch, 4.0, &clock);
        CHECK (seen.answers > 0);
        CHECK (watch.newest ()->into.count (7) == 0);
        CHECK (seen.sure[1] == 0); // the mix has a sound now that nothing accounts for
    }
    SUBCASE ("another part takes its slot")
    {
        host.leave (7);
        host.join (7);
        host.sound[7] = part (99, Host::kSeconds * 48000); // not what the mix has
        run (host, watch, 2.0, &clock);
        seen = run (host, watch, 4.0, &clock);
        CHECK (seen.answers > 0);
        CHECK (seen.wrong == 0);
        CHECK (seen.sure[7] == 0);
        CHECK (watch.newest ()->into.at (7).bus == -1);
    }
    SUBCASE ("the Stage leaves, and one at another rate comes")
    {
        const uint64_t serial = watch.newest ()->serial;
        host.leave (0);
        run (host, watch, 2.0, &clock);
        CHECK (watch.newest ()->serial == serial);
        host.join (0, 96000.0);
        run (host, watch, 3.0, &clock);
        CHECK (watch.newest ()->serial >= serial); // nothing of the session is at its rate: nothing goes wrong
    }
}

TEST_CASE ("sound watch: a Bus Last the host stops calling is not there, and its parts are its own again after")
{
    // the bus only fades what comes into it (its effects off), so that its parts alone add up to
    // the mix as well where its end is missing
    Host host;
    host.sound[6] = host.gained (5, 0.7);
    host.sound[0] = host.gained (6, 0.8);
    mixInto (host.sound[0], host.sound[7], 0.3, 0.3);
    const double gain[5] = {0.0, 0.9, 0.5, 0.25, 0.1};
    for (int k = 1; k <= 4; ++k)
        host.truth[k] = host.gained (k, 0.56 * gain[k]);
    int64_t clock = soundNanos ();
    SoundWatch watch (*host.link);
    watch.setPairs ({{5, 6}});
    // by the sound's own clock, as a host writes it
    const auto play = [&] (double seconds, std::map<int, int>& sure, std::map<int, int>& twice) {
        uint64_t last = watch.newest () ? watch.newest ()->serial : 0;
        sure.clear ();
        twice.clear ();
        for (int k = 0; k < static_cast<int> (seconds * 20.0); ++k)
        {
            host.write (clock += 50000000);
            watch.step (clock);
            const auto found = watch.newest ();
            if (!found || found->serial == last)
                continue;
            last = found->serial;
            for (const Share& one : found->shares.parts)
                sure[one.number] += watch.sure (*found, one);
            for (const auto& [number, into] : found->into)
                twice[number] += into.also >= 0;
        }
    };
    std::map<int, int> sure, twice;
    play (8.0, sure, twice);
    CHECK (watch.stalled ().empty ());
    CHECK (sure[1] > 0);
    host.called[6] = 0; // bypassed: not called, still there
    play (6.0, sure, twice);
    CHECK (watch.stalled () == std::vector<int> {6});
    CHECK (watch.newest ()->into.count (6) == 0);
    CHECK (sure[1] == 0); // its bus has no end
    host.called[6] = 1;
    play (2.0, sure, twice);
    CHECK (watch.stalled ().empty ());
    play (6.0, sure, twice);
    CHECK (watch.newest ()->into.at (6).bus == 0);
    for (int k : {1, 2})
    {
        CAPTURE (k);
        CHECK (watch.newest ()->into.at (k).bus == 5);
        CHECK (watch.newest ()->into.at (k).also == -1); // not held in the mix as well
        CHECK (sure[k] > 0);
    }
}

TEST_CASE ("sound watch: a Node the host stops calling is not there, and the rest goes on")
{
    Host host;
    int64_t clock = soundNanos ();
    SoundWatch watch (*host.link);
    watch.setPairs ({{5, 6}});
    // answers, and of them where each part is sure and where the mix is heard
    const auto play = [&] (double seconds, std::map<int, int>& sure, int& answers, int& heard) {
        uint64_t last = watch.newest () ? watch.newest ()->serial : 0;
        sure.clear ();
        answers = heard = 0;
        for (int k = 0; k < static_cast<int> (seconds * 20.0); ++k)
        {
            host.write (clock += 50000000);
            watch.step (clock);
            const auto found = watch.newest ();
            if (!found || found->serial == last)
                continue;
            last = found->serial;
            ++answers;
            const auto mix = found->buses.find (0);
            heard += mix != found->buses.end () && mix->second.heard;
            for (const Share& one : found->shares.parts)
                sure[one.number] += watch.sure (*found, one);
        }
    };
    std::map<int, int> sure;
    int answers = 0, heard = 0;
    play (8.0, sure, answers, heard);
    CHECK (watch.stalled ().empty ());
    CHECK (sure[7] > 0);
    host.called[7] = 0; // bypassed: not called, while its track still plays
    play (6.0, sure, answers, heard);
    CHECK (watch.stalled () == std::vector<int> {7});
    CHECK (watch.newest ()->into.count (7) == 0);
    // the rest is still worked out, about once a second, and the mix is heard: not held up waiting
    // for its sound (which left the mix taken as not heard, with nothing said)
    CHECK (answers >= 4);
    CHECK (heard >= 3);
    host.called[7] = 1;
    play (2.0, sure, answers, heard);
    CHECK (watch.stalled ().empty ());
    play (8.0, sure, answers, heard);
    REQUIRE (watch.newest ()->into.count (7) == 1);
    CHECK (watch.newest ()->into.at (7).bus == 0);
    CHECK (sure[7] > 0);
}

TEST_CASE ("sound watch: with too little time the loudest parts are worked out, and nothing wrong is sure")
{
    Host host;
    int64_t clock = soundNanos ();
    SoundWatch watch (*host.link, 1e-7); // no computer has that little
    watch.setPairs ({{5, 6}});
    int rests = 0;
    Seen seen;
    for (int k = 0; k < 4; ++k)
    {
        const Seen some = run (host, watch, 5.5, &clock);
        seen.answers += some.answers;
        seen.wrong += some.wrong;
        seen.left += some.left;
        rests = static_cast<int> (watch.rests ());
    }
    CHECK (seen.wrong == 0);
    CHECK (seen.answers > 0);
    CHECK (rests + seen.left > 0);
}

TEST_CASE ("shares: only so many parts, the loudest first")
{
    Host host;
    Session s;
    for (int k = 0; k < Host::kSlots; ++k)
        s.add (k, k == 0 ? SoundTree::Kind::kMix : k == 5 ? SoundTree::Kind::kBusFirst : k == 6 ? SoundTree::Kind::kBusLast : SoundTree::Kind::kPart, k == 5 ? 6 : k == 6 ? 5 : -1, host.sound[static_cast<size_t> (k)]);
    SoundTree tree;
    REQUIRE (tree.prepare (48000.0));
    tree.setMembers (s.members ());
    s.run (tree, 6.0);
    CHECK (tree.shares ().leftOut.empty ());
    CHECK (tree.shares ().parts.size () == 5);
    std::map<int, double> loud;
    for (const Share& one : tree.shares ().parts)
        for (const BandPower& p : one.power)
            loud[one.number] += p.sum ();
    tree.setMost (2);
    s.run (tree, 3.0);
    REQUIRE (tree.shares ().parts.size () == 2);
    CHECK (tree.shares ().leftOut.size () == 3);
    double quietest = 1e9;
    for (const Share& one : tree.shares ().parts)
    {
        CHECK (one.sure ());
        quietest = std::min (quietest, loud[one.number]);
    }
    for (int k : tree.shares ().leftOut)
        CHECK (loud[k] < 2.0 * quietest);
    tree.setMost (0);
    s.run (tree, 2.0);
    CHECK (tree.shares ().parts.empty ());
    tree.setMost (-1);
    s.run (tree, 3.0);
    CHECK (tree.shares ().parts.size () == 5);
    for (const Share& one : tree.shares ().parts)
        CHECK (one.sure ());
}

TEST_CASE ("sound watch: stopped in the middle of its work, and started again")
{
    Host host;
    SoundWatch watch (*host.link);
    watch.setPairs ({{5, 6}});
    for (int round = 0; round < 12; ++round)
    {
        watch.start ();
        const int steps = round % 3 == 2 ? 24 : round * 3 % 7;
        for (int k = 0; k < steps; ++k)
        {
            host.write ();
            std::this_thread::sleep_for (std::chrono::milliseconds (2));
        }
        watch.stop ();
        watch.stop (); // twice is as good as once
    }
    int64_t clock = soundNanos ();
    const Seen seen = run (host, watch, 8.0, &clock);
    CHECK (seen.answers > 3);
    CHECK (seen.wrong == 0);
    CHECK (seen.sure.count (1) == 1);
}

TEST_CASE ("sound watch: nobody looks, then somebody does")
{
    // what the bus does is changed for good while nobody looks, or never
    for (const int changed : {0, 41 * 48000})
        for (const bool known : {true, false}) // watched for a while before, or never
        {
            CAPTURE (changed);
            CAPTURE (known);
            Host host (changed ? 82 : 60, changed);
            SoundWatch watch (*host.link, 1000.0); // however slow the build
            watch.setPairs ({{5, 6}});
            int64_t clock = soundNanos ();
            if (!known)
                watch.setWatched (false);
            const Seen before = run (host, watch, 10.0, &clock);
            CHECK ((before.answers > 5) == known);
            CHECK (before.wrong == 0);
            watch.setWatched (false);
            CHECK_FALSE (watch.newest ()); // the last answer is old before long
            const Seen meanwhile = run (host, watch, 32.0, &clock);
            CHECK (meanwhile.answers == 0);
            CHECK_FALSE (watch.newest ());
            CHECK (watch.pause (clock) > 5.0);
            watch.setWatched (true);
            const Seen first = run (host, watch, 2.0, &clock);
            CHECK (first.answers > 0);
            CHECK (first.wrong == 0);
            if (!changed)
                for (int k : {1, 2, 3, 4, 7}) // no need to find it all again
                {
                    CAPTURE (k);
                    CHECK (first.sure.count (k) == 1);
                }
            // what a bus does now is learnt over half a minute, watched all along or not
            const Seen later = run (host, watch, changed ? 36.0 : 14.0, &clock);
            CHECK (later.wrong == 0);
            CHECK (later.sure.count (1) == 1);
            CHECK (watch.pause (clock) < 0.2);
        }
}

TEST_CASE ("sound watch: the host stopped, it looks less often")
{
    Host host;
    SoundWatch watch (*host.link, 1000.0); // however slow the build
    watch.setPairs ({{5, 6}});
    int64_t clock = soundNanos ();
    run (host, watch, 3.0, &clock);
    CHECK (watch.pause (clock) == doctest::Approx (0.1));
    for (int k = 0; k < 30; ++k)
        watch.step (clock += 50000000); // nothing comes
    CHECK (watch.pause (clock) == doctest::Approx (0.5));
    run (host, watch, 1.0, &clock);
    CHECK (watch.pause (clock) == doctest::Approx (0.1));
    // a thread asleep for seconds wakes at once for a window that opens, and for its end
    watch.setWatched (false);
    watch.start ();
    std::this_thread::sleep_for (std::chrono::milliseconds (300));
    const auto t = std::chrono::steady_clock::now ();
    watch.setWatched (true);
    for (int k = 0; k < 60 && !watch.newest (); ++k)
    {
        host.write ();
        std::this_thread::sleep_for (std::chrono::milliseconds (25));
    }
    CHECK (watch.newest ());
    CHECK (std::chrono::steady_clock::now () - t < std::chrono::seconds (4));
    watch.setWatched (false);
    std::this_thread::sleep_for (std::chrono::milliseconds (300));
    const auto u = std::chrono::steady_clock::now ();
    watch.stop ();
    CHECK (std::chrono::steady_clock::now () - u < std::chrono::seconds (2));
}
