// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The Stage's analysis (DESIGN.md sections 2, 3 and 5 to 7): it follows every slot of the
// link, keeps each part's last second or so of hops and two seconds or so of frames, works out
// the Own layer (X, Y, Z, width) over the windows of the user's response setting, finds each Node's lag against the mix from the spectra both
// sent, sets a Node's frame offset through the config channel when the lag is a whole sample
// or more, feeds every frame of the mix with the Nodes' frames of the same moment into the
// estimate (core/stage/estimator) and spreads its solves over the steps, works out the
// Estimated layer from the gains found, works out how loud each part is to the ear and where
// (Hearing, core/hearing) four times a second, and how the rest of the mix covers the part the
// Stage's window points at (masking), and writes the scene into the link.
//
// step() is for an ordinary thread, never an audio thread: it allocates when a part appears.

#pragma once

#include "core/hearing/hearing.h"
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

// Hearing: each part's spectrum over the long window as components, single bins below 500 Hz and
// bins grouped by half a Cam above (against every bin a component: loudness within 0.4 %, the
// centre within 0.02 Cam on the test project's stems), worked out for a fifth of the parts at each
// step, so each four times a second; past 64 parts for 13 of them a step (the share of 64), so
// each twice a second at 128 parts and once at 256, as the solves spread (above).
inline constexpr double kHearingSingleBelowHz = 500.0;
inline constexpr double kHearingGroupCams = 0.5;
inline constexpr int kHearingTurns = 5;
inline constexpr int kHearingPerStep = 13;
int hearingTurns (int parts) noexcept;

// Masking, for the part the Stage's window points at (the header's focus), four times a second.
// The mix is split, per bin over the part's frames, into what is coherent with the part (each side's
// least-squares fit on the part's two channels: the part as the mix has it, with its own other
// microphones, its doubles and the buses it goes through) and the rest, which covers it (forgotten
// over the long window, and set right for the fit's degrees of freedom). Each frame weighs as much
// as the part's own power in it, the part and the rest alike: it is masked at the moments it sounds.
// Heard out: the level at which the part's partial loudness within that rest reaches the
// threshold of Moore, Glasberg and Baer (1997), 0.003 sone, and the margin the average listener of
// the musical scene analysis test (Hake and others 2023, 656 listeners) needed beyond it to pick an
// instrument out of a mixture: on that test's excerpts, weighed the same way, the model reaches its
// threshold a median 9.7 dB under the level where its listeners do (interquartile 5.9 to 12.5,
// over the 35 series of excerpts whose listeners cross it; the excerpts' order by it against
// theirs: rank correlation 0.51, against 0.48 for plain means).
inline constexpr double kHeardOutCriterionSone = 0.003;
inline constexpr double kHeardOutListenerDb = 9.7;
inline constexpr double kHeardOutRangeDb = 60.0;   // looked for within this of the part's level
inline constexpr int kHeardOutSteps = 16;          // false-position steps at most
inline constexpr int kMaskingReadyFrames = 8;      // each half's frames of the part before its values are given
inline constexpr double kMaskingCoverShown = 0.02; // a part covering less than this share is not named
inline constexpr double kMaskingGoesWith = 0.3;    // one with this share of its sound or more coherent with the part is said to go with it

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
    // Hearing: the components of a sample rate's frames; a frame's bins into them; a part's
    // Hearing values worked out (on its turn) and written into its scene entry
    void hearingLayout (double sampleRate, uint32_t size, uint32_t first, uint32_t bins);
    void hearFrame (uint32_t index, Part& part, const FrameRecord& f, uint32_t first);
    void hear (uint32_t index, Part& part, const ScenePart& out);
    bool hearingPowers (const Part& part, int e, std::vector<double>& power);
    void putHearing (ScenePart& out, const Part& part) const noexcept;
    // Masking: the focus from the header (a new one starts afresh); a frame of the mix with the
    // Nodes' frames into the focus's sums (estimate e of each, feed as the estimate had it); its
    // values worked out
    void maskingFocus ();
    void maskingStart ();
    void maskFrame (const float* const* feed, const float* mix, int half);
    void coverRunsMake ();
    void maskingWork ();
    double heardAt (double db);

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

    // Hearing
    struct HearingLayout
    {
        double sampleRate = 0.0;
        uint32_t size = 0, first = 0, bins = 0; // the frames' size, the first bin of the even half, bins per half
        uint32_t serial = 0;                    // goes up with every new layout
        std::vector<int> compOf;                // per bin from `first` (both halves): its component
        std::vector<int> sentFrom[2];           // per half and component: its first sent bin
        std::vector<int> sentTo[2];             // and one past its last
        std::vector<double> hz;                 // per component: its frequency
        std::vector<int> band;                  // and its band (records.h), for the Estimated layer's gains
        Hearing::Ear ear;
    } hearing_;
    double listeningDb_ = 83.0;
    std::vector<float> hearSums_;
    std::vector<double> hearPower_;
    std::vector<float> hearScratch_;
    std::array<double, Hearing::kGrid> hearE_ {}, hearN_ {};

    // Masking
    uint32_t focus_ = kSceneNoSlot;    // the slot
    uint64_t focusGeneration_ = 0;     // its instance
    uint32_t maskSerial_ = 0;          // the Hearing layout its sums are in (0: none)
    int focusE_ = -1;                  // its estimate index, this step
    // per bin, the even half's then the other's (bins each): kMaskValues sums with forgetting
    // (core/stage/analyzer.cpp); and per half the weights' sum, of their squares, and frames
    std::vector<double> maskSums_;
    double maskW_[2] = {0.0, 0.0}, maskW2_[2] = {0.0, 0.0};
    uint32_t maskFrames_[2] = {0, 0};
    double maskForget_ = 0.0;          // per frame of a half
    // per slot of a part that may cover the focus: per bin, its cross with the focus, its power
    // (both mono) and its power in the mix, with the same forgetting; its gains as of this step
    std::vector<std::vector<float>> coverSums_;
    std::vector<std::array<float, kBands * 4>> coverGains_;
    std::vector<uint64_t> coverGeneration_; // per slot: the instance its sums are of
    std::vector<int> coverE_;          // per slot: its estimate index this step, or -1
    std::vector<int> binBand_;         // per bin as maskSums_: its band, or -1 for none heard
    std::vector<uint8_t> estimatedNow_; // per slot: Estimated in this step's scene
    std::vector<int> compOctave_;      // per Hearing component: its octave band
    // the octave bands where the focus has something to hear (all until its first values), and per
    // half the bins in them that the covers' sums are kept for, as runs in one band each; the
    // covers' arrays are coverStride_ long (the bins rounded up to four)
    struct CoverRun
    {
        uint32_t from, to;
        int band;
    };
    std::array<uint8_t, kSceneOctaves> coverOn_ {};
    std::vector<CoverRun> coverRuns_[2];
    uint32_t coverStride_ = 0;
    std::vector<float> maskMono_;      // the focus's mono spectrum of the frame in hand: re, then im, per bin of its half
    std::vector<double> maskT_, maskR_, maskSig_, maskTot_;
    std::array<double, Hearing::kGrid> maskES_ {}, maskETot_ {}, maskN_ {};
    SceneMasking masking_ {};
};

} // namespace MixDome
