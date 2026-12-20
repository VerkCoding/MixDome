// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "analyzer.h"

#include "core/link/labels.h"
#include "core/link/os.h"
#include "core/link/record_check.h"
#include "core/link/scene_time.h"
#include "core/link/slot_io.h"
#include "core/measure/measurer.h"
#include "core/stage/sound_scene.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>

#if defined(_M_X64) || defined(__x86_64__)
#include <emmintrin.h>
#define MIXDOME_PAIR_SSE2 1
#endif

namespace MixDome {

namespace {

// How far back each part is kept: the windows end at the moment the Stage has reached, and a Node may
// be that far ahead of it (Part::ahead). A part's own spectra, the most of it, are kept for as
// far as it has been found to run ahead (keptFor).
constexpr int kHopsKept = 256;     // 5 s of 20 ms hops
constexpr int kFramesKept = 128;   // 3.6 s at the most frames a second (35, core/measure): 1.6 s ahead of the slow response's 2 s
constexpr int kSpectraKept = 16;   // 0.7 s: a Node less than 0.3 s ahead, with what the mix's frame waits
constexpr int kSpectraMore = 8;    // and kept so many at a time more
constexpr int kStageSpectraKept = 24;
constexpr double kHardlyBehindSeconds = 0.25;
constexpr double kLagForget = 0.99; // per pair of frames: about 4 s
// a bin is in every second pair (the halves in turn, records.h): forgotten twice as much each time
constexpr double kLagForgetBin = kLagForget * kLagForget;
constexpr int kLagUpsample = 2;
constexpr int kPairsPerReading = 24;       // about a second of frames
constexpr int kPairsPerReadingKnown = 96;  // once the lag is known: every four seconds
constexpr double kQuietSeconds = 5.0;
// how often, at most, the process of a Node not running is looked at
constexpr double kGoneLookSeconds = 2.0;
// A frame of the mix does not wait for a Node whose heartbeat has stood this long (the estimate's
// side: not the response setting's)
constexpr double kFeedQuietSeconds = 0.5;
// the analysis thread's clock (adapters/vst3/processor.cpp): a step every 50 ms
constexpr double kStepSeconds = 0.05;
// the steps a frame of the mix waits for the tap's (kTapWaitSeconds)
constexpr uint64_t kTapWaitSteps = static_cast<uint64_t> (kTapWaitSeconds / kStepSeconds + 0.5);

static_assert (Hearing::kOctaves == kSceneOctaves, "the scene carries Hearing's octave bands");
static_assert (Hearing::kNoMargin == kSceneNoMargin, "the scene carries Hearing's margins");

// The masking's sums per bin (maskSums_): the focus's |L|^2, |R|^2, conj(L) R (re, im); per side of
// the mix, conj(L) m and conj(R) m (re, im each); |m|^2 per side; the focus's mono power |L + R|^2
constexpr int kMaskValues = 15;
// and of each part that may cover it (coverSums_), per half an array of each over the bins:
// conj(focus mono) times its mono (re, im), its mono power, its power in the mix
constexpr int kCoverValues = 4;
// how far the heard-out search first looks on each side of the level its largest margin points to
constexpr double kHeardOutFirstDb = 12.0;
constexpr double kHeardOutCloseDb = 0.05; // and how close it ends
// the hold on the focus's fit, against its mean power over the bins (-20 dB): its fit in a bin where
// it is that far under its mean is halved
constexpr double kMaskHold = 1e-2;
// a part's sound after the master's processing per band and frame: pL to kC as BandStats, then its
// own power on the frame's sent bins (to set the sent bins' sums to the whole band)
constexpr int kAfterValues = 10;

SceneMasking emptyMasking (uint32_t slot) noexcept
{
    SceneMasking m {};
    m.slot = slot;
    for (float& d : m.marginDb)
        d = kSceneNoMargin;
    m.heardOutDb = kSceneNoMargin;
    for (int i = 0; i < kSceneCovers; ++i)
        m.coverSlot[i] = kSceneNoSlot;
    return m;
}

// the octave band (core/hearing) whose half-octave edges hold a frequency
int octaveOf (double hz) noexcept
{
    return std::clamp (static_cast<int> (std::floor (std::log2 (hz / Hearing::kOctaveHz[0]) + 0.5)), 0, Hearing::kOctaves - 1);
}

struct HopLite
{
    int64_t position, running;
    uint32_t frames, flags;
    double sumLL, sumRR, sumLR;
};

struct FrameLite
{
    int64_t position, running;
    uint32_t size, flags;
    BandStats bands[kBands]; // per band: the Estimated layer's gains act per band; the Own layer takes their sum
};

using BandSums = std::array<BandStats, kBands>;

inline void addInto (BandStats& a, const BandStats& x) noexcept
{
    a.pL += x.pL;
    a.pR += x.pR;
    a.c += x.c;
    a.mL += x.mL;
    a.mR += x.mR;
    a.mC += x.mC;
    a.kL += x.kL;
    a.kR += x.kR;
    a.kC += x.kC;
}

inline void addInto (BandSums& a, const BandStats* x) noexcept
{
    for (int b = 0; b < kBands; ++b)
        addInto (a[static_cast<size_t> (b)], x[b]);
}

// A part's sums over a window of its newest frames, kept as the window slides, with nothing ever
// taken away (a loud passage taken away from a sum leaves a remainder that a quiet one after it
// cannot be told from): the older frames' sums as suffix sums, made all at once when the window's
// oldest frame has passed the last of them, the newer frames' as a running sum. Each frame is
// added about twice in all, whatever the window's length: summing the whole window again at every
// step made the slow response (2 s) cost a quarter to half a per cent of a core more in REAPER.
struct WindowSums
{
    uint64_t lo = 0;                 // the window's oldest frame
    uint64_t start = 0, mid = 0;     // suffix[i - start] is the sum of frames [i, mid), for i in [start, mid)
    uint64_t end = 0;                // back is the sum of frames [mid, end)
    std::vector<BandSums> suffix;
    BandSums back {};
};

} // namespace

ResponseWindows responseWindows (uint32_t response) noexcept
{
    switch (response)
    {
        case kResponseFast: return {0.25, 0.5};
        case kResponseSlow: return {1.0, 2.0};
        default: return {0.5, 1.0};
    }
}

double solveShareMicros (int parts) noexcept
{
    const double r = static_cast<double> (parts) / kSolveShareParts;
    return std::min (kSolveMicrosMostPerStep, kSolveMicrosPerStep + kSolveMicrosMorePer64 * std::max (0.0, r - 1.0));
}

double fastShareMicros (int parts) noexcept
{
    const double r = static_cast<double> (parts) / kSolveShareParts;
    return std::min (kFastMicrosMostPerStep, kFastMicrosPerStep * std::max (1.0, r * r));
}

int hearingTurns (int parts) noexcept
{
    return std::max (kHearingTurns, (parts + kHearingPerStep - 1) / kHearingPerStep);
}

double azimuthDegrees (double powerL, double powerR) noexcept
{
    const double l = std::sqrt (std::max (powerL, 0.0)), r = std::sqrt (std::max (powerR, 0.0));
    if (l + r <= 0.0)
        return 0.0;
    return std::atan ((r - l) / (l + r) * 0.57735026918962576451) * 57.295779513082320877;
}

struct Analyzer::Part
{
    bool known = false;
    uint64_t generation = 0;
    uint64_t nextHop = 0, nextFrame = 0;
    uint64_t beat = 0;
    double quiet = 0.0;
    double sinceLook = 0.0; // seconds since its owner's process was last looked at
    double sampleRate = 0.0;

    std::array<HopLite, kHopsKept> hops {};
    uint64_t hopCount = 0;
    // its newest record was made offline (the host rendering): such records are passed over
    // (DESIGN.md section 6), and the part is silent until it plays again
    bool offline = false;
    std::vector<FrameLite> frames = std::vector<FrameLite> (kFramesKept);
    uint64_t frameCount = 0;
    // the first frame since the Node's measurer last started again (prepare or reset: its running
    // count went back), or since the host started playing after frames made while it did not:
    // the windows begin there at the earliest
    uint64_t framesFrom = 0;
    // the sums over the long window (the Own layer's and the Estimated layer's) and the short one
    // (the Estimated layer's X and width), and those of this step's long window
    WindowSums longSums, shortSums;
    BandSums longNow {};
    uint32_t longCount = 0;
    // where this step's windows end (running samples), the frames that end by then (counted as
    // frameCount), how far behind its newest record that is, and the furthest it has been
    int64_t windowsEnd = 0;
    uint64_t framesTo = 0;
    int64_t ahead = 0, aheadMost = 0;

    // the newest frames' sent bins, for the lag
    uint32_t bins = 0, firstBin = 0, size = 0; // firstBin: the even half's, the first at or above 20 Hz
    int kept = 0;
    std::vector<float> spectra;        // kept x bins x 4
    std::vector<int64_t> spectraAt;    // position of each, or INT64_MIN
    std::vector<uint8_t> spectraHalf;  // which half of the bins each holds (records.h)
    std::vector<uint8_t> spectraPlaying; // made while the host played (records.h, kFlagPlaying)
    std::vector<uint8_t> paired;
    std::vector<uint64_t> spectraStep; // the analysis step it was read in
    uint64_t spectraCount = 0;

    // Node only: the cross-spectrum with the mix over both halves (2 x bins: the first half's
    // bins, then the other's, so that a pair touches only its own half's memory), and what was
    // read from it
    std::vector<double> crossRe, crossIm, powerNode, powerMix;
    int pairsSince = 0;
    double lag = 0.0, lagPeak = 0.0, lastLag = 0.0;
    int stable = 0;
    bool lagKnown = false;
    int64_t offset = 0;

    // Node only: in the estimate
    bool inEstimate = false;
    double fit = -1.0;                 // its fit in the last scene where it was Estimated (-1: it was not)
    int64_t soundFrames = 0;           // its frames the estimate has had since it appeared or last forgot it
    int64_t lastSound = INT64_MIN;     // the mix's position at the last of them
    // the moves' check (kLagCheckSeconds): its fit averaged while Estimated and sounding, and from
    // which of its sound frames (-1: not averaging); the moves not yet checked, in all, the average
    // before the first of them (-1: none to hold them to) and the sound frame of the last; an
    // offset a move was undone from
    double fitSlow = 0.0;
    int64_t fitFrom = -1;
    int64_t movedBy = 0;
    double fitBeforeMove = -1.0;
    int64_t movedAt = 0;
    int64_t refusedOffset = INT64_MIN;

    // Hearing: per frame kept, its sent bins summed per component (left power, right power, the
    // cross), in the layout numbered hearSerial, from frame hearFrom on; and what its last turn found
    std::vector<float> hear;
    uint32_t hearSerial = 0;
    uint64_t hearFrom = 0;
    Hearing::Heard heard {};

    // the master tap: per frame kept, its sound after the processing per band (kAfterValues) and per
    // Hearing component (as hear, in the layout numbered afterSerial), and whether the frame has them
    std::vector<float> afterBand, hearAfter;
    std::vector<uint8_t> afterHas;
    uint32_t afterSerial = 0;
    // the sure state: its way into the mix (dB), read every half second, the newest last; and whether
    // it was sure in the last scene
    std::array<double, kSureWayReadings> way {};
    int wayCount = 0;
    bool sure = false;
    // the look after: the share of the mix coherent with it, whether it holds the whole mix; and
    // its own level against the mix and whether it was silent, in the last scene
    double coherent = 1.0; // (as the whole mix, until it is read)
    bool looksAfter = false;
    float ownZ = -200.0f;
    bool silentNow = true;

    void forget ()
    {
        *this = Part {};
    }

    // Keep n spectra from now on, the newest carried over. A spectrum's place is its count modulo
    // the number kept, so each stays at its count's place and the Stage's count of the mix's
    // frames fed still finds them.
    void keepSpectra (int n)
    {
        if (n == kept || kept == 0 || n <= 0)
            return;
        const size_t one = static_cast<size_t> (bins) * 4, count = static_cast<size_t> (n);
        std::vector<float> sp (count * one, 0.0f);
        std::vector<int64_t> at (count, INT64_MIN);
        std::vector<uint8_t> hf (count, 0), pl (count, 0), pr (count, 0);
        std::vector<uint64_t> st (count, 0);
        const uint64_t carry = std::min<uint64_t> (spectraCount, static_cast<uint64_t> (std::min (n, kept)));
        for (uint64_t c = spectraCount - carry; c < spectraCount; ++c)
        {
            const size_t from = static_cast<size_t> (c % static_cast<uint64_t> (kept)), to = static_cast<size_t> (c % count);
            std::copy_n (spectra.data () + from * one, one, sp.data () + to * one);
            at[to] = spectraAt[from];
            hf[to] = spectraHalf[from];
            pl[to] = spectraPlaying[from];
            pr[to] = paired[from];
            st[to] = spectraStep[from];
        }
        kept = n;
        spectra.swap (sp);
        spectraAt.swap (at);
        spectraHalf.swap (hf);
        spectraPlaying.swap (pl);
        paired.swap (pr);
        spectraStep.swap (st);
    }

    // The sums of the frames kept that began at `from` or later (in running samples) up to frame
    // framesTo, into out, and how many they are.
    uint32_t window (WindowSums& w, int64_t from, BandSums& out) const
    {
        const uint64_t hi = framesTo, oldest = std::max (frameCount - std::min<uint64_t> (frameCount, kFramesKept), framesFrom);
        uint64_t lo = std::clamp (w.lo, oldest, hi);
        while (lo > oldest && frames[(lo - 1) % kFramesKept].running >= from)
            --lo; // the window grew (another response)
        while (lo < hi && frames[lo % kFramesKept].running < from)
            ++lo; // its oldest frames left it
        w.lo = lo;
        if (lo < w.start || lo >= w.mid || w.end > hi)
        {
            // the suffix sums made again, from the newest frame back to the oldest in the window
            w.suffix.resize (static_cast<size_t> (hi - lo));
            BandSums sum {};
            for (uint64_t i = hi; i > lo; --i)
            {
                addInto (sum, frames[(i - 1) % kFramesKept].bands);
                w.suffix[static_cast<size_t> (i - 1 - lo)] = sum;
            }
            w.start = lo;
            w.mid = w.end = hi;
            w.back = BandSums {};
            out = sum;
            return static_cast<uint32_t> (hi - lo);
        }
        for (; w.end < hi; ++w.end)
            addInto (w.back, frames[w.end % kFramesKept].bands);
        out = w.suffix[static_cast<size_t> (lo - w.start)];
        for (int b = 0; b < kBands; ++b)
            addInto (out[static_cast<size_t> (b)], w.back[static_cast<size_t> (b)]);
        return static_cast<uint32_t> (hi - lo);
    }

    // The measurer started again (prepare or reset: its running count went back; a host starts its
    // plug-ins again when it reopens its audio device): the frames before are out of the windows.
    void restarted () noexcept { framesFrom = frameCount; }

    // The moment, in running samples, that the windows reach back from: the newest hop's end, or
    // the newest frame's end when that frame began after it (written after the newest hop read),
    // of the frames since the measurer last started again. Needs a hop.
    int64_t windowsNow () const noexcept
    {
        const HopLite& h = hops[(hopCount - 1) % kHopsKept];
        int64_t now = h.running + h.frames;
        if (frameCount > framesFrom)
        {
            const FrameLite& f = frames[(frameCount - 1) % kFramesKept];
            if (f.running >= now)
                now = f.running + f.size;
        }
        return now;
    }

    // The running sample at timeline position `at` in its newest hop that holds it, or -1 where none kept
    // does (a seek, a loop further back than is kept, a free timeline). A moment it is just about
    // to reach (kHardlyBehindSeconds: what the host hands out in one block) is its newest.
    int64_t runningAt (int64_t at) const noexcept
    {
        int64_t newest = 0;
        if (!positionNow (newest))
            return -1;
        if (at >= newest && static_cast<double> (at - newest) <= kHardlyBehindSeconds * sampleRate)
            return windowsNow ();
        const uint64_t held = std::min<uint64_t> (hopCount, kHopsKept);
        int64_t newer = INT64_MAX;
        for (uint64_t back = 0; back < held; ++back)
        {
            const HopLite& h = hops[(hopCount - 1 - back) % kHopsKept];
            if ((h.flags & kFlagFreeTimeline) || h.running >= newer)
                return -1; // or made before the measurer started again
            newer = h.running;
            const int64_t in = at - h.position;
            if (in > 0 && in <= static_cast<int64_t> (h.frames))
                return h.running + in;
        }
        return -1;
    }

    // Its newest moment on the timeline; false: a free one.
    bool positionNow (int64_t& at) const noexcept
    {
        if (hopCount == 0 || (hops[(hopCount - 1) % kHopsKept].flags & kFlagFreeTimeline))
            return false;
        const HopLite& h = hops[(hopCount - 1) % kHopsKept];
        at = h.position + (windowsNow () - h.running);
        return true;
    }

    // a frame at timeline position q was measured, whether its spectrum is still kept or not
    bool hadFrame (int64_t q) const noexcept
    {
        const uint64_t oldest = std::max (frameCount - std::min<uint64_t> (frameCount, kFramesKept), framesFrom);
        for (uint64_t i = frameCount; i > oldest; --i)
            if (frames[(i - 1) % kFramesKept].position == q && !(frames[(i - 1) % kFramesKept].flags & kFlagFreeTimeline))
                return true;
        return false;
    }

    // its spectrum of the frame at timeline position q, if it is still kept, its half, and whether
    // it was made while the host played
    const float* spectrumAt (int64_t q, int& half, bool& playing) const noexcept
    {
        for (int i = 0; i < kept; ++i)
            if (spectraAt[static_cast<size_t> (i)] == q)
            {
                half = spectraHalf[static_cast<size_t> (i)];
                playing = spectraPlaying[static_cast<size_t> (i)] != 0;
                return spectra.data () + static_cast<size_t> (i) * bins * 4;
            }
        return nullptr;
    }

    // it has measured past the end of the frame at q (by a sample at least, so that a frame
    // closed in the same block as the hop has been written): no frame there means silence
    bool pastFrame (int64_t q) const noexcept
    {
        if (hopCount == 0)
            return false;
        const HopLite& h = hops[(hopCount - 1) % kHopsKept];
        return h.position + static_cast<int64_t> (h.frames) > q + static_cast<int64_t> (size);
    }
};

Analyzer::Analyzer (Link& link)
    : link_ (link), wholeHeard_ (kSlotCount), parts_ (kSlotCount), gone_ (kSlotCount, 0), frame_ (std::make_unique<FrameRecord> ()), scene_ (std::make_unique<Scene> ()),
      estHas_ (kSlotCount, 0), role_ (kSlotCount, 0), coverSums_ (kSlotCount), coverPowers_ (kSlotCount), coverGeneration_ (kSlotCount, 0), coverE_ (kSlotCount, -1),
      estimatedNow_ (kSlotCount, 0), masking_ (emptyMasking (kSceneNoSlot))
{
}

Analyzer::~Analyzer () = default;

void Analyzer::follow (uint32_t index, Part& part, double seconds)
{
    const Slot& s = link_.slot (index);
    const uint64_t generation = s.generation.load (std::memory_order_acquire);
    if (!part.known || part.generation != generation)
    {
        part.forget ();
        part.known = true;
        part.generation = generation;
        const uint64_t hc = s.hopCount.load (std::memory_order_acquire), fc = s.frameCount.load (std::memory_order_acquire);
        part.nextHop = hc > kHopCells ? hc - kHopCells + 1 : 0;
        part.nextFrame = fc > kFrameCells ? fc - kFrameCells + 1 : 0;
    }
    const uint64_t beat = s.heartbeat.load (std::memory_order_acquire);
    part.quiet = beat != part.beat ? 0.0 : part.quiet + seconds;
    part.beat = beat;

    HopRecord hop;
    for (;;)
    {
        const ReadResult r = readHop (s, part.nextHop, hop);
        if (r == ReadResult::lapped)
        {
            ++part.nextHop;
            continue;
        }
        if (r != ReadResult::ok)
            break;
        ++part.nextHop;
        if (!usable (hop))
        {
            ++leftOut_; // as one never sent (core/link/record_check.h)
            continue;
        }
        // a host rendering: its records say nothing of what plays, and come faster than the Stage
        // reads them; the part is silent until a record of playing comes
        part.offline = (hop.flags & kFlagOffline) != 0;
        if (part.offline)
            continue;
        if (part.hopCount > 0 && hop.running < part.hops[(part.hopCount - 1) % kHopsKept].running)
            part.restarted (); // a part that is silent makes hops only: its frames would not show it
        part.hops[part.hopCount++ % kHopsKept] = HopLite {hop.position, hop.running, hop.frames, hop.flags, hop.sumLL, hop.sumRR, hop.sumLR};
        part.sampleRate = hop.sampleRate;
    }
    for (;;)
    {
        const ReadResult r = readFrame (s, part.nextFrame, *frame_);
        if (r == ReadResult::lapped)
        {
            ++part.nextFrame;
            continue;
        }
        if (r != ReadResult::ok)
            break;
        ++part.nextFrame;
        const FrameRecord& f = *frame_;
        if (!usable (f))
        {
            ++leftOut_;
            continue;
        }
        if (f.flags & kFlagOffline)
            continue; // a host rendering (above)
        if (part.frameCount > 0)
        {
            const FrameLite& last = part.frames[(part.frameCount - 1) % kFramesKept];
            if (f.running < last.running)
                part.restarted ();
            else if ((f.flags & kFlagPlaying) && !(last.flags & kFlagPlaying))
                part.framesFrom = part.frameCount; // the host plays again: what the plug-in made while it did not (the
                                                   // master's own hiss or tail, with the tracks stopped) is not the song
        }
        FrameLite& lite = part.frames[part.frameCount++ % kFramesKept];
        if (!part.afterHas.empty ())
            part.afterHas[static_cast<size_t> ((part.frameCount - 1) % kFramesKept)] = 0; // a frame of its own now
        lite.position = f.position;
        lite.running = f.running;
        lite.size = f.size;
        lite.flags = f.flags;
        std::memcpy (lite.bands, f.bands, sizeof (lite.bands));

        const uint8_t half = (f.flags & kFlagOtherHalf) ? 1 : 0;
        const uint32_t first = f.firstBin - half;
        if (part.bins != f.binCount || part.size != f.size || part.firstBin != first)
        {
            // the first frame, or another sample rate: the spectra and the lag start again
            const bool firstFrame = part.bins == 0;
            part.bins = f.binCount;
            part.size = f.size;
            part.firstBin = first;
            part.kept = keptFor (index, part);
            part.spectra.assign (static_cast<size_t> (part.kept) * part.bins * 4, 0.0f);
            part.spectraAt.assign (static_cast<size_t> (part.kept), INT64_MIN);
            part.spectraHalf.assign (static_cast<size_t> (part.kept), 0);
            part.spectraPlaying.assign (static_cast<size_t> (part.kept), 0);
            part.paired.assign (static_cast<size_t> (part.kept), 0);
            part.spectraStep.assign (static_cast<size_t> (part.kept), 0);
            part.spectraCount = 0;
            part.crossRe.assign (2 * static_cast<size_t> (part.bins), 0.0);
            part.crossIm.assign (2 * static_cast<size_t> (part.bins), 0.0);
            part.powerNode.assign (2 * static_cast<size_t> (part.bins), 0.0);
            part.powerMix.assign (2 * static_cast<size_t> (part.bins), 0.0);
            part.pairsSince = 0;
            part.stable = 0;
            part.lagKnown = false;
            part.movedBy = 0;
            part.fitBeforeMove = -1.0;
            part.refusedOffset = INT64_MIN;
            if (firstFrame)
            {
                // A part's first frame: its Node may hold an offset from a Stage before this one
                // (the Stage removed and added again). Its frames sit on that grid,
                // so the Stage starts from it; at 0 they would never meet a mix frame. A slot just
                // claimed holds 0 (link.cpp).
                if (index != 0)
                {
                    const int64_t held = configOffset (s);
                    part.offset = held >= -kRecordOffsetMost && held <= kRecordOffsetMost ? held : 0;
                }
            }
            else if (part.offset != 0)
            {
                // another rate: the offset found at the last one means nothing at this one, and
                // the Node keeps what it was given (measurer.h), so both start again from 0
                part.offset = 0;
                writeConfig (link_.slot (index), ConfigBlock {});
            }
        }
        const size_t at = static_cast<size_t> (part.spectraCount++ % static_cast<uint64_t> (part.kept));
        std::memcpy (part.spectra.data () + at * part.bins * 4, f.bins, static_cast<size_t> (part.bins) * 4 * sizeof (float));
        part.spectraAt[at] = (f.flags & kFlagFreeTimeline) ? INT64_MIN : f.position; // a free timeline is left out of alignment
        part.spectraHalf[at] = half;
        part.spectraPlaying[at] = (f.flags & kFlagPlaying) ? 1 : 0;
        part.paired[at] = 0;
        part.spectraStep[at] = steps_;
        hearFrame (index, part, f, first);
    }
}

// Each of the Node's frames is held against the mix's frame of the same moment, once:
// the Node's frame at position q is the mix's at q - offset. Both send the same half of the bins
// (records.h); a pair that does not (a frame made just as the offset moved) is passed over.
void Analyzer::pair (Part& node)
{
    const Part& mix = *parts_[0];
    if (node.bins == 0 || mix.bins != node.bins || mix.size != node.size || mix.firstBin != node.firstBin)
        return;
    for (int i = 0; i < node.kept; ++i)
    {
        if (node.paired[static_cast<size_t> (i)] || node.spectraAt[static_cast<size_t> (i)] == INT64_MIN)
            continue;
        const int64_t want = node.spectraAt[static_cast<size_t> (i)] - node.offset;
        for (int j = 0; j < mix.kept; ++j)
        {
            if (mix.spectraAt[static_cast<size_t> (j)] != want)
                continue;
            const uint8_t half = node.spectraHalf[static_cast<size_t> (i)];
            node.paired[static_cast<size_t> (i)] = 1;
            if (mix.spectraHalf[static_cast<size_t> (j)] != half)
                break;
            const float* a = node.spectra.data () + static_cast<size_t> (i) * node.bins * 4;
            const float* m = mix.spectra.data () + static_cast<size_t> (j) * mix.bins * 4;
            uint32_t j2 = 0;
#if MIXDOME_PAIR_SSE2
            {
                // two bins side by side, each lane the arithmetic below in its order (the same sums
                // to the last bit)
                const size_t k0 = static_cast<size_t> (half) * node.bins;
                double* cr = node.crossRe.data () + k0;
                double* ci = node.crossIm.data () + k0;
                double* pn = node.powerNode.data () + k0;
                double* pm = node.powerMix.data () + k0;
                const __m128d forget = _mm_set1_pd (kLagForgetBin);
                for (; j2 + 2 <= node.bins; j2 += 2, a += 8, m += 8)
                {
                    const __m128 a0 = _mm_loadu_ps (a), a1 = _mm_loadu_ps (a + 4), m0 = _mm_loadu_ps (m), m1 = _mm_loadu_ps (m + 4);
                    const __m128d a0l = _mm_cvtps_pd (a0), a0h = _mm_cvtps_pd (_mm_movehl_ps (a0, a0));
                    const __m128d a1l = _mm_cvtps_pd (a1), a1h = _mm_cvtps_pd (_mm_movehl_ps (a1, a1));
                    const __m128d m0l = _mm_cvtps_pd (m0), m0h = _mm_cvtps_pd (_mm_movehl_ps (m0, m0));
                    const __m128d m1l = _mm_cvtps_pd (m1), m1h = _mm_cvtps_pd (_mm_movehl_ps (m1, m1));
                    // x[c], y[c]: component c (Re L, Im L, Re R, Im R) of the two bins
                    const __m128d x0 = _mm_unpacklo_pd (a0l, a1l), x1 = _mm_unpackhi_pd (a0l, a1l);
                    const __m128d x2 = _mm_unpacklo_pd (a0h, a1h), x3 = _mm_unpackhi_pd (a0h, a1h);
                    const __m128d y0 = _mm_unpacklo_pd (m0l, m1l), y1 = _mm_unpackhi_pd (m0l, m1l);
                    const __m128d y2 = _mm_unpacklo_pd (m0h, m1h), y3 = _mm_unpackhi_pd (m0h, m1h);
                    const __m128d re = _mm_add_pd (_mm_add_pd (_mm_add_pd (_mm_mul_pd (x0, y0), _mm_mul_pd (x1, y1)), _mm_mul_pd (x2, y2)), _mm_mul_pd (x3, y3));
                    const __m128d im = _mm_sub_pd (_mm_add_pd (_mm_sub_pd (_mm_mul_pd (x0, y1), _mm_mul_pd (x1, y0)), _mm_mul_pd (x2, y3)), _mm_mul_pd (x3, y2));
                    _mm_storeu_pd (cr + j2, _mm_add_pd (_mm_mul_pd (_mm_loadu_pd (cr + j2), forget), re));
                    _mm_storeu_pd (ci + j2, _mm_add_pd (_mm_mul_pd (_mm_loadu_pd (ci + j2), forget), im));
                    // the powers: the forgotten sum first, then each square, as below
                    __m128d an = _mm_mul_pd (_mm_loadu_pd (pn + j2), forget), mn = _mm_mul_pd (_mm_loadu_pd (pm + j2), forget);
                    an = _mm_add_pd (_mm_add_pd (_mm_add_pd (_mm_add_pd (an, _mm_mul_pd (x0, x0)), _mm_mul_pd (x1, x1)), _mm_mul_pd (x2, x2)), _mm_mul_pd (x3, x3));
                    mn = _mm_add_pd (_mm_add_pd (_mm_add_pd (_mm_add_pd (mn, _mm_mul_pd (y0, y0)), _mm_mul_pd (y1, y1)), _mm_mul_pd (y2, y2)), _mm_mul_pd (y3, y3));
                    _mm_storeu_pd (pn + j2, an);
                    _mm_storeu_pd (pm + j2, mn);
                }
            }
#endif
            for (; j2 < node.bins; ++j2, a += 4, m += 4)
            {
                const size_t k = static_cast<size_t> (half) * node.bins + j2; // the half's own block
                // conj(node) x mix, left and right
                const double re = static_cast<double> (a[0]) * m[0] + static_cast<double> (a[1]) * m[1] + static_cast<double> (a[2]) * m[2] +
                                  static_cast<double> (a[3]) * m[3];
                const double im = static_cast<double> (a[0]) * m[1] - static_cast<double> (a[1]) * m[0] + static_cast<double> (a[2]) * m[3] -
                                  static_cast<double> (a[3]) * m[2];
                node.crossRe[k] = node.crossRe[k] * kLagForgetBin + re;
                node.crossIm[k] = node.crossIm[k] * kLagForgetBin + im;
                node.powerNode[k] = node.powerNode[k] * kLagForgetBin + static_cast<double> (a[0]) * a[0] + static_cast<double> (a[1]) * a[1] +
                                    static_cast<double> (a[2]) * a[2] + static_cast<double> (a[3]) * a[3];
                node.powerMix[k] = node.powerMix[k] * kLagForgetBin + static_cast<double> (m[0]) * m[0] + static_cast<double> (m[1]) * m[1] +
                                   static_cast<double> (m[2]) * m[2] + static_cast<double> (m[3]) * m[3];
            }
            ++node.pairsSince;
            break;
        }
    }
}

// The lag from the cross-spectrum, back to time on a grid twice as fine, the peak within a
// quarter of a frame either way, refined by a parabola. Every bin from the
// first at 20 Hz, the two halves together (each bin from half the pairs, so its noise and the
// peak's height grow alike and the peak over the mean reads as with one half). Each bin counts by
// how much of the mix there is this Node (the cross-spectrum over the root of the two
// powers), not all alike: where a Node is a small part of the mix, or silent, a bin's phase
// says nothing about it (a bass, whitened bin by bin, read lags of hundreds of
// samples, and once a steady one of 1). The peak is the furthest from zero either way: a part
// whose polarity is turned after its Node reads its lag as a dip.
void Analyzer::estimateLag (uint32_t index, Part& node)
{
    node.pairsSince = 0;
    const int n = static_cast<int> (node.size);
    const int m = n * kLagUpsample;
    if (fft_.size () != m)
    {
        // the work arrays first: if either is refused, the transform keeps another size and both
        // are asked for again next time
        workRe_.assign (static_cast<size_t> (m), 0.0);
        workIm_.assign (static_cast<size_t> (m), 0.0);
        if (!fft_.prepare (m))
            return;
    }
    std::fill (workRe_.begin (), workRe_.end (), 0.0);
    std::fill (workIm_.begin (), workIm_.end (), 0.0);
    const size_t count = node.crossRe.size (), bins = node.bins;
    for (size_t j = 0; j < count; ++j)
    {
        const double re = node.crossRe[j], im = node.crossIm[j];
        const double mag = std::sqrt (node.powerNode[j] * node.powerMix[j]);
        if (mag <= 0.0)
            continue;
        const size_t k = node.firstBin + 2 * (j % bins) + j / bins; // the bin: its half's block, then its place in it
        if (k >= static_cast<size_t> (m) / 2)
            continue;
        workRe_[k] = re / mag; // conj(W): the forward transform then gives the conjugate of the sum wanted
        workIm_[k] = -im / mag;
    }
    fft_.forward (workRe_.data (), workIm_.data ());

    const int reach = m / 4; // a quarter of a frame either way
    int best = 0;
    double top = -1.0, sum = 0.0;
    for (int t = -reach; t <= reach; ++t)
    {
        const double v = std::fabs (workRe_[static_cast<size_t> ((t + m) % m)]);
        sum += v;
        if (v > top)
        {
            top = v;
            best = t;
        }
    }
    const double mean = sum / (2 * reach + 1);
    const double sign = workRe_[static_cast<size_t> ((best + m) % m)] < 0.0 ? -1.0 : 1.0;
    const double y0 = sign * workRe_[static_cast<size_t> ((best - 1 + m) % m)], y2 = sign * workRe_[static_cast<size_t> ((best + 1 + m) % m)];
    const double den = y0 - 2.0 * top + y2;
    const double frac = den != 0.0 ? 0.5 * (y0 - y2) / den : 0.0;
    node.lag = (best + frac) / kLagUpsample;
    node.lagPeak = mean > 0.0 ? top / mean : 0.0;

    if (node.lagPeak < kLagPeakNeeded)
    {
        node.stable = 0;
        node.lagKnown = false;
        return;
    }
    node.stable = std::fabs (node.lag - node.lastLag) < 0.25 ? node.stable + 1 : 0;
    node.lastLag = node.lag;
    node.lagKnown = node.stable >= kLagStableNeeded;
    // a small lag only on a firm peak while the fit is high, and only by what it reads beyond the
    // parts' common lag (kLagSmall): else it is read and left. A larger one only where the reading
    // stands well above the present alignment's (kLagOverPresent: not a period's second peak); and
    // never back to an offset a move was undone from. The tap's frames never move: what it reads
    // is the master's processing (commonLag).
    const bool small = std::fabs (node.lag) < kLagSmall;
    const bool firm = node.lagPeak >= kLagPeakFirm && node.fit >= kLagFitToMove;
    const bool clear = small || top >= kLagOverPresent * std::fabs (workRe_[0]);
    const double by = small ? node.lag - commonLag (index) : node.lag;
    const int64_t whole = static_cast<int64_t> (std::llround (by));
    if (node.lagKnown && std::fabs (by) >= kLagToMove && (!small || firm) && clear && node.offset - whole != node.refusedOffset && role_[index] != kRoleAfter + 1)
    {
        // the check (checkMove): the fit before the first move not yet checked, if it has been
        // averaged long enough; the time counted from this one
        if (node.movedBy == 0)
            node.fitBeforeMove = node.fitFrom >= 0 && node.soundFrames - node.fitFrom >= static_cast<int64_t> (std::llround (kLagFitSeconds * est_.frameRate ()))
                                     ? node.fitSlow
                                     : -1.0;
        node.movedBy += whole;
        node.movedAt = node.soundFrames;
        // the mix is `whole` samples behind this Node: its frames start that much earlier from now on
        node.offset -= whole;
        ConfigBlock config {};
        config.frameOffset = node.offset;
        writeConfig (link_.slot (index), config);
        std::fill (node.crossRe.begin (), node.crossRe.end (), 0.0);
        std::fill (node.crossIm.begin (), node.crossIm.end (), 0.0);
        std::fill (node.powerNode.begin (), node.powerNode.end (), 0.0);
        std::fill (node.powerMix.begin (), node.powerMix.end (), 0.0);
        node.stable = 0;
        node.lagKnown = false;
    }
}

// A Node's fit averaged over kLagFitSeconds while it is Estimated and sounding, and its moves not
// yet checked held to the average before them once the estimate has had kLagCheckSeconds of its
// sound since the last: fallen by kLagFitFall, they are undone, and that offset is not taken again.
// A part no longer Estimated (gone three seconds without a frame) starts both again.
void Analyzer::checkMove (uint32_t index, Part& node)
{
    if (!estimatedNow_[index])
    {
        node.fitFrom = -1;
        node.movedBy = 0;
        node.fitBeforeMove = -1.0;
        return;
    }
    if (node.silentNow || node.fit < 0.0)
        return;
    if (node.fitFrom < 0)
    {
        node.fitFrom = node.soundFrames;
        node.fitSlow = node.fit;
    }
    else
        node.fitSlow += (1.0 - std::exp (-kStepSeconds / kLagFitSeconds)) * (node.fit - node.fitSlow);
    if (node.movedBy == 0 || node.soundFrames - node.movedAt < static_cast<int64_t> (std::llround (kLagCheckSeconds * est_.frameRate ())))
        return;
    if (node.fitBeforeMove >= 0.0 && node.fitSlow < node.fitBeforeMove - kLagFitFall)
    {
        node.refusedOffset = node.offset;
        node.offset += node.movedBy;
        ConfigBlock config {};
        config.frameOffset = node.offset;
        writeConfig (link_.slot (index), config);
        std::fill (node.crossRe.begin (), node.crossRe.end (), 0.0);
        std::fill (node.crossIm.begin (), node.crossIm.end (), 0.0);
        std::fill (node.powerNode.begin (), node.powerNode.end (), 0.0);
        std::fill (node.powerMix.begin (), node.powerMix.end (), 0.0);
        node.stable = 0;
        node.lagKnown = false;
    }
    node.movedBy = 0;
    node.fitBeforeMove = -1.0;
}

// What the Nodes read alike (a chain after them all): the median of the small lags whose last two
// readings agreed on a believed peak, this Node's among them (the lower of the middle two when
// they are even, a reading itself); 0 when no other Node has one, so that a Node alone moves by
// its whole lag. A Node whose frames were just moved has no such reading until it reads twice again.
// The tap and a Node that holds the whole mix are left out: they read the master's processing (in
// REAPER a steady 2 samples after a tape and a mastering suite), not where the parts lie, and with
// them in, the first parts to read firmly were moved by those 2 samples one after another.
double Analyzer::commonLag (uint32_t index) const
{
    std::array<double, kSlotCount> lags {};
    size_t n = 0;
    bool others = false;
    for (uint32_t j = 1; j < kSlotCount; ++j)
    {
        const Part* p = parts_[j].get ();
        if (!p || p->stable < 1 || std::fabs (p->lag) >= kLagSmall || role_[j] == kRoleAfter + 1 || p->looksAfter)
            continue;
        lags[n++] = p->lag;
        others = others || j != index;
    }
    if (!others)
        return 0.0;
    const auto mid = lags.begin () + static_cast<std::ptrdiff_t> ((n - 1) / 2);
    std::nth_element (lags.begin (), mid, lags.begin () + static_cast<std::ptrdiff_t> (n));
    return *mid;
}

// Where a part's windows end: at the moment the Stage has reached, so that every part is shown, and
// held against the mix, as the mix has it then. A host runs the tracks ahead of the master by
// the latency of what lies between them, and by a render-ahead of its own (found: 0.2 s in
// REAPER, and over a second on a master chain with a long latency); a part whose moment cannot be
// told (a free timeline, a seek further than is kept) ends at its newest.
void Analyzer::setWindowsEnd (uint32_t index, Part& part) const
{
    const int64_t now = part.windowsNow ();
    part.windowsEnd = now;
    int64_t at = 0;
    if (index != 0 && parts_[0] && parts_[0]->known && parts_[0]->positionNow (at))
    {
        const int64_t end = part.runningAt (at + part.offset);
        if (end >= 0)
            part.windowsEnd = std::min (now, end);
    }
    part.ahead = now - part.windowsEnd;
    if (index != 0 && parts_[0] && parts_[0]->quiet < kFeedQuietSeconds) // not a Stage the host has stopped calling
        part.aheadMost = std::max (part.aheadMost, part.ahead);
    part.framesTo = part.frameCount;
    if (part.ahead == 0)
        return;
    const uint64_t oldest = std::max (part.frameCount - std::min<uint64_t> (part.frameCount, kFramesKept), part.framesFrom);
    while (part.framesTo > oldest)
    {
        const FrameLite& f = part.frames[(part.framesTo - 1) % kFramesKept];
        if (f.running + static_cast<int64_t> (f.size) <= part.windowsEnd)
            break;
        --part.framesTo;
    }
}

void Analyzer::fill (ScenePart& out, uint32_t index, Part& part, const ScenePart* mix)
{
    out = ScenePart {};
    out.slot = index;
    out.flags = (index == 0 ? static_cast<uint32_t> (kSceneStage) : 0u) | (part.quiet < kQuietSeconds ? static_cast<uint32_t> (kSceneRunning) : 0u);
    out.offset = part.offset;
    out.lag = static_cast<float> (part.lag);
    out.lagPeak = static_cast<float> (part.lagPeak);
    if (part.lagKnown)
        out.flags |= kSceneLagKnown;

    bool sounded = false;
    int64_t now = 0;
    if (part.hopCount > 0 && part.sampleRate > 0.0)
    {
        // the short window: the newest hops, back to its length
        const double want = windows_.shortSeconds * part.sampleRate;
        double have = 0.0;
        setWindowsEnd (index, part);
        now = part.windowsEnd;
        const uint64_t held = std::min<uint64_t> (part.hopCount, kHopsKept);
        uint64_t skip = 0;
        while (part.ahead > 0 && skip + 1 < held)
        {
            const HopLite& h = part.hops[(part.hopCount - 1 - skip) % kHopsKept];
            if (h.running + static_cast<int64_t> (h.frames) <= now)
                break;
            ++skip;
        }
        const HopLite& newest = part.hops[(part.hopCount - 1 - skip) % kHopsKept];
        out.hopEnd = newest.position + newest.frames;
        if (newest.flags & kFlagFreeTimeline)
            out.flags |= kSceneFree;
        int64_t newer = INT64_MAX;
        for (uint64_t back = skip; back < held && have < want; ++back)
        {
            const HopLite& h = part.hops[(part.hopCount - 1 - back) % kHopsKept];
            if ((newest.flags & kFlagPlaying) && !(h.flags & kFlagPlaying))
                break; // made before the host played again: not the song (Part::framesFrom)
            if (h.running >= newer)
                break; // made before the measurer started again (Part::restarted)
            newer = h.running;
            out.sumLL += h.sumLL;
            out.sumRR += h.sumRR;
            out.sumLR += h.sumLR;
            have += h.frames;
            ++out.hops;
            if (!(h.flags & kFlagSilent))
                sounded = true;
        }
        out.x = static_cast<float> (azimuthDegrees (out.sumLL, out.sumRR));
        const double both = std::sqrt (out.sumLL * out.sumRR);
        out.width = both > 0.0 ? static_cast<float> ((1.0 - out.sumLR / both) * 100.0) : 0.0f;
    }
    part.longCount = 0;
    if (part.frameCount > 0 && part.sampleRate > 0.0)
    {
        // the long window: the frames that began within its length before the newest hop's end
        // (windowsEnd), since the measurer last started again
        const int64_t from = now - static_cast<int64_t> (std::llround (windows_.longSeconds * part.sampleRate));
        part.longCount = part.window (part.longSums, from, part.longNow);
        out.frames = part.longCount;
        if (out.frames > 0)
        {
            const FrameLite& f = part.frames[(part.framesTo - 1) % kFramesKept];
            out.frameEnd = f.position + f.size;
        }
        for (const BandStats& b : part.longNow)
        {
            out.pL += b.pL;
            out.pR += b.pR;
            out.mL += b.mL;
            out.mR += b.mR;
            out.kL += b.kL;
            out.kR += b.kR;
        }
        if (out.pL + out.pR > 0.0)
            out.y = static_cast<float> (std::exp2 ((out.mL + out.mR) / (out.pL + out.pR)));
    }
    // Silent: no sounding hop in the short window, no frame in the long one, or a heartbeat that
    // has not moved for as long as the short window (no block processed, so no hop either): a
    // host that stops calling this plug-in (REAPER, paused or stopped, calls only the master's)
    // leaves its last hops standing, and they say nothing of now (they kept parts "heard"
    // until not running, at a level against a silent mix of 0 dB)
    if (!sounded || out.frames == 0 || part.quiet >= windows_.shortSeconds)
        out.flags |= kSceneSilent;
    if (part.offline)
        out.flags |= kSceneOffline | kSceneSilent; // the host rendering: its last records before it say nothing of now
    // Z: this part's K-weighted power against the mix's, each the mean over the frames of its
    // own long window (a second holds 23 or 24 frames at 48 kHz, depending on where the grid
    // falls). With nothing of the mix in its long window there is no level against it, and the
    // part is heard in no mix: silent.
    if (mix && out.frames > 0)
    {
        const ScenePart& m = *mix;
        if (m.frames > 0 && m.kL + m.kR > 0.0 && out.kL + out.kR > 0.0)
            out.z = static_cast<float> (10.0 * std::log10 ((out.kL + out.kR) / out.frames * m.frames / (m.kL + m.kR)));
        else
            out.flags |= kSceneSilent;
    }
}

void Analyzer::step (double seconds, int64_t now)
{
    try
    {
        stepOnce (seconds, now);
    }
    catch (...)
    {
        startOver ();
    }
}

// Everything learnt let go, as a Stage just added: the parts (their records are read again from
// where the link is), the estimate, Hearing's layout and the masking. Nothing here allocates.
void Analyzer::startOver () noexcept
{
    ++startedOver_;
    for (auto& p : parts_)
        p.reset ();
    dropEstimate ();
    HearingLayout& h = hearing_;
    h.sampleRate = 0.0;
    h.size = h.first = h.bins = 0;
    h.serial = 0; // no layout: nothing is heard until one is made again
    h.compOf.clear ();
    for (int half = 0; half < 2; ++half)
    {
        h.sentFrom[half].clear ();
        h.sentTo[half].clear ();
    }
    h.hz.clear ();
    h.band.clear ();
    focus_ = kSceneNoSlot;
    focusGeneration_ = 0;
    masking_ = emptyMasking (kSceneNoSlot);
}

// The estimate let go whole (and what was made with it: the masking's sums for the covers); the
// next pass that makes one starts it again as for a new Stage.
void Analyzer::dropEstimate () noexcept
{
    est_.clear ();
    estSize_ = estFirst_ = estBins_ = 0;
    estRate_ = 0.0;
    estStage_ = 0;
    std::fill (estHas_.begin (), estHas_.end (), uint8_t {0});
    for (auto& p : parts_)
        if (p)
        {
            p->inEstimate = false;
            p->soundFrames = 0;
            p->lastSound = INT64_MIN;
        }
    solveWanted_ = fastWanted_ = false;
    shiftSquare_ = 0.0;
    rolesSeen_ = ~uint64_t (0);
    rolesParts_ = 0;
    tap_ = kSceneNoSlot;
    tapGeneration_ = 0;
    tapFrames_ = 0;
    lastFed_ = INT64_MIN;
    for (auto& p : parts_)
        if (p)
            p->afterHas.clear ();
    feed_.clear ();
    focusE_ = -1;
    maskSerial_ = 0;
    for (auto& c : coverSums_)
        c.clear ();
    std::fill (coverGeneration_.begin (), coverGeneration_.end (), uint64_t {0});
    std::fill (coverE_.begin (), coverE_.end (), -1);
}

void Analyzer::stepOnce (double seconds, int64_t now)
{
    const auto began = std::chrono::steady_clock::now ();
    ++steps_;
    // the user's response setting, as the Stage's window last wrote it
    response_ = link_.header ().response.load (std::memory_order_relaxed);
    if (response_ != kResponseFast && response_ != kResponseSlow)
        response_ = kResponseNormal;
    windows_ = responseWindows (response_);
    listeningDb_ = listeningDb (link_.header ().listening.load (std::memory_order_relaxed));

    const uint32_t me = Os::currentProcessId ();
    for (uint32_t i = 0; i < kSlotCount; ++i)
    {
        const Slot& s = link_.slot (i);
        // a Bus First's or Bus Last's slot is no part of the mix: it has no entry here
        bool live = s.owner.load (std::memory_order_acquire) != 0 && kindOnStage (s.kind.load (std::memory_order_acquire));
        if (live && gone_[i] != 0 && gone_[i] == s.generation.load (std::memory_order_acquire))
            live = false;
        if (!live)
        {
            if (parts_[i])
                parts_[i].reset ();
            continue;
        }
        if (!parts_[i])
            parts_[i] = std::make_unique<Part> ();
        Part& part = *parts_[i];
        follow (i, part, seconds);
        // A Node not running for a while: is its owner's process still there? (Every few seconds
        // at most; an owner in this process is.) One that has gone leaves the scene, as a Node
        // removed does (otherwise REAPER's separate process killed left its Nodes on the stage,
        // silent, for good).
        part.sinceLook += seconds;
        if (i != 0 && part.quiet >= kQuietSeconds && part.sinceLook >= kGoneLookSeconds)
        {
            part.sinceLook = 0.0;
            const uint32_t pid = s.pid.load (std::memory_order_acquire);
            if (pid != me && !Os::processAlive (pid, s.processStart.load (std::memory_order_acquire)))
            {
                gone_[i] = part.generation;
                parts_[i].reset ();
            }
        }
    }

    if (sound_)
    {
        readRoles ();
        bool after = false;
        for (uint32_t i = 1; i < kSlotCount && !after; ++i)
            after = parts_[i] && role_[i] == kRoleAfter + 1;
        sound_->step (now != 0 ? now : soundNanos (), seconds, windows_.shortSeconds, windows_.longSeconds, after);
    }
    maskingFocus ();
    if (steps_ >= estimateAfter_)
    {
        try
        {
            estimate ();
        }
        catch (...)
        {
            // memory refused (at 256 parts the estimate holds over 100 MB): the estimate let go,
            // and tried again later; the rest of the pass goes on
            dropEstimate ();
            estimateAfter_ = steps_ + static_cast<uint64_t> (std::llround (kEstimateRetrySeconds / kStepSeconds));
        }
    }

    Part* mix = parts_[0] && parts_[0]->known ? parts_[0].get () : nullptr;
    // the mix's own entry, once: every part's Z is against it
    ScenePart mixOwn {};
    if (mix)
        fill (mixOwn, 0, *mix, nullptr);
    // and the tap's, once: the parts' Z after the master's processing is against it
    Part* tapPart = tap_ != kSceneNoSlot && parts_[tap_] && parts_[tap_]->known ? parts_[tap_].get () : nullptr;
    ScenePart tapOwn {};
    if (tapPart)
        fill (tapOwn, tap_, *tapPart, mix ? &mixOwn : nullptr);
    tapOwn_ = tapPart ? &tapOwn : nullptr;
    Scene& scene = *scene_;
    scene.parts = 0;
    int live = 0;
    for (const auto& p : parts_)
        live += p ? 1 : 0;
    const uint32_t turns = static_cast<uint32_t> (hearingTurns (live));
    std::fill (estimatedNow_.begin (), estimatedNow_.end (), uint8_t {0});
    for (uint32_t i = 0; i < kSlotCount; ++i)
    {
        if (!parts_[i])
            continue;
        Part& part = *parts_[i];
        if (i != 0 && mix)
        {
            pair (part);
            if (part.pairsSince >= (part.lagKnown ? kPairsPerReadingKnown : kPairsPerReading))
                estimateLag (i, part);
            lookAfter (i, part);
        }
        ScenePart& out = scene.part[scene.parts++];
        if (i == 0 && mix)
            out = mixOwn; // filled above, from the same frames
        else if (i == tap_ && tapPart)
            out = tapOwn; // the same
        else
            fill (out, i, part, i == 0 || !mix ? nullptr : &mixOwn);
        if (i == tap_ && tapPart)
            out.flags |= kSceneTap;
        if (i != 0 && part.looksAfter && role_[i] == 0)
            out.flags |= kSceneLooksAfter;
        part.ownZ = out.z;
        part.silentNow = (out.flags & kSceneSilent) != 0;
        if (i != 0 && estHas_[i])
            fillEstimated (out, i, part, mix ? &mixOwn : nullptr);
        estimatedNow_[i] = (out.flags & kSceneEstimated) ? 1 : 0;
        part.fit = estimatedNow_[i] ? static_cast<double> (out.fit) : -1.0;
        if (i != 0)
            checkMove (i, part);
        if (i != 0 && sound_)
        {
            SoundScene::Own own;
            for (int b = 0; b < kBands; ++b)
            {
                const BandStats& x = part.longNow[static_cast<size_t> (b)];
                own.power[b] = x.pL + x.pR;
                own.middle[b] = x.mL + x.mR;
            }
            sound_->put (out, own);
        }
        if (i % turns == steps_ % turns)
            hear (i, part, out);
        putHearing (out, part.heard);
    }
    if (sound_)
    {
        const uint32_t nodes = scene.parts;
        sound_->finish (scene);
        for (uint32_t k = nodes; k < scene.parts; ++k)
        {
            ScenePart& out = scene.part[k];
            Hearing::Heard& heard = wholeHeard_[out.slot];
            if (k % turns == steps_ % turns || !(out.flags & kSceneBySound))
                heard = soundPowers (static_cast<int> (out.slot), nullptr, hearPower_) ? heardOf (hearPower_) : Hearing::Heard {};
            putHearing (out, heard);
        }
    }
    if (steps_ % kHearingTurns == 0)
        maskingWork ();
    scene.masking = masking_;
    scene.solves = static_cast<uint64_t> (est_.solves ());
    scene.response = response_;
    scene.unexplained = est_.configured () && est_.solves () > 0 ? static_cast<float> (est_.unexplained ()) : -1.0f;
    scene.shift = static_cast<float> (std::sqrt (shiftSquare_));
    tapOwn_ = nullptr;
    // the detector, and the master's processing as the tap shows it
    const bool estOn = est_.configured ();
    scene.tapSlot = tapPart ? tap_ : kSceneNoSlot;
    scene.detector = estOn ? est_.detector ().cause () : static_cast<uint32_t> (kDetectorQuiet);
    scene.evidence = estOn ? static_cast<float> (est_.detector ().evidence ()) : 0.0f;
    const bool tapOn = tapPart && estOn && est_.tapOn () && est_.tap ().frames () > 0;
    scene.added = tapOn ? static_cast<float> (est_.tap ().added ()) : 0.0f;
    for (int b = 0; b < kBands; ++b)
    {
        scene.addedBand[b] = tapOn ? static_cast<float> (est_.tap ().added (b)) : 0.0f;
        scene.movement[b] = tapOn ? static_cast<float> (est_.tap ().movement (b)) : 0.0f;
    }

    const double micros = std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now () - began).count ();
    microsSum_ += micros;
    scene.number = ++scenes_;
    scene.stepMicros = micros;
    scene.stepMicrosMean = microsSum_ / static_cast<double> (scenes_);

    // into the link, behind its sequence number, with the time it was written (for the window)
    writeScene (link_.scene (), scene, sceneMicros ());
}

// The estimate kept with the link: its parts the Nodes whose frames have the Stage's shape, the
// user's roles in it, every frame of the mix fed with the Nodes' frames of the same moment
// (a Node's frame at q is the mix's at q - offset, as for the lag), and its solves spread over
// the steps.
void Analyzer::estimate ()
{
    Part* stage = parts_[0] ? parts_[0].get () : nullptr;
    if (!stage || !stage->known || stage->bins == 0 || stage->kept == 0 || !(stage->sampleRate > 0.0))
        return;
    if (!est_.configured () || estSize_ != stage->size || estFirst_ != stage->firstBin || estBins_ != stage->bins ||
        estRate_ != stage->sampleRate || estStage_ != stage->generation)
    {
        // a Stage, or another sample rate: everything learnt is of another mix
        est_.configure (stage->sampleRate, stage->size, stage->firstBin, 2, stage->bins);
        estSize_ = stage->size;
        estFirst_ = stage->firstBin;
        estBins_ = stage->bins;
        estRate_ = stage->sampleRate;
        estStage_ = stage->generation;
        std::fill (estHas_.begin (), estHas_.end (), uint8_t {0});
        for (auto& p : parts_)
            if (p)
                p->inEstimate = false;
        mixFed_ = stage->spectraCount;
        solveWanted_ = fastWanted_ = false;
        rolesSeen_ = ~uint64_t (0);
        // per half and sent bin: log2 f, K (f) and its band, for a part's sums after the master's
        // processing as the frame records have them
        for (int h = 0; h < 2; ++h)
        {
            binLog2_[h].assign (stage->bins, 0.0f);
            binK_[h].assign (stage->bins, 0.0f);
            binBand_8_[h].assign (stage->bins, -1);
            for (uint32_t j = 0; j < stage->bins; ++j)
            {
                const double f = (stage->firstBin + static_cast<double> (h) + 2.0 * j) * stage->sampleRate / stage->size;
                if (f < kBandEdgesHz[0] || f >= kBandEdgesHz[kBands])
                    continue;
                int b = kBands - 1;
                while (b > 0 && f < kBandEdgesHz[b])
                    --b;
                binLog2_[h][j] = static_cast<float> (std::log2 (f));
                binK_[h][j] = static_cast<float> (kWeightPower (f));
                binBand_8_[h][j] = b;
            }
        }
        tap_ = kSceneNoSlot; // the estimator starts without one
        tapGeneration_ = 0;
        tapFrames_ = 0;
        maskingStart ();
    }

    // the fast gain follows a fader ride at the normal and fast responses; the slow one keeps the
    // filters' long memory alone
    est_.setFast (response_ != kResponseSlow);

    // the roles the user set, and the tap among them (never a part of the estimate)
    readRoles ();
    chooseTap ();

    // the parts: a new instance in a slot starts with no history
    for (uint32_t i = 1; i < kSlotCount; ++i)
    {
        Part* p = parts_[i].get ();
        const bool fits = p && p->known && p->bins == stage->bins && p->size == stage->size && p->firstBin == stage->firstBin && i != tap_;
        if (fits && !p->inEstimate)
        {
            if (estHas_[i])
                est_.remove (i);
            est_.add (i);
            estHas_[i] = 1;
            p->inEstimate = true;
            p->soundFrames = 0;
            p->lastSound = INT64_MIN;
        }
        else if (fits && p->kept < keptFor (i, *p))
            p->keepSpectra (keptFor (i, *p));
        else if (!fits && estHas_[i])
        {
            est_.remove (i);
            estHas_[i] = 0;
            if (p)
                p->inEstimate = false;
        }
    }

    // the roles the user set: a bus leaves the solve, and so does a Node after the master's
    // processing that is not the tap in use; a part or a return said so is never taken for a bus;
    // with nothing set, the analysis may find it is one, and a Node that looks like the mix after
    // the master's processing leaves the solve until the user says what it is
    for (int e = 0; e < est_.parts (); ++e)
    {
        const uint32_t k = est_.key (e);
        const uint8_t r = role_[k];
        const bool bus = r == kRoleBus + 1 || r == kRoleAfter + 1 || (r == 0 && parts_[k] && parts_[k]->looksAfter);
        est_.setUserBus (e, bus);
        est_.setUserPart (e, r != 0 && !bus);
    }

    // the mix's frames not yet fed, each when every Node has its frame of that moment or has gone
    // past it without one (silent), or after a short wait
    const uint64_t have = stage->spectraCount, kept = static_cast<uint64_t> (stage->kept);
    if (have > mixFed_ + kept)
        mixFed_ = have - kept; // lost to the ring (a long step)
    const int n = est_.parts ();
    feed_.resize (static_cast<size_t> (n));
    const double forget = kEstimateForgetsSeconds * stage->sampleRate;

    // the masking's: the focus, and the parts that may cover it with their way into the mix as it stands
    // (a part in the solve; a bus left it), when Hearing's components are of the Stage's frames
    focusE_ = -1;
    std::fill (coverE_.begin (), coverE_.end (), -1);
    const HearingLayout& h = hearing_;
    if (focus_ != kSceneNoSlot && focus_ != 0 && maskSerial_ != 0 && maskSerial_ == h.serial && h.size == stage->size &&
        h.first == stage->firstBin && h.bins == stage->bins && h.sampleRate == stage->sampleRate)
        focusE_ = est_.find (focus_);
    if (focusE_ >= 0)
    {
        maskForget_ = std::exp (-2.0 / (est_.frameRate () * windows_.longSeconds));
        const size_t values = 2 * static_cast<size_t> (kCoverValues) * coverStride_;
        for (int e = 0; e < n; ++e)
        {
            const uint32_t k = est_.key (e);
            if (e == focusE_ || !est_.inSolve (e) || !parts_[k])
                continue;
            coverE_[k] = e;
            std::vector<float>& sums = coverSums_[k];
            if (sums.size () != values || coverGeneration_[k] != parts_[k]->generation)
            {
                sums.assign (values, 0.0f);
                coverGeneration_[k] = parts_[k]->generation;
            }
            // each band's way into the mix as powers, both sides summed: the part's power there
            // from its own left, right and cross, as Hearing and the Estimated layer take it
            std::array<float, kBands * 4>& g = coverPowers_[k];
            for (int b = 0; b < kBands; ++b)
            {
                double pw[3], sum[3] = {0.0, 0.0, 0.0};
                for (int side = 0; side < 2; ++side)
                {
                    est_.power (e, side, b, pw);
                    for (int v = 0; v < 3; ++v)
                        sum[v] += pw[v];
                }
                for (int v = 0; v < 3; ++v)
                    g[static_cast<size_t> (4 * b + v)] = static_cast<float> (sum[v]);
                g[static_cast<size_t> (4 * b + 3)] = 0.0f;
            }
        }
    }
    while (mixFed_ < have)
    {
        const size_t at = static_cast<size_t> (mixFed_ % kept);
        const int64_t q0 = stage->spectraAt[at];
        if (q0 == INT64_MIN)
        {
            ++mixFed_; // a free timeline: no moment to pair it with
            continue;
        }
        const int half = stage->spectraHalf[at];
        bool ready = true, otherHalf = false, lost = false, nodePlayed = false, nodeStopped = false;
        for (int e = 0; e < n; ++e)
        {
            const Part& node = *parts_[est_.key (e)];
            const int64_t q = q0 + node.offset;
            int itsHalf = half;
            bool itsPlaying = false;
            const float* sp = node.spectrumAt (q, itsHalf, itsPlaying);
            feed_[static_cast<size_t> (e)] = sp;
            lost = lost || (!sp && node.hadFrame (q));
            if (!sp && !node.pastFrame (q) && node.quiet < kFeedQuietSeconds)
                ready = false;
            if (sp && itsHalf != half)
                otherHalf = true;
            if (sp)
                (itsPlaying ? nodePlayed : nodeStopped) = true;
        }
        // the tap's frame of the moment (none of another half: the moment goes in without it),
        // waited for longer: it comes after the master's processing (kTapWaitSeconds)
        const float* tapSp = nullptr;
        bool tapReady = true;
        if (tap_ != kSceneNoSlot)
        {
            const Part& t = *parts_[tap_];
            const int64_t q = q0 + t.offset;
            int itsHalf = half;
            bool itsPlaying = false;
            tapSp = t.spectrumAt (q, itsHalf, itsPlaying);
            if (!tapSp && !t.pastFrame (q) && t.quiet < kFeedQuietSeconds)
                tapReady = false;
            if (tapSp && itsHalf != half)
                tapSp = nullptr;
        }
        const uint64_t waited = steps_ - stage->spectraStep[at];
        if ((!ready && waited < static_cast<uint64_t> (kEstimateWaitSteps)) || (!tapReady && waited < kTapWaitSteps))
            break;
        if (otherHalf || lost)
        {
            ++mixFed_; // a Node's frame of another half (made just as its offset moved), or let go before the
            continue;  // mix came to it (a Node found just now to run that far ahead): the moment is left out
        }
        // A frame the mix made while the host was not playing goes in only when Nodes heard that
        // moment stopped as well (something played live through them). With no Node's frame, the
        // host has stopped the tracks and the mix holds what its own plug-ins make (a hiss, a
        // tail, or the song's last moment made up with silence): it would only wear the memory
        // away while nothing plays, and cost a solve every half second. With a Node's frame made
        // while playing, the song went on in the Node when the host started again, and not in the
        // mix's frame.
        if (!stage->spectraPlaying[at] && (!nodeStopped || nodePlayed))
        {
            ++mixFed_;
            continue;
        }
        const float* mixSp = stage->spectra.data () + at * stage->bins * 4;
        est_.addFrame (feed_.data (), mixSp, half, tapSp);
        lastFed_ = q0;
        {
            const double keep = std::exp (-1.0 / est_.frameRate ()), shift = est_.shift ();
            shiftSquare_ = keep * shiftSquare_ + (1.0 - keep) * shift * shift;
        }
        // each part's sound after the master's processing, beside its own frame of the moment
        if (est_.lastHadTap ())
        {
            ++tapFrames_;
            for (int e = 0; e < n; ++e)
                if (feed_[static_cast<size_t> (e)])
                {
                    Part& node = *parts_[est_.key (e)];
                    keepAfter (node, e, q0 + node.offset, half);
                }
        }
        // the masking: against the mix, or with the tap against the mix after the processing (a
        // moment without the tap's frame then left out)
        if (focusE_ >= 0 && (tap_ == kSceneNoSlot || est_.lastHadTap ()))
            maskFrame (feed_.data (), tap_ == kSceneNoSlot ? mixSp : tapSp, half);
        if (est_.solveDue ())
        {
            solveWanted_ = true;
            fastWanted_ = est_.fast ();
        }
        for (int e = 0; e < n; ++e)
        {
            Part& node = *parts_[est_.key (e)];
            if (feed_[static_cast<size_t> (e)])
            {
                if (node.soundFrames == 0)
                    est_.readConfidence (); // it comes in: what the others share is another question now
                ++node.soundFrames;
                node.lastSound = q0;
            }
            else if (node.lastSound == INT64_MIN || static_cast<double> (q0 - node.lastSound) > forget)
                node.soundFrames = 0;
        }
        ++mixFed_;
    }

    // A piece at a time, each within its own share of the step (a piece begun is finished): the
    // fast gain's solve first (a ride followed twice a second whatever the whole solve's pace);
    // then the whole solve, and a look for buses under way beside it, a part of the look after each
    // piece of the solve (or alone, when no solve is). At most one whole solve ends in a step.
    const auto micros = [] (std::chrono::steady_clock::time_point since) {
        return std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now () - since).count ();
    };
    if (fastWanted_ || est_.fastSolving ())
    {
        const double share = fastShareMicros (n);
        const auto t0 = std::chrono::steady_clock::now ();
        do
        {
            if (!est_.fastSolving ())
                fastWanted_ = false; // this call starts the one wanted
            est_.fastStep ();
        } while (est_.fastSolving () && micros (t0) < share);
    }
    if (solveWanted_ || est_.solving () || est_.looking ())
    {
        const double share = solveShareMicros (n);
        const auto t0 = std::chrono::steady_clock::now ();
        bool lookTurn = false, solved = false;
        for (;;)
        {
            const bool solve = !solved && (solveWanted_ || est_.solving ());
            if (est_.looking () && (lookTurn || !solve))
                est_.lookStep ();
            else if (solve)
            {
                if (!est_.solving ())
                    solveWanted_ = false; // this call starts the one wanted
                solved = est_.solveStep ();
                if (!solved && !est_.solving () && !est_.looking ())
                    break; // nothing to solve yet
            }
            else
                break;
            lookTurn = !lookTurn;
            if (micros (t0) >= share)
                break;
        }
    }
}

// The part as the mix has it: its own band sums over the Own windows through the filters
// the estimate found. X and width over the short window, Y and Z over the long one; the width of
// a mono part is its own; the fit, the share of the mix explained in its bands and sides, each
// by how much of it is there.
void Analyzer::fillEstimated (ScenePart& out, uint32_t index, Part& part, const ScenePart* mix)
{
    const bool wasSure = part.sure;
    part.sure = false;
    const int e = est_.find (index);
    if (e < 0)
        return;
    if (est_.inSolve (e))
        out.flags |= kSceneInSolve;
    if (est_.foundBus (e))
        out.flags |= kSceneFoundBus;
    if (!est_.inSolve (e) || part.frameCount == 0 || part.hopCount == 0 || !(part.sampleRate > 0.0))
        return;
    out.confidence = static_cast<float> (est_.confidence (e));
    const int like = est_.sharesWith (e);
    if (like >= 0 && est_.splitDoubt (e) >= kSharesNamedFrom)
        out.sharesWith = est_.key (like);

    // the long window's sums are this step's, from fill; the short window's from its own sums
    const int64_t now = part.windowsEnd;
    const int64_t fromShort = now - static_cast<int64_t> (std::llround (windows_.shortSeconds * part.sampleRate));
    BandSums shortNow;
    part.window (part.shortSums, fromShort, shortNow);
    const uint32_t longFrames = part.longCount;
    double sp[kBands][3], lp[kBands][3], lm[kBands][3], lk[kBands][3];
    for (int b = 0; b < kBands; ++b)
    {
        const BandStats& x = part.longNow[static_cast<size_t> (b)];
        const BandStats& y = shortNow[static_cast<size_t> (b)];
        lp[b][0] = x.pL;
        lp[b][1] = x.pR;
        lp[b][2] = x.c;
        lm[b][0] = x.mL;
        lm[b][1] = x.mR;
        lm[b][2] = x.mC;
        lk[b][0] = x.kL;
        lk[b][1] = x.kR;
        lk[b][2] = x.kC;
        sp[b][0] = y.pL;
        sp[b][1] = y.pR;
        sp[b][2] = y.c;
    }
    double hs[3], hp[3], hm[3], hk[3];
    est_.heard (e, sp, hs);
    est_.heard (e, lp, hp);
    est_.heard (e, lm, hm);
    est_.heard (e, lk, hk);
    // its way into the mix before the master's processing (the sure state's), and its level per band
    double wayDb = std::numeric_limits<double>::quiet_NaN ();
    {
        double own = 0.0;
        for (const BandStats& y : shortNow)
            own += y.pL + y.pR;
        if (own > 0.0 && hs[0] + hs[1] > 0.0)
            wayDb = 10.0 * std::log10 ((hs[0] + hs[1]) / own);
    }
    double bandPower[kBands];
    for (int b = 0; b < kBands; ++b)
    {
        double o[3];
        est_.heardBand (e, b, lp[b], o);
        bandPower[b] = o[0] + o[1];
    }
    // after the master's processing: the part's sums on the sent bins of the frames that came with
    // the tap's, each band set to the whole band and to all the window's frames by its own power
    // there (the frame records') against its own on those sent bins. The tap's frames come late
    // (kTapWaitSeconds), so these windows end at the moment the tap has reached, as the tap's own
    // do: the part as heard and the mix as heard over the same seconds.
    bool afterOk = false;
    uint32_t afterFrames = 0;
    double moves = 0.0, heard = 0.0; // how fast the processing moves its gain, each band by what the part has there
    const int64_t to = tap_ != kSceneNoSlot && est_.tapOn () ? afterEnd (part) : -1;
    if (to >= 0)
    {
        double L[kBands][kAfterValues], S[kBands][kAfterValues], lOwn[kBands], sOwn[kBands];
        uint32_t lAll = 0, sAll = 0;
        const int64_t lasts = std::llround (windows_.longSeconds * part.sampleRate), brief = std::llround (windows_.shortSeconds * part.sampleRate);
        const uint32_t lWith = afterSums (part, to - lasts, to, L, lAll, lOwn);
        const uint32_t sWith = afterSums (part, to - brief, to, S, sAll, sOwn);
        if (lWith > 0 && sWith > 0 && lWith >= kTapAfterShare * lAll && sWith >= kTapAfterShare * sAll)
        {
            afterOk = true;
            afterFrames = lAll;
            for (int k = 0; k < 3; ++k)
                hs[k] = hp[k] = hm[k] = hk[k] = 0.0;
            for (int b = 0; b < kBands; ++b)
            {
                const double rl = L[b][9] > 0.0 ? lOwn[b] / L[b][9] : 0.0;
                const double rs = S[b][9] > 0.0 ? sOwn[b] / S[b][9] : 0.0;
                for (int k = 0; k < 3; ++k)
                {
                    hs[k] += rs * S[b][k];
                    hp[k] += rl * L[b][k];
                    hm[k] += rl * L[b][3 + k];
                    hk[k] += rl * L[b][6 + k];
                }
                bandPower[b] = rl * (L[b][0] + L[b][1]);
                moves += rl * (L[b][6] + L[b][7]) * est_.tap ().movement (b);
                heard += rl * (L[b][6] + L[b][7]);
            }
        }
    }
    out.hpL = hp[0];
    out.hpR = hp[1];
    out.hpC = hp[2];
    out.hkL = hk[0];
    out.hkR = hk[1];
    out.ex = static_cast<float> (azimuthDegrees (hs[0], hs[1]));
    const double both = std::sqrt (std::max (hs[0], 0.0) * std::max (hs[1], 0.0));
    out.ew = est_.mono (e) && !afterOk ? out.width : (both > 0.0 ? static_cast<float> ((1.0 - hs[2] / both) * 100.0) : 0.0f);
    if (hp[0] + hp[1] > 0.0)
        out.ey = static_cast<float> (std::exp2 ((hm[0] + hm[1]) / (hp[0] + hp[1])));
    // Z as the Own layer has it: the mean over the part's frames of the long window against the
    // mean over the mix's (after the master's processing, the tap's)
    if (afterOk && tapOwn_)
        mix = tapOwn_;
    const uint32_t zFrames = afterOk ? afterFrames : longFrames;
    if (mix && zFrames > 0)
    {
        const ScenePart& m = *mix;
        if (m.frames > 0 && m.kL + m.kR > 0.0 && hk[0] + hk[1] > 0.0)
            out.ez = static_cast<float> (10.0 * std::log10 ((hk[0] + hk[1]) / zFrames * m.frames / (m.kL + m.kR)));
        else
            out.ez = -200.0f;
    }
    double num = 0.0, den = 0.0;
    for (int c = 0; c < 2; ++c)
        for (int b = 0; b < kBands; ++b)
        {
            double pw[3];
            est_.power (e, c, b, pw);
            const double w = pw[0] * lp[b][0] + pw[1] * lp[b][1] + 2.0 * pw[2] * lp[b][2];
            if (w > 0.0)
            {
                num += w * est_.explained (c, b);
                den += w;
            }
        }
    out.fit = den > 0.0 ? static_cast<float> (num / den) : 0.0f;
    if (part.soundFrames >= static_cast<int64_t> (std::llround (kEstimatedAfterSeconds * est_.frameRate ())))
        out.flags |= kSceneEstimated;
    sureState (out, part, e, bandPower, afterOk, heard > 0.0 ? moves / heard : 0.0, wayDb, wasSure);
}

uint32_t reasonsOff (const Estimator::Check& c, double tapMoves, bool wasSure, float& doubt) noexcept
{
    doubt = 99.0f;
    if (!c.ready)
        return kWhyMeasuring;
    const double read = c.off + kSureSpreads * c.spread + kSureTapMoves * tapMoves, chance = kSureChances * c.chance;
    const double all = read + chance;
    if (!std::isfinite (all) || !std::isfinite (c.move) || !std::isfinite (c.apart))
        return kWhyMeasuring;
    const SureLimits& most = wasSure ? kSureStays : kSureBegins;
    // a movement or a way apart that is past its limit is how far off it can be too
    doubt = static_cast<float> (std::min (std::max ({all, c.move > most.moveDb ? c.move : 0.0, c.apart > most.apartDb ? c.apart : 0.0}), 99.0));
    if (c.move > most.moveDb || (all > most.offDb && read > chance)) // and which of its shares makes it so
        return kWhyDetector;
    return all > most.offDb || c.apart > most.apartDb ? static_cast<uint32_t> (kWhyConfidence) : 0u;
}

void Analyzer::sureState (ScenePart& out, Part& part, int e, const double* bandPower, bool afterOk, double tapMoves, double wayDb, bool wasSure)
{
    // the way, every half second (a reading of nothing starts the count again)
    const uint64_t every = static_cast<uint64_t> (std::max<long long> (1, std::llround (kSureWaySeconds / kStepSeconds)));
    if (steps_ % every == 0)
    {
        if (std::isfinite (wayDb))
        {
            std::rotate (part.way.begin (), part.way.begin () + 1, part.way.end ());
            part.way.back () = wayDb;
            part.wayCount = std::min (part.wayCount + 1, kSureWayReadings);
        }
        else
            part.wayCount = 0;
    }
    uint32_t why = 0;
    const int64_t settle = static_cast<int64_t> (std::llround (kSureSettleSeconds * est_.frameRate ()));
    const bool tapOn = tap_ != kSceneNoSlot && est_.tapOn ();
    if (!(out.flags & kSceneEstimated) || part.soundFrames < settle || (tapOn && (tapFrames_ < settle || !afterOk)))
        why |= kWhyMeasuring;
    if (part.wayCount < kSureWayReadings)
        why |= kWhyMeasuring;
    else
    {
        const auto [lo, hi] = std::minmax_element (part.way.begin (), part.way.end ());
        if (*hi - *lo > kSureWayDb)
            why |= kWhyMeasuring;
    }
    why |= reasonsOff (est_.check (e), tapMoves, wasSure, out.doubt);
    if (out.fit < kSureFit)
        why |= kWhyUnexplained;
    // per band, its level against the mix's there (after the processing, the tap's)
    const Part* m = afterOk && tapOn && parts_[tap_] ? parts_[tap_].get () : parts_[0].get ();
    uint32_t bands = 0;
    for (int b = 0; b < kBands; ++b)
    {
        const double p = bandPower[b];
        if (!(p > 0.0))
            continue;
        const BandStats& x = m->longNow[static_cast<size_t> (b)];
        const double mixP = x.pL + x.pR;
        const double limit = tapOn && est_.tap ().movement (b) >= kTapFastMoveDb ? kSureShareFastDb : kSureShareDb;
        if (mixP > 0.0 && 10.0 * std::log10 (p / mixP) >= limit)
            bands |= 1u << b;
    }
    out.why = why;
    out.sureBands = bands;
    part.sure = why == 0;
    if (part.sure)
        out.flags |= kSceneSure;
}

// The user's roles, for every slot: read again when the header's labels move on or the parts come
// and go.
void Analyzer::readRoles ()
{
    uint64_t mixed = 0;
    for (uint32_t i = 1; i < kSlotCount; ++i)
        if (parts_[i])
            mixed = mixed * 1099511628211ull + parts_[i]->generation * kSlotCount + i;
    const uint64_t labels = link_.header ().labelsSeq.load (std::memory_order_acquire);
    if (labels == rolesSeen_ && mixed == rolesParts_)
        return;
    rolesSeen_ = labels;
    rolesParts_ = mixed;
    for (uint32_t i = 1; i < kSlotCount; ++i)
    {
        PartSettings ps {};
        if (parts_[i] && !readSettings (link_, i, ps))
        {
            rolesSeen_ = ~uint64_t (0); // being written: as it was, and asked again at the next step
            continue;
        }
        role_[i] = parts_[i] && (ps.flags & kSetRole) && ps.role <= kRoleAfter ? static_cast<uint8_t> (ps.role + 1) : uint8_t {0};
    }
}

// The tap: the first Node whose role is "after the master's processing", with frames of the
// Stage's shape. Another one (or another instance) starts the transfer, the parts' values after it
// and the masking afresh.
void Analyzer::chooseTap ()
{
    const Part& stage = *parts_[0];
    uint32_t tap = kSceneNoSlot;
    for (uint32_t i = 1; i < kSlotCount && tap == kSceneNoSlot; ++i)
    {
        const Part* p = parts_[i].get ();
        if (p && p->known && role_[i] == kRoleAfter + 1 && p->bins == stage.bins && p->size == stage.size && p->firstBin == stage.firstBin)
            tap = i;
    }
    const uint64_t generation = tap != kSceneNoSlot ? parts_[tap]->generation : 0;
    if (tap == tap_ && generation == tapGeneration_)
        return;
    tap_ = tap;
    tapGeneration_ = generation;
    tapFrames_ = 0;
    est_.setTap (tap != kSceneNoSlot);
    // every part keeps its spectra for the tap's wait while there is a tap (keptFor)
    for (uint32_t i = 0; i < kSlotCount; ++i)
        if (parts_[i])
        {
            Part& p = *parts_[i];
            p.afterHas.clear ();
            p.keepSpectra (keptFor (i, p));
        }
    maskingStart ();
}

int Analyzer::keptFor (uint32_t index, const Part& part) const
{
    int n = index == 0 ? kStageSpectraKept : kSpectraKept;
    if (part.size > 0 && index != 0 && part.aheadMost > 0)
        n += static_cast<int> ((part.aheadMost / part.size / kSpectraMore + 1) * kSpectraMore);
    if (part.size > 0 && tap_ != kSceneNoSlot)
        n += static_cast<int> (std::ceil (kTapWaitSeconds * (part.sampleRate > 0.0 ? part.sampleRate : 48000.0) / part.size));
    return n;
}

int64_t Analyzer::afterEnd (const Part& part) const
{
    const Part* t = tap_ != kSceneNoSlot ? parts_[tap_].get () : nullptr;
    int64_t at = 0;
    return t && t->positionNow (at) ? part.runningAt (at - t->offset + part.offset) : -1;
}

// A part's sound after the master's processing in the frame just fed (Estimator::after), kept
// beside its own frame of that moment: per band, as the frame records' sums (each sent bin's power
// with its log2 f and K weight), with its own power on the same bins; per Hearing component, as hear.
void Analyzer::keepAfter (Part& part, int e, int64_t q, int half)
{
    const float* a = est_.after (e);
    const float* own = feed_[static_cast<size_t> (e)];
    if (!a || !own || part.frameCount == 0)
        return;
    const uint64_t hi = part.frameCount, lo = hi - std::min<uint64_t> (hi, kFramesKept);
    uint64_t at = hi;
    for (uint64_t i = hi; i > lo; --i)
        if (part.frames[(i - 1) % kFramesKept].position == q)
        {
            at = i - 1;
            break;
        }
    if (at == hi)
        return;
    const HearingLayout& h = hearing_;
    const size_t comps = h.hz.size ();
    const bool hearIt = h.serial != 0 && part.hearSerial == h.serial && h.bins == part.bins && h.first == part.firstBin && h.size == part.size;
    if (part.afterHas.size () != static_cast<size_t> (kFramesKept) || part.afterSerial != h.serial)
    {
        part.afterBand.assign (static_cast<size_t> (kFramesKept) * kBands * kAfterValues, 0.0f);
        part.hearAfter.assign (hearIt ? static_cast<size_t> (kFramesKept) * comps * 3 : 0, 0.0f);
        part.afterHas.assign (static_cast<size_t> (kFramesKept), 0);
        part.afterSerial = h.serial;
    }
    const size_t k = static_cast<size_t> (at % kFramesKept);
    double v[kBands][kAfterValues] = {};
    const int* band = binBand_8_[half].data ();
    const float* lg = binLog2_[half].data ();
    const float* kw = binK_[half].data ();
    const uint32_t bins = std::min<uint32_t> (part.bins, static_cast<uint32_t> (binBand_8_[half].size ()));
    for (uint32_t j = 0; j < bins; ++j)
    {
        const int b = band[j];
        if (b < 0)
            continue;
        const double pl = a[3 * j], pr = a[3 * j + 1], cx = a[3 * j + 2];
        const float* x = own + 4 * j;
        double* w = v[b];
        w[0] += pl;
        w[1] += pr;
        w[2] += cx;
        w[3] += pl * lg[j];
        w[4] += pr * lg[j];
        w[5] += cx * lg[j];
        w[6] += pl * kw[j];
        w[7] += pr * kw[j];
        w[8] += cx * kw[j];
        w[9] += static_cast<double> (x[0]) * x[0] + static_cast<double> (x[1]) * x[1] + static_cast<double> (x[2]) * x[2] +
                static_cast<double> (x[3]) * x[3];
    }
    float* row = part.afterBand.data () + k * kBands * kAfterValues;
    for (int b = 0; b < kBands; ++b)
        for (int x = 0; x < kAfterValues; ++x)
            row[b * kAfterValues + x] = static_cast<float> (v[b][x]);
    if (hearIt && part.hearAfter.size () == static_cast<size_t> (kFramesKept) * comps * 3)
    {
        float* hr = part.hearAfter.data () + k * comps * 3;
        const int* from = h.sentFrom[half].data ();
        const int* to = h.sentTo[half].data ();
        for (size_t c = 0; c < comps; ++c)
        {
            float pl = 0.0f, pr = 0.0f, cx = 0.0f;
            for (int i = from[c]; i < to[c]; ++i)
            {
                pl += a[3 * i];
                pr += a[3 * i + 1];
                cx += a[3 * i + 2];
            }
            hr[3 * c] = pl;
            hr[3 * c + 1] = pr;
            hr[3 * c + 2] = cx;
        }
    }
    part.afterHas[k] = 1;
}

// A part's sums after the master's processing over the frames of a window (from: as Part::window;
// to: the frames that end by then), those that came with the tap's; frames: all of the window's,
// own: its own power per band over all of them (the frame records'). Returns how many had them.
uint32_t Analyzer::afterSums (const Part& part, int64_t from, int64_t to, double (*sums)[10], uint32_t& frames, double* own) const
{
    for (int b = 0; b < kBands; ++b)
    {
        own[b] = 0.0;
        for (int x = 0; x < kAfterValues; ++x)
            sums[b][x] = 0.0;
    }
    frames = 0;
    if (part.afterHas.size () != static_cast<size_t> (kFramesKept))
        return 0;
    const uint64_t hi = part.frameCount, oldest = std::max (hi - std::min<uint64_t> (hi, kFramesKept), part.framesFrom);
    uint32_t with = 0;
    for (uint64_t i = hi; i > oldest; --i)
    {
        const size_t k = static_cast<size_t> ((i - 1) % kFramesKept);
        if (part.frames[k].running < from)
            break;
        if (part.frames[k].running + static_cast<int64_t> (part.frames[k].size) > to)
            continue; // newer than the window
        ++frames;
        for (int b = 0; b < kBands; ++b)
            own[b] += part.frames[k].bands[b].pL + part.frames[k].bands[b].pR;
        if (!part.afterHas[k])
            continue;
        ++with;
        const float* v = part.afterBand.data () + k * kBands * kAfterValues;
        for (int b = 0; b < kBands; ++b)
            for (int x = 0; x < kAfterValues; ++x)
                sums[b][x] += v[b * kAfterValues + x];
    }
    return with;
}

// Whether a Node holds the whole mix, once a second: the share of the mix's power coherent with it
// per bin (the lag's sums, about 4 s), with two other parts of some level sounding.
void Analyzer::lookAfter (uint32_t index, Part& part)
{
    if (role_[index] != 0 || index == tap_)
    {
        part.looksAfter = false;
        return;
    }
    if ((steps_ + index) % 20 != 0 || part.powerMix.empty ())
        return;
    double coherent = 0.0, mix = 0.0;
    for (size_t k = 0; k < part.powerMix.size (); ++k)
    {
        mix += part.powerMix[k];
        if (part.powerNode[k] > 0.0)
            coherent += (part.crossRe[k] * part.crossRe[k] + part.crossIm[k] * part.crossIm[k]) / part.powerNode[k];
    }
    part.coherent = mix > 0.0 ? coherent / mix : 0.0;
    int others = 0;
    for (uint32_t j = 1; j < kSlotCount; ++j)
    {
        const Part* p = parts_[j].get ();
        if (j != index && j != tap_ && p && p->inEstimate && !p->looksAfter && !p->silentNow && p->ownZ >= kLooksAfterOthersDb && p->coherent < kLooksAfterCoherence)
            ++others;
    }
    part.looksAfter = part.looksAfter ? part.coherent >= kLooksAfterLetGo : part.coherent >= kLooksAfterCoherence && others >= kLooksAfterOthers;
}


// Hearing's components for frames of this shape: below 500 Hz every bin its own, above it the bins
// of each half Cam (from 500 Hz) within a band (records.h, whose gains the Estimated layer takes)
// together, at their mean frequency. Allocates.
void Analyzer::hearingLayout (double sampleRate, uint32_t size, uint32_t first, uint32_t bins)
{
    HearingLayout& h = hearing_;
    h.sampleRate = sampleRate;
    h.size = size;
    h.first = first;
    h.bins = bins;
    ++h.serial;
    h.compOf.assign (2 * static_cast<size_t> (bins), -1);
    h.hz.clear ();
    h.band.clear ();
    std::vector<int> members;
    const double camFrom = Hearing::camOf (kHearingSingleBelowHz);
    long lastKey = -1;
    int lastBand = -1;
    for (uint32_t j = 0; j < 2 * bins; ++j)
    {
        const double f = static_cast<double> (first + j) * sampleRate / size;
        if (f < kBandEdgesHz[0] || f >= kBandEdgesHz[kBands])
            continue;
        int b = kBands - 1;
        while (b > 0 && f < kBandEdgesHz[b])
            --b;
        const bool single = f < kHearingSingleBelowHz;
        const long key = single ? -1 : static_cast<long> (std::floor ((Hearing::camOf (f) - camFrom) / kHearingGroupCams));
        if (single || key != lastKey || b != lastBand)
        {
            h.hz.push_back (0.0);
            h.band.push_back (b);
            members.push_back (0);
        }
        lastKey = key;
        lastBand = b;
        const size_t c = h.hz.size () - 1;
        h.hz[c] += f;
        ++members[c];
        h.compOf[j] = static_cast<int> (c);
    }
    for (size_t c = 0; c < h.hz.size (); ++c)
        h.hz[c] /= members[c];
    // each half's sent bins by component: the even half's i-th is bin first + 2 i, the other's one more
    for (uint32_t half = 0; half < 2; ++half)
    {
        h.sentFrom[half].assign (h.hz.size (), 0);
        h.sentTo[half].assign (h.hz.size (), 0);
        for (uint32_t i = 0; i < bins; ++i)
        {
            const int c = h.compOf[half + 2 * static_cast<size_t> (i)];
            if (c < 0)
                continue;
            if (h.sentTo[half][static_cast<size_t> (c)] == 0)
                h.sentFrom[half][static_cast<size_t> (c)] = static_cast<int> (i);
            h.sentTo[half][static_cast<size_t> (c)] = static_cast<int> (i) + 1;
        }
    }
    h.ear.setComponents (h.hz.data (), static_cast<int> (h.hz.size ()));
    const size_t comps = h.hz.size ();
    hearSums_.assign (4 * 2 * comps * 3, 0.0f); // own, after, own with after and own over after's window, per half
    hearPower_.assign (comps, 0.0);
    hearScratch_.assign (static_cast<size_t> (h.ear.scratchFloats ()), 0.0f);
}

// A frame's sent bins into its row of the part's components. The layout follows the Stage's
// frames (the first part's until the Stage has one); a part whose frames have another shape is
// not heard.
void Analyzer::hearFrame (uint32_t index, Part& part, const FrameRecord& f, uint32_t first)
{
    HearingLayout& h = hearing_;
    if (h.sampleRate != f.sampleRate || h.size != f.size || h.first != first || h.bins != f.binCount)
    {
        if (h.serial != 0 && index != 0)
            return;
        hearingLayout (f.sampleRate, f.size, first, f.binCount);
    }
    const size_t comps = h.hz.size ();
    const uint64_t at = part.frameCount - 1;
    if (part.hearSerial != h.serial)
    {
        part.hear.assign (static_cast<size_t> (kFramesKept) * comps * 3, 0.0f);
        part.hearSerial = h.serial;
        part.hearFrom = at;
    }
    float* row = part.hear.data () + static_cast<size_t> (at % kFramesKept) * comps * 3;
    const uint32_t half = std::min<uint32_t> (f.firstBin - first, 1);
    const int* from = h.sentFrom[half].data ();
    const int* to = h.sentTo[half].data ();
    for (size_t c = 0; c < comps; ++c)
    {
        float pl = 0.0f, pr = 0.0f, cx = 0.0f;
        for (int i = from[c]; i < to[c]; ++i)
        {
            const float* x = f.bins[i];
            pl += x[0] * x[0] + x[1] * x[1];
            pr += x[2] * x[2] + x[3] * x[3];
            cx += x[0] * x[2] + x[1] * x[3];
        }
        row[3 * c] = pl;
        row[3 * c + 1] = pr;
        row[3 * c + 2] = cx;
    }
}

// A part's components over its long window (as fill left it), as power at the listener with both
// sides summed (core/hearing): its own, or as the mix has it through the estimate's filters for
// estimate part e (-1: its own). Each half of the bins is taken over its own frames, so a window
// needs a frame of each.
bool Analyzer::hearingPowers (const Part& part, int e, std::vector<double>& power)
{
    const HearingLayout& h = hearing_;
    if (h.serial == 0 || part.hearSerial != h.serial || part.frameCount == 0)
        return false;
    const uint64_t hi = part.framesTo, newest = part.frameCount, kept = newest - std::min<uint64_t> (newest, kFramesKept);
    const uint64_t lo = std::max ({part.longSums.lo, part.hearFrom, kept});
    if (lo >= hi)
        return false;
    const size_t comps = h.hz.size (), stride = comps * 3;
    std::fill (hearSums_.begin (), hearSums_.end (), 0.0f);
    // after the master's processing: the frames that came with the tap's, and the part's own sums
    // on those frames, to set them to all the window's. That window ends at the moment the tap has
    // reached (afterEnd: the tap's frames come late), and holds as many.
    bool after = e >= 0 && tap_ != kSceneNoSlot && est_.tapOn () && part.afterSerial == h.serial && part.hopCount > 0 &&
                 part.afterHas.size () == static_cast<size_t> (kFramesKept) && part.hearAfter.size () == static_cast<size_t> (kFramesKept) * stride;
    uint64_t afterLo = 0, afterHi = newest;
    if (after)
    {
        const int64_t to = afterEnd (part);
        after = to >= 0;
        const uint64_t oldest = std::max ({part.hearFrom, part.framesFrom, kept});
        while (after && afterHi > oldest)
        {
            const FrameLite& f = part.frames[static_cast<size_t> ((afterHi - 1) % kFramesKept)];
            if (f.running + static_cast<int64_t> (f.size) <= to)
                break;
            --afterHi;
        }
        afterLo = afterHi - std::min (hi - lo, afterHi - std::min (afterHi, oldest));
    }
    uint32_t count[2] = {0, 0}, with[2] = {0, 0}, afterCount[2] = {0, 0};
    for (uint64_t i = lo; i < hi; ++i)
    {
        const size_t at = static_cast<size_t> (i % kFramesKept);
        const int half = (part.frames[at].flags & kFlagOtherHalf) ? 1 : 0;
        ++count[half];
        const float* row = part.hear.data () + at * stride;
        float* sum = hearSums_.data () + static_cast<size_t> (half) * stride;
        for (size_t k = 0; k < stride; ++k)
            sum[k] += row[k];
    }
    for (uint64_t i = afterLo; after && i < afterHi; ++i)
    {
        const size_t at = static_cast<size_t> (i % kFramesKept);
        const int half = (part.frames[at].flags & kFlagOtherHalf) ? 1 : 0;
        ++afterCount[half];
        const float* row = part.hear.data () + at * stride;
        float* sx = hearSums_.data () + (6 + static_cast<size_t> (half)) * stride;
        for (size_t k = 0; k < stride; ++k)
            sx[k] += row[k];
        if (!part.afterHas[at])
            continue;
        ++with[half];
        const float* ra = part.hearAfter.data () + at * stride;
        float* sa = hearSums_.data () + (2 + static_cast<size_t> (half)) * stride;
        float* so = hearSums_.data () + (4 + static_cast<size_t> (half)) * stride;
        for (size_t k = 0; k < stride; ++k)
        {
            sa[k] += ra[k];
            so[k] += row[k];
        }
    }
    if (count[0] == 0 || count[1] == 0)
        return false;
    after = after && with[0] > 0 && with[1] > 0 && with[0] >= kTapAfterShare * afterCount[0] && with[1] >= kTapAfterShare * afterCount[1];
    // a Hann frame's one-sided power sum S is a mean square of 16 S / (3 N^2)
    const double unit = Hearing::powerAt (16.0 / (3.0 * static_cast<double> (h.size) * h.size), listeningDb_);
    const double w0 = unit / count[0], w1 = unit / count[1];
    const float* s0 = hearSums_.data ();
    const float* s1 = s0 + stride;
    power.resize (comps);
    for (size_t c = 0; c < comps; ++c)
    {
        const double pl = s0[3 * c] * w0 + s1[3 * c] * w1;
        const double pr = s0[3 * c + 1] * w0 + s1[3 * c + 1] * w1;
        const double cx = s0[3 * c + 2] * w0 + s1[3 * c + 2] * w1;
        double p = pl + pr;
        bool done = false;
        if (after)
        {
            // each half's sums after the processing, set to all the frames of their window (the
            // one that ends with the tap's) by the part's own, as a mean over those frames
            double q = 0.0;
            for (int half = 0; half < 2 && q >= 0.0; ++half)
            {
                const float* sa = hearSums_.data () + (2 + static_cast<size_t> (half)) * stride;
                const float* so = hearSums_.data () + (4 + static_cast<size_t> (half)) * stride;
                const float* sw = hearSums_.data () + (6 + static_cast<size_t> (half)) * stride;
                const double ownWith = static_cast<double> (so[3 * c]) + so[3 * c + 1], ownAll = static_cast<double> (sw[3 * c]) + sw[3 * c + 1];
                if (ownWith > 0.0)
                    q += unit / afterCount[half] * (static_cast<double> (sa[3 * c]) + sa[3 * c + 1]) * ownAll / ownWith;
                else if (ownAll > 0.0)
                    q = -1.0; // it sounded only in frames without the tap's: as before the processing
            }
            if (q >= 0.0)
            {
                p = q;
                done = true;
            }
        }
        if (e >= 0 && !done)
        {
            const int b = h.band[c];
            p = 0.0;
            for (int side = 0; side < 2; ++side)
            {
                double pw[3];
                est_.power (e, side, b, pw);
                p += pw[0] * pl + pw[1] * pr + 2.0 * pw[2] * cx;
            }
        }
        power[c] = std::max (p, 0.0);
    }
    return true;
}

// What the ear hears of a part on its own, on its turn: an Estimated part at its level in the mix
// (through the estimate's filters), any other part (and the mix) at its own level; nothing masking it.
void Analyzer::hear (uint32_t index, Part& part, const ScenePart& out)
{
    const int e = index != 0 && (out.flags & kSceneEstimated) ? est_.find (index) : -1;
    const bool bySound = (out.flags & kSceneBySound) != 0;
    if (!(bySound ? soundPowers (static_cast<int> (index), &part, hearPower_) : hearingPowers (part, e, hearPower_)))
    {
        part.heard = Hearing::Heard {};
        return;
    }
    part.heard = heardOf (hearPower_);
}

Hearing::Heard Analyzer::heardOf (const std::vector<double>& power)
{
    hearing_.ear.excitation (power.data (), hearScratch_.data (), hearE_.data ());
    Hearing::specificLoudness (hearE_.data (), hearN_.data ());
    return Hearing::summarise (hearN_.data (), hearN_.data ());
}

bool Analyzer::soundPowers (int slot, const Part* part, std::vector<double>& power)
{
    const HearingLayout& h = hearing_;
    const SoundScene::Seen* seen = sound_ ? sound_->seen (slot) : nullptr;
    if (h.serial == 0 || !seen)
        return false;
    const std::vector<double>& hz = sound_->hz ();
    const size_t comps = h.hz.size ();
    if (soundSerial_ != h.serial || soundHz_ != hz)
    {
        // each component's band is the one whose middle is nearest, as an interval
        soundSerial_ = h.serial;
        soundHz_ = hz;
        soundBandOf_.assign (comps, 0);
        for (size_t c = 0; c < comps; ++c)
            for (size_t q = 1; q < hz.size (); ++q)
                if (std::fabs (std::log (h.hz[c] / hz[q])) < std::fabs (std::log (h.hz[c] / hz[static_cast<size_t> (soundBandOf_[c])])))
                    soundBandOf_[c] = static_cast<int> (q);
    }
    if (!part || !hearingPowers (*part, -1, power))
        power.assign (comps, 0.0);
    soundOwn_.assign (hz.size () * 2, 0.0); // its own power in each band, and how many components are there
    for (size_t c = 0; c < comps; ++c)
    {
        soundOwn_[2 * static_cast<size_t> (soundBandOf_[c])] += power[c];
        soundOwn_[2 * static_cast<size_t> (soundBandOf_[c]) + 1] += 1.0;
    }
    const double size = static_cast<double> (sound_->frame ());
    const double unit = Hearing::powerAt (16.0 / (3.0 * size * size), listeningDb_);
    for (size_t c = 0; c < comps; ++c)
    {
        const size_t q = static_cast<size_t> (soundBandOf_[c]);
        const double all = unit * seen->bands[q], own = soundOwn_[2 * q];
        power[c] = own > 0.0 ? power[c] / own * all : all / std::max (soundOwn_[2 * q + 1], 1.0);
    }
    return true;
}

void Analyzer::putHearing (ScenePart& out, const Hearing::Heard& h) const noexcept
{
    out.hy = static_cast<float> (h.centreHz);
    out.hyLow = static_cast<float> (h.lowHz);
    out.hyHigh = static_cast<float> (h.highHz);
    out.sone = static_cast<float> (h.sone);
    for (int b = 0; b < kSceneOctaves; ++b)
        out.octave[b] = h.octave[static_cast<size_t> (b)];
}

// The part the Stage's window points at, from the header: another part, another instance of it or
// another layout of Hearing's components starts its sums afresh.
void Analyzer::maskingFocus ()
{
    const uint32_t f = link_.header ().focus.load (std::memory_order_relaxed);
    const uint32_t slot = f >= 1 && f <= kSlotCount ? f - 1 : kSceneNoSlot;
    const uint64_t generation = slot != kSceneNoSlot && parts_[slot] ? parts_[slot]->generation : 0;
    if (slot != focus_ || generation != focusGeneration_ || maskSerial_ != hearing_.serial)
    {
        focus_ = slot;
        focusGeneration_ = generation;
        maskingStart ();
    }
}

// The focus's sums afresh, in the layout of Hearing's components as it stands: its values are not
// ready until it has sounded again for a few frames of each half. Allocates.
void Analyzer::maskingStart ()
{
    const HearingLayout& h = hearing_;
    maskSerial_ = h.serial;
    const size_t bins = 2 * static_cast<size_t> (h.bins);
    maskSums_.assign (bins * kMaskValues, 0.0);
    coverStride_ = (h.bins + 3) / 4 * 4;
    maskMono_.assign (2 * static_cast<size_t> (coverStride_), 0.0f);
    for (int half = 0; half < 2; ++half)
    {
        maskW_[half] = maskW2_[half] = 0.0;
        maskFrames_[half] = 0;
    }
    for (std::vector<float>& c : coverSums_)
        c.clear ();
    // per bin, the even half's then the other's: its band, from its component (none: not heard)
    binBand_.assign (bins, -1);
    for (uint32_t half = 0; half < 2 && h.serial != 0; ++half)
        for (uint32_t i = 0; i < h.bins; ++i)
        {
            const int c = h.compOf[half + 2 * static_cast<size_t> (i)];
            binBand_[half * h.bins + i] = c < 0 ? -1 : h.band[static_cast<size_t> (c)];
        }
    compOctave_.resize (h.hz.size ());
    for (size_t c = 0; c < h.hz.size (); ++c)
        compOctave_[c] = octaveOf (h.hz[c]);
    coverOn_.fill (1);
    coverRunsMake ();
    masking_ = emptyMasking (focus_);
}

// The bins the covers' sums are kept for, those heard in the octave bands now on, as runs of bins
// in one band each. Allocates.
void Analyzer::coverRunsMake ()
{
    const HearingLayout& h = hearing_;
    for (uint32_t half = 0; half < 2; ++half)
    {
        std::vector<CoverRun>& runs = coverRuns_[half];
        runs.clear ();
        for (uint32_t i = 0; i < h.bins && h.serial != 0; ++i)
        {
            const int c = h.compOf[half + 2 * static_cast<size_t> (i)];
            if (c < 0 || !coverOn_[static_cast<size_t> (compOctave_[static_cast<size_t> (c)])])
                continue;
            const int b = binBand_[half * h.bins + i];
            if (!runs.empty () && runs.back ().to == i && runs.back ().band == b)
                ++runs.back ().to;
            else
                runs.push_back ({i, i + 1, b});
        }
    }
}

// A frame of the mix with the focus's frame of the same moment into its sums, and with each other
// part's in the solve into that part's; with forgetting over the long window. Each frame weighs as
// much as the focus's own power in it: the part is masked at the moments it sounds, as loud as it
// is then (a drum's hits, not the long average its gaps thin out); frames of its silence weigh nothing.
void Analyzer::maskFrame (const float* const* feed, const float* mix, int half)
{
    const float* x = feed[focusE_];
    if (!x)
        return;
    const uint32_t bins = hearing_.bins;
    const size_t base = static_cast<size_t> (half) * bins;
    const int* band = binBand_.data () + base;
    double weight = 0.0;
    for (uint32_t i = 0; i < bins; ++i)
        if (band[i] >= 0)
        {
            const float* y = x + 4 * static_cast<size_t> (i);
            weight += static_cast<double> (y[0]) * y[0] + static_cast<double> (y[1]) * y[1] + static_cast<double> (y[2]) * y[2] +
                      static_cast<double> (y[3]) * y[3];
        }
    if (!(weight > 0.0))
        return;
    const double lam = maskForget_;
    maskW_[half] = lam * maskW_[half] + weight;
    maskW2_[half] = lam * lam * maskW2_[half] + weight * weight;
    ++maskFrames_[half];
    double* s = maskSums_.data () + base * kMaskValues;
    float* const monoRe = maskMono_.data (); // this half's bins
    float* const monoIm = monoRe + coverStride_;
    for (uint32_t i = 0; i < bins; ++i, s += kMaskValues)
    {
        const double lr = x[4 * i], li = x[4 * i + 1], rr = x[4 * i + 2], ri = x[4 * i + 3];
        monoRe[i] = static_cast<float> (lr + rr);
        monoIm[i] = static_cast<float> (li + ri);
        if (band[i] < 0)
            continue;
        const float* m = mix + 4 * static_cast<size_t> (i);
        const double ar = m[0], ai = m[1], br = m[2], bi = m[3]; // the mix's left and right
        // conj (u) v = u.re v.re + u.im v.im + i (u.re v.im - u.im v.re)
        const double v[kMaskValues] = {lr * lr + li * li,
                                       rr * rr + ri * ri,
                                       lr * rr + li * ri,
                                       lr * ri - li * rr,
                                       lr * ar + li * ai,
                                       lr * ai - li * ar,
                                       rr * ar + ri * ai,
                                       rr * ai - ri * ar,
                                       lr * br + li * bi,
                                       lr * bi - li * br,
                                       rr * br + ri * bi,
                                       rr * bi - ri * br,
                                       ar * ar + ai * ai,
                                       br * br + bi * bi,
                                       (lr + rr) * (lr + rr) + (li + ri) * (li + ri)};
        for (int k = 0; k < kMaskValues; ++k)
            s[k] = lam * s[k] + weight * v[k];
    }

    const float lf = static_cast<float> (lam), wf = static_cast<float> (weight);
    const int n = est_.parts ();
    for (int e = 0; e < n; ++e)
    {
        const uint32_t key = est_.key (e);
        if (coverE_[key] != e)
            continue;
        float* const c0 = coverSums_[key].data () + static_cast<size_t> (half) * kCoverValues * coverStride_;
        float* const c1 = c0 + coverStride_;
        float* const c2 = c1 + coverStride_;
        float* const c3 = c2 + coverStride_;
        const float* q = feed[e];
        if (!q)
        {
            for (const CoverRun& r : coverRuns_[half])
                for (uint32_t i = r.from; i < r.to; ++i)
                {
                    c0[i] *= lf;
                    c1[i] *= lf;
                    c2[i] *= lf;
                    c3[i] *= lf;
                }
            continue;
        }
        const float* af = tap_ != kSceneNoSlot ? est_.after (e) : nullptr;
        if (af)
        {
            // its power after the master's processing, per bin
            for (const CoverRun& r : coverRuns_[half])
                for (uint32_t i = r.from; i < r.to; ++i)
                {
                    const float* y = q + 4 * static_cast<size_t> (i);
                    const float pr = monoRe[i], pi = monoIm[i];
                    const float qr = y[0] + y[2], qi = y[1] + y[3];
                    c0[i] = lf * c0[i] + wf * (pr * qr + pi * qi);
                    c1[i] = lf * c1[i] + wf * (pr * qi - pi * qr);
                    c2[i] = lf * c2[i] + wf * (qr * qr + qi * qi);
                    c3[i] = lf * c3[i] + wf * (af[3 * i] + af[3 * i + 1]);
                }
            continue;
        }
        const float* g = coverPowers_[key].data ();
        for (const CoverRun& r : coverRuns_[half])
        {
            const float* gb = g + 4 * r.band; // its power in the mix from its left, its right, their cross
            uint32_t i = r.from;
#if MIXDOME_PAIR_SSE2
            const __m128 pL = _mm_set1_ps (gb[0]), pR = _mm_set1_ps (gb[1]), pC = _mm_set1_ps (2.0f * gb[2]);
            const __m128 keep = _mm_set1_ps (lf), by = _mm_set1_ps (wf);
            for (; i + 4 <= r.to; i += 4)
            {
                // four bins, each Re L, Im L, Re R, Im R, turned into each of those for the four
                __m128 lr = _mm_loadu_ps (q + 4 * static_cast<size_t> (i)), li = _mm_loadu_ps (q + 4 * static_cast<size_t> (i) + 4);
                __m128 rr = _mm_loadu_ps (q + 4 * static_cast<size_t> (i) + 8), ri = _mm_loadu_ps (q + 4 * static_cast<size_t> (i) + 12);
                _MM_TRANSPOSE4_PS (lr, li, rr, ri);
                const __m128 pr = _mm_loadu_ps (monoRe + i), pi = _mm_loadu_ps (monoIm + i);
                const __m128 qr = _mm_add_ps (lr, rr), qi = _mm_add_ps (li, ri);
                const __m128 v0 = _mm_add_ps (_mm_mul_ps (pr, qr), _mm_mul_ps (pi, qi));
                const __m128 v1 = _mm_sub_ps (_mm_mul_ps (pr, qi), _mm_mul_ps (pi, qr));
                const __m128 v2 = _mm_add_ps (_mm_mul_ps (qr, qr), _mm_mul_ps (qi, qi));
                const __m128 ll = _mm_add_ps (_mm_mul_ps (lr, lr), _mm_mul_ps (li, li)), rr2 = _mm_add_ps (_mm_mul_ps (rr, rr), _mm_mul_ps (ri, ri));
                const __m128 lrc = _mm_add_ps (_mm_mul_ps (lr, rr), _mm_mul_ps (li, ri));
                const __m128 v3 = _mm_add_ps (_mm_add_ps (_mm_mul_ps (pL, ll), _mm_mul_ps (pR, rr2)), _mm_mul_ps (pC, lrc));
                _mm_storeu_ps (c0 + i, _mm_add_ps (_mm_mul_ps (keep, _mm_loadu_ps (c0 + i)), _mm_mul_ps (by, v0)));
                _mm_storeu_ps (c1 + i, _mm_add_ps (_mm_mul_ps (keep, _mm_loadu_ps (c1 + i)), _mm_mul_ps (by, v1)));
                _mm_storeu_ps (c2 + i, _mm_add_ps (_mm_mul_ps (keep, _mm_loadu_ps (c2 + i)), _mm_mul_ps (by, v2)));
                _mm_storeu_ps (c3 + i, _mm_add_ps (_mm_mul_ps (keep, _mm_loadu_ps (c3 + i)), _mm_mul_ps (by, v3)));
            }
#endif
            for (; i < r.to; ++i)
            {
                const float* y = q + 4 * static_cast<size_t> (i);
                const float pr = monoRe[i], pi = monoIm[i];
                const float qr = y[0] + y[2], qi = y[1] + y[3];
                c0[i] = lf * c0[i] + wf * (pr * qr + pi * qi);
                c1[i] = lf * c1[i] + wf * (pr * qi - pi * qr);
                c2[i] = lf * c2[i] + wf * (qr * qr + qi * qi);
                c3[i] = lf * c3[i] + wf * (gb[0] * (y[0] * y[0] + y[1] * y[1]) + gb[1] * (y[2] * y[2] + y[3] * y[3]) +
                                           2.0f * gb[2] * (y[0] * y[2] + y[1] * y[3]));
            }
        }
    }
}

// The focus's loudness within the rest when its level is moved by db (Hearing's partial loudness)
double Analyzer::heardAt (double db)
{
    const double g = std::pow (10.0, db / 10.0);
    for (size_t c = 0; c < maskT_.size (); ++c)
    {
        maskSig_[c] = maskT_[c] * g;
        maskTot_[c] = maskSig_[c] + maskR_[c];
    }
    hearing_.ear.excitation (maskSig_.data (), hearScratch_.data (), maskES_.data ());
    hearing_.ear.excitation (maskTot_.data (), hearScratch_.data (), maskETot_.data ());
    Hearing::partialSpecificLoudness (maskES_.data (), maskETot_.data (), maskN_.data ());
    return Hearing::loudness (maskN_.data ());
}

// The focus's masking, four times a second: the part as the mix has it over the long window
// against the rest (its sums), per octave band, heard out, and the parts that cover it most.
void Analyzer::maskingWork ()
{
    if (focus_ == kSceneNoSlot)
    {
        masking_ = emptyMasking (focus_);
        return;
    }
    const Part* part = parts_[focus_].get ();
    const int e = focus_ != 0 && part ? est_.find (focus_) : -1;
    SceneMasking m = emptyMasking (focus_);
    if (e < 0)
    {
        m.flags = kMaskingNoPlace; // the mix itself, or a part whose frames are not the mix's shape
        masking_ = m;
        return;
    }
    const HearingLayout& h = hearing_;
    if (maskSerial_ == 0 || maskSerial_ != h.serial || maskFrames_[0] < kMaskingReadyFrames || maskFrames_[1] < kMaskingReadyFrames)
    {
        masking_ = m; // not ready: too few of its frames yet
        return;
    }
    const size_t comps = h.hz.size ();
    maskT_.assign (comps, 0.0);
    maskR_.assign (comps, 0.0);
    maskSig_.resize (comps);
    maskTot_.resize (comps);
    const double unit = Hearing::powerAt (16.0 / (3.0 * static_cast<double> (h.size) * h.size), listeningDb_);

    // Per bin, each side of the mix split by its fit on the focus's two channels: the fit is the focus
    // as the mix has it, with all that goes with it (its other microphones, its doubles, the buses it
    // goes through), the remainder the rest. The fit is held, by 1e-3 of the focus's power in the bin
    // and kMaskHold of its mean power over the bins, so that where the focus has next to nothing it
    // takes next to nothing of the mix. Each the mean over the frames as weighed, set right for the
    // fit's degrees of freedom (one channel and as much of the other as is not the first's, less what
    // the hold takes) against the frames it had (as many as the weights' spread makes them): by
    // chance the fit takes that share of the rest with it, given back here. The focus's share is summed
    // per component as found, chance taking from it as often as adding, and only the sum kept at 0 or over.
    double restOctave[kSceneOctaves] = {};
    for (uint32_t half = 0; half < 2; ++half)
    {
        const double w = maskW_[half];
        const double neff = maskW2_[half] > 0.0 ? w * w / maskW2_[half] : 0.0;
        const double* s = maskSums_.data () + static_cast<size_t> (half) * h.bins * kMaskValues;
        double mean = 0.0;
        int heard = 0;
        for (uint32_t i = 0; i < h.bins; ++i)
            if (h.compOf[half + 2 * static_cast<size_t> (i)] >= 0)
            {
                mean += s[static_cast<size_t> (i) * kMaskValues] + s[static_cast<size_t> (i) * kMaskValues + 1];
                ++heard;
            }
        const double floor = heard > 0 ? kMaskHold * mean / heard : 0.0;
        for (uint32_t i = 0; i < h.bins; ++i, s += kMaskValues)
        {
            const int c = h.compOf[half + 2 * static_cast<size_t> (i)];
            if (c < 0 || !(w > 0.0))
                continue;
            const double own = s[0] + s[1];
            const double hold = 1e-3 * own + floor;
            const double a00 = s[0] + hold, a11 = s[1] + hold;
            const double cr = s[2], ci = s[3];
            const double det = a00 * a11 - (cr * cr + ci * ci);
            double resid = 0.0, fitted = 0.0;
            for (int side = 0; side < 2; ++side)
            {
                const double* b = s + 4 + 4 * side;
                const double b0r = b[0], b0i = b[1], b1r = b[2], b1i = b[3];
                double fit = 0.0;
                if (det > 0.0)
                {
                    // conj (b0) a01 b1, its real part
                    const double tr = b0r * cr + b0i * ci, ti = b0r * ci - b0i * cr;
                    fit = (a11 * (b0r * b0r + b0i * b0i) + a00 * (b1r * b1r + b1i * b1i) - 2.0 * (tr * b1r - ti * b1i)) / det;
                }
                fit = std::clamp (fit, 0.0, s[12 + side]);
                resid += s[12 + side] - fit;
                fitted += fit;
            }
            double dof = 0.0;
            if (s[0] > 0.0 && s[1] > 0.0)
                dof = 2.0 - std::min ((cr * cr + ci * ci) / (s[0] * s[1]), 1.0);
            else if (s[0] > 0.0 || s[1] > 0.0)
                dof = 1.0;
            dof *= own > 0.0 ? own / (own + 2.0 * hold) : 0.0;
            const double chance = neff > 0.0 ? std::min (dof / neff, 0.5) : 0.0;
            const double r = resid / w / (1.0 - chance);
            maskR_[static_cast<size_t> (c)] += r * unit;
            maskT_[static_cast<size_t> (c)] += (fitted / w - r * chance) * unit;
            restOctave[compOctave_[static_cast<size_t> (c)]] += r;
        }
    }

    // Per octave band: how far it stands over the threshold the rest sets, and its own loudness
    for (size_t c = 0; c < comps; ++c)
    {
        maskT_[c] = std::max (maskT_[c], 0.0);
        maskTot_[c] = maskT_[c] + maskR_[c];
    }
    hearing_.ear.excitation (maskT_.data (), hearScratch_.data (), maskES_.data ());
    hearing_.ear.excitation (maskTot_.data (), hearScratch_.data (), maskETot_.data ());
    Hearing::octaveMargins (maskES_.data (), maskETot_.data (), m.marginDb);
    // and its loudness alone and within the rest: what the rest takes of it, per octave band
    std::array<double, Hearing::kGrid> within {};
    Hearing::specificLoudness (maskES_.data (), maskN_.data ());
    Hearing::partialSpecificLoudness (maskES_.data (), maskETot_.data (), within.data ());
    const Hearing::Heard heard = Hearing::summarise (within.data (), maskN_.data ());

    // Heard out: the level, within kHeardOutRangeDb of its own, where its partial loudness reaches
    // the criterion, as a margin over the listeners'. Found by false position on the logarithm of
    // that loudness (the Illinois way), from a range about the level its largest margin points to,
    // widened to the whole when the level is not in it.
    float largest = kSceneNoMargin;
    for (const float g : m.marginDb)
        largest = std::max (largest, g);
    const double guess = largest > kSceneNoMargin ? std::clamp (-static_cast<double> (largest), -kHeardOutRangeDb, kHeardOutRangeDb) : 0.0;
    auto over = [this] (double db) { return std::log10 (std::max (heardAt (db), 1e-12) / kHeardOutCriterionSone); };
    double lo = std::max (guess - kHeardOutFirstDb, -kHeardOutRangeDb), hi = std::min (guess + kHeardOutFirstDb, kHeardOutRangeDb);
    double fLo = over (lo), fHi = over (hi);
    if (fLo >= 0.0 && lo > -kHeardOutRangeDb)
    {
        hi = lo;
        fHi = fLo;
        lo = -kHeardOutRangeDb;
        fLo = over (lo);
    }
    else if (fHi < 0.0 && hi < kHeardOutRangeDb)
    {
        lo = hi;
        fLo = fHi;
        hi = kHeardOutRangeDb;
        fHi = over (hi);
    }
    if (fHi >= 0.0)
    {
        double at = hi;
        if (fLo >= 0.0)
            at = lo; // heard even at the range's foot
        else
            for (int k = 0, side = 0; k < kHeardOutSteps && hi - lo > kHeardOutCloseDb; ++k)
            {
                at = (lo * fHi - hi * fLo) / (fHi - fLo);
                const double f = over (at);
                if (std::abs (f) < 1e-4)
                    break;
                if (f >= 0.0)
                {
                    hi = at;
                    fHi = f;
                    if (side > 0)
                        fLo *= 0.5;
                    side = 1;
                }
                else
                {
                    lo = at;
                    fLo = f;
                    if (side < 0)
                        fHi *= 0.5;
                    side = -1;
                }
            }
        m.heardOutDb = static_cast<float> (-at - kHeardOutListenerDb);
    }

    // The covers' sums are kept from now on in the bands where the focus has something to hear (a
    // band coming in starts from nothing)
    std::array<uint8_t, kSceneOctaves> on {};
    for (int o = 0; o < kSceneOctaves; ++o)
        on[static_cast<size_t> (o)] = m.marginDb[o] != kSceneNoMargin ? 1 : 0;
    if (on != coverOn_)
    {
        for (uint32_t half = 0; half < 2; ++half)
            for (uint32_t i = 0; i < h.bins; ++i)
            {
                const int c = h.compOf[half + 2 * static_cast<size_t> (i)];
                const size_t o = c < 0 ? 0 : static_cast<size_t> (compOctave_[static_cast<size_t> (c)]);
                if (c < 0 || !on[o] || coverOn_[o])
                    continue;
                for (std::vector<float>& sums : coverSums_)
                    if (!sums.empty ())
                        for (int k = 0; k < kCoverValues; ++k)
                            sums[(static_cast<size_t> (half) * kCoverValues + static_cast<size_t> (k)) * coverStride_ + i] = 0.0f;
            }
        coverOn_ = on;
        coverRunsMake ();
    }

    // Covers: each part's power in the mix less what of it is coherent with the focus, against the
    // rest, per octave band, weighted by the loudness the rest takes of the focus there
    double weight[kSceneOctaves] = {}, weights = 0.0;
    for (int o = 0; o < kSceneOctaves; ++o)
        if (m.marginDb[o] != kSceneNoMargin && restOctave[o] > 0.0)
        {
            const size_t b = static_cast<size_t> (o);
            weight[o] = std::max (static_cast<double> (heard.octaveAlone[b]) - heard.octave[b], 0.0);
            weights += weight[o];
        }
    struct Cover
    {
        double share;
        uint32_t slot;
        bool with;
    };
    std::array<Cover, kSceneCovers> best {};
    for (Cover& b : best)
        b = {0.0, kSceneNoSlot, false};
    for (uint32_t k = 0; k < kSlotCount && weights > 0.0; ++k)
    {
        if (coverE_[k] < 0 || !estimatedNow_[k] || coverSums_[k].empty ())
            continue;
        double covering[kSceneOctaves] = {}, going[kSceneOctaves] = {}, all[kSceneOctaves] = {};
        for (uint32_t half = 0; half < 2; ++half)
        {
            const double w = maskW_[half];
            const double* ss = maskSums_.data () + static_cast<size_t> (half) * h.bins * kMaskValues;
            const float* c0 = coverSums_[k].data () + static_cast<size_t> (half) * kCoverValues * coverStride_;
            const float* c1 = c0 + coverStride_;
            const float* c2 = c1 + coverStride_;
            const float* c3 = c2 + coverStride_;
            for (const CoverRun& r : coverRuns_[half])
                for (uint32_t i = r.from; i < r.to; ++i)
                {
                    if (!(c3[i] > 0.0f))
                        continue;
                    const double pp = ss[static_cast<size_t> (i) * kMaskValues + 14], qq = c2[i];
                    const double cross = static_cast<double> (c0[i]) * c0[i] + static_cast<double> (c1[i]) * c1[i];
                    const double coh = pp > 0.0 && qq > 0.0 ? std::min (cross / (pp * qq), 1.0) : 0.0;
                    const size_t o = static_cast<size_t> (compOctave_[static_cast<size_t> (h.compOf[half + 2 * static_cast<size_t> (i)])]);
                    covering[o] += c3[i] * (1.0 - coh) / w;
                    going[o] += c3[i] * coh;
                    all[o] += c3[i];
                }
        }
        double score = 0.0, goes = 0.0;
        for (int o = 0; o < kSceneOctaves; ++o)
            if (weight[o] > 0.0)
            {
                score += weight[o] * std::min (covering[o] / restOctave[o], 1.0);
                goes += all[o] > 0.0 ? weight[o] * going[o] / all[o] : 0.0;
            }
        score /= weights;
        if (score > best[kSceneCovers - 1].share)
        {
            // said of a part much of whose sound goes with the focus (another microphone of the same
            // instrument, or one its bleed fills): only what of it does not go with it covers it
            best[kSceneCovers - 1] = {score, k, goes / weights >= kMaskingGoesWith};
            std::sort (best.begin (), best.end (), [] (const Cover& a, const Cover& b) { return a.share > b.share; });
        }
    }
    for (int i = 0; i < kSceneCovers; ++i)
    {
        const Cover& b = best[static_cast<size_t> (i)];
        if (b.share >= kMaskingCoverShown)
        {
            m.coverSlot[i] = b.slot;
            m.coverShare[i] = static_cast<float> (b.share);
            if (b.with)
                m.coverWith |= 1u << i;
        }
    }
    m.flags = kMaskingReady;
    masking_ = m;
}

} // namespace MixDome
