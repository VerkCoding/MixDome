// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The detector (DESIGN.md 3.2): processing after the Nodes whose gain moves faster than the
// estimate follows (a compressor or limiter on a bus after its Nodes, or on the master after the
// Stage), from the Stage's own data. Per frame and band of the estimator, on the sent bins, the
// mix as aligned against the estimate's prediction (each part's sound through its filters and fast
// gain): E0 = |y - p|^2; with one complex gain per band shared by every part, E1 = |y - g p|^2. What
// that gain explains beyond what one complex unknown explains of the residual by chance (E0 over
// twice the bins), over a memory of 4 s, against the mix's power, is the evidence. Each band's
// frame counts at most as all unexplained (a prediction far off in the first frames would hold the
// memory for tens of seconds), and the memory starts after the first 4 s. While a part is in its
// first 4 s of sound, the memory holds still and no frame counts: its sound is not explained yet,
// and it is shown as measuring. A gain of one part's own that explains as much as the shared gain
// is a ride on that part (the fast gain follows it, and the part is shown as measuring until it
// settles), unless a second part's own explains half as much: several parts moving together are a
// bus's gain. Latched: on after 2 s of evidence above 0.04 % within 10 s, off after 30 s below;
// armed while a frame of the last 10 s stood above it. What it names while on: processing where
// gains (the shared one, or the two parts' own that explain most) explain half or more of what is
// unexplained beyond chance, else sound from no Node (a return without a Node, a reverb); the name
// changes only past a band of 0.1 either way, and is read on the frames above the threshold only.
//
// Ported from the Python reference (not part of this repository). The estimator feeds it
// (core/stage/estimator). Allocates when parts come.

#pragma once

#include "core/measure/records.h"

#include <cstdint>
#include <vector>

namespace MixDome {

struct DetectorSettings
{
    double memorySeconds = 4.0;
    double threshold = 4e-4;     // the evidence, a share of the mix's power
    double onSeconds = 2.0;      // on after this much evidence above the threshold
    double withinSeconds = 10.0; // within this long
    double offSeconds = 30.0;    // off after this long below it
    double ride = 1.0;           // a part's own gain explaining this many times the shared gain's: a ride
    double group = 0.5;          // unless a second part's explains this many times it: a bus's gain
    double cause = 0.5;          // processing where gains explain this share of what no Node explains
    double causeBand = 0.1;      // the name changes only this far past it
    double startSeconds = 4.0;   // no evidence counted before the estimate has had this long
    double entrySeconds = 4.0;   // nor while a part is in its first seconds of sound
    double sound = 1e-3;         // a part sounds above this share of the mix's power (slowly)
};

enum DetectorCause : uint32_t
{
    kDetectorQuiet = 0,
    kDetectorProcessing = 1, // processing after the Nodes the Stage cannot follow
    kDetectorNoNode = 2,     // sound from no Node
};

class Detector
{
public:
    void configure (double frameRate, const DetectorSettings& settings = {});
    // History let go (the Stage starts again)
    void reset () noexcept;
    // the parts, in the estimator's order: one added at the end, or part i taken out
    void addPart ();
    void removePart (int i);

    // One frame: per band of the estimator {E0, E1, the mix's power, chance} (bands with no sent
    // bin all 0); per part, what a gain of its own per band explains of the residual beyond chance,
    // summed over the bands where it sounds, and its own power there (parts as added).
    void frame (const double (*band)[4], const double* part, const double* own) noexcept;

    bool on () const noexcept { return on_; }
    // a frame of the last 10 s stood above the threshold (on or not): nothing is drawn as sure
    bool armed () const noexcept { return aboveCount_ > 0; }
    // a part is in its first seconds of sound: the memory holds still
    bool entering () const noexcept { return entering_; }
    uint32_t cause () const noexcept { return on_ ? cause_ : kDetectorQuiet; }
    double evidence () const noexcept { return value_; }       // the shared gain's share beyond chance, 0 to 1
    double unexplained () const noexcept { return unexplained_; }
    int ridePart () const noexcept { return ride_; }           // the part a ride is on (-1: none)
    // the same while the evidence stands above the threshold (a ride that would otherwise count as
    // processing: the part is being measured)
    int ridingPart () const noexcept { return value_ >= settings_.threshold ? ride_ : -1; }

private:
    DetectorSettings settings_;
    double lam_ = 0.0;
    int onN_ = 1, withinN_ = 1, offN_ = 1, startN_ = 0;
    int entryN_ = 0;
    double s_[4] {};
    std::vector<double> p_;
    std::vector<int> heard_;          // per part: frames of its sound so far (to entryN_)
    double level_ = 0.0;              // the mix's power per frame, slowly
    bool entering_ = false;
    std::vector<uint8_t> above_;      // a ring of the last withinN_ frames: above the threshold
    int aboveAt_ = 0, aboveCount_ = 0, aboveHeld_ = 0;
    int below_ = 0;
    uint64_t frames_ = 0;
    bool on_ = false;
    uint32_t cause_ = kDetectorQuiet;
    double value_ = 0.0, unexplained_ = 0.0;
    int ride_ = -1;
};

} // namespace MixDome
