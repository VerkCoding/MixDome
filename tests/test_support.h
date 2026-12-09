// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// Shared by the core's tests: a count of memory allocations (the test binary replaces
// operator new), a sink that keeps every record, and test signals.

#pragma once

#include "core/measure/measurer.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

extern std::atomic<long long> gAllocations; // every operator new of the test binary
extern std::atomic<long long> gRefuseAt;    // the allocation, by that count, that throws std::bad_alloc (0: none)
extern std::atomic<bool> gRefuseTrace;      // and where it was, printed (a build with the address sanitizer)

namespace Test {

inline constexpr double kPi = 3.14159265358979323846;

struct KeepAll final : MixDome::RecordSink
{
    std::vector<MixDome::HopRecord> hops;
    std::vector<MixDome::FrameRecord> frames;

    void onHop (const MixDome::HopRecord& hop) noexcept override { hops.push_back (hop); }
    void onFrame (const MixDome::FrameRecord& frame) noexcept override { frames.push_back (frame); }

    bool sameAs (const KeepAll& o) const
    {
        return hops.size () == o.hops.size () && frames.size () == o.frames.size () &&
               (hops.empty () || std::memcmp (hops.data (), o.hops.data (), hops.size () * sizeof (MixDome::HopRecord)) == 0) &&
               (frames.empty () || std::memcmp (frames.data (), o.frames.data (), frames.size () * sizeof (MixDome::FrameRecord)) == 0);
    }
};

// A small generator with a fixed sequence on every compiler: uniform in [-1, 1).
struct Noise
{
    uint64_t state;
    explicit Noise (uint64_t seed) : state (seed * 0x9E3779B97F4A7C15ull + 0x1234567ull) {}
    float next ()
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return static_cast<float> (static_cast<double> (state >> 11) / 9007199254740992.0 * 2.0 - 1.0);
    }
};

inline std::vector<float> sine (double sampleRate, double hz, double amplitude, int samples)
{
    std::vector<float> x (static_cast<size_t> (samples));
    for (int i = 0; i < samples; ++i)
        x[static_cast<size_t> (i)] = static_cast<float> (amplitude * std::sin (2.0 * kPi * hz * i / sampleRate));
    return x;
}

inline std::vector<float> noise (uint64_t seed, double amplitude, int samples)
{
    Noise g (seed);
    std::vector<float> x (static_cast<size_t> (samples));
    for (float& v : x)
        v = static_cast<float> (amplitude) * g.next ();
    return x;
}

// Feeds a whole signal in blocks of one size, playing from `start`.
inline void feed (MixDome::Measurer& m, MixDome::RecordSink& sink, const std::vector<float>& l, const std::vector<float>& r,
                  int blockSize, int64_t start = 0, bool playing = true, bool idle = false)
{
    const int total = static_cast<int> (l.size ());
    for (int i = 0; i < total; i += blockSize)
    {
        MixDome::Measurer::Block b;
        b.position = start + i;
        b.playing = playing;
        b.idle = idle;
        m.process (l.data () + i, r.data () + i, std::min (blockSize, total - i), b, sink);
    }
}

} // namespace Test
