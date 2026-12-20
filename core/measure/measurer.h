// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The measuring of a Node (DESIGN.md section 6).
// Fed blocks of audio with their place on the timeline, it writes hop records and frame
// records to a sink. prepare() allocates; process() allocates nothing, takes no lock and
// calls nothing but the sink, so it may run on an audio thread.

#pragma once

#include "fft.h"
#include "records.h"

#include <cstdint>
#include <vector>

namespace MixDome {

// The frame length N for a sample rate: 2048 at 44.1 and 48 kHz, doubled per doubling of
// the rate (about 43 to 46 ms each).
int frameSizeFor (double sampleRate) noexcept;

// K-weighting (ITU-R BS.1770: the shelving filter and the high-pass, as specified for
// 48 kHz) as a power gain at frequency f in Hz. About +0.69 dB at 997 Hz.
double kWeightPower (double f) noexcept;

// Receives the records. Called from process(): must not allocate or block.
class RecordSink
{
public:
    virtual void onHop (const HopRecord& hop) noexcept = 0;
    virtual void onFrame (const FrameRecord& frame) noexcept = 0;

protected:
    ~RecordSink () = default;
};

class Measurer
{
public:
    struct Block
    {
        int64_t position = 0;  // project time of the block's first sample, used while playing
        bool playing = false;  // false: the timeline runs on from where it was
        bool idle = false;     // true: sums only, no frames (no Stage is listening)
        bool silent = false;   // true: every sample is silence (silence.h), taken for zeros and not looked at
        uint32_t flags = 0;    // kFlagOffline, kFlagBypassed, kFlagMono
    };

    // Allocates for this sample rate and forgets everything measured, but not the frame
    // offset: that is the Stage's to set, and only the Stage moves it (a host sets processing
    // up again, at the same rate or another, while the Stage holds the offset it last wrote;
    // at another rate the Stage sets it to 0 when it sees the new frames). False if the rate is
    // unusable (not positive, or a frame longer than the FFT allows).
    bool prepare (double sampleRate);

    // Forgets the audio and the timeline; keeps the tables. Allocates nothing.
    void reset () noexcept;

    // Moves the frame grid: frames start where (position - offset) is a multiple of N.
    // Takes effect at the next block: the frame being gathered on the old grid is dropped.
    // To be called from the thread that calls process(), between two calls.
    void setFrameOffset (int64_t offset) noexcept { frameOffset_ = offset; offsetChanged_ = true; }

    // right may equal left (a mono bus). n <= 0 does nothing.
    void process (const float* left, const float* right, int32_t n, const Block& block, RecordSink& sink) noexcept;
    void process (const double* left, const double* right, int32_t n, const Block& block, RecordSink& sink) noexcept;

    bool prepared () const noexcept { return frameSize_ > 0; }
    double sampleRate () const noexcept { return sampleRate_; }
    int frameSize () const noexcept { return frameSize_; }
    int hopSize () const noexcept { return hopSize_; }
    int firstBin () const noexcept { return firstBin_; }
    int lastBin () const noexcept { return lastBin_; }
    int sentBins () const noexcept { return sentBins_; }

private:
    template <typename Sample>
    void run (const Sample* left, const Sample* right, int32_t n, const Block& block, RecordSink& sink) noexcept;
    void jump (int64_t position, RecordSink& sink) noexcept;
    void closeHop (RecordSink& sink) noexcept;
    void closeFrame (RecordSink& sink) noexcept;

    double sampleRate_ = 0.0;
    int frameSize_ = 0;
    int hopSize_ = 0;
    int firstBin_ = 0;  // first bin at or above 20 Hz
    int lastBin_ = 0;   // last bin under 20 kHz
    int sentBins_ = 0;

    Fft fft_;
    std::vector<double> window_;   // Hann, numpy.hanning(N)
    std::vector<double> re_, im_;  // the frame being gathered: window x left, window x right
    std::vector<int8_t> bandOf_;   // per bin from firstBin_
    std::vector<double> log2f_;    // per bin from firstBin_
    std::vector<double> kWeight_;  // per bin from firstBin_

    // the timeline
    bool haveTimeline_ = false;
    bool haveHost_ = false;    // the last block was playing: hostNext_ is where the host should be next
    int64_t hostNext_ = 0;
    int jumpStreak_ = 0;       // blocks in a row whose position was not where the last block ended
    bool freeRun_ = false;     // the host's position is not trusted (kFlagFreeTimeline)
    double followed_ = 0.0;    // samples of blocks that followed each other while not trusted
    int64_t next_ = 0;         // timeline position expected for the next sample
    int64_t running_ = 0;      // samples measured since prepare() or reset()
    int64_t frameOffset_ = 0;
    bool offsetChanged_ = false;
    bool afterJumpHop_ = false;
    bool afterJumpFrame_ = false;
    uint32_t blockFlags_ = 0;

    // the hop being summed
    int hopIndex_ = 0;         // place inside the hop's cell of the timeline
    uint32_t hopFrames_ = 0;
    int64_t hopPosition_ = 0;
    int64_t hopRunning_ = 0;
    double sumLL_ = 0.0, sumRR_ = 0.0, sumLR_ = 0.0;
    double peakL_ = 0.0, peakR_ = 0.0;

    // the frame being gathered
    int frameIndex_ = 0;       // place inside the frame's cell of the timeline
    bool gathering_ = false;   // this cell is being gathered from its first sample
    bool blank_ = false;       // all of it silent blocks so far: nothing written to re_ and im_
    int64_t framePosition_ = 0;
    int64_t frameRunning_ = 0;
    double framePeak_ = 0.0;

    FrameRecord frame_ {};
};

} // namespace MixDome
