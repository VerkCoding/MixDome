// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// What a bus does to its sound, learnt by listening at its two ends (Bus First and Bus Last), and
// done again to each of its parts (DESIGN.md section 5.9).
//
// A bus's effects hear the sum of its parts, so what each part leaves the bus with cannot be had by
// running it through the effects alone. But what an equaliser and a compressor did to the sum they
// did to every part in it: a filter, and a gain that moves. Those are read from the sum and
// applied to the part. What they do not explain (a reverb, hard clipping) is said, band by band and
// for the middle and the sides apart, so that nothing is taken as known that is not.
//
//   the filter   4096 taps at 48 kHz, learnt over about the last 10 s; one for the middle (left
//                plus right) and one for the sides (left less right), so that a widener, a mono
//                low end and an equaliser of either are followed too
//   the gain     one for all frequencies, every sample, smoothed over 5 ms; or, where that leaves
//                four times less, one smoothed over 0.7 ms (a clipper, which is a gain that moves
//                very fast), or one for each of 8 overlapping bands (a multiband compressor)
//
// Nothing here is for an audio thread.

#pragma once

#include "core/stage/fast_fft.h"
#include "core/stage/parents.h"

#include <cstdint>
#include <vector>

namespace MixDome {

// A stretch of sound, its two channels apart: they are one complex signal to the FFT.
struct Wave
{
    std::vector<float> l, r;
    void assign (size_t n) { l.assign (n, 0.0f); r.assign (n, 0.0f); }
    size_t size () const noexcept { return l.size (); }
};

// Filters of one length, one for each of two channels, by FFT.
class Convolver
{
public:
    struct Filter // half the two filters' sum and half their difference, as spectra
    {
        std::vector<float> pre, pim, qre, qim;
        bool alike = true;
    };
    bool prepare (int taps, int blockSize); // blockSize: a power of two, more than twice the taps
    void set (Filter& f, const double* left, const double* right); // the one channel's and the other's; alike: the same twice
    // one for the middle (left plus right) and one for the sides (left less right), of a sound given as left and right
    void setAcross (Filter& f, const double* middle, const double* sides);
    // out[i] = sum over k of taps[k] in[i + taps - 1 - k], for i under n: in holds n + taps - 1 values
    void run (const Filter& f, const float* inL, const float* inR, int n, float* outL, float* outR);

private:
    int taps_ = 0, size_ = 0;
    FastFftF fft_;
    void put (const double* a, const double* b, double times, std::vector<float>& re, std::vector<float>& im);
    std::vector<float> re_, im_;
};

// What working on a bus takes up, for as long as it is worked on: lent from one to the next.
struct ChainRoom
{
    int frame = 0; // it is laid out for frames of this length; 0: not yet
    Convolver chain, smooth, quick;
    Convolver::Filter smoothBy, quickBy;
    FastFftF longFft, smallFft, lagFft, warpFft;
    std::vector<float> longWindow, shortWindow;
    std::vector<double> tapWindow, centre;                         // centre: short bins by 8 bands
    Wave x, y;                                                     // what came in and went out, middle and sides
    std::vector<double> newCross, newCrossIm, newPower, taps, sideTaps;
    std::vector<float> xre, xim, zre, zim;
    std::vector<float> el, er, gain, quickGain, up, down, upS, downS;
    std::vector<float> ere, eim, yre, yim, bandGain, ml, mr;       // short frames; bandGain: frame by short bin
    std::vector<double> level;                                     // the sum's power over 5 ms, for the curve
    std::vector<int> step;                                         // which step of the curve each instant is on
    std::vector<float> readL, readR;                               // one frame of the reading, for its powers
    std::vector<BandPower> three;
    std::vector<double> outPower, readPower, leftPower, bandLog;   // frame by band, for the look of what is left
    std::vector<BandPower> one, two;
    std::vector<float> warpRe, warpIm, warpCre, warpCim, warpL, warpR; // the moving delay: its windows, and what came in before it was taken out
    std::vector<double> warpAt, warpBy, warpSmooth;                    // where each window's middle is, the delay read there, and smoothed
    std::vector<double> warpCurve;                                     // the delay taken out, sample by sample of what came in
    Wave warpPart;                                                     // a part with the same delay taken out
    std::vector<float> moveWindow, moveM, moveS, moveA, moveB;          // a filter that moves: short windows, and the reading it starts from
    std::vector<float> moveYre, moveYim, moveEre, moveEim;              // short frame by bin: what came out, and the reading
    std::vector<float> moveRe, moveIm, moveKeepRe, moveKeepIm;          // short frame by bin: the gains, and the other way's
    std::vector<double> moveCr, moveCi, moveCd;                         // short frame by bin: the sums the gains are read from
    std::vector<float> moveL, moveR, moveSum;                           // a part, short frame by short frame, and the windows' weight
};

// What listen () found is apply ()'s to use until the next listen () of any follower in the same room.
class ChainFollower
{
public:
    static constexpr int kSegment = 24; // frames worked on at once: about a second
    static constexpr int kLead = 4;     // frames before them, listened to as well

    // the ruler and the room outlive this
    bool prepare (SoundRuler& ruler, ChainRoom& room);
    void forget (); // another bus

    // In frames, how much sound the calls below need before the segment and after it.
    int before () const noexcept { return 2 + (delay_ + frame_ - 1) / frame_; }
    static constexpr int kAfter = 1;
    static constexpr int kMaxDelayFrames = 8;

    // One segment. first: from kLead + before () frames before it to kAfter after it. last: from
    // kLead before it to its end. whole: false where either has a hole (what was learnt before is used).
    // The filter takes in every segment, or every fifth where it explains all but a trace.
    void listen (const Wave& first, const Wave& last, bool whole);

    // The same done to a part of what came in: from before () frames before the segment to kAfter
    // after it; out: the segment.
    void apply (const Wave& in, Wave& out);
    // The same with the slow gain, where the fast or the band gains were used: what the part would
    // be by the plainer reading of the bus. The two readings may differ only by what the faster ones
    // took from a sound they cannot see, a phase that moves (DESIGN.md section 5.9).
    void applySlow (const Wave& in, Wave& out);
    bool quick () const noexcept { return fast_ || many_; } // the fast or the band gains were used
    // The same with a gain that also follows the sum's level from instant to instant: a saturator or
    // a clipper takes the most from the sum's peaks, and a part away from them keeps more than the
    // gain read over 5 ms gives it. Only where that gain explains much more of the bus (curved ()).
    void applyCurve (const Wave& in, Wave& out);
    bool curved () const noexcept { return curved_; }
    // What is left looks like a delay or a filter that moves (tape wow and flutter, vibrato, a drift,
    // an auto-filter): it rises with frequency, and the powers, frame by frame, still go with the
    // reading. Only where a five-hundredth of the bus or more is left.
    bool moving () const noexcept { return moving_; }
    // How far a delay between what comes in and what goes out moved in the last segment, in samples,
    // where it moved enough to be taken out (tape wow and flutter, a drift); 0 where it held still.
    double warp () const noexcept { return warp_; }
    // A filter that moves (a phaser, a chorus, an auto-filter) followed short frame by short frame,
    // where that leaves much less unexplained; apply () and the others do the same to the parts.
    bool followsMoves () const noexcept { return moveOn_; }
    bool followsMovesOnInput () const noexcept { return moveOn_ && moveOnInput_; } // followed from what came in, with its delay only

    // the part of what came out that the filter and the gain do not explain (0 to 1 and more), in
    // the middle (side 0) and at the sides (1)
    double left (int frame, int band, int side) const noexcept { return left_[static_cast<size_t> ((frame * bands_ + band) * 2 + side)]; }
    double leftOver () const noexcept { return over_; } // of the whole segment; 0 when it is silent
    bool nothing () const noexcept { return nothing_; } // what comes out is what came in
    bool many () const noexcept { return many_; }       // a gain for each band was used
    bool fast () const noexcept { return fast_; }       // a gain that moves within a millisecond was used
    uint64_t learnt () const noexcept { return learnt_; } // times the filter was learnt
    int delay () const noexcept { return delay_; }      // samples from first to last, of its own (0 when the host counts it in)

    // How much later `last` is, read by the sound over a segment each, and how clearly (5 and more:
    // not by chance). first and last: n samples of the same stretch.
    struct Delay
    {
        int samples = 0;
        double clear = 0.0;
    };
    Delay findDelay (const float* firstL, const float* firstR, const float* lastL, const float* lastR, int n);
    void setDelay (int samples); // forgets what was learnt

private:
    static void turn (const Wave& in, Wave& out); // left and right into middle and sides, or back
    void filter (const Convolver::Filter& by, const Wave& in, int inBefore, int from, int to, float* l, float* r);
    void readGain (const float* yl, const float* yr, int n, bool quickly, std::vector<float>& gain);
    static void smoother (Convolver& c, Convolver::Filter& f, int length);
    void learn (const float* xl, const float* xr, int inBefore, int rounds);
    void readBands ();
    void readGains ();
    void weigh ();
    void readCurve ();
    void readLook (); // moving_
    void dewarp (const float* x, const float* y, int n); // takes a delay that moves out of what came in
    void followMoves (int n);                            // moveOn_
    double readMoves (int n, bool onInput, std::vector<double>& left); // gains into the room, and what they leave
    void spectra (const float* l, const float* r, int n, std::vector<float>& re, std::vector<float>& im);
    void moveApply (Wave& out);   // where a filter that moves is followed
    const Wave& unwarped (const Wave& in); // a part with the delay taken out that was taken out of what came in
    void moveThrough (Wave& out); // the gains in the room, done

    SoundRuler* ruler_ = nullptr;
    ChainRoom* room_ = nullptr;
    int frame_ = 0, bands_ = 0, taps_ = 0, swing_ = 0, flick_ = 0, short_ = 0, hop_ = 0;
    Convolver::Filter chain_, across_;            // chain_: for middle and sides; across_: the same for left and right
    std::vector<double> cross_, crossIm_, power_; // the filters' sums, over the last seconds
    std::vector<double> left_;
    double over_ = 0.0;
    uint64_t learnt_ = 0;
    int untilLearn_ = 0;
    bool many_ = false, fast_ = false, nothing_ = false, curved_ = false, moving_ = false;
    std::vector<float> curve_; // the gain by the curve, for the segment
    std::vector<double> warpPast_; // the delay's middle in each of the last segments
    double warp_ = 0.0;
    int stillFor_ = 0;       // segments of sound in a row that left next to nothing and moved nothing
    double plainOver_ = 0.0; // what the filter and the gain leave, before a filter that moves is followed
    bool moveOn_ = false, moveOnInput_ = false; // a filter that moves is followed; on what came in, not on the reading
    int moveFrames_ = 0;
    std::vector<double> leftKeep_, leftOther_;
    bool heardLast_ = false; // the last segment had sound to learn from
    int delay_ = 0;
};

} // namespace MixDome
