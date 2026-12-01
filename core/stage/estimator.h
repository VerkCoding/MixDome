// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The Estimated layer's solve (DESIGN.md 3.2): where the mix puts each part, from the
// parts' spectra and the mix's, with no routing information. The model, ported from a Python
// reference that is not part of this repository:
//
//   between a Node and the mix lies one 2x2 matrix of non-negative gains that does not depend
//   on frequency (the fader with the pan, the width or dual pan), then gains per band and side
//   (buses, sends, a bus EQ). Per band b, one Gram matrix over every part's left and right
//   columns, Re(sum over the band's sent bins of conj(x_i) x_j), with forgetting (1 s), and per
//   side the vector against the mix. Twice a second, per side: one solve on the Gram summed
//   over the bands gives each stereo part's mix of its own channel and the other (scaled so
//   the larger is 1); then per band one column per part, that mix, and its gain. Every solve
//   is non-negative least squares on columns scaled to unit power, pulled lightly toward the
//   last answer (1e-3) and toward gain 1 (1e-5 of the mean part power, which binds only a
//   part with little data); any gain capped at +30 dB. A part whose left and right are one
//   signal has one column. A part that other parts explain (R squared 0.98, at least two of
//   them) is found to be a bus, for good, and leaves the solve: looked for after 2 s, then
//   every 5 s, past 64 parts every 5 s times (parts / 64) squared, the look's cost growing with
//   about that square.
//
// Plain arithmetic, no link: the analyzer feeds it frames, tools/est_replay feeds it files.
// It allocates when parts come and go, never per frame once grown.

#pragma once

#include "core/measure/records.h"
#include "core/stage/nnls.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace MixDome {

struct EstimatorSettings
{
    double tau = 1.0;              // forgetting time constant, s
    double solveSeconds = 0.5;     // time between solves
    double mu = 1e-3;              // pull toward the last answer, relative to unit power
    double muPrior = 1e-5;         // pull toward gain 1, relative to the mean part power
    double gainMaxDb = 30.0;       // cap on any gain
    double busR2 = 0.98;           // a part explained this well by others is a bus
    double busFirstSeconds = 2.0;  // the first look for buses
    double busEverySeconds = 5.0;  // and every so often after it,
    int busScaleParts = 64;        // times (parts / this) squared past this many parts
    bool detectBuses = true;
};

class Estimator
{
public:
    Estimator ();
    // the way of the heaviest arithmetic this machine runs (core/stage/gram.h)
    const char* kernelName () const noexcept;

    // What the frames carry (FrameRecord: size, binStep, binCount at a sample rate; firstBin the
    // first bin at or above 20 Hz, the even half's: an odd frame's is one more, records.h).
    // Clears every part and all history.
    void configure (double sampleRate, uint32_t frameSize, uint32_t firstBin, uint32_t binStep, uint32_t binCount,
                    const EstimatorSettings& settings = {});
    bool configured () const noexcept { return binCount_ > 0; }
    double frameRate () const noexcept { return fps_; }
    uint32_t binCount () const noexcept { return binCount_; }

    // The parts, by a key of the caller's (a slot). A new part starts with no history and its own
    // channels at gain 1; removing one keeps the others' history.
    int add (uint32_t key);
    void remove (uint32_t key);
    int find (uint32_t key) const noexcept;
    int parts () const noexcept { return static_cast<int> (keys_.size ()); }
    uint32_t key (int i) const noexcept { return keys_[static_cast<size_t> (i)]; }

    // The user's roles: a part marked a bus leaves the solve; a part
    // the user says is a part is never taken for a bus by the detection.
    void setUserBus (int i, bool on) noexcept;
    void setUserPart (int i, bool on) noexcept;

    // One frame of the mix and each part's frame of the same moment, in the order of the parts
    // (nullptr: silent, no frame). Each spectrum: binCount x 4 floats, Re L, Im L, Re R, Im R.
    // half: which half of the bins they carry (1 for a frame with kFlagOtherHalf), all the same.
    void addFrame (const float* const* parts, const float* mix, int half = 0);
    uint64_t frames () const noexcept { return frames_; }
    // The frame just added ends a solve period (every 12 frames at 48 kHz): solve now.
    bool solveDue () const noexcept { return frames_ > 0 && frames_ % static_cast<uint64_t> (solveEvery_) == 0; }

    // A whole solve: the look for buses when due, whole, then both sides (as the reference does).
    void solveAll ();
    // The same, a piece at a time (the analysis thread spreads it over its steps): each side's
    // pooled solve, then its bands. True when a whole solve has just been finished. A look for
    // buses that is due is begun at a solve's start (the Gram blocks as they stand, a piece of
    // its own) and goes on in lookStep, a part per call, beside the solves that follow (without this,
    // at 256 parts a look is some 0.6 s of work, which held the solves up for 15 s at the
    // analysis thread's share); what it finds leaves the solve that starts after it ends.
    bool solveStep ();
    bool solving () const noexcept { return phase_ != 0; }
    void lookStep ();
    bool looking () const noexcept { return looking_; }
    // where a solve under way stands (0 none, 2 to 5 the sides and their bands): for measuring
    int solvePhase () const noexcept { return phase_; }

    // The gain from part i's channel (0 left, 1 right) into side (0, 1) in band b.
    double gain (int i, int side, int band, int channel) const noexcept
    {
        return g_[static_cast<size_t> (side * kBands + band)][static_cast<size_t> (2 * i + channel)];
    }
    bool foundBus (int i) const noexcept { return found_[static_cast<size_t> (i)] != 0; }
    bool inSolve (int i) const noexcept { return found_[static_cast<size_t> (i)] == 0 && userBus_[static_cast<size_t> (i)] == 0; }
    bool mono (int i) const noexcept { return mono_[static_cast<size_t> (i)] != 0; }
    int solves () const noexcept { return solves_; }

    // Part i as heard, from its own band sums ({left, right, cross} per band, any weighting:
    // plain, log2 f or K): out = {side L, side R, cross between the sides}. With the gains a and b
    // from its left and right into a side: a^2 L + b^2 R + 2 a b cross.
    void heard (int i, const double (*bandSums)[3], double out[3]) const noexcept;

    // How much of the mix the parts explain, side and band, at the last solve: 1 - residual over
    // the mix's power, from 0 to 1.
    double explained (int side, int band) const noexcept { return fit_[static_cast<size_t> (side * kBands + band)]; }
    // The mix's power per side and band over the forgetting window (the sent bins)
    double mixPower (int side, int band) const noexcept { return mixPow_[static_cast<size_t> (side * kBands + band)]; }

private:
    // band b's Gram matrix at (r, c), read from the block kept (gram_)
    double sym (int band, size_t r, size_t c) const noexcept
    {
        const size_t d = dim ();
        return r / 2 <= c / 2 ? gram_[static_cast<size_t> (band)][r * d + c] : gram_[static_cast<size_t> (band)][c * d + r];
    }
    size_t dim () const noexcept { return 2 * keys_.size (); }
    void resize (size_t oldParts, int removed);
    void prepareSolve ();
    void solveSide (int side);
    void solveBand (int side, int band);
    void lookForBus (int j);
    void finishBusLook ();
    void updateFit ();
    // the reference's _nnls_reg: least squares, non-negative, on columns scaled to unit power, with the
    // two pulls; m: n x n (overwritten), v: n; g0 the last answer, gp the prior; out g
    void regularised (double* m, const double* v, int n, const double* g0, const double* gp, double* g);
    // the reference's _explained: non-negative regression of column j on `others` in the n x n Gram m;
    // R squared and how many others carry 5 % or more of it
    void explain (const double* m, int n, int j, const std::vector<int>& others, double& r2, int& members);

    EstimatorSettings settings_;
    double fps_ = 0.0, lambda_ = 0.0, gainMax_ = 0.0;
    uint32_t binCount_ = 0;
    int solveEvery_ = 12, busFirst_ = 0, busEvery_ = 0;
    int bandLo_[2][kBands] {}, bandHi_[2][kBands] {}; // sent-bin ranges, per half

    std::vector<uint32_t> keys_;
    std::vector<char> userBus_, userPart_, found_, mono_, keep_;
    // dim x dim, row-major. The matrix is symmetric: only the 2 x 2 blocks of a part against
    // itself and the parts after it are kept up to date (half the arithmetic and memory per
    // frame), the others are not read; sym () reads any place.
    std::vector<double> gram_[kBands];
    std::vector<double> vec_[2 * kBands];       // per side and band, dim
    double mixPow_[2 * kBands] {};
    std::vector<double> g_[2 * kBands];         // effective gains, dim
    std::vector<double> gb_[2 * kBands];        // the band gains, one per part
    std::vector<double> gw_[2];                 // the pooled solve's gains, dim
    std::vector<double> al_[2], be_[2];         // each part's mix into each side: own channel, the other
    double fit_[2 * kBands] {};
    uint64_t frames_ = 0;
    int64_t nextBus_ = 0;
    int solves_ = 0;

    // the solve spread over calls, and the look for buses beside it
    int phase_ = 0, phaseItem_ = 0;
    bool looking_ = false, lookDone_ = false;
    int lookItem_ = 0;
    std::vector<int> busCandidates_;
    std::vector<double> busR2_;

    // per frame
    std::vector<float> rows_;                   // the band's rows, stride floats each
    std::vector<float> dots_;
    std::vector<int> rowOf_;                    // per column: its row this frame, -1 silent
    std::vector<int> active_;
    std::vector<std::pair<const float*, int>> rowSrc_; // each row's spectrum and channel
    // per solve
    std::vector<double> pooled_, pooledVec_[2];
    std::vector<double> work_, workVec_, workG0_, workGp_, workG_; // a solve's own problem
    std::vector<double> sub_, subVec_, d_, h_;  // scaled, inside regularised () and explain ()
    std::vector<int> cols_, idx_, okIdx_, others_;
    std::vector<double> blocks_[2 * kBands + 2]; // the look for buses: each side's block per band, then pooled
    Nnls::Workspace ws_;
    void (*kernel_) (const float*, int, int, float*) noexcept;
};

} // namespace MixDome
