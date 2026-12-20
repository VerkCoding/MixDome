// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// Made sessions with a known answer, for the tests of the buses found and followed by the sound
// (test_parents, test_shares): parts of noise, buses with processing, and a host that hands the
// sounds over in blocks.

#pragma once

#include "core/stage/sound_tree.h"
#include "test_support.h"

#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

namespace Test {

using namespace MixDome;

using Stereo = std::vector<float>; // left and right by turns

// a part of its own colour, its two sides alike in part, that comes and goes
inline Stereo part (uint64_t seed, int frames, double wide = 0.3)
{
    Noise a (seed), b (seed + 1000), c (seed + 2000);
    Stereo x (static_cast<size_t> (frames) * 2);
    const double pole = 0.95 * std::sin (static_cast<double> (seed) * 1.7);
    double l = 0.0, r = 0.0;
    for (int i = 0; i < frames; ++i)
    {
        const double m = a.next (), breath = 0.6 + 0.4 * std::sin (i * (1e-4 + 1e-5 * static_cast<double> (seed)));
        l = pole * l + m + wide * b.next ();
        r = pole * r + m + wide * c.next ();
        x[static_cast<size_t> (2 * i)] = static_cast<float> (0.05 * breath * l);
        x[static_cast<size_t> (2 * i + 1)] = static_cast<float> (0.05 * breath * r);
    }
    return x;
}

inline void mixInto (Stereo& to, const Stereo& x, double left, double right, double leftToRight = 0.0)
{
    for (size_t i = 0; i + 1 < to.size () && i + 1 < x.size (); i += 2)
    {
        to[i] += static_cast<float> (left * x[i]);
        to[i + 1] += static_cast<float> (right * x[i + 1] + leftToRight * x[i]);
    }
}

// a bus's processing: a filter and a gain that moves with the sound
inline Stereo processed (const Stereo& x)
{
    Stereo y (x.size ());
    double z[2] = {}, level = 0.0;
    for (size_t i = 0; i < x.size (); ++i)
    {
        z[i % 2] += 0.35 * (x[i] - z[i % 2]);
        const double v = 0.4 * x[i] + 0.9 * z[i % 2];
        level += 0.002 * (std::fabs (v) - level);
        y[i] = static_cast<float> (v / (1.0 + 4.0 * level));
    }
    return y;
}

inline Stereo later (const Stereo& x, int frames)
{
    Stereo y (x.size (), 0.0f);
    for (size_t i = static_cast<size_t> (frames) * 2; i < x.size (); ++i)
        y[i] = x[i - static_cast<size_t> (frames) * 2];
    return y;
}

inline double db (double gain)
{
    return 20.0 * std::log10 (gain + 1e-12);
}

// A session handed over as instances do it: each in blocks of its own lengths and at its own
// moments, in steps of 50 ms.
struct Session
{
    static constexpr double kRate = 48000.0;
    struct Instance
    {
        SoundTree::Member member;
        Stereo sound;             // from project position 0
        double ahead = 0.0;       // seconds before the mix
        int block = 512;
        int64_t done = 0;         // clock samples handed over
        uint64_t count = 0;
        int nameOff = 0;          // every so many blocks the position is one off (0: never)
        int blocks = 0;
        int64_t silentFrom = -1;  // clock sample from which it is not called any more
    };
    std::vector<Instance> all;
    // which project position plays at a clock sample (runs on by default)
    std::function<int64_t (int64_t)> timeline = [] (int64_t clock) { return clock; };
    uint32_t flags = kSoundPlaying;
    int64_t clock = 0;
    int64_t base = 5000000000;

    Instance& add (int number, SoundTree::Kind kind, int pair, Stereo sound, double ahead = 0.0, int block = 512)
    {
        Instance i;
        i.member = {number, kind, pair};
        i.sound = std::move (sound);
        i.ahead = ahead;
        i.block = block;
        all.push_back (std::move (i));
        return all.back ();
    }
    std::vector<SoundTree::Member> members () const
    {
        std::vector<SoundTree::Member> m;
        for (const Instance& i : all)
            m.push_back (i.member);
        return m;
    }
    int64_t now () const { return base + static_cast<int64_t> (static_cast<double> (clock) / kRate * 1e9); }

    template <typename Take> // (number, blocks, sound)
    void step (Take&& take)
    {
        clock += 2400;
        for (Instance& i : all)
        {
            std::vector<SoundBlock> blocks;
            std::vector<float> sound;
            while (i.done + i.block <= clock + static_cast<int64_t> (i.ahead * kRate) && (i.silentFrom < 0 || i.done < i.silentFrom))
            {
                // a block ends where the timeline jumps, as hosts split theirs
                int n = 1;
                const int64_t from = timeline (i.done);
                while (n < i.block && timeline (i.done + n) == from + n)
                    ++n;
                SoundBlock b {};
                b.start = i.count;
                b.position = from + (i.nameOff && ++i.blocks % i.nameOff == 0 ? 1 : 0);
                b.nanos = base + static_cast<int64_t> ((static_cast<double> (i.done) / kRate - i.ahead) * 1e9);
                b.frames = static_cast<uint32_t> (n);
                b.flags = flags;
                blocks.push_back (b);
                for (int k = 0; k < n; ++k)
                    for (size_t c = 0; c < 2; ++c)
                    {
                        const size_t at = static_cast<size_t> (from + k) * 2 + c;
                        sound.push_back (at < i.sound.size () ? i.sound[at] : 0.0f);
                    }
                i.done += n;
                i.count += static_cast<uint64_t> (n);
            }
            if (!blocks.empty ())
                take (i.member.number, blocks, sound);
        }
    }
    void run (SoundTree& tree, double seconds)
    {
        for (int k = 0; k < static_cast<int> (seconds * 20.0); ++k)
        {
            step ([&] (int number, const std::vector<SoundBlock>& b, const std::vector<float>& s) { tree.add (number, 0, b, s); });
            while (tree.work (now ()))
                ;
        }
    }
};

// Numbers: the mix 0; parts 1 to 5; a bus of 1 to 3 (first 10, last 11) inside a bus with 4
// (first 12, last 13); 5 and the outer bus straight into the mix.
struct Made
{
    static constexpr int kSeconds = 24;
    Stereo p[6], inner, innerOut, outer, outerOut, mix;
    Made ()
    {
        const int n = kSeconds * 48000;
        for (int k = 1; k <= 5; ++k)
            p[k] = part (static_cast<uint64_t> (k), n);
        inner.assign (static_cast<size_t> (n) * 2, 0.0f);
        outer = mix = inner;
        mixInto (inner, p[1], 0.5, 0.5);
        mixInto (inner, p[2], 0.8, 0.3);
        mixInto (inner, p[3], 0.1, 0.25, 0.2); // a width: its left reaches both sides
        innerOut = processed (inner);
        mixInto (outer, innerOut, 0.7, 0.7);
        mixInto (outer, p[4], 1.2, 0.6);
        outerOut = processed (outer);
        mixInto (mix, outerOut, 0.9, 0.9);
        mixInto (mix, p[5], 0.4, 0.4);
    }
    void into (Session& s, double ahead = 0.0) const
    {
        const int blocks[6] = {0, 512, 128, 480, 1024, 333};
        for (int k = 1; k <= 5; ++k)
            s.add (k, SoundTree::Kind::kPart, -1, p[k], ahead * k / 5.0, blocks[k]);
        s.add (10, SoundTree::Kind::kBusFirst, 11, inner, ahead / 10.0);
        s.add (11, SoundTree::Kind::kBusLast, 10, innerOut, ahead / 10.0);
        s.add (12, SoundTree::Kind::kBusFirst, 13, outer);
        s.add (13, SoundTree::Kind::kBusLast, 12, outerOut);
        s.add (0, SoundTree::Kind::kMix, -1, mix);
    }
};

inline const Made& made ()
{
    static const Made m;
    return m;
}

} // namespace Test
