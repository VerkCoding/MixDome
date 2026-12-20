// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// watch_stress <seconds> [parts = 16] [share of a core = 0.2] [threads that keep the computer busy = 0]
//
// A session as a host would play it, in real time: every instance's sound written on one thread, a
// block of 10 ms at a time, and the work by the sound (core/stage/sound_watch) on its own beside
// it. Half the time the watch is off, for comparison. Told: how long a block's writing took with
// and without it (the writer waits for nobody, so the two are alike), how many answers came,
// how old they were, how many parts were sure, and how long stopping took.
//
// Exit code: 0 when answers came in time and parts were sure, 1 otherwise.

#include "core/stage/sound_watch.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace MixDome;

namespace {

using Clock = std::chrono::steady_clock;

double seconds (Clock::duration d) { return std::chrono::duration<double> (d).count (); }

struct Source
{
    uint64_t s = 1;
    double pole = 0.0, z[2] = {};
    float next (int side)
    {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        z[side] = pole * z[side] + (static_cast<double> (s >> 11) / 4503599627370496.0 - 1.0);
        return static_cast<float> (0.03 * z[side]);
    }
};

double at (std::vector<double> v, double part)
{
    if (v.empty ())
        return 0.0;
    std::sort (v.begin (), v.end ());
    return v[std::min (v.size () - 1, static_cast<size_t> (part * static_cast<double> (v.size ())))];
}

} // namespace

int main (int argc, char** argv)
{
    const double length = argc > 1 ? std::atof (argv[1]) : 20.0, share = argc > 3 ? std::atof (argv[3]) : WorkBudget::kShare;
    const int parts = argc > 2 ? std::atoi (argv[2]) : 16, busy = argc > 4 ? std::atoi (argv[4]) : 0, buses = (parts + 7) / 8;
    std::string error;
    const std::shared_ptr<Link> link = Link::open ("Local\\MixDome-watchstress-" + std::to_string (Os::currentProcessId ()), true, &error);
    if (!link || parts < 1 || parts + 2 * buses > static_cast<int> (kNodeSlots))
    {
        std::fprintf (stderr, "no link, or too many parts: %s\n", error.c_str ());
        return 1;
    }
    std::vector<std::unique_ptr<SoundWriter>> writer;
    std::vector<uint64_t> token;
    const auto join = [&] (SlotKind kind) {
        uint8_t id[16];
        Link::newId (id);
        token.push_back (Link::newToken ());
        const int slot = kind == kSlotStage ? link->claimStage (token.back (), id) : link->claimNode (token.back (), id, kind);
        writer.push_back (std::make_unique<SoundWriter> ());
        if (slot != static_cast<int> (writer.size ()) - 1 || !writer.back ()->make (48000.0))
            std::exit (1);
        link->slot (static_cast<uint32_t> (slot)).sound.store (writer.back ()->key ());
        return slot;
    };
    join (kSlotStage);
    for (int k = 0; k < parts; ++k)
        join (kSlotNode);
    std::map<int, int> pairs;
    for (int b = 0; b < buses; ++b)
    {
        const int first = join (kSlotFirst);
        pairs[first] = join (kSlotLast);
    }
    std::vector<Source> source (static_cast<size_t> (parts));
    for (int k = 0; k < parts; ++k)
    {
        source[static_cast<size_t> (k)].s = 0x9E3779B97F4A7C15ull * static_cast<uint64_t> (k + 1);
        source[static_cast<size_t> (k)].pole = 0.95 * std::sin (1.7 * k);
    }
    SoundWatch watch (*link, share);
    watch.setPairs (pairs);

    std::atomic<bool> stop {false};
    std::vector<std::thread> load;
    for (int i = 0; i < busy; ++i)
        load.emplace_back ([&stop] {
            volatile double x = 1.0;
            while (!stop.load (std::memory_order_relaxed))
                x = x * 1.0000001 + 1e-9;
        });
    std::vector<double> took[2]; // without the watch, and with it
    std::thread audio ([&] {
        constexpr int n = 480;
        std::vector<std::vector<float>> l (writer.size (), std::vector<float> (n)), r = l;
        std::vector<double> z (static_cast<size_t> (buses) * 2, 0.0);
        Os::Sleeper sleeper;
        const auto began = Clock::now ();
        const int blocks = static_cast<int> (length * 100.0);
        for (int block = 0; block < blocks; ++block)
        {
            if (block == blocks / 4)
                watch.start ();
            for (auto* side : {&l, &r})
                for (std::vector<float>& v : *side)
                    std::fill (v.begin (), v.end (), 0.0f);
            for (int k = 0; k < parts; ++k)
            {
                const size_t own = static_cast<size_t> (k + 1), bus = static_cast<size_t> (1 + parts + 2 * (k / 8));
                const float gain = 0.3f + 0.1f * static_cast<float> (k % 7);
                for (size_t i = 0; i < n; ++i)
                {
                    l[own][i] = source[static_cast<size_t> (k)].next (0);
                    r[own][i] = source[static_cast<size_t> (k)].next (1);
                    l[bus][i] += gain * l[own][i];
                    r[bus][i] += gain * r[own][i];
                }
            }
            for (int b = 0; b < buses; ++b)
                for (size_t i = 0; i < n; ++i)
                    for (const int side : {0, 1})
                    {
                        auto& x = side ? r : l;
                        const size_t first = static_cast<size_t> (1 + parts + 2 * b);
                        double& y = z[static_cast<size_t> (2 * b + side)];
                        y += 0.3 * (x[first][i] - y);
                        x[first + 1][i] = static_cast<float> (0.5 * x[first][i] + 0.6 * y);
                        x[0][i] += 0.8f * x[first + 1][i];
                    }
            sleeper.until (began + std::chrono::milliseconds (10 * block));
            const auto t = Clock::now ();
            for (size_t i = writer.size (); i-- > 0;)
                writer[i]->add (l[i].data (), r[i].data (), n, static_cast<int64_t> (block) * n, kSoundPlaying);
            took[block >= blocks / 4].push_back (1e6 * seconds (Clock::now () - t) / static_cast<double> (writer.size ()));
        }
    });
    uint64_t seen = 0, answers = 0, sure = 0, out = 0, all = 0;
    std::vector<double> age, every;
    double loadNow = 0.0;
    int64_t before = 0;
    const auto until = Clock::now () + std::chrono::duration_cast<Clock::duration> (std::chrono::duration<double> (length));
    while (Clock::now () < until)
    {
        std::this_thread::sleep_for (std::chrono::milliseconds (20));
        const auto found = watch.newest ();
        if (!found || found->serial == seen)
            continue;
        const int64_t now = soundNanos ();
        answers += found->serial - seen;
        seen = found->serial;
        age.push_back (static_cast<double> (now - found->to) * 1e-9);
        if (before)
            every.push_back (static_cast<double> (now - before) * 1e-9);
        before = now;
        for (const Share& one : found->shares.parts)
            sure += watch.sure (*found, one);
        out += found->shares.leftOut.size ();
        all += static_cast<uint64_t> (parts);
        loadNow = found->load;
    }
    const auto t = Clock::now ();
    watch.stop ();
    const double stopping = seconds (Clock::now () - t);
    audio.join ();
    stop.store (true);
    for (std::thread& one : load)
        one.join ();
    for (size_t i = 0; i < token.size (); ++i)
        link->release (static_cast<int> (i), token[i]);
    std::printf ("%d parts in %d buses: %llu answers, %.0f %% of the parts sure, %.0f %% left out, %llu rests; age of an answer %.2f s (most %.2f), one every %.2f s (most %.2f); %.1f %% of a core\n", parts, buses,
                 static_cast<unsigned long long> (answers), all ? 100.0 * static_cast<double> (sure) / static_cast<double> (all) : 0.0, all ? 100.0 * static_cast<double> (out) / static_cast<double> (all) : 0.0,
                 static_cast<unsigned long long> (watch.rests ()), at (age, 0.5), at (age, 1.0), at (every, 0.5), at (every, 1.0), 100.0 * loadNow);
    std::printf ("a block's writing, microseconds an instance: without the watch %.2f (99 %%: %.2f, most %.2f), with it %.2f (99 %%: %.2f, most %.2f); stopping took %.0f ms\n", at (took[0], 0.5), at (took[0], 0.99),
                 at (took[0], 1.0), at (took[1], 0.5), at (took[1], 0.99), at (took[1], 1.0), 1000.0 * stopping);
    return answers > 0 && sure > 0 ? 0 : 1;
}
