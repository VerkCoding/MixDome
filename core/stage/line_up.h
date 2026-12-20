// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The sounds the instances keep (core/link/sound.h), taken from them and lined up on the host's
// timeline: the same stretch of the project's time from each, to the sample (DESIGN.md section
// 5.8). Instances are called at different moments for the same place in the song (a track may
// run 0.4 s ahead of the master), in blocks of their own lengths.
//
// A run is sound without a break: blocks that follow one another in the project's time, with
// nothing lost between them. A window is only ever given from inside one run of each instance;
// where there is none, there is no window, and nothing is joined across a break.
//
//   - A position one sample off is no break. Hosts round a block's position by themselves after
//     a jump to a place between two samples: the name moves by one and back, the sound runs on.
//     The place is where most of the blocks around the window say.
//   - Where a loop has brought the same place more than once, the pass is the one heard nearest
//     in clock time.
//   - Offline rendering and sound heard while the host is stopped are passed over. At a play rate
//     other than 1 the positions do not follow the sound, every block is a break, and no
//     window is given.
//
// Not for an audio thread.

#pragma once

#include "core/link/sound.h"

#include <cstdint>
#include <deque>
#include <vector>

namespace MixDome {

class LineUp
{
public:
    // Sound kept for each instance: it must cover how far apart instances run, with the window.
    explicit LineUp (double sampleRate, double secondsKept = 2.5);

    // Instances by the caller's own small numbers. What SoundReader::take () gave; lost: what it
    // returned.
    void add (int who, uint64_t lost, const std::vector<SoundBlock>& blocks, const std::vector<float>& sound);
    void forget (int who);

    struct Place
    {
        int64_t position = 0; // the window's first sample in the project's time
        int64_t nanos = 0;    // when this instance heard it (soundNanos ())
    };

    // This instance's next window of n samples, hop samples after the last one given here; from
    // the start of the next run when the run ended before. False when it is not there yet.
    bool next (int who, int n, int hop, Place& at);

    enum class Found
    {
        kHere,   // written to out
        kNotYet, // may still come: this instance has not got there
        kNone,   // it has no unbroken sound there
    };
    // The same window from this instance: n pairs, left and right. shift: take it from so many
    // samples later (an instance known to be late by that much).
    Found get (int who, const Place& at, int n, float* out, int shift = 0) const;

    // This far apart in clock time at most, and what is later than this is waited for.
    static constexpr int64_t kApart = 1500000000;

private:
    static constexpr uint64_t kStart = UINT64_MAX; // the run's start

    struct Piece
    {
        uint64_t at;      // its first sample in this instance's sound, as counted here
        int64_t position;
        int64_t nanos;
        uint32_t frames;
        uint32_t run;
    };
    struct Who
    {
        bool known = false;
        std::vector<float> sound;  // a ring
        uint64_t end = 0;          // samples taken so far
        uint32_t run = 0;
        bool open = false;         // the last piece may be gone on from
        int64_t name[3] = {};      // the origins the open run's blocks name, with how often: the first leads
        uint32_t votes[3] = {};
        std::deque<Piece> pieces;
        uint64_t cursor = kStart;  // next (): where the next window starts in cursorRun
        uint32_t cursorRun = 1;
    };
    static bool goesOn (Who& w, int64_t origin) noexcept;
    const Who* find (int who) const noexcept;
    // the project position of sample 0 of this instance's count, as the pieces of that run near there say
    int64_t origin (const Who& w, uint32_t run, uint64_t from, uint64_t to) const;
    int64_t heardAt (const Who& w, uint64_t at) const;

    double rate_;
    size_t kept_; // samples, a power of two
    std::vector<Who> who_;
};

} // namespace MixDome
