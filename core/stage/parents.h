// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// Which bus each part goes into, and through what fader and pan, found by the sound alone
// (DESIGN.md section 5.8).
//
// What a bus hears at its start (its Bus First) is the sum of what is sent to it, each times a
// fader and a pan, and nothing else: no equaliser, no compressor, nothing to guess. So in a
// window of 4 frames (0.17 s), non-negative least squares on the spectra says how much of each
// sound it takes to make what the bus hears. A sound is in the bus when the bus adds up to what
// was found and adds up clearly worse without that sound.
//
// The sounds tried are the Nodes' and the Bus Lasts' (a bus in a bus), all of one window: the
// same stretch of the project's time, to the sample (core/stage/line_up.h).
//
// Nothing here is for an audio thread. Memory grows with the parts and is then kept.

#pragma once

#include "core/stage/fast_fft.h"
#include "core/stage/nnls.h"

#include <array>
#include <cstdint>
#include <deque>
#include <utility>
#include <vector>

namespace MixDome {

// One sound's window as spectra: band by band, and in each band frame by frame, real and
// imaginary parts by turns.
struct SoundSpectrum
{
    std::vector<double> left, right;
    double energy = 0.0; // the sum of both sides' squares
};

// One frame's power in one band: each side's, and what the two have in common.
struct BandPower
{
    double left = 0.0, right = 0.0, both = 0.0;
    double sum () const noexcept { return left + right; }
    double middle () const noexcept { return 0.5 * sum () + both; } // of left plus right
    double sides () const noexcept { return 0.5 * sum () - both; }  // of left less right
};

// The frames, bins and bands of a sample rate.
class SoundRuler
{
public:
    static constexpr int kFrames = 4;

    bool prepare (double sampleRate); // false for an unusable rate
    double sampleRate () const noexcept { return rate_; }
    int frame () const noexcept { return frame_; }             // 2048 at 44.1 and 48 kHz, 4096 at 88.2 and 96
    int samples () const noexcept { return kFrames * frame_; } // a window's
    int bands () const noexcept { return static_cast<int> (at_.size ()) - 1; } // 20 Hz to 20 kHz
    int searched () const noexcept { return searched_; } // the first so many, up to 16 kHz, say who is in which bus: above, some sounds have nothing and others only noise
    int bandStart (int band) const noexcept { return at_[static_cast<size_t> (band)]; } // in left and right; bands () gives their length
    double weight (int band) const noexcept { return weight_[static_cast<size_t> (band)]; } // K, of power: what powers () has in it and spectrum () has not
    double hz (int band) const noexcept { return hz_[static_cast<size_t> (band)]; } // its middle

    // sound: samples () pairs, left and right. A value that is no number makes it silence (and false).
    bool spectrum (const float* sound, SoundSpectrum& out);

    // One frame's power in each band, bands () of them, weighed as the ear hears loudness (K).
    void powers (const float* left, const float* right, BandPower* out);

private:
    double rate_ = 0.0;
    int frame_ = 0, searched_ = 0;
    FastFftF fft_;
    std::vector<float> window_, re_, im_;
    std::vector<double> weight_, hz_; // a band's
    std::vector<int> bin_; // the bins taken, band by band, one after the other
    std::vector<int> at_;
};

// What one side of a bus's start is made of, in one window.
struct SideFit
{
    struct Sound
    {
        int node;     // index in the list given
        double worse; // how many times more is left unexplained without it
        double gain;  // its two sides' gains into this side, added
    };
    bool heard = false;  // false: nothing sounded, or no answer
    double left = 1.0;   // the part of the sound (each band counted alike) left unexplained: 0 to 1
    std::vector<Sound> sounds;
};

// The least squares both classes below stand on.
class SoundSums
{
public:
    // rows: each sound's left, then each one's right. Adds up, for each target and side, the
    // products of all rows with each other and with the target, each band weighed so that the
    // quiet top counts as much as the loud bottom.
    struct Target
    {
        double energy[2];
        std::vector<double> gram[2], rhs[2];
    };
    void add (const SoundRuler& ruler, const SoundSpectrum* const* sounds, int count, const SoundSpectrum* const* targets, int targetCount);
    const Target& target (int i) const noexcept { return targets_[static_cast<size_t> (i)]; }

private:
    std::vector<Target> targets_;
    std::vector<double> band_, weight_;
    std::vector<const double*> row_;
};

class SoundSolve
{
public:
    // The sums of one target's side: what is asked next is asked of these. out: for each sound, not
    // to be used at all when not 0 (null: all are). ridge: what keeps two sounds that are alike apart.
    // slack: the rows left aside may together take this much of what is left unexplained, and no more
    // (0: none); they are what fits the rounding and the noise.
    void begin (const SoundSums::Target& t, int side, int count, const char* out, double ridge, double slack = 0.0);
    // with all, or with all but those marked: the part left unexplained; negative: no answer
    double all ();
    double without (const char* marked);
    // of the answer of all (): a row's gain, and the part of the target's energy it stands for
    double gain (int row) const noexcept { return gain_[static_cast<size_t> (row)]; }
    double share (int row) const noexcept { return share_[static_cast<size_t> (row)]; }

private:
    // The least squares with these rows of on_ (h: a start, and the answer): the part left. With many
    // rows, few of which take part, it is solved with those alone, every other is held against what
    // they leave, and those that could take from it are let in, until none can: the same answer.
    double solve (const std::vector<int>& rows, std::vector<double>& h);
    double solveAll (const std::vector<int>& rows, std::vector<double>& h); // with all of them at once
    int count_ = 0;
    double energy_ = 0.0, ridge_ = 0.0, slack_ = 0.0;
    std::vector<int> on_, use_;                           // rows that sound, into gain_
    std::vector<double> gram_, rhs_, scale_;              // of those rows, each scaled to 1
    std::vector<double> gain_, share_, h_, m_, b_, some_; // m_, b_: the part asked for
    std::vector<int> few_, fewAt_;                        // those let in: of on_, and where in the rows asked for
    std::vector<double> fewH_;
    std::vector<char> in_;
    std::vector<std::pair<double, int>> more_;
    Nnls::Workspace ws_;
};

// Two sounds can stand for each other: a bus whose effects are off sends on just what its parts
// bring, so where that bus goes, the bus and its parts together explain the same. What is known
// already decides it: a sound held by a bus is not asked to stand in for that bus, nor a bus for what
// is inside it.
class ParentSearch
{
public:
    struct Bus
    {
        const SoundSpectrum* first; // what its start hears
        int own;                    // which of the sounds is this bus's own Last, or -1
    };
    // One window, all buses at once (the costly part is the same for each): out gets two sides a bus.
    // holder: for each sound, which of them is the Last of the bus known to hold it, or -1.
    void look (const SoundRuler& ruler, const SoundSpectrum* const* sounds, int count, const int* holder, const Bus* buses, int busCount, SideFit (*out)[2]);

private:
    SoundSums sums_;
    SoundSolve solve_;
    std::vector<const SoundSpectrum*> target_;
    std::vector<char> out_, marked_;
};

// The windows' findings kept, and each sound's parent from them. Sounds and buses go by any small
// numbers of the caller's (slots).
class ParentBook
{
public:
    static constexpr double kAddsUp = 3e-3; // a window says something only when less than this is left (-25 dB)
    static constexpr double kNeeded = 4.0;  // a sound is in it when this many times more is left without it
    static constexpr int kTwice = 2;        // seen so often (each side of a window counts)
    static constexpr int kWindows = 128;    // each bus's newest, of those in which it sounded
    static constexpr int kMoved = 4;        // searches in which a sound is found in one bus and no more in another: it moved
    static constexpr int kBoth = 2;         // found in both in more searches than this: it goes into both

    void turn () noexcept { ++turn_; } // a new search: what is added until the next is of one window of time

    // One bus's window; numbers: what each index in the fit stands for.
    void add (int bus, const SideFit (&fit)[2], const int* numbers);
    void forgetBus (int bus);     // gone, or another takes its number
    void forgetSound (int sound);
    void clear ();
    uint64_t now () const noexcept { return turn_; } // the search going on
    // The bus has its other end again, missing since that search: what was found elsewhere since then
    // of the sounds found in it is taken back. While a bus is not whole its sound is heard in the bus
    // that holds it as its members' own, and that would stay held against them for minutes.
    void undoSince (int bus, uint64_t since);

    // The bus this sound goes into, or -1: none found, or two found equally often. sound may be a
    // bus's Last: busOf (its number) is then the bus it ends.
    int parentOf (int sound) const;
    int seen (int sound, int bus) const;
    int elsewhere (int sound, int bus) const; // another bus than this it is found in often enough, the one most often; -1: none

private:
    using Sides = std::vector<std::pair<int, int>>; // (sound, sides)
    struct Window
    {
        uint64_t turn;
        bool asked; // the bus added up, so who is not in found is not in it
        Sides found;
        bool has (int sound) const;
    };
    struct Page
    {
        int bus;
        std::deque<Window> windows;
        Sides seen; // summed over them
    };
    Page* page (int bus);
    bool movedOn (int sound, const Page& from, const Page& to) const;
    static void drop (Page& p, int sound);
    std::vector<Page> pages_;
    uint64_t turn_ = 0;
};

// The faders and pans of one bus's children, window by window (every 4 frames).
struct FaderPan
{
    // gain[a][b]: how much of the part's side b reaches the bus's side a. A fader alone: both
    // [0][0] and [1][1]; a balance: the two differ; REAPER's stereo pan and width cross over.
    float gain[2][2];
};

class FaderReader
{
public:
    // out: count of them. Returns the part of the bus's sound left unexplained, each band counted
    // alike, the worse side; 1 when nothing could be said, 0 and no gains when the bus is silent.
    double read (const SoundRuler& ruler, const SoundSpectrum& first, const SoundSpectrum* const* children, int count, FaderPan* out);

private:
    SoundSums sums_;
    SoundSolve solve_;
};

// How late each sound is against each bus's start, read by the sound: for a host that does not
// line the tracks up (its delay compensation off, a plug-in's latency not told). Only needed where
// a bus does not add up at the positions the host names.
class DelaySearch
{
public:
    bool prepare (const SoundRuler& ruler, int soundCount, int busCount);
    int reach () const noexcept { return reach_; } // samples looked at, early and late (1024 at 48 kHz)

    // One window of samples () pairs each; null: not there. All of one stretch of the project's time.
    void add (const float* const* sounds, const float* const* buses);

    struct Delay
    {
        int samples = 0;    // what the bus hears comes this much later than the sound: negative when the sound is late
        double clear = 0.0; // the peak against what is around it: a sound in the bus stands out, others give about 4
    };
    Delay of (int sound, int bus);

private:
    void transform (const float* sound);
    int window_ = 0, size_ = 0, reach_ = 0, sounds_ = 0, buses_ = 0;
    FastFft fft_;
    std::vector<double> fade_; // the window's ends faded: cut hard, all sounds would click together
    std::vector<double> re_, im_;
    std::vector<double> sre_, sim_; // the window's transforms of the sounds
    std::vector<double> power_;
    std::vector<float> cross_;      // [bus][sound][bin] re, im
    std::vector<char> there_;
};

} // namespace MixDome
