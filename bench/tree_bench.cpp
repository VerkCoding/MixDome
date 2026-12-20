// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// tree_bench [seconds of audio = 20]
//
// What it costs a background thread to keep a session's tree (core/stage/sound_tree): every part
// sounding all the time, 8 to a bus, each bus with processing of its own, all buses into the
// mix. As a share of one core, with the longest single window's work: while everything is still
// to be found out (the first 6 seconds), and from then on. Handing the sounds over is counted too.

#include "core/stage/sound_tree.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace MixDome;

namespace {

double seconds ()
{
    return std::chrono::duration<double> (std::chrono::steady_clock::now ().time_since_epoch ()).count ();
}

struct Source // noise of its own colour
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

} // namespace

int main (int argc, char** argv)
{
    const double length = argc > 1 ? std::atof (argv[1]) : 20.0;
    const int block = 480;
    for (const int parts : {16, 32, 64, 128})
    {
        const int buses = parts / 8;
        std::vector<Source> source (static_cast<size_t> (parts));
        for (int k = 0; k < parts; ++k)
        {
            source[static_cast<size_t> (k)].s = 0x9E3779B97F4A7C15ull * static_cast<uint64_t> (k + 1);
            source[static_cast<size_t> (k)].pole = 0.95 * std::sin (1.7 * k);
        }
        std::vector<SoundTree::Member> members {{0, SoundTree::Kind::kMix, -1}};
        for (int k = 0; k < parts; ++k)
            members.push_back ({1 + k, SoundTree::Kind::kPart, -1});
        for (int b = 0; b < buses; ++b)
        {
            members.push_back ({200 + b, SoundTree::Kind::kBusFirst, 300 + b});
            members.push_back ({300 + b, SoundTree::Kind::kBusLast, 200 + b});
        }
        SoundTree tree;
        tree.prepare (48000.0);
        tree.setMembers (members);
        std::vector<std::vector<float>> x (static_cast<size_t> (parts)), in (static_cast<size_t> (buses)), out (static_cast<size_t> (buses));
        std::vector<float> mix;
        std::vector<double> z (static_cast<size_t> (buses) * 2, 0.0);
        std::vector<SoundBlock> blocks (5);
        double spent[2] = {}, longest[2] = {}; // at the start, and after
        constexpr double kStart = 6.0;
        uint64_t at = 0;
        const int n = block * 5; // 50 ms
        for (int step = 0; step < static_cast<int> (length * 20.0); ++step, at += static_cast<uint64_t> (n))
        {
            mix.assign (static_cast<size_t> (n) * 2, 0.0f);
            for (auto* group : {&in, &out})
                for (std::vector<float>& v : *group)
                    v.assign (static_cast<size_t> (n) * 2, 0.0f);
            for (int k = 0; k < parts; ++k)
            {
                std::vector<float>& v = x[static_cast<size_t> (k)];
                v.resize (static_cast<size_t> (n) * 2);
                const float gain = 0.3f + 0.1f * static_cast<float> (k % 7);
                for (size_t i = 0; i < v.size (); ++i)
                {
                    v[i] = source[static_cast<size_t> (k)].next (static_cast<int> (i % 2));
                    in[static_cast<size_t> (k / 8)][i] += gain * v[i];
                }
            }
            for (int b = 0; b < buses; ++b)
                for (size_t i = 0; i < mix.size (); ++i)
                {
                    double& y = z[static_cast<size_t> (b) * 2 + i % 2];
                    const float v = in[static_cast<size_t> (b)][i];
                    y += 0.3 * (v - y);
                    out[static_cast<size_t> (b)][i] = static_cast<float> (0.5 * v + 0.6 * y);
                    mix[i] += 0.8f * out[static_cast<size_t> (b)][i];
                }
            for (size_t i = 0; i < blocks.size (); ++i)
            {
                const uint64_t from = at + i * block;
                blocks[i] = {from, static_cast<int64_t> (from), static_cast<int64_t> (static_cast<double> (from) / 48e-6), static_cast<uint32_t> (block), kSoundPlaying};
            }
            const int when = step >= static_cast<int> (kStart * 20.0);
            const double t = seconds ();
            for (int k = 0; k < parts; ++k)
                tree.add (1 + k, 0, blocks, x[static_cast<size_t> (k)]);
            for (int b = 0; b < buses; ++b)
            {
                tree.add (200 + b, 0, blocks, in[static_cast<size_t> (b)]);
                tree.add (300 + b, 0, blocks, out[static_cast<size_t> (b)]);
            }
            tree.add (0, 0, blocks, mix);
            for (;;)
            {
                const double w = seconds ();
                if (!tree.work (static_cast<int64_t> (static_cast<double> (at + static_cast<uint64_t> (n)) / 48e-6)))
                    break;
                longest[when] = std::max (longest[when], seconds () - w);
            }
            spent[when] += seconds () - t;
        }
        int right = 0;
        for (int k = 0; k < parts; ++k)
            right += tree.into (1 + k).bus == 200 + k / 8;
        for (int b = 0; b < buses; ++b)
            right += tree.into (300 + b).bus == 0;
        std::printf ("%3d parts in %2d buses: %6.2f %% of a core, the longest window %6.1f ms; the first %.0f s %6.2f %%, %6.1f ms; %d of %d in the right bus\n", parts, buses,
                     100.0 * spent[1] / std::max (length - kStart, 1e-9), 1000.0 * longest[1], kStart, 100.0 * spent[0] / std::min (length, kStart), 1000.0 * longest[0], right, parts + buses);
    }
    return 0;
}
