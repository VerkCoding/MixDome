// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// analyzer_bench [parts = 64] [stereo parts = 15] [seconds of audio = 30] [response = normal: fast, normal or slow]
//                [MB touched before each step = 0] [focus slot = none] [ride = 0] [ride from, s = 10]
//
// The Stage's whole analysis (core/stage/analyzer: following the slots, the Own layer, the lag,
// the estimate and its solves, the scene) at its cost, as a share of one core: Nodes and a Stage
// write into a link as the plug-ins do (a measurer each, 480-sample blocks at 48 kHz), the
// analyzer steps every 50 ms of audio, and only its steps are timed. Each part plays noise of its
// own through a slope (a stereo part two, a mono part one in both channels), the mix their sum
// through fixed gains and pans; a sixth of the parts fall silent for a while and come back. The
// defaults follow a cost test in REAPER: 64 Nodes, 15 of them stereo (a multitrack's
// stems in turn). The response setting is written into the link's header as the Stage's window
// does: its windows are what the Own and Estimated layers sum over. With MB touched, that much
// memory is written over before each step, as a host's own work between two steps leaves the
// caches holding nothing of the analysis's (in REAPER the slow response cost far more than here).
// With a focus slot, that part is the one whose masking the analysis works out, as the Stage's
// window sets it for the part the user points at or selects. With ride 1, the first part's fader
// is ridden 10 dB down over 4 s from 10 s or the time given (a ride after the Node: its own sound
// as before), and what the scene says of its level in the mix (Z as estimated) is followed: how
// long after the ride's end it stays within 1 dB of where it settles (its value at the end; give
// 16 s or more after the ride's end).

#include "core/link/link.h"
#include "core/link/os.h"
#include "core/link/slot_io.h"
#include "core/measure/measurer.h"
#include "core/stage/analyzer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

using namespace MixDome;

namespace {

double now ()
{
    return std::chrono::duration<double> (std::chrono::steady_clock::now ().time_since_epoch ()).count ();
}

struct Rng
{
    uint64_t s;
    double next ()
    {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return static_cast<double> (s >> 11) / 9007199254740992.0 * 2.0 - 1.0;
    }
};

struct Voice
{
    Measurer measurer;
    SlotWriter writer;
    double gl = 1.0, gr = 1.0;
    bool stereo = false;
    double lowL = 0.0, lowR = 0.0; // a one-pole low pass: noise with a slope
};

} // namespace

int main (int argc, char** argv)
{
    const int parts = argc > 1 ? std::atoi (argv[1]) : 64;
    const int stereo = std::min (parts, argc > 2 ? std::atoi (argv[2]) : 15);
    const double audio = argc > 3 ? std::atof (argv[3]) : 30.0;
    const std::string responseName = argc > 4 ? argv[4] : "normal";
    const uint32_t response = responseName == "fast" ? kResponseFast : responseName == "slow" ? kResponseSlow : kResponseNormal;
    std::vector<uint8_t> other (static_cast<size_t> (std::max (0.0, argc > 5 ? std::atof (argv[5]) : 0.0) * 1048576.0));
    const double rate = 48000.0;
    const int block = 480;

    std::string error;
    auto link = Link::open ("Local\\MixDome-bench-analyzer-" + std::to_string (Os::currentProcessId ()), true, &error);
    if (!link)
    {
        std::fprintf (stderr, "no link: %s\n", error.c_str ());
        return 1;
    }
    link->headerMut ().response.store (response);
    const int focus = argc > 6 ? std::atoi (argv[6]) : -1;
    link->headerMut ().focus.store (focus >= 0 ? static_cast<uint32_t> (focus) + 1 : 0u);
    const bool ride = argc > 7 && std::atoi (argv[7]) != 0;
    const double rideFrom = argc > 8 ? std::atof (argv[8]) : 10.0, rideFor = 4.0, rideDb = -10.0;
    Analyzer analyzer (*link);

    Rng rng {0x9E3779B97F4A7C15ull};
    std::vector<std::unique_ptr<Voice>> nodes;
    uint32_t rideSlot = 0;
    for (int i = 0; i < parts; ++i)
    {
        nodes.push_back (std::make_unique<Voice> ());
        Voice& v = *nodes.back ();
        uint8_t id[16];
        Link::newId (id);
        const int slot = link->claimNode (Link::newToken (), id);
        if (slot <= 0)
        {
            std::fprintf (stderr, "no slot for Node %d\n", i);
            return 1;
        }
        v.writer.bind (&link->slot (static_cast<uint32_t> (slot)));
        v.measurer.prepare (rate);
        v.stereo = i < stereo;
        if (i == 0)
            rideSlot = static_cast<uint32_t> (slot);
        const double g = std::pow (10.0, (-12.0 + 15.0 * (rng.next () + 1.0) / 2.0) / 20.0);
        const double pan = 0.5 + 0.45 * rng.next ();
        v.gl = g * std::cos (pan * 1.5707963267948966);
        v.gr = g * std::sin (pan * 1.5707963267948966);
    }
    Voice mix;
    {
        uint8_t id[16];
        Link::newId (id);
        if (link->claimStage (Link::newToken (), id) != 0)
        {
            std::fprintf (stderr, "no Stage slot\n");
            return 1;
        }
        mix.writer.bind (&link->slot (0));
        mix.measurer.prepare (rate);
    }

    std::vector<float> l (static_cast<size_t> (block)), r (static_cast<size_t> (block));
    std::vector<float> ml (static_cast<size_t> (block)), mr (static_cast<size_t> (block));
    const int total = static_cast<int> (audio * rate);
    double tStep = 0.0, worst = 0.0;
    int steps = 0;
    std::vector<double> rideAt, rideEz; // after the ride's end: the time and Z as estimated
    float beforeEz = 0.0f;
    for (int fed = 0; fed + block <= total; fed += block)
    {
        std::fill (ml.begin (), ml.end (), 0.0f);
        std::fill (mr.begin (), mr.end (), 0.0f);
        const double t = fed / rate;
        for (int i = 0; i < parts; ++i)
        {
            Voice& v = *nodes[static_cast<size_t> (i)];
            // every sixth part silent from 10 to 14 s of every 20
            const bool quiet = i % 6 == 5 && std::fmod (t, 20.0) >= 10.0 && std::fmod (t, 20.0) < 14.0;
            // the ride: the fader's gain in dB along a straight line
            const double down = (ride && i == 0) ? std::pow (10.0, rideDb * std::clamp ((t - rideFrom) / rideFor, 0.0, 1.0) / 20.0) : 1.0;
            for (int k = 0; k < block; ++k)
            {
                v.lowL = 0.9 * v.lowL + 0.1 * rng.next ();
                v.lowR = v.stereo ? 0.9 * v.lowR + 0.1 * rng.next () : v.lowL;
                l[static_cast<size_t> (k)] = quiet ? 0.0f : static_cast<float> (v.lowL);
                r[static_cast<size_t> (k)] = quiet ? 0.0f : static_cast<float> (v.lowR);
                ml[static_cast<size_t> (k)] += static_cast<float> (down * v.gl * l[static_cast<size_t> (k)]);
                mr[static_cast<size_t> (k)] += static_cast<float> (down * v.gr * r[static_cast<size_t> (k)]);
            }
            v.writer.beat ();
            ConfigBlock config;
            if (v.writer.takeConfig (config))
                v.measurer.setFrameOffset (config.frameOffset);
            Measurer::Block b;
            b.playing = true;
            b.position = fed;
            v.measurer.process (l.data (), r.data (), block, b, v.writer);
        }
        mix.writer.beat ();
        Measurer::Block b;
        b.playing = true;
        b.position = fed;
        mix.measurer.process (ml.data (), mr.data (), block, b, mix.writer);
        if ((fed + block) % 2400 == 0)
        {
            for (size_t k = 0; k < other.size (); k += 64)
                other[k] = static_cast<uint8_t> (other[k] + 1);
            const double s0 = now ();
            analyzer.step (0.05);
            const double s1 = now ();
            if (fed >= 48000 * 2) // after the first 2 s: the estimate has its parts
            {
                tStep += s1 - s0;
                worst = std::max (worst, s1 - s0);
                ++steps;
            }
            if (ride)
            {
                const Scene& sc = link->scene ();
                for (uint32_t k = 0; k < sc.parts; ++k)
                    if (sc.part[k].slot == rideSlot)
                    {
                        const double at = (fed + block) / rate;
                        if (at <= rideFrom)
                            beforeEz = sc.part[k].ez;
                        else if (at >= rideFrom + rideFor)
                        {
                            rideAt.push_back (at - rideFrom - rideFor);
                            rideEz.push_back (sc.part[k].ez);
                        }
                    }
            }
        }
    }
    const Scene& scene = link->scene ();
    const double span = steps * 0.05;
    std::printf ("%d parts (%d stereo), %.0f s of audio at 48 kHz, response %u, %d steps timed (after the first 2 s); %u parts in the "
                 "scene, %llu solves\n",
                 parts, stereo, audio, scene.response, steps, scene.parts, static_cast<unsigned long long> (scene.solves));
    std::printf ("  a step %.1f us on average, the longest %.2f ms: %.3f %% of one core\n", 1e6 * tStep / std::max (1, steps), 1e3 * worst,
                 100.0 * tStep / std::max (span, 1e-9));
    if (focus >= 0)
        std::printf ("  masking of slot %d: flags %u, heard out %.1f dB, first cover slot %d\n", focus, scene.masking.flags,
                     static_cast<double> (scene.masking.heardOutDb), scene.masking.coverSlot[0] == kSceneNoSlot ? -1 : static_cast<int> (scene.masking.coverSlot[0]));
    if (ride && !rideEz.empty ())
    {
        const double settled = rideEz.back ();
        double within = 0.0;
        for (size_t k = 0; k < rideEz.size (); ++k)
            if (std::fabs (rideEz[k] - settled) > 1.0)
                within = rideAt[k] + 0.05;
        std::printf ("  the ride: Z as estimated %.2f dB before it, %.2f dB where it settles; within 1 dB of that from %.2f s after "
                     "the ride's end\n",
                     static_cast<double> (beforeEz), settled, within);
    }
    return 0;
}
