// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "measurer.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace MixDome {

namespace {

constexpr double kTwoPi = 6.283185307179586476925286766559;

// a mod m, in [0, m), for negative a too
inline int floorMod (int64_t a, int m) noexcept
{
    const int64_t r = a % m;
    return static_cast<int> (r < 0 ? r + m : r);
}

} // namespace

int frameSizeFor (double sampleRate) noexcept
{
    int n = 2048;
    while (sampleRate / n > 48000.0 / 2048.0 * 1.5 && n < (1 << 20))
        n *= 2;
    return n;
}

double kWeightPower (double f) noexcept
{
    // ITU-R BS.1770-4, annex 1: the coefficients given for a sample rate of 48 kHz.
    // Their response, evaluated at f, is used as the weighting curve at every sample rate.
    static constexpr double b1[3] = {1.53512485958697, -2.69169618940638, 1.19839281085285};
    static constexpr double a1[3] = {1.0, -1.69065929318241, 0.73248077421585};
    static constexpr double b2[3] = {1.0, -2.0, 1.0};
    static constexpr double a2[3] = {1.0, -1.99004745483398, 0.99007225036621};
    const double w = kTwoPi * f / 48000.0;
    const std::complex<double> z1 = std::polar (1.0, -w), z2 = std::polar (1.0, -2.0 * w);
    const std::complex<double> h1 = (b1[0] + b1[1] * z1 + b1[2] * z2) / (a1[0] + a1[1] * z1 + a1[2] * z2);
    const std::complex<double> h2 = (b2[0] + b2[1] * z1 + b2[2] * z2) / (a2[0] + a2[1] * z1 + a2[2] * z2);
    return std::norm (h1) * std::norm (h2);
}

bool Measurer::prepare (double sampleRate)
{
    frameSize_ = 0;
    if (!(sampleRate > 0.0))
        return false;
    const int n = frameSizeFor (sampleRate);
    if (!fft_.prepare (n))
        return false;

    sampleRate_ = sampleRate;
    hopSize_ = std::max (1, static_cast<int> (std::lround (kHopSeconds * sampleRate)));

    const double df = sampleRate / n;
    int first = std::max (1, static_cast<int> (std::ceil (kBandEdgesHz[0] / df)));
    while (first * df < kBandEdgesHz[0])
        ++first;
    int last = std::min (n / 2, static_cast<int> (std::floor (kBandEdgesHz[kBands] / df)));
    while (last >= first && last * df >= kBandEdgesHz[kBands])
        --last;
    if (last < first)
        return false;
    firstBin_ = first;
    lastBin_ = last;
    sentBins_ = std::min (kMaxSentBins, (last - first) / 2 + 1);

    window_.resize (static_cast<size_t> (n));
    for (int i = 0; i < n; ++i)
        window_[static_cast<size_t> (i)] = 0.5 - 0.5 * std::cos (kTwoPi * i / (n - 1));
    re_.assign (static_cast<size_t> (n), 0.0);
    im_.assign (static_cast<size_t> (n), 0.0);

    const size_t bins = static_cast<size_t> (last - first + 1);
    bandOf_.resize (bins);
    log2f_.resize (bins);
    kWeight_.resize (bins);
    for (int k = first; k <= last; ++k)
    {
        const double f = k * df;
        int b = 0;
        while (b < kBands - 1 && f >= kBandEdgesHz[b + 1])
            ++b;
        const size_t i = static_cast<size_t> (k - first);
        bandOf_[i] = static_cast<int8_t> (b);
        log2f_[i] = std::log2 (f);
        kWeight_[i] = kWeightPower (f);
    }

    frame_ = FrameRecord {}; // no bin of another sample rate left behind the ones sent
    frameSize_ = n;
    reset (); // the frame offset stays (measurer.h)
    return true;
}

void Measurer::reset () noexcept
{
    haveTimeline_ = false;
    haveHost_ = false;
    hostNext_ = 0;
    jumpStreak_ = 0;
    freeRun_ = false;
    followed_ = 0.0;
    next_ = 0;
    running_ = 0;
    offsetChanged_ = false;
    afterJumpHop_ = afterJumpFrame_ = false;
    blockFlags_ = 0;
    hopIndex_ = 0;
    hopFrames_ = 0;
    hopPosition_ = hopRunning_ = 0;
    sumLL_ = sumRR_ = sumLR_ = 0.0;
    peakL_ = peakR_ = 0.0;
    frameIndex_ = 0;
    gathering_ = blank_ = false;
    framePosition_ = frameRunning_ = 0;
    framePeak_ = 0.0;
}

void Measurer::process (const float* left, const float* right, int32_t n, const Block& block, RecordSink& sink) noexcept
{
    run (left, right, n, block, sink);
}

void Measurer::process (const double* left, const double* right, int32_t n, const Block& block, RecordSink& sink) noexcept
{
    run (left, right, n, block, sink);
}

// The timeline moved (a seek, a loop, the transport starting elsewhere, or the first block):
// what was being summed ends here, the frame being gathered is dropped, and both grids are
// taken up again at the new position.
void Measurer::jump (int64_t position, RecordSink& sink) noexcept
{
    if (hopFrames_ > 0)
        closeHop (sink);
    next_ = position;
    haveTimeline_ = true;
    hopIndex_ = floorMod (position, hopSize_);
    hopPosition_ = position;
    hopRunning_ = running_;
    frameIndex_ = floorMod (position - frameOffset_, frameSize_);
    gathering_ = false;
    offsetChanged_ = false;
    afterJumpHop_ = afterJumpFrame_ = true;
}

void Measurer::closeHop (RecordSink& sink) noexcept
{
    HopRecord hop;
    hop.position = hopPosition_;
    hop.running = hopRunning_;
    hop.sampleRate = sampleRate_;
    hop.sumLL = sumLL_;
    hop.sumRR = sumRR_;
    hop.sumLR = sumLR_;
    hop.peakL = static_cast<float> (peakL_);
    hop.peakR = static_cast<float> (peakR_);
    hop.frames = hopFrames_;
    hop.flags = blockFlags_;
    if (peakL_ < kSilencePeak && peakR_ < kSilencePeak)
        hop.flags |= kFlagSilent;
    if (afterJumpHop_)
        hop.flags |= kFlagAfterJump;
    afterJumpHop_ = false;
    sink.onHop (hop);

    hopFrames_ = 0;
    sumLL_ = sumRR_ = sumLR_ = 0.0;
    peakL_ = peakR_ = 0.0;
}

void Measurer::closeFrame (RecordSink& sink) noexcept
{
    if (framePeak_ < kSilencePeak)
        return; // a silent frame is not written

    const int n = frameSize_;
    double* re = re_.data ();
    double* im = im_.data ();
    fft_.forward (re, im);

    // One complex FFT of z = L + iR holds both channels:
    //   L(k) = (Z(k) + conj Z(N-k)) / 2,   R(k) = (Z(k) - conj Z(N-k)) / 2i.
    // which half of the bins it sends: by its index on the frame grid (records.h), so that a
    // Node's frame and the mix's of the same moment send the same half whatever the offset
    const int64_t onGrid = framePosition_ - frameOffset_;
    const int64_t index = onGrid >= 0 ? onGrid / n : -((-onGrid + n - 1) / n);
    const int half = static_cast<int> (index & 1);
    frame_.position = framePosition_;
    frame_.running = frameRunning_;
    frame_.sampleRate = sampleRate_;
    frame_.size = static_cast<uint32_t> (n);
    frame_.firstBin = static_cast<uint32_t> (firstBin_ + half);
    frame_.binStep = 2;
    frame_.binCount = static_cast<uint32_t> (sentBins_);
    frame_.flags = blockFlags_ | (afterJumpFrame_ ? static_cast<uint32_t> (kFlagAfterJump) : 0u) |
                   (half ? static_cast<uint32_t> (kFlagOtherHalf) : 0u);
    frame_.reserved = 0;
    afterJumpFrame_ = false;
    for (BandStats& s : frame_.bands)
        s = BandStats {};
    if (half)
    {
        // the other half may hold one bin fewer: its last slot then stays zero
        float* last = frame_.bins[sentBins_ - 1];
        last[0] = last[1] = last[2] = last[3] = 0.0f;
    }

    const int8_t* bandOf = bandOf_.data ();
    const double* lg = log2f_.data ();
    const double* kw = kWeight_.data ();
    for (int k = firstBin_; k <= lastBin_; ++k)
    {
        const int i = k - firstBin_;
        const double a = re[k], b = im[k], c = re[n - k], d = im[n - k];
        const double lr = 0.5 * (a + c), li = 0.5 * (b - d);
        const double rr = 0.5 * (b + d), ri = 0.5 * (c - a);
        const double pl = lr * lr + li * li;
        const double pr = rr * rr + ri * ri;
        const double cx = lr * rr + li * ri;
        BandStats& s = frame_.bands[bandOf[i]];
        s.pL += pl;
        s.pR += pr;
        s.c += cx;
        s.mL += pl * lg[i];
        s.mR += pr * lg[i];
        s.mC += cx * lg[i];
        s.kL += pl * kw[i];
        s.kR += pr * kw[i];
        s.kC += cx * kw[i];
        if ((i & 1) == half && (i >> 1) < sentBins_)
        {
            float* out = frame_.bins[i >> 1];
            out[0] = static_cast<float> (lr);
            out[1] = static_cast<float> (li);
            out[2] = static_cast<float> (rr);
            out[3] = static_cast<float> (ri);
        }
    }
    sink.onFrame (frame_);
}

template <typename Sample>
void Measurer::run (const Sample* left, const Sample* right, int32_t n, const Block& block, RecordSink& sink) noexcept
{
    if (n <= 0 || frameSize_ == 0)
        return;

    // a jump first: the hop it cuts short belongs to the blocks before this one, with their flags
    if (block.playing)
    {
        const bool follows = haveHost_ && block.position == hostNext_;
        haveHost_ = true;
        hostNext_ = block.position + n;
        if (!haveTimeline_)
            jump (block.position, sink);
        else if (freeRun_)
        {
            // not trusted: until the positions have followed each other for a second
            followed_ = follows ? followed_ + n : 0.0;
            if (followed_ >= sampleRate_)
            {
                freeRun_ = false;
                jumpStreak_ = 0;
                jump (block.position, sink);
            }
        }
        else if (block.position != next_)
        {
            if (++jumpStreak_ >= kJumpsToGiveUp)
            {
                freeRun_ = true; // the timeline runs on from where it is
                followed_ = 0.0;
            }
            else
                jump (block.position, sink);
        }
        else
            jumpStreak_ = 0;
    }
    else
    {
        haveHost_ = false;
        if (!haveTimeline_)
            jump (0, sink);
    }
    blockFlags_ = (block.flags & (kFlagOffline | kFlagBypassed | kFlagMono)) | (block.playing ? static_cast<uint32_t> (kFlagPlaying) : 0u) |
                  (freeRun_ ? static_cast<uint32_t> (kFlagFreeTimeline) : 0u);

    const int frameSize = frameSize_;
    const int hopSize = hopSize_;
    const double* window = window_.data ();
    double* re = re_.data ();
    double* im = im_.data ();

    int32_t i = 0;
    while (i < n)
    {
        if (frameIndex_ == 0 || offsetChanged_)
        {
            if (offsetChanged_)
            {
                // a new grid: drop what was gathered on the old one
                offsetChanged_ = false;
                frameIndex_ = floorMod (next_ + i - frameOffset_, frameSize);
                gathering_ = false;
            }
            if (frameIndex_ == 0)
            {
                gathering_ = blank_ = !block.idle;
                framePosition_ = next_ + i;
                frameRunning_ = running_ + i;
                framePeak_ = 0.0;
            }
        }
        if (hopFrames_ == 0)
        {
            hopPosition_ = next_ + i;
            hopRunning_ = running_ + i;
        }

        const int32_t chunk = std::min ({n - i, static_cast<int32_t> (hopSize - hopIndex_), static_cast<int32_t> (frameSize - frameIndex_)});
        const Sample* l = left + i;
        const Sample* r = right + i;
        if (gathering_ && (!block.silent || !blank_))
        {
            // what was not written while all was silent, or is silent now: zeros
            const size_t from = block.silent ? static_cast<size_t> (frameIndex_) : 0;
            const size_t count = block.silent ? static_cast<size_t> (chunk) : blank_ ? static_cast<size_t> (frameIndex_) : 0;
            std::fill_n (re + from, count, 0.0);
            std::fill_n (im + from, count, 0.0);
            blank_ = false;
        }
        double sLL = sumLL_, sRR = sumRR_, sLR = sumLR_, pkL = 0.0, pkR = 0.0; // peaks of this chunk
        if (block.silent)
        {
            // nothing to add up
        }
        else if (gathering_)
        {
            const double* w = window + frameIndex_;
            double* fr = re + frameIndex_;
            double* fi = im + frameIndex_;
            for (int32_t j = 0; j < chunk; ++j)
            {
                const double x = static_cast<double> (l[j]), y = static_cast<double> (r[j]);
                sLL += x * x;
                sRR += y * y;
                sLR += x * y;
                pkL = std::max (pkL, std::fabs (x));
                pkR = std::max (pkR, std::fabs (y));
                fr[j] = w[j] * x;
                fi[j] = w[j] * y;
            }
        }
        else
        {
            for (int32_t j = 0; j < chunk; ++j)
            {
                const double x = static_cast<double> (l[j]), y = static_cast<double> (r[j]);
                sLL += x * x;
                sRR += y * y;
                sLR += x * y;
                pkL = std::max (pkL, std::fabs (x));
                pkR = std::max (pkR, std::fabs (y));
            }
        }
        sumLL_ = sLL;
        sumRR_ = sRR;
        sumLR_ = sLR;
        peakL_ = std::max (peakL_, pkL);
        peakR_ = std::max (peakR_, pkR);
        if (gathering_)
            framePeak_ = std::max ({framePeak_, pkL, pkR});

        i += chunk;
        hopIndex_ += chunk;
        hopFrames_ += static_cast<uint32_t> (chunk);
        frameIndex_ += chunk;
        if (hopIndex_ == hopSize)
        {
            closeHop (sink);
            hopIndex_ = 0;
        }
        if (frameIndex_ == frameSize)
        {
            if (gathering_)
                closeFrame (sink);
            frameIndex_ = 0;
            gathering_ = false;
        }
    }
    next_ += n;
    running_ += n;
}

} // namespace MixDome
