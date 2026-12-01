// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "analyzer.h"

#include "core/link/labels.h"
#include "core/link/os.h"
#include "core/link/scene_time.h"
#include "core/link/slot_io.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#if defined(_M_X64) || defined(__x86_64__)
#include <emmintrin.h>
#define MIXDOME_PAIR_SSE2 1
#endif

namespace MixDome {

namespace {

constexpr int kHopsKept = 64;      // 1.3 s of 20 ms hops: the slow response's 1 s
constexpr int kFramesKept = 80;    // 2.3 s at the most frames a second (35, core/measure): the slow response's 2 s
constexpr int kSpectraKept = 16;   // a Node may write up to 0.3 s before the Stage
constexpr int kStageSpectraKept = 24;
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
    return std::min (kSolveMicrosMostPerStep, kSolveMicrosPerStep * std::max (1.0, r * r));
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
    // count went back): the windows begin there at the earliest
    uint64_t framesFrom = 0;
    // the sums over the long window (the Own layer's and the Estimated layer's) and the short one
    // (the Estimated layer's X and width), and those of this step's long window
    WindowSums longSums, shortSums;
    BandSums longNow {};
    uint32_t longCount = 0;

    // the newest frames' sent bins, for the lag
    uint32_t bins = 0, firstBin = 0, size = 0; // firstBin: the even half's, the first at or above 20 Hz
    int kept = 0;
    std::vector<float> spectra;        // kept x bins x 4
    std::vector<int64_t> spectraAt;    // position of each, or INT64_MIN
    std::vector<uint8_t> spectraHalf;  // which half of the bins each holds (records.h)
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
    int64_t soundFrames = 0;           // its frames the estimate has had since it appeared or last forgot it
    int64_t lastSound = INT64_MIN;     // the mix's position at the last of them

    void forget ()
    {
        *this = Part {};
    }

    // The sums of the frames kept that began at `from` or later (in running samples), into out,
    // and how many they are.
    uint32_t window (WindowSums& w, int64_t from, BandSums& out) const
    {
        const uint64_t hi = frameCount, oldest = std::max (hi - std::min<uint64_t> (hi, kFramesKept), framesFrom);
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

    // The moment, in running samples, that the windows reach back from: the newest hop's end, or
    // the newest frame's when that frame began after it (the measurer started again, and its hops
    // from the new start have come in before its frames). Needs a hop.
    int64_t windowsNow () const noexcept
    {
        const HopLite& h = hops[(hopCount - 1) % kHopsKept];
        int64_t now = h.running + h.frames;
        if (frameCount > 0)
        {
            const FrameLite& f = frames[(frameCount - 1) % kFramesKept];
            if (f.running >= now)
                now = f.running + f.size;
        }
        return now;
    }

    // its spectrum of the frame at timeline position q, if it is still kept, and its half
    const float* spectrumAt (int64_t q, int& half) const noexcept
    {
        for (int i = 0; i < kept; ++i)
            if (spectraAt[static_cast<size_t> (i)] == q)
            {
                half = spectraHalf[static_cast<size_t> (i)];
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
    : link_ (link), parts_ (kSlotCount), gone_ (kSlotCount, 0), frame_ (std::make_unique<FrameRecord> ()), scene_ (std::make_unique<Scene> ()),
      estHas_ (kSlotCount, 0)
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
        // a host rendering: its records say nothing of what plays, and come faster than the Stage
        // reads them; the part is silent until a record of playing comes
        part.offline = (hop.flags & kFlagOffline) != 0;
        if (part.offline)
            continue;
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
        if (f.flags & kFlagOffline)
            continue; // a host rendering (above)
        if (part.frameCount > 0 && f.running < part.frames[(part.frameCount - 1) % kFramesKept].running)
            part.framesFrom = part.frameCount; // the measurer started again: the frames before are out of the windows
        FrameLite& lite = part.frames[part.frameCount++ % kFramesKept];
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
            part.kept = index == 0 ? kStageSpectraKept : kSpectraKept;
            part.spectra.assign (static_cast<size_t> (part.kept) * part.bins * 4, 0.0f);
            part.spectraAt.assign (static_cast<size_t> (part.kept), INT64_MIN);
            part.spectraHalf.assign (static_cast<size_t> (part.kept), 0);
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
            if (firstFrame)
            {
                // A part's first frame: its Node may hold an offset from a Stage before this one
                // (the Stage removed and added again). Its frames sit on that grid,
                // so the Stage starts from it; at 0 they would never meet a mix frame. A slot just
                // claimed holds 0 (link.cpp).
                if (index != 0)
                    part.offset = configOffset (s);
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
        part.paired[at] = 0;
        part.spectraStep[at] = steps_;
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
// samples, and once a steady one of 1).
void Analyzer::estimateLag (uint32_t index, Part& node)
{
    node.pairsSince = 0;
    const int n = static_cast<int> (node.size);
    const int m = n * kLagUpsample;
    if (fft_.size () != m)
    {
        if (!fft_.prepare (m))
            return;
        workRe_.assign (static_cast<size_t> (m), 0.0);
        workIm_.assign (static_cast<size_t> (m), 0.0);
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
    double top = -1e300, sum = 0.0;
    for (int t = -reach; t <= reach; ++t)
    {
        const double v = workRe_[static_cast<size_t> ((t + m) % m)];
        sum += std::fabs (v);
        if (v > top)
        {
            top = v;
            best = t;
        }
    }
    const double mean = sum / (2 * reach + 1);
    const double y0 = workRe_[static_cast<size_t> ((best - 1 + m) % m)], y2 = workRe_[static_cast<size_t> ((best + 1 + m) % m)];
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
    if (node.lagKnown && std::fabs (node.lag) >= kLagToMove)
    {
        const int64_t whole = static_cast<int64_t> (std::llround (node.lag));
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
        const HopLite& newest = part.hops[(part.hopCount - 1) % kHopsKept];
        now = part.windowsNow ();
        out.hopEnd = newest.position + newest.frames;
        if (newest.flags & kFlagFreeTimeline)
            out.flags |= kSceneFree;
        const uint64_t held = std::min<uint64_t> (part.hopCount, kHopsKept);
        for (uint64_t back = 0; back < held && have < want; ++back)
        {
            const HopLite& h = part.hops[(part.hopCount - 1 - back) % kHopsKept];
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
        // (windowsNow), since the measurer last started again
        const int64_t from = now - static_cast<int64_t> (std::llround (windows_.longSeconds * part.sampleRate));
        part.longCount = part.window (part.longSums, from, part.longNow);
        out.frames = part.longCount;
        if (out.frames > 0)
        {
            const FrameLite& f = part.frames[(part.frameCount - 1) % kFramesKept];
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

void Analyzer::step (double seconds)
{
    const auto began = std::chrono::steady_clock::now ();
    ++steps_;
    // the user's response setting, as the Stage's window last wrote it
    response_ = link_.header ().response.load (std::memory_order_relaxed);
    if (response_ != kResponseFast && response_ != kResponseSlow)
        response_ = kResponseNormal;
    windows_ = responseWindows (response_);

    const uint32_t me = Os::currentProcessId ();
    for (uint32_t i = 0; i < kSlotCount; ++i)
    {
        const Slot& s = link_.slot (i);
        bool live = s.owner.load (std::memory_order_acquire) != 0 && s.kind.load (std::memory_order_acquire) != kSlotNone;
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

    estimate ();

    Part* mix = parts_[0] && parts_[0]->known ? parts_[0].get () : nullptr;
    // the mix's own entry, once: every part's Z is against it
    ScenePart mixOwn {};
    if (mix)
        fill (mixOwn, 0, *mix, nullptr);
    Scene& scene = *scene_;
    scene.parts = 0;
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
        }
        ScenePart& out = scene.part[scene.parts++];
        if (i == 0 && mix)
            out = mixOwn; // filled above, from the same frames
        else
            fill (out, i, part, i == 0 || !mix ? nullptr : &mixOwn);
        if (i != 0 && estHas_[i])
            fillEstimated (out, i, part, mix ? &mixOwn : nullptr);
    }
    scene.solves = static_cast<uint64_t> (est_.solves ());
    scene.response = response_;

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
        solveWanted_ = false;
        rolesSeen_ = ~uint64_t (0);
    }

    // the parts: a new instance in a slot starts with no history
    bool added = false;
    for (uint32_t i = 1; i < kSlotCount; ++i)
    {
        Part* p = parts_[i].get ();
        const bool fits = p && p->known && p->bins == stage->bins && p->size == stage->size && p->firstBin == stage->firstBin;
        if (fits && !p->inEstimate)
        {
            if (estHas_[i])
                est_.remove (i);
            est_.add (i);
            estHas_[i] = 1;
            p->inEstimate = true;
            p->soundFrames = 0;
            p->lastSound = INT64_MIN;
            added = true;
        }
        else if (!fits && estHas_[i])
        {
            est_.remove (i);
            estHas_[i] = 0;
            if (p)
                p->inEstimate = false;
        }
    }

    // the roles the user set: a bus leaves the solve; a part or a return said so is never
    // taken for a bus; with nothing set, the analysis may find it is one
    const uint64_t labels = link_.header ().labelsSeq.load (std::memory_order_acquire);
    if (added || labels != rolesSeen_)
    {
        rolesSeen_ = labels;
        for (int e = 0; e < est_.parts (); ++e)
        {
            PartSettings ps {};
            bool bus = false, part = false;
            if (readSettings (link_, est_.key (e), ps) && (ps.flags & kSetRole))
            {
                bus = ps.role == kRoleBus;
                part = !bus;
            }
            est_.setUserBus (e, bus);
            est_.setUserPart (e, part);
        }
    }

    // the mix's frames not yet fed, each when every Node has its frame of that moment or has gone
    // past it without one (silent), or after a short wait
    const uint64_t have = stage->spectraCount, kept = static_cast<uint64_t> (stage->kept);
    if (have > mixFed_ + kept)
        mixFed_ = have - kept; // lost to the ring (a long step)
    const int n = est_.parts ();
    feed_.resize (static_cast<size_t> (n));
    const double forget = kEstimateForgetsSeconds * stage->sampleRate;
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
        bool ready = true, otherHalf = false;
        for (int e = 0; e < n; ++e)
        {
            const Part& node = *parts_[est_.key (e)];
            const int64_t q = q0 + node.offset;
            int itsHalf = half;
            const float* sp = node.spectrumAt (q, itsHalf);
            feed_[static_cast<size_t> (e)] = sp;
            if (!sp && !node.pastFrame (q) && node.quiet < kFeedQuietSeconds)
                ready = false;
            if (sp && itsHalf != half)
                otherHalf = true;
        }
        if (!ready && steps_ - stage->spectraStep[at] < static_cast<uint64_t> (kEstimateWaitSteps))
            break;
        if (otherHalf)
        {
            ++mixFed_; // a Node's frame of another half (made just as its offset moved): the moment is left out
            continue;
        }
        est_.addFrame (feed_.data (), stage->spectra.data () + at * stage->bins * 4, half);
        if (est_.solveDue ())
            solveWanted_ = true;
        for (int e = 0; e < n; ++e)
        {
            Part& node = *parts_[est_.key (e)];
            if (feed_[static_cast<size_t> (e)])
            {
                ++node.soundFrames;
                node.lastSound = q0;
            }
            else if (node.lastSound == INT64_MIN || static_cast<double> (q0 - node.lastSound) > forget)
                node.soundFrames = 0;
        }
        ++mixFed_;
    }

    // the solve, a piece at a time within this step's share, and a look for buses under way beside
    // it, a part of the look after each piece of the solve (or alone, when no solve is): at most one
    // solve ends in a step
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
            if (std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now () - t0).count () >= share)
                break;
        }
    }
}

// The part as the mix has it: its own band sums over the Own windows through the gains
// the estimate found. X and width over the short window, Y and Z over the long one; the width of
// a mono part is its own; the fit, the share of the mix explained in its bands and sides, each
// by how much of it is there.
void Analyzer::fillEstimated (ScenePart& out, uint32_t index, Part& part, const ScenePart* mix)
{
    const int e = est_.find (index);
    if (e < 0)
        return;
    if (est_.inSolve (e))
        out.flags |= kSceneInSolve;
    if (est_.foundBus (e))
        out.flags |= kSceneFoundBus;
    if (!est_.inSolve (e) || part.frameCount == 0 || part.hopCount == 0 || !(part.sampleRate > 0.0))
        return;

    // the long window's sums are this step's, from fill; the short window's from its own sums
    const int64_t now = part.windowsNow ();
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
    out.hpL = hp[0];
    out.hpR = hp[1];
    out.hpC = hp[2];
    out.hkL = hk[0];
    out.hkR = hk[1];
    out.ex = static_cast<float> (azimuthDegrees (hs[0], hs[1]));
    const double both = std::sqrt (std::max (hs[0], 0.0) * std::max (hs[1], 0.0));
    out.ew = est_.mono (e) ? out.width : (both > 0.0 ? static_cast<float> ((1.0 - hs[2] / both) * 100.0) : 0.0f);
    if (hp[0] + hp[1] > 0.0)
        out.ey = static_cast<float> (std::exp2 ((hm[0] + hm[1]) / (hp[0] + hp[1])));
    // Z as the Own layer has it: the mean over the part's frames of the long window against the
    // mean over the mix's
    if (mix && longFrames > 0)
    {
        const ScenePart& m = *mix;
        if (m.frames > 0 && m.kL + m.kR > 0.0 && hk[0] + hk[1] > 0.0)
            out.ez = static_cast<float> (10.0 * std::log10 ((hk[0] + hk[1]) / longFrames * m.frames / (m.kL + m.kR)));
        else
            out.ez = -200.0f;
    }
    double num = 0.0, den = 0.0;
    for (int c = 0; c < 2; ++c)
        for (int b = 0; b < kBands; ++b)
        {
            const double a = est_.gain (e, c, b, 0), g = est_.gain (e, c, b, 1);
            const double w = a * a * lp[b][0] + g * g * lp[b][1] + 2.0 * a * g * lp[b][2];
            if (w > 0.0)
            {
                num += w * est_.explained (c, b);
                den += w;
            }
        }
    out.fit = den > 0.0 ? static_cast<float> (num / den) : 0.0f;
    if (part.soundFrames >= static_cast<int64_t> (std::llround (kEstimatedAfterSeconds * est_.frameRate ())))
        out.flags |= kSceneEstimated;
}

} // namespace MixDome
