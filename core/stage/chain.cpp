// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "chain.h"

#include "sound_math.h"

#include <algorithm>
#include <cmath>

namespace MixDome {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr float kHalf = 0.70710678118654752440f; // the square root of a half: power stays as it is
constexpr double kMemory = 10.0;    // seconds the filter is learnt over
constexpr double kQuiet = 1e-9;     // mean square under which there is nothing to learn from
constexpr int kSteps = 16;        // the curve's steps, a quarter of the sum's level over 5 ms each
constexpr double kCurveSpread = 3e-4, kCurveNeeds = 0.9; // the curve is taken where it bends and leaves less than this of the rest
constexpr double kMovesFrom = 150.0, kMovesTo = 8000.0, kRiseTo = 6000.0; // Hz: where the leftover is read, and its rise
// Where much is left (a hundredth of the bus or more), and where little is (a five-hundredth or
// more): there a saturator's leftover rises too, if less steeply, and its powers go less along.
constexpr double kMovesLeft = 0.01, kMovesRise = 0.6, kMovesMisfit = 0.2;
constexpr double kMovesLittle = 0.002, kMovesLittleRise = 1.2, kMovesLittleMisfit = 0.1;
constexpr double kMoveFrom = kMovesLittle; // a filter that moves is looked for where a five-hundredth of the bus is left
constexpr double kUnsaturated = 0.5; // a band with less than half of it left: its rise not yet flattened
constexpr int kUnsaturatedBands = 4; // at least, for a rise of their own
constexpr double kMostGain = 4.0;   // the moving gain's ceiling; the filter holds what is steady
constexpr double kAlike = 1e-4;     // what is this far under the whole says little: there the two filters are taken as alike
constexpr int kRounds = 3;          // filter and gain by turns, while little is known
constexpr int kOverlap = 2;         // the windows learnt from begin this part of their length apart
constexpr int kSteady = 10;         // times learnt so; then the memory is full, and one round takes the newest in
constexpr int kLearnEvery = 5;      // segments from one learning to the next where what is known does well
constexpr double kSame = 1e-11;     // what comes out is what came in, to the rounding of its samples
constexpr double kWell = 1e-4;      // which is when so little is left (-40 dB): no part's doubt comes from it
constexpr int kLagSize = 65536;
constexpr double kWarpFrom = 500.0, kWarpTo = 12000.0; // Hz: where a moving delay is read
constexpr double kWarpEvery = 0.02;  // seconds from one reading of it to the next
constexpr int kWarpSegments = 10;    // segments whose delay says where it rests
constexpr double kWarpMoves = 0.15;  // samples it must move by, from where it rests, to be taken out
// A filter that moves is followed by a complex gain per short bin and short frame (a hop of half a
// short frame), the same on the middle and the sides, each read over five short frames: 53 ms at
// 48 kHz.
constexpr int kMoveAround = 2;              // short frames on either side that a gain is read over
constexpr double kMoveMost = 4.0;           // the most a gain may be (12 dB)
constexpr double kMoveNeeds = 0.25;         // kept where it leaves at most this share of what was left without it
constexpr double kMoveFreedom = 10.0 / 9.0; // each gain is fitted to ten values (five frames, two sides): a tenth of what is left is fitted away
constexpr int kWarpStill = 5;        // segments of sound with next to nothing left, after which it is looked for every fifth
constexpr double kManyNeeds = 0.25; // gains by band, or the fast one, are used where they leave this much of what the slow one leaves

size_t at (int i) noexcept { return static_cast<size_t> (i); }

} // namespace

//-------------------------------------------------------------------------------------------------
bool Convolver::prepare (int taps, int blockSize)
{
    taps_ = taps;
    size_ = blockSize;
    if (taps < 1 || blockSize < 2 * taps || !fft_.prepare (blockSize))
        return false;
    re_.assign (at (size_), 0.0f);
    im_.assign (at (size_), 0.0f);
    return true;
}

// The two channels are one complex sound, left + i right. With P half the sum of the two filters'
// spectra and Q half their difference, what comes out is P[k] X[k] + Q[k] conj (X[-k]).
void Convolver::put (const double* a, const double* b, double times, std::vector<float>& re, std::vector<float>& im)
{
    re.assign (at (size_), 0.0f);
    im.assign (at (size_), 0.0f);
    for (int i = 0; i < taps_; ++i)
        re[at (i)] = static_cast<float> (0.5 * (a[i] + times * b[i]) / size_);
    fft_.forward (re.data (), im.data ());
}

void Convolver::set (Filter& f, const double* left, const double* right)
{
    f.alike = left == right;
    put (left, right, 1.0, f.pre, f.pim);
    if (!f.alike)
        put (left, right, -1.0, f.qre, f.qim);
}

// Left gets h of left and g of right, right h of right and g of left, h half the filters' sum and
// g half their difference: h X + g (right + i left), and the latter is i times conj (X).
void Convolver::setAcross (Filter& f, const double* middle, const double* sides)
{
    f.alike = middle == sides;
    put (middle, sides, 1.0, f.pre, f.pim);
    if (f.alike)
        return;
    put (middle, sides, -1.0, f.qim, f.qre);
    for (float& v : f.qre)
        v = -v;
}

void Convolver::run (const Filter& f, const float* inL, const float* inR, int n, float* outL, float* outR)
{
    const int have = n + taps_ - 1, step = size_ - taps_ + 1;
    for (int from = 0; from < n; from += step)
    {
        const size_t in = at (std::min (size_, have - from));
        std::copy_n (inL + from, in, re_.data ());
        std::copy_n (inR + from, in, im_.data ());
        std::fill (re_.begin () + static_cast<std::ptrdiff_t> (in), re_.end (), 0.0f);
        std::fill (im_.begin () + static_cast<std::ptrdiff_t> (in), im_.end (), 0.0f);
        fft_.forward (re_.data (), im_.data ());
        SoundMath::mirrorTimes (re_.data (), im_.data (), size_, f.pre.data (), f.pim.data (), f.alike ? nullptr : f.qre.data (), f.qim.data ());
        fft_.forward (im_.data (), re_.data ()); // the two changed over: the way back
        const int to = std::min (step, n - from);
        std::copy_n (re_.data () + taps_ - 1, at (to), outL + from);
        std::copy_n (im_.data () + taps_ - 1, at (to), outR + from);
    }
}

//-------------------------------------------------------------------------------------------------
bool ChainFollower::prepare (SoundRuler& ruler, ChainRoom& room)
{
    ruler_ = &ruler;
    room_ = &room;
    frame_ = ruler.frame ();
    bands_ = ruler.bands ();
    taps_ = 2 * frame_;
    swing_ = frame_ / 8;
    flick_ = frame_ / 64;
    short_ = frame_ / 2;
    hop_ = short_ / 4;
    ChainRoom& r = room;
    if (r.frame != frame_)
    {
        r.frame = 0;
        if (!r.chain.prepare (taps_, 4 * taps_) || !r.smooth.prepare (swing_, 32 * swing_) || !r.quick.prepare (flick_, 32 * flick_) || !r.longFft.prepare (taps_) || !r.smallFft.prepare (short_) || !r.lagFft.prepare (kLagSize) || !r.warpFft.prepare (2 * taps_))
            return false;
        r.longWindow.resize (at (taps_));
        r.tapWindow.resize (at (taps_));
        for (int i = 0; i < taps_; ++i)
        {
            r.longWindow[at (i)] = static_cast<float> (0.5 - 0.5 * std::cos (2.0 * kPi * i / taps_));
            r.tapWindow[at (i)] = 0.5 - 0.5 * std::cos (2.0 * kPi * i / (taps_ - 1));
        }
        r.shortWindow.resize (at (short_));
        r.moveWindow.resize (at (short_));
        for (int i = 0; i < short_; ++i)
            r.moveWindow[at (i)] = static_cast<float> (std::sqrt (0.5 - 0.5 * std::cos (2.0 * kPi * i / short_)));
        for (int i = 0; i < short_; ++i)
            r.shortWindow[at (i)] = static_cast<float> (std::sin (kPi * (i + 0.5) / short_));
        smoother (r.smooth, r.smoothBy, swing_);
        smoother (r.quick, r.quickBy, flick_);
        // eight bands that fade into each other, straight lines over the octaves
        const double hz[8] = {60.0, 150.0, 300.0, 600.0, 1200.0, 2500.0, 5000.0, 11000.0};
        r.centre.assign (at (short_ / 2 + 1) * 8, 0.0);
        for (int k = 0; k <= short_ / 2; ++k)
        {
            const double f = std::log (std::max (k * ruler.sampleRate () / short_, 20.0));
            int b = 0;
            while (b < 6 && f > std::log (hz[b + 1]))
                ++b;
            const double t = std::clamp ((f - std::log (hz[b])) / (std::log (hz[b + 1]) - std::log (hz[b])), 0.0, 1.0);
            r.centre[at (k) * 8 + at (b)] = 1.0 - t;
            r.centre[at (k) * 8 + at (b + 1)] = t;
        }
        r.one.resize (at (bands_));
        r.two.resize (at (bands_));
        r.frame = frame_;
    }
    left_.assign (at (kSegment * bands_ * 2), 1.0);
    forget ();
    return true;
}

// a Hann, its sum 1
void ChainFollower::smoother (Convolver& c, Convolver::Filter& f, int length)
{
    std::vector<double> ker (at (length));
    double sum = 0.0;
    for (int i = 0; i < length; ++i)
        sum += ker[at (i)] = 0.5 - 0.5 * std::cos (2.0 * kPi * (i + 1) / (length + 1));
    for (double& v : ker)
        v /= sum;
    c.set (f, ker.data (), ker.data ());
}

void ChainFollower::forget ()
{
    ChainRoom& r = *room_;
    const size_t n = at (taps_ / 2 + 1) * 2; // bin by bin, the middle's and the sides'
    cross_.assign (n, 0.0);
    crossIm_.assign (n, 0.0);
    power_.assign (n, 0.0);
    r.taps.assign (at (taps_), 0.0);
    r.taps[at (taps_ / 2)] = 1.0;
    room_->chain.set (chain_, r.taps.data (), r.taps.data ());
    room_->chain.setAcross (across_, r.taps.data (), r.taps.data ());
    delay_ = 0;
    many_ = fast_ = nothing_ = false;
    over_ = 0.0;
    learnt_ = 0;
    untilLearn_ = 0;
    warpPast_.clear ();
    warp_ = 0.0;
    stillFor_ = 0;
    plainOver_ = 0.0;
    moveOn_ = moveOnInput_ = false;
    heardLast_ = false;
}

void ChainFollower::setDelay (int samples)
{
    forget ();
    delay_ = std::clamp (samples, 0, kMaxDelayFrames * frame_);
}

void ChainFollower::turn (const Wave& in, Wave& out)
{
    out.l.resize (in.size ());
    out.r.resize (in.size ());
    const float *l = in.l.data (), *r = in.r.data ();
    float *m = out.l.data (), *s = out.r.data ();
    for (size_t i = 0, n = in.size (); i < n; ++i)
    {
        const float a = l[i], b = r[i];
        m[i] = (a + b) * kHalf;
        s[i] = (a - b) * kHalf;
    }
}

// samples from to to, counted from the segment's start, of a sound given from inBefore samples before it
void ChainFollower::filter (const Convolver::Filter& by, const Wave& in, int inBefore, int from, int to, float* l, float* r)
{
    const int start = inBefore + from - delay_ - taps_ / 2 + 1;
    room_->chain.run (by, in.l.data () + start, in.r.data () + start, to - from, l, r);
}

// the gain from what the filter gives (el, er) to what came out
void ChainFollower::readGain (const float* yl, const float* yr, int n, bool quickly, std::vector<float>& gain)
{
    ChainRoom& r = *room_;
    const int length = quickly ? flick_ : swing_, half = length / 2;
    r.up.assign (at (n + length - 1), 0.0f);
    r.down.assign (at (n + length - 1), 0.0f);
    const float *el = r.el.data (), *er = r.er.data ();
    float *up = r.up.data () + half, *down = r.down.data () + half;
    for (int i = 0; i < n; ++i)
    {
        up[i] = el[i] * yl[i] + er[i] * yr[i];
        down[i] = el[i] * el[i] + er[i] * er[i];
    }
    r.upS.resize (at (n));
    r.downS.resize (at (n));
    (quickly ? r.quick : r.smooth).run (quickly ? r.quickBy : r.smoothBy, r.up.data (), r.down.data (), n, r.upS.data (), r.downS.data ());
    gain.resize (at (n));
    const float *a = r.upS.data (), *b = r.downS.data (), most = static_cast<float> (kMostGain);
    float* g = gain.data ();
    for (int i = 0; i < n; ++i)
    {
        const float by = b[i] > 1e-10f ? b[i] : 1e-10f, v = a[i] / by;
        g[i] = v < 0.0f ? 0.0f : v > most ? most : v;
    }
}

// learnt again: the filter's sums take in this stretch, and the filter and the gain are read by turns
void ChainFollower::learn (const float* xl, const float* xr, int inBefore, int rounds)
{
    ChainRoom& r = *room_;
    const float *yl = r.y.l.data (), *yr = r.y.r.data ();
    const int lead = kLead * frame_, n = lead + kSegment * frame_;
    const int step = taps_ / kOverlap, count = (n - taps_) / step + 1, half = taps_ / 2;
    const size_t size = at (taps_);
    r.xre.resize (size * at (count));
    r.xim.resize (size * at (count));
    r.zre.resize (size);
    r.zim.resize (size);
    const double keep = std::exp (-kSegment * frame_ / ruler_->sampleRate () / kMemory);
    r.newPower = power_;
    for (double& v : r.newPower)
        v *= keep;
    for (int f = 0; f < count; ++f)
    {
        float *re = r.xre.data () + size * at (f), *im = r.xim.data () + size * at (f);
        for (int i = 0; i < taps_; ++i)
        {
            re[i] = r.longWindow[at (i)] * xl[f * step + i];
            im[i] = r.longWindow[at (i)] * xr[f * step + i];
        }
        r.longFft.forward (re, im);
        for (int k = 0; k <= half; ++k)
        {
            const int m = (taps_ - k) % taps_;
            const double ar = 0.5f * (re[k] + re[m]), ai = 0.5f * (im[k] - im[m]), br = 0.5f * (im[k] + im[m]), bi = 0.5f * (re[m] - re[k]);
            r.newPower[at (2 * k)] += ar * ar + ai * ai;
            r.newPower[at (2 * k + 1)] += br * br + bi * bi;
        }
    }
    r.sideTaps.resize (at (taps_));
    const double least = 1e-6 * *std::max_element (r.newPower.begin (), r.newPower.end ()) + 1e-12;
    std::vector<float>& gain = r.quickGain;
    for (int round = 0; round < rounds; ++round)
    {
        filter (chain_, r.x, inBefore, -lead, n - lead, r.el.data (), r.er.data ());
        readGain (yl, yr, n, false, gain);
        r.newCross.resize (cross_.size ());
        r.newCrossIm.resize (cross_.size ());
        for (size_t k = 0; k < cross_.size (); ++k)
        {
            r.newCross[k] = keep * cross_[k];
            r.newCrossIm[k] = keep * crossIm_[k];
        }
        for (int f = 0; f < count; ++f)
        {
            for (int i = 0; i < taps_; ++i)
            {
                const int t = f * step + i;
                const float w = r.longWindow[at (i)] / std::max (gain[at (t)], 0.05f);
                r.zre[at (i)] = w * yl[t];
                r.zim[at (i)] = w * yr[t];
            }
            r.longFft.forward (r.zre.data (), r.zim.data ());
            const float *re = r.xre.data () + size * at (f), *im = r.xim.data () + size * at (f);
            for (int k = 0; k <= half; ++k)
            {
                // the two channels' spectra lie in k and in its mirror
                const size_t u = at (k), m = at ((taps_ - k) % taps_);
                const double ar = re[u] + re[m], ai = im[u] - im[m], br = im[u] + im[m], bi = re[m] - re[u];
                const double cr = r.zre[u] + r.zre[m], ci = r.zim[u] - r.zim[m], dr = r.zim[u] + r.zim[m], di = r.zre[m] - r.zre[u];
                r.newCross[2 * u] += 0.25 * (ar * cr + ai * ci);
                r.newCrossIm[2 * u] += 0.25 * (ar * ci - ai * cr);
                r.newCross[2 * u + 1] += 0.25 * (br * dr + bi * di);
                r.newCrossIm[2 * u + 1] += 0.25 * (br * di - bi * dr);
            }
        }
        // the taps: the inverse transform, its middle at 0, faded at both ends
        for (int k = 0; k <= half; ++k)
        {
            const size_t u = at (k), m = at ((taps_ - k) % taps_);
            const double p = r.newPower[2 * u] + r.newPower[2 * u + 1], d = std::max (p, least), few = kAlike * p + least;
            const double jr = (r.newCross[2 * u] + r.newCross[2 * u + 1]) / d, ji = (r.newCrossIm[2 * u] + r.newCrossIm[2 * u + 1]) / d;
            const double dm = r.newPower[2 * u] + few, ds = r.newPower[2 * u + 1] + few;
            const double mr = (r.newCross[2 * u] + few * jr) / dm, sr = (r.newCross[2 * u + 1] + few * jr) / ds;
            double mi = (r.newCrossIm[2 * u] + few * ji) / dm, si = (r.newCrossIm[2 * u + 1] + few * ji) / ds;
            if (k == 0 || k == half)
                mi = si = 0.0;
            r.zre[u] = static_cast<float> (mr - si);
            r.zim[u] = static_cast<float> (mi + sr);
            r.zre[m] = static_cast<float> (mr + si);
            r.zim[m] = static_cast<float> (sr - mi);
        }
        r.longFft.forward (r.zim.data (), r.zre.data ()); // the two changed over: the way back
        for (int i = 0; i < taps_; ++i)
        {
            const double w = r.tapWindow[at (i)] / taps_;
            r.taps[at (i)] = w * r.zre[at ((i + half) % taps_)];
            r.sideTaps[at (i)] = w * r.zim[at ((i + half) % taps_)];
        }
        room_->chain.set (chain_, r.taps.data (), r.sideTaps.data ());
    }
    room_->chain.setAcross (across_, r.taps.data (), r.sideTaps.data ());
    cross_ = r.newCross;
    crossIm_ = r.newCrossIm;
    power_ = r.newPower;
}

// a gain for each band (bandGain), and what came out by it (ml, mr)
void ChainFollower::readBands ()
{
    ChainRoom& r = *room_;
    const float *yl = r.y.l.data (), *yr = r.y.r.data ();
    const int lead = kLead * frame_, n = lead + kSegment * frame_;
    const int seg = kSegment * frame_, frames = seg / hop_ + short_ / hop_ - 1, bins = short_ / 2 + 1;
    r.bandGain.resize (at (frames) * at (bins));
    r.ml.assign (at (seg + 2 * short_), 0.0f);
    r.mr.assign (at (seg + 2 * short_), 0.0f);
    r.ere.resize (at (short_));
    r.eim.resize (at (short_));
    r.yre.resize (at (short_));
    r.yim.resize (at (short_));
    for (int f = 0; f < frames; ++f)
    {
        const int from = lead - short_ + hop_ * (f + 1);
        for (int i = 0; i < short_; ++i)
        {
            const int t = from + i;
            const float w = t < n ? r.shortWindow[at (i)] : 0.0f;
            const size_t u = at (std::min (t, n - 1));
            r.ere[at (i)] = w * r.el[u];
            r.eim[at (i)] = w * r.er[u];
            r.yre[at (i)] = w * yl[u];
            r.yim[at (i)] = w * yr[u];
        }
        r.smallFft.forward (r.ere.data (), r.eim.data ());
        r.smallFft.forward (r.yre.data (), r.yim.data ());
        double cr[8] = {}, ee[8] = {}, crAll = 0.0, eeAll = 0.0;
        for (int k = 0; k < bins; ++k)
        {
            const size_t u = at (k), m = at ((short_ - k) % short_);
            const double c = 0.5 * (r.ere[u] * r.yre[u] + r.eim[u] * r.yim[u] + r.ere[m] * r.yre[m] + r.eim[m] * r.yim[m]);
            const double e = 0.5 * (r.ere[u] * r.ere[u] + r.eim[u] * r.eim[u] + r.ere[m] * r.ere[m] + r.eim[m] * r.eim[m]);
            for (size_t b = 0; b < 8; ++b)
            {
                cr[b] += r.centre[u * 8 + b] * c;
                ee[b] += r.centre[u * 8 + b] * e;
            }
        }
        for (int b = 0; b < 8; ++b)
        {
            crAll += cr[b];
            eeAll += ee[b];
        }
        const double all = crAll / std::max (eeAll, 1e-9), hold = 0.01 * eeAll + 1e-9;
        for (int b = 0; b < 8; ++b)
            cr[b] = std::clamp ((cr[b] + hold * all) / (ee[b] + hold), 0.0, kMostGain);
        float* g = r.bandGain.data () + at (f) * at (bins);
        for (int k = 0; k < bins; ++k)
        {
            double sum = 0.0;
            for (size_t b = 0; b < 8; ++b)
                sum += r.centre[at (k) * 8 + b] * cr[b];
            g[k] = static_cast<float> (sum);
        }
        for (int k = 0; k < short_; ++k)
        {
            const float v = g[std::min (k, short_ - k)] / static_cast<float> (short_);
            r.ere[at (k)] *= v;
            r.eim[at (k)] *= v;
        }
        r.smallFft.forward (r.eim.data (), r.ere.data ());
        for (int i = 0; i < short_; ++i)
        {
            const size_t t = at (hop_ * (f + 1) + i);
            r.ml[t] += 0.5f * r.shortWindow[at (i)] * r.ere[at (i)];
            r.mr[t] += 0.5f * r.shortWindow[at (i)] * r.eim[at (i)];
        }
    }
}

// The gain to go by: the slow one where it does well, or else the best of the three.
void ChainFollower::readGains ()
{
    ChainRoom& r = *room_;
    const float *yl = r.y.l.data (), *yr = r.y.r.data ();
    const int lead = kLead * frame_, seg = kSegment * frame_, n = lead + seg;
    readGain (yl, yr, n, false, r.gain);
    many_ = fast_ = false;
    const auto left = [&] (const std::vector<float>& gain) { return SoundMath::energyLess (yl + lead, yr + lead, gain.data () + lead, r.el.data () + lead, r.er.data () + lead, seg); };
    const double byOne = left (r.gain);
    if (byOne <= kWell * SoundMath::energy (yl + lead, yr + lead, seg))
        return;
    readGain (yl, yr, n, true, r.quickGain);
    readBands ();
    const double byQuick = left (r.quickGain), byMany = SoundMath::energyLess (yl + lead, yr + lead, nullptr, r.ml.data () + short_, r.mr.data () + short_, seg);
    many_ = byMany < kManyNeeds * byOne && byMany < byQuick;
    fast_ = !many_ && byQuick < kManyNeeds * byOne;
    if (fast_)
        r.gain.swap (r.quickGain);
}

// what the filter and the gain do not explain, frame by frame and band by band
void ChainFollower::weigh ()
{
    ChainRoom& r = *room_;
    const float *yl = r.y.l.data (), *yr = r.y.r.data ();
    const int lead = kLead * frame_;
    double whole = 0.0, rest = 0.0;
    std::vector<float> &dl = r.ere, &dr = r.eim;
    dl.resize (at (frame_));
    dr.resize (at (frame_));
    r.readL.resize (at (frame_));
    r.readR.resize (at (frame_));
    r.three.resize (at (bands_));
    r.outPower.assign (at (kSegment * bands_), 0.0);
    r.readPower.assign (at (kSegment * bands_), 0.0);
    r.leftPower.assign (at (kSegment * bands_), 0.0);
    for (int f = 0; f < kSegment; ++f)
    {
        const int from = lead + f * frame_;
        for (const bool side : {false, true})
        {
            const float *y = (side ? yr : yl) + from, *e = (side ? r.er : r.el).data () + from, *g = r.gain.data () + from, *m = many_ ? (side ? r.mr : r.ml).data () + short_ + f * frame_ : nullptr;
            float* d = (side ? dr : dl).data ();
            if (many_)
                for (int i = 0; i < frame_; ++i)
                    d[i] = y[i] - m[i];
            else
                for (int i = 0; i < frame_; ++i)
                    d[i] = y[i] - g[i] * e[i];
        }
        ruler_->powers (yl + from, yr + from, r.one.data ());
        ruler_->powers (dl.data (), dr.data (), r.two.data ());
        for (int i = 0; i < frame_; ++i)
        {
            r.readL[at (i)] = yl[from + i] - dl[at (i)];
            r.readR[at (i)] = yr[from + i] - dr[at (i)];
        }
        ruler_->powers (r.readL.data (), r.readR.data (), r.three.data ());
        for (int b = 0; b < bands_; ++b)
        {
            r.outPower[at (f * bands_ + b)] = r.one[at (b)].sum ();
            r.readPower[at (f * bands_ + b)] = r.three[at (b)].sum ();
            r.leftPower[at (f * bands_ + b)] = r.two[at (b)].sum ();
        }
        for (int b = 0; b < bands_; ++b)
        {
            left_[at ((f * bands_ + b) * 2)] = r.two[at (b)].left / std::max (r.one[at (b)].left, 1e-9);
            left_[at ((f * bands_ + b) * 2 + 1)] = r.two[at (b)].right / std::max (r.one[at (b)].right, 1e-9);
            whole += r.one[at (b)].sum ();
            rest += r.two[at (b)].sum ();
        }
    }
    over_ = whole > 1e-9 ? rest / whole : 0.0;
    readCurve ();
    readLook ();
}

// Two things tell a delay or a filter that moves from sound the bus adds. What is left of a moving
// delay grows with frequency (as 1 - J0 (2 pi f A) squared, for a delay that swings by A). And
// frame by frame, the powers of what comes out still go with the reading's, band by band, as
// one constant for each band times one for each frame: the moving phase takes the waveform apart
// and leaves the powers. A reverb, a chorus or a saturator adds powers that do not go along.
// (That the reading's power and the leftover's add up to the output's says nothing: the reading is
// a least-squares fit.)
void ChainFollower::readLook ()
{
    ChainRoom& r = *room_;
    moving_ = false;
    if (over_ < kMovesLittle)
        return;
    const auto used = [&] (int b) { return ruler_->hz (b) >= kMovesFrom && ruler_->hz (b) <= kMovesTo; };
    const auto both = [&] (size_t u) { return r.outPower[u] > 1e-14 && r.readPower[u] > 1e-14; };
    // the leftover's share band by band, and its rise: a fit of its log against the frequency's, by
    // the power. A delay that swings far leaves next to all of the highs, and its rise flattens
    // there: the rise of the bands with less than half left is taken too, the steeper of the two.
    struct Fit
    {
        double w = 0.0, x = 0.0, y = 0.0, xx = 0.0, xy = 0.0;
        int n = 0;
        void add (double v, double lx, double ly) { w += v; x += v * lx; y += v * ly; xx += v * lx * lx; xy += v * lx * ly; ++n; }
        double rise () const { const double s = w * xx - x * x; return s > 1e-12 ? (w * xy - x * y) / s : -1e9; }
    } all, low;
    double out = 0.0, left = 0.0;
    for (int b = 0; b < bands_; ++b)
    {
        if (!used (b))
            continue;
        double o = 0.0, d = 0.0;
        for (int f = 0; f < kSegment; ++f)
        {
            o += r.outPower[at (f * bands_ + b)];
            d += r.leftPower[at (f * bands_ + b)];
        }
        out += o;
        left += d;
        if (o <= 1e-12 || d <= 1e-15 || ruler_->hz (b) > kRiseTo)
            continue;
        const double v = std::sqrt (o), lx = std::log (ruler_->hz (b)), ly = std::log (d / o);
        all.add (v, lx, ly);
        if (d < kUnsaturated * o)
            low.add (v, lx, ly);
    }
    const bool much = over_ >= kMovesLeft;
    const double rise = std::max (all.rise (), low.n >= kUnsaturatedBands ? low.rise () : -1e9);
    if (out <= 1e-12 || rise < (much ? kMovesRise : kMovesLittleRise))
        return;
    // the misfit: the log of out over reading, less a constant for each band and one for each frame
    std::vector<double>& band = r.bandLog;
    double frame[kSegment] = {};
    band.assign (at (bands_), 0.0);
    for (int round = 0; round < 6; ++round)
    {
        for (int b = 0; b < bands_; ++b)
        {
            double n = 0.0, m = 0.0;
            for (int f = 0; used (b) && f < kSegment; ++f)
                if (const size_t u = at (f * bands_ + b); both (u))
                {
                    n += r.outPower[u] * (std::log (r.outPower[u] / r.readPower[u]) - frame[f]);
                    m += r.outPower[u];
                }
            band[at (b)] = m > 0.0 ? n / m : 0.0;
        }
        for (int f = 0; f < kSegment; ++f)
        {
            double n = 0.0, m = 0.0;
            for (int b = 0; b < bands_; ++b)
                if (const size_t u = at (f * bands_ + b); used (b) && both (u))
                {
                    n += r.outPower[u] * (std::log (r.outPower[u] / r.readPower[u]) - band[at (b)]);
                    m += r.outPower[u];
                }
            frame[f] = m > 0.0 ? n / m : 0.0;
        }
    }
    double misfit = 0.0, m = 0.0;
    for (int f = 0; f < kSegment; ++f)
        for (int b = 0; b < bands_; ++b)
            if (const size_t u = at (f * bands_ + b); used (b) && both (u))
            {
                const double e = std::log (r.outPower[u] / r.readPower[u]) - band[at (b)] - frame[f];
                misfit += r.outPower[u] * e * e;
                m += r.outPower[u];
            }
    moving_ = m > 0.0 && misfit / m < (much ? kMovesMisfit : kMovesLittleMisfit) * left / out;
}

// The gain as before, times a curve of the sum's level at the instant against its level over 5 ms,
// read from the segment itself. A bus whose gain moves only with the level over some milliseconds
// (an EQ, a compressor, a limiter) has a flat curve.
void ChainFollower::readCurve ()
{
    ChainRoom& r = *room_;
    curved_ = false;
    const int lead = kLead * frame_, seg = kSegment * frame_, n = lead + seg;
    const float *yl = r.y.l.data (), *yr = r.y.r.data (), *el = r.el.data (), *er = r.er.data ();
    const float* slow = (fast_ ? r.quickGain : r.gain).data ();
    r.level.resize (at (n));
    const double a = 1.0 - std::exp (-1.0 / (0.5 * swing_ + 1.0));
    double z = 0.0;
    for (int i = 0; i < n; ++i)
    {
        z += a * (static_cast<double> (el[i]) * el[i] + static_cast<double> (er[i]) * er[i] - z);
        r.level[at (i)] = z;
    }
    for (int i = n - 1; i >= 0; --i)
    {
        z += a * (static_cast<double> (el[i]) * el[i] + static_cast<double> (er[i]) * er[i] - z);
        r.level[at (i)] = 0.5 * (r.level[at (i)] + z);
    }
    double up[kSteps] = {}, down[kSteps] = {};
    r.step.resize (at (seg));
    for (int i = 0; i < seg; ++i)
    {
        const int t = lead + i;
        const double e = static_cast<double> (el[t]) * el[t] + static_cast<double> (er[t]) * er[t];
        const int k = std::min (static_cast<int> (4.0 * std::sqrt (e / std::max (r.level[at (t)], 1e-20))), kSteps - 1);
        r.step[at (i)] = k;
        up[k] += slow[t] * (static_cast<double> (el[t]) * yl[t] + static_cast<double> (er[t]) * yr[t]);
        down[k] += static_cast<double> (slow[t]) * slow[t] * e;
    }
    double all = 0.0, spread = 0.0, curve[kSteps];
    for (const double v : down)
        all += v;
    if (all <= 1e-12)
        return;
    for (int k = 0; k < kSteps; ++k)
    {
        curve[k] = down[k] > 1e-4 * all ? std::clamp (up[k] / down[k], 0.0, kMostGain) : 1.0;
        spread += down[k] * (curve[k] - 1.0) * (curve[k] - 1.0);
    }
    if (spread <= kCurveSpread * all)
        return;
    curve_.resize (at (seg));
    double byCurve = 0.0, byTaken = 0.0;
    for (int i = 0; i < seg; ++i)
    {
        const int t = lead + i;
        const float h = static_cast<float> (slow[t] * curve[r.step[at (i)]]);
        curve_[at (i)] = h;
        const double dl = yl[t] - h * el[t], dr = yr[t] - h * er[t];
        const double tl = yl[t] - (many_ ? r.ml[at (short_ + i)] : r.gain[at (t)] * el[t]), tr = yr[t] - (many_ ? r.mr[at (short_ + i)] : r.gain[at (t)] * er[t]);
        byCurve += dl * dl + dr * dr;
        byTaken += tl * tl + tr * tr;
    }
    curved_ = byCurve < kCurveNeeds * byTaken;
}

// A delay that moves (tape wow and flutter, a drift) takes a filter's phase apart: what comes in
// and what goes out are read against each other every 20 ms over two frames (GCC-PHAT, 500 Hz to
// 12 kHz, to a part of a sample), the readings smoothed by a median of five, and where the delay
// moves by 0.15 sample or more from where it rests over the last segments, what came in is read
// again at that delay, all of it: the filter and the gain are then learnt as for a delay that holds
// still. The parts are made as before; a delay changes no power. x and y: the middles, n samples.
void ChainFollower::dewarp (const float* x, const float* y, int n)
{
    ChainRoom& r = *room_;
    warp_ = 0.0;
    const int w = taps_, size = 2 * taps_, hop = std::max (1, static_cast<int> (std::lround (kWarpEvery * ruler_->sampleRate ()))), most = 64 * frame_ / 2048;
    const double hz = ruler_->sampleRate () / size;
    const int k0 = std::max (1, static_cast<int> (kWarpFrom / hz)), k1 = std::min (size / 2 - 1, static_cast<int> (kWarpTo / hz));
    r.warpRe.resize (at (size));
    r.warpIm.resize (at (size));
    r.warpCre.resize (at (size));
    r.warpCim.resize (at (size));
    r.warpAt.clear ();
    r.warpBy.clear ();
    for (int s = 0; s + w <= n; s += hop)
    {
        double ex = 0.0, ey = 0.0;
        for (int i = 0; i < size; ++i)
        {
            const float g = i < w ? static_cast<float> (r.tapWindow[at (i)]) : 0.0f;
            const float a = i < w ? x[s + i] * g : 0.0f, b = i < w ? y[s + i] * g : 0.0f;
            r.warpRe[at (i)] = a;
            r.warpIm[at (i)] = b;
            ex += static_cast<double> (a) * a;
            ey += static_cast<double> (b) * b;
        }
        if (ex < kQuiet * w || ey < kQuiet * w)
            continue;
        r.warpFft.forward (r.warpRe.data (), r.warpIm.data ()); // both at once: x real, y imaginary
        std::fill (r.warpCre.begin (), r.warpCre.end (), 0.0f);
        std::fill (r.warpCim.begin (), r.warpCim.end (), 0.0f);
        for (int k = k0; k <= k1; ++k)
        {
            const double zr = r.warpRe[at (k)], zi = r.warpIm[at (k)], vr = r.warpRe[at (size - k)], vi = -r.warpIm[at (size - k)];
            const double xr0 = 0.5 * (zr + vr), xi0 = 0.5 * (zi + vi), yr0 = 0.5 * (zi - vi), yi0 = -0.5 * (zr - vr);
            double cr = yr0 * xr0 + yi0 * xi0, ci = yi0 * xr0 - yr0 * xi0; // y times x's conjugate, its phase only
            const double m = std::sqrt (cr * cr + ci * ci) + 1e-20;
            cr /= m;
            ci /= m;
            r.warpCre[at (k)] = static_cast<float> (cr);
            r.warpCim[at (k)] = static_cast<float> (-ci);
            r.warpCre[at (size - k)] = static_cast<float> (cr);
            r.warpCim[at (size - k)] = static_cast<float> (ci);
        }
        r.warpFft.forward (r.warpCre.data (), r.warpCim.data ()); // the correlation by lag, in the real part
        const auto c = [&] (int k) { return static_cast<double> (r.warpCre[at ((k + size) % size)]); };
        int best = 0;
        for (int k = -most; k <= most; ++k)
            if (c (k) > c (best))
                best = k;
        if (best <= -most || best >= most)
            continue;
        const double a = c (best - 1), b = c (best), d = c (best + 1), den = a - 2.0 * b + d;
        r.warpAt.push_back (s + w / 2);
        r.warpBy.push_back (best + (den < 0.0 ? 0.5 * (a - d) / den : 0.0));
    }
    const size_t m = r.warpBy.size ();
    if (m < 5)
        return;
    r.warpSmooth.resize (m);
    for (size_t i = 0; i < m; ++i)
    {
        double v[5];
        for (int k = -2; k <= 2; ++k)
            v[k + 2] = r.warpBy[std::min (m - 1, static_cast<size_t> (std::max<std::ptrdiff_t> (0, static_cast<std::ptrdiff_t> (i) + k)))];
        std::nth_element (v, v + 2, v + 5);
        r.warpSmooth[i] = v[2];
    }
    // where it rests: the middle of the last segments' middles
    std::vector<double>& sm = r.warpSmooth;
    r.warpBy.assign (sm.begin (), sm.end ());
    std::nth_element (r.warpBy.begin (), r.warpBy.begin () + static_cast<std::ptrdiff_t> (m / 2), r.warpBy.end ());
    warpPast_.push_back (r.warpBy[m / 2]);
    if (warpPast_.size () > kWarpSegments)
        warpPast_.erase (warpPast_.begin ());
    r.warpBy.assign (warpPast_.begin (), warpPast_.end ());
    std::nth_element (r.warpBy.begin (), r.warpBy.begin () + static_cast<std::ptrdiff_t> (r.warpBy.size () / 2), r.warpBy.end ());
    const double rests = r.warpBy[r.warpBy.size () / 2];
    const auto [lo, hi] = std::minmax_element (sm.begin (), sm.end ());
    const double moves = std::max (*hi - rests, rests - *lo);
    if (moves < kWarpMoves)
        return;
    warp_ = moves;
    // all of what came in read again at the delay, which is taken out whole (from zero): the same way
    // in every segment, so what is learnt over segments fits together
    const int off = static_cast<int> (x - r.x.l.data ()), all = static_cast<int> (r.x.size ());
    r.warpL.assign (r.x.l.begin (), r.x.l.end ());
    r.warpR.assign (r.x.r.begin (), r.x.r.end ());
    r.warpCurve.resize (at (all));
    const std::vector<double>& cs = r.warpAt;
    size_t j = 0;
    for (int q = 0; q < all; ++q)
    {
        const int t = q - off;
        while (j + 1 < m && cs[j + 1] <= t)
            ++j;
        const double d = t <= cs.front () ? sm.front () : t >= cs.back () ? sm.back () : sm[j] + (sm[j + 1] - sm[j]) * (t - cs[j]) / (cs[j + 1] - cs[j]);
        r.warpCurve[at (q)] = d;
        const double where = std::clamp (q - d, 0.0, all - 1.0);
        const int i = static_cast<int> (where);
        const double u = where - i;
        const auto read = [&] (const std::vector<float>& v) { // Catmull-Rom
            const auto s = [&] (int k) { return static_cast<double> (v[at (std::clamp (k, 0, all - 1))]); };
            const double p0 = s (i - 1), p1 = s (i), p2 = s (i + 1), p3 = s (i + 2);
            return static_cast<float> (p1 + 0.5 * u * (p2 - p0 + u * (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3 + u * (3.0 * (p1 - p2) + p3 - p0))));
        };
        r.x.l[at (q)] = read (r.warpL);
        r.x.r[at (q)] = read (r.warpR);
    }
}

void ChainFollower::listen (const Wave& first, const Wave& last, bool whole)
{
    ChainRoom& r = *room_;
    const int lead = kLead * frame_, n = lead + kSegment * frame_, inBefore = lead + before () * frame_;
    turn (first, r.x);
    turn (last, r.y);
    const float *xl = r.x.l.data () + inBefore - lead - delay_, *xr = r.x.r.data () + inBefore - lead - delay_;
    // a bus that left next to nothing and moved nothing for five seconds of sound is looked at again
    // every fifth second
    if (heardLast_)
        stillFor_ = plainOver_ < kWell && warp_ == 0.0 ? stillFor_ + 1 : 0;
    if (warp_ > 0.0 || stillFor_ < kWarpStill || stillFor_ % kWarpStill == 0)
        dewarp (xl, r.y.l.data (), n);
    else
        warp_ = 0.0;
    r.el.resize (at (n));
    r.er.resize (at (n));
    const double energy = SoundMath::energy (xl, xr, n);
    const bool can = whole && energy >= kQuiet * 2.0 * n;
    heardLast_ = can;
    curved_ = moving_ = moveOn_ = false;
    if (can)
    {
        const double off = SoundMath::energyLess (r.y.l.data (), r.y.r.data (), nullptr, xl, xr, n);
        nothing_ = off <= kSame * energy;
        if (nothing_)
        {
            std::fill (left_.begin (), left_.end (), 0.0);
            many_ = fast_ = false;
            over_ = plainOver_ = off / energy;
            return;
        }
    }
    const auto look = [&] {
        filter (chain_, r.x, inBefore, -lead, n - lead, r.el.data (), r.er.data ());
        readGains ();
        weigh ();
    };
    // A bus well followed is only looked at, and learnt now and then. One that is not (a clipper, a
    // reverb) is learnt every time: the filter that does best there is not quite the same for long.
    if (can && learnt_ >= kSteady && plainOver_ <= kWell && --untilLearn_ > 0)
    {
        look ();
        if (over_ <= kWell)
        {
            plainOver_ = over_;
            followMoves (n);
            return;
        }
    }
    if (can)
    {
        learn (xl, xr, inBefore, learnt_ < kSteady ? kRounds : 1);
        ++learnt_;
        untilLearn_ = kLearnEvery;
    }
    look ();
    plainOver_ = over_;
    followMoves (n);
}

// A part is read again at the same delay as what came in, sample by sample, so that it goes the
// way what was left was measured on. (A delay changes no power, but a gain per short frame and bin
// is laid over the next one by its phase, and that phase was read with the delay taken out.) The
// part starts kLead frames after what came in.
const Wave& ChainFollower::unwarped (const Wave& in)
{
    if (warp_ <= 0.0)
        return in;
    ChainRoom& r = *room_;
    const int lead = kLead * frame_, all = static_cast<int> (in.size ()), curve = static_cast<int> (r.warpCurve.size ());
    r.warpPart.l.resize (at (all));
    r.warpPart.r.resize (at (all));
    for (int q = 0; q < all; ++q)
    {
        const double d = r.warpCurve[at (std::clamp (q + lead, 0, curve - 1))];
        const double where = std::clamp (q - d, 0.0, all - 1.0);
        const int i = static_cast<int> (where);
        const double u = where - i;
        const auto read = [&] (const std::vector<float>& v) { // Catmull-Rom, as for what came in
            const auto s = [&] (int k) { return static_cast<double> (v[at (std::clamp (k, 0, all - 1))]); };
            const double p0 = s (i - 1), p1 = s (i), p2 = s (i + 1), p3 = s (i + 2);
            return static_cast<float> (p1 + 0.5 * u * (p2 - p0 + u * (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3 + u * (3.0 * (p1 - p2) + p3 - p0))));
        };
        r.warpPart.l[at (q)] = read (in.l);
        r.warpPart.r[at (q)] = read (in.r);
    }
    return r.warpPart;
}

// Where the filter and the gain leave much, what is left is followed by a gain per short bin and
// frame: once on the reading, once on what came in with its delay only (where the filter itself is
// far off), and the one that leaves less is kept if it leaves at most a quarter of what was left.
// left_ and over_ are then what it leaves, and the look of what is left is read again from it.
void ChainFollower::followMoves (int n)
{
    ChainRoom& r = *room_;
    moveOn_ = moveOnInput_ = false;
    if (over_ < kMoveFrom)
        return;
    spectra (r.y.l.data (), r.y.r.data (), n, r.moveYre, r.moveYim);
    const double byReading = readMoves (n, false, leftKeep_);
    r.moveKeepRe.swap (r.moveRe);
    r.moveKeepIm.swap (r.moveIm);
    const double byInput = readMoves (n, true, leftOther_);
    const bool input = byInput < byReading;
    if (!input)
    {
        r.moveKeepRe.swap (r.moveRe);
        r.moveKeepIm.swap (r.moveIm);
    }
    const double best = input ? byInput : byReading;
    if (best > kMoveNeeds * over_)
        return;
    left_.swap (input ? leftOther_ : leftKeep_);
    over_ = best;
    moveOn_ = true;
    moveOnInput_ = input;
    readLook ();
}

// short frames of a stretch of n samples, both sides at once (the left as real, the right as
// imaginary), from half a short frame before it
void ChainFollower::spectra (const float* l, const float* r, int n, std::vector<float>& re, std::vector<float>& im)
{
    ChainRoom& room = *room_;
    const int K = short_, H = K / 2, T = n / H + 1;
    re.resize (at (T) * at (K));
    im.resize (at (T) * at (K));
    room.moveA.resize (at (K));
    room.moveB.resize (at (K));
    for (int t = 0; t < T; ++t)
    {
        const int c = t * H - K / 2;
        for (int i = 0; i < K; ++i)
        {
            const int q = c + i;
            const bool in = q >= 0 && q < n;
            const float w = room.moveWindow[at (i)];
            room.moveA[at (i)] = in ? w * l[q] : 0.0f;
            room.moveB[at (i)] = in ? w * r[q] : 0.0f;
        }
        room.smallFft.forward (room.moveA.data (), room.moveB.data ());
        std::copy (room.moveA.begin (), room.moveA.end (), re.begin () + at (t) * at (K));
        std::copy (room.moveB.begin (), room.moveB.end (), im.begin () + at (t) * at (K));
    }
}

double ChainFollower::readMoves (int n, bool onInput, std::vector<double>& left)
{
    ChainRoom& r = *room_;
    const int lead = kLead * frame_, K = short_, H = K / 2, bins = K / 2 + 1, T = n / H + 1;
    const int inBefore = lead + before () * frame_;
    // the reading, middle and sides, over the lead and the segment; or what came in
    r.moveM.resize (at (n));
    r.moveS.resize (at (n));
    for (int i = 0; i < n; ++i)
    {
        if (onInput)
        {
            r.moveM[at (i)] = r.x.l[at (inBefore - lead - delay_ + i)];
            r.moveS[at (i)] = r.x.r[at (inBefore - lead - delay_ + i)];
            continue;
        }
        const bool m = many_ && i >= lead;
        r.moveM[at (i)] = m ? r.ml[at (short_ + i - lead)] : r.gain[at (i)] * r.el[at (i)];
        r.moveS[at (i)] = m ? r.mr[at (short_ + i - lead)] : r.gain[at (i)] * r.er[at (i)];
    }
    spectra (r.moveM.data (), r.moveS.data (), n, r.moveEre, r.moveEim);
    // bin by bin: what came out times the reading's conjugate, over middle and sides, and the
    // reading's power; the sides' spectra taken apart from the packed one
    r.moveCr.assign (at (T) * at (bins), 0.0);
    r.moveCi.assign (at (T) * at (bins), 0.0);
    r.moveCd.assign (at (T) * at (bins), 0.0);
    const auto split = [&] (const std::vector<float>& re, const std::vector<float>& im, int t, int k, double& m0, double& m1, double& s0, double& s1) {
        const size_t u = at (t) * at (K) + at (k), v = at (t) * at (K) + at ((K - k) % K);
        const double zr = re[u], zi = im[u], wr = re[v], wi = -im[v];
        m0 = 0.5 * (zr + wr);
        m1 = 0.5 * (zi + wi);
        s0 = 0.5 * (zi - wi);
        s1 = -0.5 * (zr - wr);
    };
    for (int t = 0; t < T; ++t)
        for (int k = 0; k <= K / 2; ++k)
        {
            double ym0, ym1, ys0, ys1, em0, em1, es0, es1;
            split (r.moveYre, r.moveYim, t, k, ym0, ym1, ys0, ys1);
            split (r.moveEre, r.moveEim, t, k, em0, em1, es0, es1);
            const size_t u = at (t) * at (bins) + at (k);
            r.moveCr[u] = ym0 * em0 + ym1 * em1 + ys0 * es0 + ys1 * es1;
            r.moveCi[u] = ym1 * em0 - ym0 * em1 + ys1 * es0 - ys0 * es1;
            r.moveCd[u] = em0 * em0 + em1 * em1 + es0 * es0 + es1 * es1;
        }
    r.moveRe.assign (at (T) * at (bins), 1.0f);
    r.moveIm.assign (at (T) * at (bins), 0.0f);
    // every bin, the lowest and the highest too (what came in is far louder than what goes out where
    // a bus takes much away: a bin left as it was would pass it on); those two take a real gain, as
    // their sound is real
    for (int t = 0; t < T; ++t)
        for (int k = 0; k <= K / 2; ++k)
        {
            double a0 = 0.0, a1 = 0.0, d0 = 0.0;
            for (int u = std::max (0, t - kMoveAround); u <= std::min (T - 1, t + kMoveAround); ++u)
            {
                const size_t v = at (u) * at (bins) + at (k);
                a0 += r.moveCr[v];
                a1 += r.moveCi[v];
                d0 += r.moveCd[v];
            }
            if (d0 <= 1e-12)
                continue;
            double g0 = a0 / d0, g1 = k == 0 || k == K / 2 ? 0.0 : a1 / d0;
            if (const double m = std::sqrt (g0 * g0 + g1 * g1); m > kMoveMost)
            {
                g0 *= kMoveMost / m;
                g1 *= kMoveMost / m;
            }
            r.moveRe[at (t) * at (bins) + at (k)] = static_cast<float> (g0);
            r.moveIm[at (t) * at (bins) + at (k)] = static_cast<float> (g1);
        }
    moveFrames_ = T;
    // the reading again through them, and what it leaves, frame by frame and band by band
    Wave w;
    w.l.assign (r.moveM.begin () + lead, r.moveM.end ());
    w.r.assign (r.moveS.begin () + lead, r.moveS.end ());
    moveThrough (w);
    const float *yl = r.y.l.data (), *yr = r.y.r.data ();
    std::vector<float> &dl = r.ere, &dr = r.eim;
    dl.resize (at (frame_));
    dr.resize (at (frame_));
    left.resize (left_.size ());
    r.outPower.assign (at (kSegment * bands_), 0.0);
    r.readPower.assign (at (kSegment * bands_), 0.0);
    r.leftPower.assign (at (kSegment * bands_), 0.0);
    double whole = 0.0, rest = 0.0;
    for (int f = 0; f < kSegment; ++f)
    {
        const int from = lead + f * frame_;
        for (int i = 0; i < frame_; ++i)
        {
            dl[at (i)] = yl[from + i] - w.l[at (f * frame_ + i)];
            dr[at (i)] = yr[from + i] - w.r[at (f * frame_ + i)];
        }
        ruler_->powers (yl + from, yr + from, r.one.data ());
        ruler_->powers (dl.data (), dr.data (), r.two.data ());
        ruler_->powers (w.l.data () + f * frame_, w.r.data () + f * frame_, r.three.data ());
        for (int q = 0; q < bands_; ++q)
        {
            left[at ((f * bands_ + q) * 2)] = kMoveFreedom * r.two[at (q)].left / std::max (r.one[at (q)].left, 1e-9);
            left[at ((f * bands_ + q) * 2 + 1)] = kMoveFreedom * r.two[at (q)].right / std::max (r.one[at (q)].right, 1e-9);
            r.outPower[at (f * bands_ + q)] = r.one[at (q)].sum ();
            r.readPower[at (f * bands_ + q)] = r.three[at (q)].sum ();
            r.leftPower[at (f * bands_ + q)] = kMoveFreedom * r.two[at (q)].sum ();
            whole += r.one[at (q)].sum ();
            rest += kMoveFreedom * r.two[at (q)].sum ();
        }
    }
    return whole > 1e-9 ? rest / whole : 0.0;
}

void ChainFollower::moveApply (Wave& out)
{
    if (moveOn_)
        moveThrough (out);
}

// The gains on a segment of a part, short frame by short frame, the same on both sides
void ChainFollower::moveThrough (Wave& out)
{
    ChainRoom& r = *room_;
    const int lead = kLead * frame_, seg = static_cast<int> (out.size ()), K = short_, H = K / 2, bins = K / 2 + 1;
    r.moveA.resize (at (K));
    r.moveB.resize (at (K));
    r.moveL.assign (at (seg), 0.0f);
    r.moveR.assign (at (seg), 0.0f);
    r.moveSum.assign (at (seg), 0.0f);
    float *a = r.moveA.data (), *b = r.moveB.data ();
    for (int t = 0; t < moveFrames_; ++t)
    {
        const int c = t * H - K / 2 - lead; // in the segment's samples
        if (c + K <= 0 || c >= seg)
            continue;
        for (int i = 0; i < K; ++i)
        {
            const int q = c + i;
            const bool in = q >= 0 && q < seg;
            const float w = r.moveWindow[at (i)];
            a[i] = in ? w * out.l[at (q)] : 0.0f;
            b[i] = in ? w * out.r[at (q)] : 0.0f;
        }
        r.smallFft.forward (a, b);
        // one complex gain on both sides: (a + i b) is left + i right, linear in each
        const float* gr = r.moveRe.data () + at (t) * at (bins);
        const float* gi = r.moveIm.data () + at (t) * at (bins);
        for (int k = 0; k < K; ++k)
        {
            const int kk = k <= K / 2 ? k : K - k;
            const float g0 = gr[kk], g1 = (k <= K / 2 ? 1.0f : -1.0f) * gi[kk];
            const float x0 = a[k], x1 = b[k];
            a[k] = (g0 * x0 - g1 * x1) / static_cast<float> (K);
            b[k] = (g0 * x1 + g1 * x0) / static_cast<float> (K);
        }
        r.smallFft.forward (b, a); // the two changed over: the way back
        for (int i = 0; i < K; ++i)
        {
            const int q = c + i;
            if (q < 0 || q >= seg)
                continue;
            const float w = r.moveWindow[at (i)];
            r.moveL[at (q)] += w * a[i];
            r.moveR[at (q)] += w * b[i];
            r.moveSum[at (q)] += w * w;
        }
    }
    for (int q = 0; q < seg; ++q)
        if (r.moveSum[at (q)] > 1e-6f)
        {
            out.l[at (q)] = r.moveL[at (q)] / r.moveSum[at (q)];
            out.r[at (q)] = r.moveR[at (q)] / r.moveSum[at (q)];
        }
}

void ChainFollower::applySlow (const Wave& given, Wave& out)
{
    const Wave& in = unwarped (given);
    if (moveOn_ && moveOnInput_) // followed from what came in, with its delay only
    {
        const std::ptrdiff_t from = before () * frame_ - delay_;
        const int seg = kSegment * frame_;
        out.l.assign (in.l.begin () + from, in.l.begin () + from + seg);
        out.r.assign (in.r.begin () + from, in.r.begin () + from + seg);
        moveApply (out);
        return;
    }
    ChainRoom& r = *room_;
    const int inBefore = before () * frame_, seg = kSegment * frame_, lead = kLead * frame_;
    out.assign (at (seg));
    filter (across_, in, inBefore, 0, seg, out.l.data (), out.r.data ());
    const float* g = (fast_ ? r.quickGain : r.gain).data () + lead; // the slow gain, where the fast one was swapped in
    for (std::vector<float>* side : {&out.l, &out.r})
    {
        float* x = side->data ();
        for (int i = 0; i < seg; ++i)
            x[i] *= g[i];
    }
    moveApply (out);
}

void ChainFollower::applyCurve (const Wave& given, Wave& out)
{
    const Wave& in = unwarped (given);
    if (moveOn_ && moveOnInput_) // followed from what came in, with its delay only
    {
        const std::ptrdiff_t from = before () * frame_ - delay_;
        const int seg = kSegment * frame_;
        out.l.assign (in.l.begin () + from, in.l.begin () + from + seg);
        out.r.assign (in.r.begin () + from, in.r.begin () + from + seg);
        moveApply (out);
        return;
    }
    const int inBefore = before () * frame_, seg = kSegment * frame_;
    out.assign (at (seg));
    filter (across_, in, inBefore, 0, seg, out.l.data (), out.r.data ());
    for (std::vector<float>* side : {&out.l, &out.r})
    {
        float* x = side->data ();
        for (int i = 0; i < seg; ++i)
            x[i] *= curve_[at (i)];
    }
    moveApply (out);
}

void ChainFollower::apply (const Wave& given, Wave& out)
{
    const Wave& in = unwarped (given);
    if (moveOn_ && moveOnInput_) // followed from what came in, with its delay only
    {
        const std::ptrdiff_t from = before () * frame_ - delay_;
        const int seg = kSegment * frame_;
        out.l.assign (in.l.begin () + from, in.l.begin () + from + seg);
        out.r.assign (in.r.begin () + from, in.r.begin () + from + seg);
        moveApply (out);
        return;
    }
    ChainRoom& r = *room_;
    const int inBefore = before () * frame_, seg = kSegment * frame_, lead = kLead * frame_;
    if (nothing_)
    {
        const std::ptrdiff_t from = inBefore - delay_;
        out.l.assign (in.l.begin () + from, in.l.begin () + from + seg);
        out.r.assign (in.r.begin () + from, in.r.begin () + from + seg);
        return;
    }
    out.assign (at (seg));
    if (!many_)
    {
        filter (across_, in, inBefore, 0, seg, out.l.data (), out.r.data ());
        const float* g = r.gain.data () + lead;
        for (std::vector<float>* side : {&out.l, &out.r})
        {
            float* x = side->data ();
            for (int i = 0; i < seg; ++i)
                x[i] *= g[i];
        }
        moveApply (out);
        return;
    }
    const int back = short_ - hop_, frames = seg / hop_ + short_ / hop_ - 1, bins = short_ / 2 + 1;
    r.el.resize (at (seg + back));
    r.er.resize (at (seg + back));
    filter (across_, in, inBefore, -back, seg, r.el.data (), r.er.data ());
    r.ere.resize (at (short_));
    r.eim.resize (at (short_));
    for (int f = 0; f < frames; ++f)
    {
        const int from = hop_ * f; // from back samples before the segment
        for (int i = 0; i < short_; ++i)
        {
            const float w = from + i < seg + back ? r.shortWindow[at (i)] : 0.0f;
            const size_t u = at (std::min (from + i, seg + back - 1));
            r.ere[at (i)] = w * r.el[u];
            r.eim[at (i)] = w * r.er[u];
        }
        r.smallFft.forward (r.ere.data (), r.eim.data ());
        const float* g = r.bandGain.data () + at (f) * at (bins);
        for (int k = 0; k < short_; ++k)
        {
            const float v = g[std::min (k, short_ - k)] / static_cast<float> (short_);
            r.ere[at (k)] *= v;
            r.eim[at (k)] *= v;
        }
        r.smallFft.forward (r.eim.data (), r.ere.data ());
        for (int i = std::max (0, back - from); i < short_ && from + i < seg + back; ++i)
        {
            out.l[at (from + i - back)] += 0.5f * r.shortWindow[at (i)] * r.ere[at (i)];
            out.r[at (from + i - back)] += 0.5f * r.shortWindow[at (i)] * r.eim[at (i)];
        }
    }
    moveApply (out);
}

// by the whitened cross-correlation of the two sounds, both faded at their ends
ChainFollower::Delay ChainFollower::findDelay (const float* firstL, const float* firstR, const float* lastL, const float* lastR, int n)
{
    ChainRoom& r = *room_;
    n = std::min (n, kLagSize * 3 / 4);
    const int early = frame_ / 2, late = std::min (kMaxDelayFrames * frame_, kLagSize / 4 - early);
    std::vector<float> re (at (kLagSize), 0.0f), im (at (kLagSize), 0.0f);
    for (int i = 0; i < n; ++i)
    {
        const float w = static_cast<float> (0.5 - 0.5 * std::cos (2.0 * kPi * i / (n - 1)));
        re[at (i)] = w * (firstL[i] + firstR[i]);
        im[at (i)] = w * (lastL[i] + lastR[i]);
    }
    r.lagFft.forward (re.data (), im.data ());
    const int half = kLagSize / 2;
    std::vector<double> cr (at (half + 1)), ci (at (half + 1)), px (at (half + 1));
    double mean = 0.0;
    for (int k = 0; k <= half; ++k)
    {
        const size_t u = at (k), m = at ((kLagSize - k) % kLagSize);
        const double ar = 0.5 * (re[u] + re[m]), ai = 0.5 * (im[u] - im[m]), br = 0.5 * (im[u] + im[m]), bi = 0.5 * (re[m] - re[u]);
        cr[u] = ar * br + ai * bi;
        ci[u] = ar * bi - ai * br;
        px[u] = ar * ar + ai * ai;
        mean += px[u] / (half + 1);
    }
    if (!(mean > 0.0))
        return {};
    for (int k = 0; k <= half; ++k)
    {
        const size_t u = at (k), m = at ((kLagSize - k) % kLagSize);
        const double d = px[u] + 1e-3 * mean, a = cr[u] / d, b = k == 0 || k == half ? 0.0 : ci[u] / d;
        re[u] = re[m] = static_cast<float> (a);
        im[u] = static_cast<float> (-b);
        im[m] = static_cast<float> (b);
    }
    r.lagFft.forward (re.data (), im.data ());
    Delay d;
    double most = 0.0, sum = 0.0;
    for (int s = -early; s <= late; ++s)
    {
        const double v = std::fabs (re[at ((s + kLagSize) % kLagSize)]);
        sum += v * v;
        if (v > most)
        {
            most = v;
            d.samples = s;
        }
    }
    d.clear = sum > 0.0 ? most / std::sqrt (sum / (early + late + 1)) : 0.0;
    return d;
}

} // namespace MixDome
