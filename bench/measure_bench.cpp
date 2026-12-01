// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// measure_bench [seconds of audio = 60] [runs = 7]
//
// The measurer's cost, its records written into a slot of a link as in the plug-in: the time
// it takes to measure the audio, as a share of the audio's own length, which is the share of
// one core it would take in a host. Per sample rate and block
// size, with frames ("active") and without ("idle": no Stage listening), the median of the
// runs with their lowest and highest.
//
// "disturbed": between blocks the program reads through 256 KB of other memory, as a host's
// other plug-ins would push the measurer's tables out of the nearest caches; the time of that
// reading alone is measured and taken off.

#include "core/link/link.h"
#include "core/link/slot_io.h"
#include "core/measure/measurer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

using namespace MixDome;

namespace {

double seconds ()
{
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double> (clock::now ().time_since_epoch ()).count ();
}

// Music-like and never silent: noise falling 3 dB per octave or so, and three tones.
void makeSignal (double sampleRate, std::vector<float>& l, std::vector<float>& r)
{
    uint64_t s = 0x2545F4914F6CDD1Dull;
    double lpL = 0.0, lpR = 0.0;
    const double twoPi = 6.283185307179586;
    for (size_t i = 0; i < l.size (); ++i)
    {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        const double a = static_cast<double> (s >> 11) / 9007199254740992.0 * 2.0 - 1.0;
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        const double b = static_cast<double> (s >> 11) / 9007199254740992.0 * 2.0 - 1.0;
        lpL += 0.05 * (a - lpL);
        lpR += 0.05 * (b - lpR);
        const double t = static_cast<double> (i) / sampleRate;
        const double tones = 0.2 * std::sin (twoPi * 110.0 * t) + 0.1 * std::sin (twoPi * 440.0 * t) + 0.05 * std::sin (twoPi * 3520.0 * t);
        l[i] = static_cast<float> (0.5 * lpL + 0.05 * a + tones);
        r[i] = static_cast<float> (0.5 * lpR + 0.05 * b + 0.8 * tones);
    }
}

volatile uint64_t gSink = 0;

inline void disturb (const std::vector<uint8_t>& other)
{
    uint64_t sum = 0;
    for (size_t i = 0; i < other.size (); i += 64)
        sum += other[i];
    gSink = gSink + sum;
}

struct Stat
{
    double median = 0, low = 0, high = 0;
};

Stat stat (std::vector<double> v)
{
    std::sort (v.begin (), v.end ());
    return {v[v.size () / 2], v.front (), v.back ()};
}

} // namespace

int main (int argc, char** argv)
{
    const double audioSeconds = argc > 1 ? std::atof (argv[1]) : 60.0;
    const int runs = argc > 2 ? std::max (1, std::atoi (argv[2])) : 7;

#if defined(_WIN32)
    SetPriorityClass (GetCurrentProcess (), HIGH_PRIORITY_CLASS);
    SetThreadAffinityMask (GetCurrentThread (), static_cast<DWORD_PTR> (1) << 2); // one core, not the first
    SetThreadPriority (GetCurrentThread (), THREAD_PRIORITY_HIGHEST);
#endif

    std::printf ("measure_bench: %.0f s of audio, %d runs each; %% of one core: median (lowest to highest)\n", audioSeconds, runs);
    std::printf ("%-8s %-6s %-28s %-28s %-28s\n", "rate", "block", "active", "idle", "active, disturbed");

    const std::vector<uint8_t> other (256 * 1024, 1);
    // a link of the benchmark's own, and one Node's slot in it
    std::string error;
    const std::shared_ptr<Link> link = Link::open ("Local\\MixDome-bench-" + std::to_string (Os::currentProcessId ()), true, &error);
    uint8_t id[16];
    Link::newId (id);
    const int index = link ? link->claimNode (Link::newToken (), id) : -1;
    if (index < 0)
    {
        std::printf ("no link: %s\n", error.c_str ());
        return 1;
    }
    Slot& slot = link->slot (static_cast<uint32_t> (index));
    SlotWriter writer;
    writer.bind (&slot);
    SlotWriter* ring = &writer;

    for (double sampleRate : {44100.0, 48000.0, 96000.0})
    {
        const size_t samples = static_cast<size_t> (audioSeconds * sampleRate);
        std::vector<float> l (samples), r (samples);
        makeSignal (sampleRate, l, r);
        Measurer m;
        if (!m.prepare (sampleRate))
            return 1;

        for (int block : {32, 64, 128, 256, 512, 1024})
        {
            std::vector<double> active, idle, disturbed;
            for (int run = 0; run < runs; ++run)
            {
                for (int mode = 0; mode < 3; ++mode)
                {
                    m.reset ();
                    Measurer::Block b;
                    b.playing = true;
                    b.idle = mode == 1;
                    double spent;
                    if (mode < 2)
                    {
                        const double t0 = seconds ();
                        for (size_t i = 0; i < samples; i += static_cast<size_t> (block))
                        {
                            b.position = static_cast<int64_t> (i);
                            ring->beat ();
                            m.process (l.data () + i, r.data () + i, static_cast<int32_t> (std::min (static_cast<size_t> (block), samples - i)), b, *ring);
                        }
                        spent = seconds () - t0;
                    }
                    else
                    {
                        const double t0 = seconds ();
                        for (size_t i = 0; i < samples; i += static_cast<size_t> (block))
                        {
                            disturb (other);
                            b.position = static_cast<int64_t> (i);
                            ring->beat ();
                            m.process (l.data () + i, r.data () + i, static_cast<int32_t> (std::min (static_cast<size_t> (block), samples - i)), b, *ring);
                        }
                        const double t1 = seconds ();
                        for (size_t i = 0; i < samples; i += static_cast<size_t> (block))
                            disturb (other);
                        const double t2 = seconds ();
                        spent = (t1 - t0) - (t2 - t1);
                    }
                    (mode == 0 ? active : mode == 1 ? idle : disturbed).push_back (100.0 * spent / audioSeconds);
                }
            }
            const Stat a = stat (active), i = stat (idle), d = stat (disturbed);
            std::printf ("%-8.0f %-6d %.4f (%.4f to %.4f)   %.4f (%.4f to %.4f)   %.4f (%.4f to %.4f)\n", sampleRate, block, a.median, a.low,
                         a.high, i.median, i.low, i.high, d.median, d.low, d.high);
            std::fflush (stdout);
        }
        if (slot.frameCount.load () == 0)
            std::printf ("warning: no frame was written\n");
    }
    return 0;
}
