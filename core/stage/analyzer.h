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

class SoundScene;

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
// A nonlinear chain on the master (a glue compressor, a maximizer, a tape) turns the mix's phase,
// which the reading took for lags of 1 to 5 samples and moved Nodes by. The estimate's complex
// filters take in a lag of a sample or two, so a lag under kLagSmall moves a Node's frames only on
// a firm peak while the part is Estimated with a high fit; a larger one is no chain's phase and
// more than the filters take in (a host that does not line the parts up), and moves as above.
// Such a chain delays every part alike (in REAPER, after a tape and a mastering suite, all parts
// read 1.1 to 3 samples, and the firmest moved alone): a small lag moves a Node only by what it
// reads beyond the parts' common lag (the median of the small lags read on a believed peak, 0 for
// a Node alone), and what all read alike is left to the filters and the mix's time shift.
inline constexpr double kLagSmall = 8.0;           // samples
inline constexpr double kLagPeakFirm = 40.0;       // twice the height a lag is believed at
inline constexpr double kLagFitToMove = 0.9;       // the part's fit, 0 to 1
// A part that repeats itself, a bass above all, reads a second peak a period away nearly as high
// as the first (in REAPER a bass read 278 samples one way and 42 the other in turn, its period of
// 320 between them, and three readings in a row moved it the wrong way; at its wrong place it
// was never read firmly enough to move back). A lag of kLagSmall or more moves a Node's frames
// only where the reading stands kLagOverPresent times as high as at the present alignment. And a
// move is checked once the estimate has had kLagCheckSeconds of the part's sound after it: where
// the part's fit, averaged over kLagFitSeconds, stands kLagFitFall under its average before the
// move, the move is undone and that offset is not taken again while the part lasts. A move
// before the part has been Estimated that long is not checked (there is no fit to hold it to).
inline constexpr double kLagOverPresent = 2.0;
inline constexpr double kLagCheckSeconds = 12.0;   // of the part's sound
inline constexpr double kLagFitSeconds = 4.0;
inline constexpr double kLagFitFall = 0.05;        // of the fit, 0 to 1

// The Estimated layer. A part is Estimated once the solve has had a second of its sound
// since it appeared or since it last went three seconds without a frame, when that second is
// counted again from nothing (a short rest keeps the layer: what is drawn then is still the
// mix's).
inline constexpr double kEstimatedAfterSeconds = 1.0;
// A part's split with another is in doubt, and that part named (ScenePart::sharesWith), when the
// pull decides a tenth of its answer or more for want of telling the two apart.
inline constexpr double kSharesNamedFrom = 0.1;
inline constexpr double kEstimateForgetsSeconds = 3.0;
// A frame of the mix waits for the Nodes' frames of its moment at most this many steps (a Node
// whose frame is not there and who has not gone past that moment yet); then it goes in without.
inline constexpr int kEstimateWaitSteps = 2;
// The estimate, after a step in which it could not be made (memory refused while parts came): let
// go whole, and tried again after this long; the Own layer and Hearing go on meanwhile.
inline constexpr double kEstimateRetrySeconds = 10.0;
// The whole solve's share of one step, in microseconds, spent a piece at a time: a piece is begun
// while the step's share is not spent, so a step's share passes it by at most the piece it ends
// with. A whole solve costs some 20 ms at 64 parts, 53 at 128 and 224 at 256 (the bench, every part
// stereo; about half that with a quarter of them stereo, as a multitrack's stems), its work growing
// with more than the square of the parts. 1 ms a step up to 64 parts: a solve every half second,
// as the reference has it; then 0.6 ms more for every 64 parts more (1.6 ms at 128, a solve about
// every second), up to 2 ms (about every 4 s at 256, where the fast gain's own solve, below,
// follows a ride).
inline constexpr double kSolveMicrosPerStep = 1000.0;
inline constexpr double kSolveMicrosMorePer64 = 600.0;
inline constexpr int kSolveShareParts = 64;
inline constexpr double kSolveMicrosMostPerStep = 2000.0;
double solveShareMicros (int parts) noexcept;
// The fast gain's solve has a share of its own, taken first, so that it ends within half a second
// whatever the whole solve's pace (a ride followed as soon at 256 parts as at 64). It costs about
// 1 ms at 64 parts, 4.5 ms at 128 and 27 ms at 256 (the bench, every part stereo; some 8 ms of it
// at 256 the frames waiting, put in at its start, which would be put in with the next batch
// anyway); its share grows with the square of the parts past 64, enough for it in ten steps.
inline constexpr double kFastMicrosPerStep = 200.0;
inline constexpr double kFastMicrosMostPerStep = 4000.0;
double fastShareMicros (int parts) noexcept;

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

// The master tap (core/stage/tap.h): the first Node whose role is "after the master's processing"
// (kRoleAfter) with frames of the Stage's shape. It is never a part of the estimate; its frames go in
// with the mix's, and each part's sound is carried through the processing's transfer, so that the
// Estimated layer, Hearing and the masking take the parts as heard after it. Its values are used
// once the frames that came with the tap's hold this share of the window's.
inline constexpr double kTapAfterShare = 0.5;
// The tap's frame of a moment comes after the mix's by the latency of the master's processing and,
// in a host that processes tracks ahead of the master, by that lead as well: 0.34 s in REAPER after
// a mastering chain of 7566 samples, with its 0.2 s render-ahead. With the tap in use, a frame of
// the mix waits for the tap's at most this long (the Nodes' frames for kEstimateWaitSteps), every
// part keeps its spectra that much longer, and the windows of the values after the processing end
// at the moment the tap has reached.
inline constexpr double kTapWaitSeconds = 1.0;
// A Node that holds nearly the whole mix (the share of the mix's power coherent with it, over the
// lag's memory, this much or more) while two other parts of at least a tenth of the mix's level each
// sound looks like a Node after the master's processing (or a bus of everything): it leaves the
// solve until the user says what it is.
inline constexpr double kLooksAfterCoherence = 0.9;
inline constexpr double kLooksAfterLetGo = 0.8;   // and is let go under this
inline constexpr double kLooksAfterOthersDb = -10.0;
inline constexpr int kLooksAfterOthers = 2;

// When a part's Estimated values are drawn as sure (the rest faded, with the reasons: SceneWhy, core/
// link/layout.h):
//   settled: the estimate has had the part for 4 s (and the tap's frames for 4 s), and its way into
//   the mix before the master's processing (as heard over its own power, the short window, read
//   every half second) moved by 0.5 dB at most over the last 2 s;
//   how far off its level can be (Estimator::Check): the error read over the last 2 s with twice
//   that reading's standard error, and three times the level's own by chance with every other part
//   free to move, and with a tap a fifth of how fast the processing moves its gain from frame to
//   frame (the gain moves within a frame, and a frame has one answer): 0.6 dB at most together;
//   the error's movement from frame to frame 1 dB at most;
//   the answer in use within 0.7 dB of the path's shape;
//   the Nodes explain 99.5 % or more of the mix where it sounds (its fit).
// A part becomes sure a little inside those limits (kSureBegins) and stays so up to them, so that one
// at a limit does not go and come. The detector (core/stage/detector.h) speaks of the mix as a whole,
// and has no say here.
// Measured on 223 made cases against their exact answers (four songs and a made band, 8 to 31 parts;
// EQ, compressors, limiters, saturation, side chains, parallel buses, sends and returns, on groups
// and on the master): 99.9 % of the readings drawn as sure within 1 dB, 98 % in the worst case, and
// 27 % of all readings sure. Judged by the mix as a whole before: 8 %, and 26 of the cases under 95 %.
// Per band, a part's level is drawn as sure where it is within 30 dB of the mix's there (20 dB where
// the master's processing moves its gain by 0.8 dB or more from frame to frame on average: a
// limiter, a multiband compressor).
struct SureLimits
{
    double offDb, moveDb, apartDb;
};
inline constexpr SureLimits kSureStays = {0.6, 1.0, 0.7};
inline constexpr SureLimits kSureBegins = {0.5, 0.9, 0.6};
inline constexpr double kSureSpreads = 2.0;
inline constexpr double kSureChances = 3.0;
inline constexpr double kSureTapMoves = 0.2;
inline constexpr double kSureFit = 0.995;
inline constexpr double kSureSettleSeconds = 4.0;
inline constexpr double kSureWayDb = 0.5;
inline constexpr int kSureWayReadings = 4;        // half a second apart: 2 s
inline constexpr double kSureWaySeconds = 0.5;
inline constexpr double kSureShareDb = -30.0;
inline constexpr double kTapFastMoveDb = 0.8;
inline constexpr double kSureShareFastDb = -20.0;

// What of those limits a part is past (SceneWhy; 0: none), by how far off its level can be, how fast the
// master's processing moves its gain (dB from frame to frame, 0 with no tap) and whether it was sure in the
// last scene. doubt: how far off it can be, dB (99: not known).
uint32_t reasonsOff (const Estimator::Check& check, double tapMoves, bool wasSure, float& doubt) noexcept;

// Tangent law on RMS amplitudes, speakers at +-30 degrees, + to the right; from the two powers.
double azimuthDegrees (double powerL, double powerR) noexcept;

class Analyzer
{
public:
    explicit Analyzer (Link& link);
    // What the work by the sound says goes into the scene as well (null: the estimate alone). Set
    // before the first step; it outlives this.
    void use (SoundScene* sound) noexcept { sound_ = sound; }
    ~Analyzer ();

    // One pass over the link. seconds: the time since the last call (for "not running"). It does
    // not throw: a pass that fails halfway (memory refused) lets go of what the analysis has
    // learnt, as a Stage just added, so that nothing half made is used again.
    // now: soundNanos (), or 0 to have it asked here.
    void step (double seconds, int64_t now = 0);

    // For tests: the records left out (core/link/record_check.h), the passes that failed halfway,
    // and whether the estimate is waiting to be tried again after one.
    uint64_t recordsLeftOut () const noexcept { return leftOut_; }
    int startedOver () const noexcept { return startedOver_; }
    bool estimateWaiting () const noexcept { return steps_ < estimateAfter_; }

private:
    struct Part;

    void stepOnce (double seconds, int64_t now);
    void startOver () noexcept;
    void dropEstimate () noexcept;

    void follow (uint32_t index, Part& part, double seconds);
    void pair (Part& node);
    void estimateLag (uint32_t index, Part& node);
    // a Node's fit averaged, and its last move checked against it (kLagCheckSeconds)
    void checkMove (uint32_t index, Part& node);
    double commonLag (uint32_t index) const;
    // mix: the mix's own entry of this step, for Z (none for the mix itself); the part's window
    // sums move on
    void fill (ScenePart& out, uint32_t index, Part& part, const ScenePart* mix);
    void estimate ();
    void fillEstimated (ScenePart& out, uint32_t index, Part& part, const ScenePart* mix);
    // the master tap: the user's roles read again (all slots), the tap chosen; a part's sound after
    // the processing kept from the frame of the moment at q; its sums over the frames of a window;
    // how much of the mix a Node holds (for the look after)
    void readRoles ();
    void chooseTap ();
    void keepAfter (Part& part, int e, int64_t q, int half);
    uint32_t afterSums (const Part& part, int64_t from, int64_t to, double (*sums)[10], uint32_t& frames, double* own) const;
    // where the values after the processing end (the part's running samples): at the moment the tap
    // has reached, or -1 when the part has no hop kept of that moment
    int64_t afterEnd (const Part& part) const;
    // where a part's windows end
    void setWindowsEnd (uint32_t index, Part& part) const;
    // how many spectra a part keeps (the Stage's at slot 0): as far as it runs ahead of the Stage, and
    // longer while a tap is in use
    int keptFor (uint32_t index, const Part& part) const;
    void lookAfter (uint32_t index, Part& part);
    // the sure state of an Estimated part: its reasons and sure bands from its band levels (both
    // sides summed) and the mix's; tapMoves: how fast the master's processing moves its gain where
    // the part sounds, dB from frame to frame (0 without a tap)
    void sureState (ScenePart& out, Part& part, int e, const double* bandPower, bool afterOk, double tapMoves, double wayDb, bool wasSure);
    // Hearing: the components of a sample rate's frames; a frame's bins into them; a part's
    // Hearing values worked out (on its turn) and written into its scene entry
    void hearingLayout (double sampleRate, uint32_t size, uint32_t first, uint32_t bins);
    void hearFrame (uint32_t index, Part& part, const FrameRecord& f, uint32_t first);
    void hear (uint32_t index, Part& part, const ScenePart& out);
    bool hearingPowers (const Part& part, int e, std::vector<double>& power);
    void putHearing (ScenePart& out, const Hearing::Heard& heard) const noexcept;
    // the powers of a sound worked out by the sound itself, in Hearing's components: the part's own
    // shape in each of its bands (null: none is known, evenly)
    bool soundPowers (int slot, const Part* part, std::vector<double>& power);
    Hearing::Heard heardOf (const std::vector<double>& power);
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
    SoundScene* sound_ = nullptr;
    std::vector<Hearing::Heard> wholeHeard_; // per slot: of a bus drawn as one part
    std::vector<int> soundBandOf_;           // per Hearing component: the band by the sound
    std::vector<double> soundOwn_, soundHz_;
    uint32_t soundSerial_ = 0;               // the layout they are of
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
    uint64_t leftOut_ = 0;
    int startedOver_ = 0;
    uint64_t estimateAfter_ = 0;      // the estimate waits until this step (after a failed one)
    uint32_t response_ = kResponseNormal; // read from the header at each step
    ResponseWindows windows_ = responseWindows (kResponseNormal);

    // the estimate
    Estimator est_;
    uint32_t estSize_ = 0, estFirst_ = 0, estBins_ = 0;
    double estRate_ = 0.0;
    uint64_t estStage_ = 0;            // the Stage's generation it was set up for
    std::vector<uint8_t> estHas_;      // per slot: the estimator has it
    uint64_t mixFed_ = 0;              // the Stage's frames up to here have gone into it
    bool solveWanted_ = false, fastWanted_ = false;
    uint64_t rolesSeen_ = ~uint64_t (0); // the header's labelsSeq when the roles were last read
    uint64_t rolesParts_ = 0;            // and the live parts then (their generations, mixed)
    std::vector<uint8_t> role_;          // per slot: the role the user set, plus one (0: none)
    std::vector<const float*> feed_;

    // the master tap
    uint32_t tap_ = kSceneNoSlot;        // the slot in use (kSceneNoSlot: none)
    uint64_t tapGeneration_ = 0;
    int64_t tapFrames_ = 0;              // the mix's frames fed with the tap's since it came
    int64_t lastFed_ = INT64_MIN;        // the newest moment fed
    const ScenePart* tapOwn_ = nullptr;  // the tap's own entry of this step (Z after the processing)
    std::vector<float> binLog2_[2], binK_[2]; // per half and sent bin of the estimate: log2 f, and K (f)
    std::vector<int> binBand_8_[2];      // and its band (records.h), or -1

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
    double shiftSquare_ = 0.0;         // the mix's time shift squared, over about a second of the frames fed
    // per slot of a part that may cover the focus: per bin, its cross with the focus, its power
    // (both mono) and its power in the mix, with the same forgetting; its way into the mix as of
    // this step: per band, the powers from its left, from its right and their cross, the mix's two
    // sides summed (Estimator::power), and a zero
    std::vector<std::vector<float>> coverSums_;
    std::vector<std::array<float, kBands * 4>> coverPowers_;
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
