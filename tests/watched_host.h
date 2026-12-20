// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// A session whose instances keep their sound in a link, for the tests of what reads it there
// (test_watch, test_scene).

#pragma once

#include "doctest/doctest.h"

#include "core/link/link.h"
#include "core/link/os.h"
#include "core/link/sound.h"
#include "made_session.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace Test {

// Parts 1 to 4 (slots) in a bus (first 5, last 6) with processing, part 7 beside it in the mix (0).
struct Host
{
    static constexpr int kSeconds = 24;
    int other = 0; // from this frame on the bus does something else (0: never)
    std::shared_ptr<Link> link;
    std::vector<uint64_t> token;
    std::vector<Stereo> sound;
    std::vector<std::unique_ptr<SoundWriter>> writer;
    std::map<int, Stereo> truth; // in the mix
    int64_t at = 0;
    static constexpr int kSlots = 8;
    std::vector<char> called = std::vector<char> (kSlots, 1); // 0: the host leaves it out (bypassed in REAPER)

    explicit Host (int seconds = kSeconds, int changedFrom = 0) : other (changedFrom)
    {
        static int made = 0;
        link = Link::open ("Local\\MixDome-watch-" + std::to_string (Os::currentProcessId ()) + "-" + std::to_string (++made), true);
        REQUIRE (link);
        const int n = seconds * 48000;
        sound.resize (kSlots);
        sound[5].assign (static_cast<size_t> (n) * 2, 0.0f);
        sound[0] = sound[5];
        const double gain[5] = {0.0, 0.9, 0.5, 0.25, 0.1};
        for (int k = 1; k <= 4; ++k)
        {
            sound[static_cast<size_t> (k)] = part (static_cast<uint64_t> (k + 30), n);
            mixInto (sound[5], sound[static_cast<size_t> (k)], gain[k], gain[k]);
        }
        sound[6] = filtered (sound[5]);
        sound[7] = part (40, n);
        mixInto (sound[0], sound[6], 0.8, 0.8);
        mixInto (sound[0], sound[7], 0.3, 0.3);
        for (int k = 1; k <= 4; ++k)
        {
            Stereo x (sound[0].size (), 0.0f);
            mixInto (x, filtered (sound[static_cast<size_t> (k)]), 0.8 * gain[k], 0.8 * gain[k]);
            truth[k] = std::move (x);
        }
        truth[7].assign (sound[0].size (), 0.0f);
        mixInto (truth[7], sound[7], 0.3, 0.3);
        writer.resize (kSlots);
        token.resize (kSlots);
        for (int k = 0; k < kSlots; ++k)
            join (k);
    }
    Stereo filtered (const Stereo& x) const
    {
        Stereo y (x.size ());
        double z[2] = {};
        for (size_t i = 0; i < x.size (); ++i)
        {
            z[i % 2] += 0.3 * (x[i] - z[i % 2]);
            const bool now = other > 0 && i >= static_cast<size_t> (other) * 2;
            y[i] = static_cast<float> (now ? 1.3 * x[i] - 1.1 * z[i % 2] : 0.5 * x[i] + 0.6 * z[i % 2]);
        }
        return y;
    }
    void join (int k, double rate = 48000.0)
    {
        uint8_t id[16];
        Link::newId (id);
        const size_t i = static_cast<size_t> (k);
        token[i] = Link::newToken ();
        REQUIRE ((k == 0 ? link->claimStage (token[i], id) : link->claimNode (token[i], id, k == 5 ? kSlotFirst : k == 6 ? kSlotLast : kSlotNode)) == k);
        writer[i] = std::make_unique<SoundWriter> ();
        REQUIRE (writer[i]->make (rate));
        link->slot (static_cast<uint32_t> (k)).sound.store (writer[i]->key ());
    }
    void leave (int k)
    {
        link->slot (static_cast<uint32_t> (k)).sound.store (0);
        link->release (k, token[static_cast<size_t> (k)]);
        writer[static_cast<size_t> (k)].reset ();
    }
    // a slot's sound at a level of its own: the truth for what is only faded on its way
    Stereo gained (int k, double gain) const
    {
        Stereo x (sound[0].size (), 0.0f);
        mixInto (x, sound[static_cast<size_t> (k)], gain, gain);
        return x;
    }
    // 50 ms from every instance there is, written now (0: by the computer's clock)
    void write (int64_t now = 0)
    {
        constexpr int n = 480;
        float l[n], r[n];
        for (int b = 0; b < 5; ++b, at += n)
            for (int k = kSlots - 1; k >= 0; --k)
            {
                const size_t i = static_cast<size_t> (k);
                if (!writer[i] || !called[i])
                    continue;
                for (int j = 0; j < n; ++j)
                {
                    const size_t from = static_cast<size_t> (at + j) * 2;
                    l[j] = from < sound[i].size () ? sound[i][from] : 0.0f;
                    r[j] = from < sound[i].size () ? sound[i][from + 1] : 0.0f;
                }
                writer[i]->add (l, r, n, at, kSoundPlaying, now != 0 ? now - (4 - b) * 10000000ll : 0);
            }
    }
};

inline double total (SoundRuler& ruler, const Stereo& x, int64_t position, int frames)
{
    std::vector<float> l (static_cast<size_t> (ruler.frame ())), r (l);
    std::vector<BandPower> p (static_cast<size_t> (ruler.bands ()));
    double sum = 0.0;
    for (int f = 0; f < frames; ++f)
    {
        for (size_t i = 0; i < l.size (); ++i)
        {
            const int64_t t = (position + f * static_cast<int64_t> (l.size ()) + static_cast<int64_t> (i)) * 2;
            const bool in = t >= 0 && t + 1 < static_cast<int64_t> (x.size ());
            l[i] = in ? x[static_cast<size_t> (t)] : 0.0f;
            r[i] = in ? x[static_cast<size_t> (t + 1)] : 0.0f;
        }
        ruler.powers (l.data (), r.data (), p.data ());
        for (const BandPower& b : p)
            sum += b.sum ();
    }
    return sum;
}

// The level of a sound over any stretch of it: by the share work's own weights, as a frame's mean.
class Powers
{
public:
    explicit Powers (double rate) { ruler_.prepare (rate); }
    double of (const Stereo& x, int64_t from, int64_t to)
    {
        const int64_t n = ruler_.frame ();
        const int frames = static_cast<int> ((to - from) / n);
        return frames > 0 ? total (ruler_, x, from, frames) / frames : 0.0;
    }

private:
    SoundRuler ruler_;
};

} // namespace Test
