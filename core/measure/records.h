// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// What a Node (and the Stage, for the mix) measures: hop records and frame records
// (DESIGN.md sections 5.3 and 6). Plain data, no host types: the link carries these
// same structures.

#pragma once

#include <cstdint>

namespace MixDome {

// The estimator's 8 bands: 20-80 Hz, then octaves to 5120 Hz, then 5120-20000 Hz.
// A bin of frequency f belongs to band b when edges[b] <= f < edges[b + 1].
inline constexpr int kBands = 8;
inline constexpr double kBandEdgesHz[kBands + 1] = {20.0, 80.0, 160.0, 320.0, 640.0, 1280.0, 2560.0, 5120.0, 20000.0};

inline constexpr double kHopSeconds = 0.02;    // a hop record about every 20 ms of audio
inline constexpr double kSilencePeak = 1.0e-5; // -100 dBFS: a frame under it is not written

// Every second bin is sent, the two halves in turn: a
// frame whose index on the frame grid (its first sample less the Node's offset, over N) is even
// sends the bins from the first at or above 20 Hz, an odd one the bins between them, so that a
// Node's frame and the mix's of the same moment send the same half whatever the offset, and the
// estimate sees every bin over two frames. 427 at 48 kHz (the odd half 426, its last slot zero),
// 464 at 44.1 kHz; never more than 568 at any rate (frame sizes below).
inline constexpr int kMaxSentBins = 576;

// A host whose project time does not advance by the block length (a play rate other than 1,
// a position that stands still): after this many blocks in a row that each look like a jump
// the position is given up and the timeline runs on its own count, until the positions have
// followed each other again for a second.
inline constexpr int kJumpsToGiveUp = 8;

enum RecordFlags : uint32_t
{
    kFlagPlaying = 1u << 0,   // the host's transport was running: position is project time
    kFlagOffline = 1u << 1,   // offline rendering
    kFlagBypassed = 1u << 2,  // the plug-in's bypass was on
    kFlagSilent = 1u << 3,    // hop: both peaks under kSilencePeak
    kFlagAfterJump = 1u << 4, // the first record after the timeline jumped (seek, loop, start)
    kFlagMono = 1u << 5,      // a mono bus: left = right
    kFlagFreeTimeline = 1u << 6, // the host's position did not follow the audio: the timeline runs on its own count
    kFlagOtherHalf = 1u << 7, // frame: an odd index on the grid, the other half of the bins sent (firstBin one past the first at 20 Hz)
};

// Sums over one hop of audio. Hops sit on the timeline: each ends at a multiple of the hop
// length, so every Node's hops cover the same samples; the first hop after a jump is shorter.
struct HopRecord
{
    int64_t position;   // timeline position of the hop's first sample (project time while playing)
    int64_t running;    // samples measured since prepare(), at the hop's first sample
    double sampleRate;
    double sumLL;       // sum of L^2
    double sumRR;       // sum of R^2
    double sumLR;       // sum of L*R
    float peakL;
    float peakR;
    uint32_t frames;    // samples in this hop
    uint32_t flags;     // RecordFlags
};

// One band of a frame, summed over every bin of the band (not only the bins sent).
// With L(k), R(k) the frame's spectra: power p = |.|^2, cross = Re(L conj R).
// The cross sums are what a mix of left into right needs: a side that hears a L + b R has
// the power a^2 pL + b^2 pR + 2 a b c, and likewise for the weighted sums.
struct BandStats
{
    double pL;  // sum of |L|^2
    double pR;  // sum of |R|^2
    double c;   // sum of Re(L conj R)
    double mL;  // sum of |L|^2 log2(f)
    double mR;  // sum of |R|^2 log2(f)
    double mC;  // sum of Re(L conj R) log2(f)
    double kL;  // sum of |L|^2 K(f): K-weighted power (ITU-R BS.1770)
    double kR;  // sum of |R|^2 K(f)
    double kC;  // sum of Re(L conj R) K(f)
};

// One analysis frame: N samples through a Hann window, one FFT. Frames sit back to back on
// the timeline, each starting at a multiple of N (plus the Node's offset).
// The spectrum is numpy's rfft of the windowed frame, not normalised.
struct FrameRecord
{
    int64_t position;   // timeline position of the frame's first sample
    int64_t running;    // samples measured since prepare(), at the frame's first sample
    double sampleRate;
    uint32_t size;      // N
    uint32_t firstBin;  // index of the first bin sent: the first at or above 20 Hz, or the next with kFlagOtherHalf
    uint32_t binStep;   // 2: every second bin
    uint32_t binCount;  // bins sent
    uint32_t flags;     // RecordFlags
    uint32_t reserved;
    BandStats bands[kBands];
    float bins[kMaxSentBins][4]; // per sent bin: Re L, Im L, Re R, Im R
};

} // namespace MixDome
