// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The master tap (DESIGN.md 3.2): the master's processing measured from its input, the Stage's
// mix (the Stage first on the master), to its output, a Node last on the master with the role
// "after the master's processing". Per frame and band, the 2x2 complex transfer from the mix's
// left and right to the tap's, by least squares over the band's sent bins, with a ridge of a
// hundredth of the frame's power there pulled toward the band's stereo shape over the last 10 s at
// the frame's own gain: a nearly mono mix says little in one frame of how the processing treats
// its side, and a ridge toward nothing took 1 to 4 dB off wide parts. The estimate carries each
// part's sound through it (core/stage/estimator), so that the parts are as heard after the
// processing. Below a few hundred hertz a band is a handful of bins, and an equaliser's shape within
// it would go to every part alike (a kick and a bass 1 to 3 dB off after a high pass and a low
// bell): so each bin of each side has a steady shape of its own on top, what the tap has there
// against what the band's transfer makes of the mix, learnt over the same 10 s, and the frame's
// transfer is found under it. What the transfer leaves of the tap's frames is what the processing adds
// (saturation's new sound, noise), per band of the estimator over 4 s. Where the processing moves
// its gain fast (a limiter, a multiband compressor: the band's gain through it changing by 0.8 dB or
// more from frame to frame on average over the last 2 s), a part's band is drawn as sure only within
// 20 dB of the mix there rather than 30 (kTapFastMoveDb, core/stage/analyzer.h): the gain moves
// within a frame, and the parts that sound little there take the error (on made chains with an
// exact answer, a fast limiter's cells drawn as sure went from 94.0 to 96.7 % within 1 dB).
//
// The transfer's bands: third octaves from 20 Hz, each closed at its upper edge once it holds four
// bins or more, so that the low ones merge (21 at 48 kHz with frames of 2048); bins left over at
// the top join the last.
//
// Ported from the Python reference (not part of this repository). Plain arithmetic; allocates in
// configure only.

#pragma once

#include "core/measure/records.h"

#include <cstdint>
#include <vector>

namespace MixDome {

struct TapSettings
{
    double ridge = 1e-2;         // the ridge, a share of the frame's power in the band (per channel)
    double slowSeconds = 10.0;   // the stereo shape's memory
    double slowRidge = 1e-5;     // the shape's own ridge, a share of its power
    double addedSeconds = 4.0;   // the memory of what the transfer leaves
    double moveSeconds = 2.0;    // the memory of how fast the processing moves its gain
    int minBins = 4;             // a band closes once it holds this many bins
};

class Tap
{
public:
    // The frames' shape, as the Estimator's (records.h). Clears all history.
    void configure (double sampleRate, uint32_t frameSize, uint32_t firstBin, uint32_t binStep, uint32_t binCount,
                    const TapSettings& settings = {});
    bool configured () const noexcept { return binCount_ > 0; }
    // History let go (the tap came again): the next frames start the shape afresh.
    void reset () noexcept;

    // One frame: the Stage's mix and the tap's of the same moment, each binCount x 4 floats (Re L,
    // Im L, Re R, Im R), half as records.h.
    void frame (const float* mix, const float* tap, int half) noexcept;
    uint64_t frames () const noexcept { return frames_; }

    int bands () const noexcept { return bands_; }
    // per sent bin of a half, its band (-1: none)
    const int* bandOf (int half) const noexcept { return bandOf_[half ? 1 : 0].data (); }
    // band b's transfer as the last frame left it: after = shape x (T before), T row by row, complex
    // (T00 re, im, T01 re, im, T10 re, im, T11 re, im)
    const double* transfer (int b) const noexcept { return t_.data () + 8 * static_cast<size_t> (b); }

    // and per sent bin of a half, the steady shape of its two sides: {L re, im, R re, im}
    const float* shape (int half) const noexcept { return shape_[half ? 1 : 0].data (); }

    // The share of the tap's power the transfer does not explain, over the memory: per band of the
    // estimator (0 where it has not heard the band), and in all.
    double added (int band) const noexcept;
    double added () const noexcept;
    // How fast the processing moves its gain: per band of the estimator, the mean change of the
    // tap's power over the mix's from one frame to the next over the memory, dB (0: none known).
    double movement (int band) const noexcept;

private:
    TapSettings settings_;
    uint32_t binCount_ = 0;
    int bands_ = 0;
    double rho_ = 0.0, lam_ = 0.0;
    std::vector<int> bandOf_[2];        // per half and sent bin: its band
    std::vector<int> band8_[2];         // and its band of the estimator (records.h), or -1
    std::vector<double> t_;             // per band, the transfer (8)
    std::vector<double> as_, cs_;       // per band, the slow shape's sums: A (8) and C over the gain (8)
    std::vector<double> a_, c_;         // per band, the frame's sums (8 each)
    std::vector<double> u_, w_;         // and under the shape: per side the mix's (16), the tap's on the mix (8)
    std::vector<double> k_;             // per band, the slow transfer at the frame's gain (8), zeros where none
    std::vector<float> shape_[2];       // per half and sent bin, the shape (4)
    std::vector<double> sums_[2];       // and its sums, per side: conj (through k_) tap (re, im), |through k_|^2
    std::vector<int> n_;                // per band, the frame's sent bins
    double e8_[kBands] {}, y8_[kBands] {};
    // the gain's changes: per frame of the memory (a ring of moveCap_), per band, the change in dB
    // (negative: none, a band silent in either frame)
    std::vector<float> moves_;
    int moveCap_ = 0, moveAt_ = 0, moveHeld_ = 0;
    double lastGain_[kBands] {};
    bool lastKnown_[kBands] {};
    uint64_t frames_ = 0;
};

} // namespace MixDome
