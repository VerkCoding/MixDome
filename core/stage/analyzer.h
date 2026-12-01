// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The Stage's analysis (DESIGN.md sections 2, 3 and 5 to 7): it follows every slot of the
// link, keeps each part's last second or so of hops and two seconds or so of frames, works out
// the Own layer (X, Y, Z, width) over the windows of the user's response setting, finds each Node's lag against the mix from the spectra both
// sent, sets a Node's frame offset through the config channel when the lag is a whole sample
// or more, feeds every frame of the mix with the Nodes' frames of the same moment into the
// estimate (core/stage/estimator) and spreads its solves over the steps, works out the
// Estimated layer from the gains found, and writes the scene into the link.
//
// step() is for an ordinary thread, never an audio thread: it allocates when a part appears.

#pragma once

#include "core/link/link.h"
#include "core/measure/fft.h"
#include "core/stage/estimator.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace MixDome {

// The Own windows, per Response (core/link/layout.h): X and width over the
// short one, Y and Z over the long one. The Estimated layer takes the same; the solve's memory
// (1 s, core/stage/estimator) does not change with them.
struct ResponseWindows
{
    double shortSeconds; // X and width
    double longSeconds;  // Y and Z
};
ResponseWindows responseWindows (uint32_t response) noexcept; // a value it does not know: normal's
// When a lag reading is believed, and when it moves a Node's frames (measured on
// several test sessions in REAPER and on 16 tracks in Cubase, where every
// true lag is 0): believed readings (a peak of 20 or more, three alike) lay within 0.56
// sample, the largest on a guitar behind a bus EQ (the EQ's phase, not a delay); single
// readings at such peaks reached 0.82 (a piano among parts playing the same chords); between
// 8 and 20, readings went up to 3 samples astray. A Node's frames move only by whole samples
// and only when the lag is about a whole sample or more: moving on a reading of
// 0.5 made the guitar hunt.
inline constexpr double kLagPeakNeeded = 20.0;     // a lag is believed above this peak height
inline constexpr int kLagStableNeeded = 3;         // after that many like readings in a row (one a second)
inline constexpr double kLagToMove = 0.9;          // and moves a Node's frames from this size on (a whole sample, less a clean reading's noise)

// The Estimated layer. A part is Estimated once the solve has had a second of its sound
// since it appeared or since the solve last forgot it: with no frame from it for
// three seconds, three times the solve's memory, its own data in the solve is under 5 % and its
// gains drift toward 1 (a short rest keeps the layer: what is drawn then is still the mix's).
inline constexpr double kEstimatedAfterSeconds = 1.0;
inline constexpr double kEstimateForgetsSeconds = 3.0;
// A frame of the mix waits for the Nodes' frames of its moment at most this many steps (a Node
// whose frame is not there and who has not gone past that moment yet); then it goes in without.
inline constexpr int kEstimateWaitSteps = 2;
// The solves' share of one step, in microseconds: a whole solve with 64 stereo parts takes
// about 2 ms, with a look for buses about 5, so they spread over a few steps. A piece of
// the solve is begun while the step's share is not spent, so a step's share passes it by at most
// the piece it ends with.
inline constexpr double kSolveMicrosPerStep = 400.0;
// Past 64 parts a solve's work grows with about the square of the parts (a solve every
// 0.5 s cost 0.6 % of a core at 64 parts, 1.9 % at 128, 20 % at 256, in the bench, every part
// sounding), and so does the share, up to 2 ms a step: a solve every half second
// up to about 128 parts, about every second at 256.
inline constexpr int kSolveShareParts = 64;
inline constexpr double kSolveMicrosMostPerStep = 2000.0;
double solveShareMicros (int parts) noexcept;

// Tangent law on RMS amplitudes, speakers at +-30 degrees, + to the right; from the two powers.
double azimuthDegrees (double powerL, double powerR) noexcept;

class Analyzer
{
public:
    explicit Analyzer (Link& link);
    ~Analyzer ();

    // One pass over the link. seconds: the time since the last call (for "not running").
    void step (double seconds);

private:
    struct Part;

    void follow (uint32_t index, Part& part, double seconds);
    void pair (Part& node);
    void estimateLag (uint32_t index, Part& node);
    // mix: the mix's own entry of this step, for Z (none for the mix itself); the part's window
    // sums move on
    void fill (ScenePart& out, uint32_t index, Part& part, const ScenePart* mix);
    void estimate ();
    void fillEstimated (ScenePart& out, uint32_t index, Part& part, const ScenePart* mix);

    Link& link_;
    std::vector<std::unique_ptr<Part>> parts_;
    // per slot: the generation whose owner's process was found gone (a helper process that died,
    // DESIGN 5.1), or 0. Such a slot is as good as given back: out of the scene until it is
    // claimed again (its generation moves on)
    std::vector<uint64_t> gone_;
    Fft fft_;
    std::vector<double> workRe_, workIm_;
    std::unique_ptr<FrameRecord> frame_;
    std::unique_ptr<Scene> scene_;
    uint64_t scenes_ = 0;
    double microsSum_ = 0.0;
    uint64_t steps_ = 0;
    uint32_t response_ = kResponseNormal; // read from the header at each step
    ResponseWindows windows_ = responseWindows (kResponseNormal);

    // the estimate
    Estimator est_;
    uint32_t estSize_ = 0, estFirst_ = 0, estBins_ = 0;
    double estRate_ = 0.0;
    uint64_t estStage_ = 0;            // the Stage's generation it was set up for
    std::vector<uint8_t> estHas_;      // per slot: the estimator has it
    uint64_t mixFed_ = 0;              // the Stage's frames up to here have gone into it
    bool solveWanted_ = false;
    uint64_t rolesSeen_ = ~uint64_t (0); // the header's labelsSeq when the roles were last read
    std::vector<const float*> feed_;
};

} // namespace MixDome
