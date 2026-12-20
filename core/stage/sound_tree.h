// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The session's tree from its sound: the sounds the instances keep go in as they come, and each
// part's bus, with its fader and pan there, comes out (DESIGN.md section 5.8). It lines the
// sounds up (line_up), looks for who is in which bus once a second and reads the faders of
// those found every 4 frames (parents), and reads a part's delay by its sound when a bus does not
// add up without it. From that it makes each part's share of what the Stage hears (shares).
//
// For a background thread: one call of work () is one window's work, and nothing waits for it.

#pragma once

#include "core/stage/line_up.h"
#include "core/stage/parents.h"
#include "core/stage/shares.h"

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

namespace MixDome {

class SoundTree
{
public:
    enum class Kind
    {
        kPart,     // a Node on a track or a return
        kBusFirst, // what a bus hears at its start
        kBusLast,  // what it sends on
        kMix       // the Stage: the clock of it all, and a bus itself where no Bus First stands for it (pair -1)
    };
    struct Member
    {
        int number; // the caller's: a slot
        Kind kind;
        int pair;   // a bus's other end (for the mix, the Bus First on its channel), or -1
    };

    bool prepare (double sampleRate); // forgets everything; false for an unusable rate
    double sampleRate () const noexcept { return ruler_.sampleRate (); }

    // Who is there. Those not named any more, and those of another kind now, are forgotten.
    void setMembers (const std::vector<Member>& members);
    void forget (int number); // another instance has that number now

    // What SoundReader::take () gave, and returned.
    void add (int number, uint64_t lost, const std::vector<SoundBlock>& blocks, const std::vector<float>& sound);

    // The next window's work, if its sound is there (now: soundNanos ()). False when there is none to do.
    bool work (int64_t now);

    struct Into
    {
        int bus = -1;       // the number of its bus's Bus First (or the mix's); -1: not found, or found in two alike
        bool read = false;  // fader is of the last window the bus could be read in
        FaderPan fader {};
        int64_t nanos = 0;  // when the fader was heard
        int late = 0;       // samples, read by the sound: 0 where the host lines it up
        int also = -1;      // another bus it is heard in, too: no one share is all of it (-1: none)
    };
    struct Bus
    {
        bool heard = false;  // it sounded in the last window
        double left = 1.0;   // the part of its sound its children do not explain, there (0 to 1)
        int children = 0;
    };
    Into into (int number) const;
    Bus bus (int number) const;

    // Each part's share of what the Stage hears, the last second of it that is worked out. New ones are
    // told by counts ().shares.
    int frame () const noexcept { return ruler_.frame (); } // samples
    const Shares& shares () const noexcept { return shares_; }
    void setStop (const std::atomic<bool>* stop) noexcept { stop_ = stop; maker_.setStop (stop); } // ends work () soon, nothing found
    void setMost (int parts) noexcept { maker_.setMost (parts); } // worked out at most (ShareMaker::setMost)
    void setWhole (std::vector<int> lasts) { maker_.setWhole (std::move (lasts)); } // buses with a share of their own (ShareMaker::setWhole)
    const SoundRuler& ruler () const noexcept { return ruler_; }
    ShareMaker::Chain chain (int bus) const { return maker_.chain (bus); } // what a bus does, as last heard

    struct Counts
    {
        uint64_t windows = 0;  // worked out
        uint64_t searches = 0; // those in which who is where was asked
        uint64_t all = 0;      // buses asked with every sound there is, not only those likely in them
        uint64_t gaps = 0;     // times a bus could not be read for want of a child's sound
        uint64_t delays = 0;   // delays read by the sound and used
        uint64_t shares = 0;   // times each part's share was worked out
        uint64_t breaks = 0;   // times the windows did not follow on one another
    };
    const Counts& counts () const noexcept { return counts_; }

private:
    struct One
    {
        Member member {};
        bool here = false; // in this window
        uint64_t hereAt = 0; // the last search it was in
        uint64_t got = 0, gotThen = 0; // times sound came from it; and when it was last waited for in vain
        bool gone = false;             // it was, and nothing has come since: not waited for again
        std::vector<float> sound;
        SoundSpectrum spectrum;
        bool held = false; // its bus could be read in this window, all its children there
        Into into;
        Bus bus;
        int unfound = 0;   // windows asked in which it sounded and had no bus
        int patience = kPatience;
        int astray = 0;    // a bus: searches in a row in which it did not add up
        double asked = 0.0; // a bus: what was left when all sounds were last tried in it
        int untilAll = 0;  // and searches till they are all tried again
    };
    static constexpr int kEvery = 6;        // windows from one search to the next: about a second
    static constexpr int kAskAll = 16;      // searches from one with all sounds to the next, for a bus that adds up
    static constexpr int kAskLost = 4;      // and for one that has not added up for kPatience of them
    static constexpr double kMoreLeft = 4.0; // so many times more left than then: all are tried at once
    static constexpr int kPatience = 8;     // searches a bus does not add up, and a part has none, before its delay is looked for
    static constexpr int kDelayWindows = 40;
    static constexpr int kDelaySounds = 32; // at once
    static constexpr double kClear = 5.0;   // a delay's peak: lower ones are chance

    bool isBus (const One& one) const noexcept { return one.member.kind == Kind::kBusFirst || (one.member.kind == Kind::kMix && one.member.pair < 0); }
    static bool isSound (const One& one) noexcept { return one.member.kind == Kind::kPart || one.member.kind == Kind::kBusLast; }
    const One* find (int number) const noexcept;
    One* find (int number) noexcept { return const_cast<One*> (static_cast<const SoundTree*> (this)->find (number)); }
    const One* around (const One& bus) const noexcept; // the Last of the bus this one goes into
    bool within (const One& bus, const One& last) const noexcept; // this bus ends in it, or is inside the one that does
    void look ();
    enum class Near { kDoes, kDoesNot, kNotAsked };
    Near lookNear (const One& bus, size_t b); // who is in it, asked only of the sounds likely there
    void place ();
    void readFaders (int64_t nanos);
    void makeShares ();
    void lookForDelays ();
    void stopDelays ();

    SoundRuler ruler_;
    std::unique_ptr<LineUp> lined_;
    ParentSearch search_;
    ParentBook book_;
    std::map<int, uint64_t> alone_; // each Bus First without its Bus Last, or not long whole again: the search since which
    FaderReader reader_;
    DelaySearch delay_;
    std::vector<std::unique_ptr<One>> all_;
    const std::atomic<bool>* stop_ = nullptr;
    bool waiting_ = false;
    LineUp::Place at_;
    int64_t due_ = 0; // where the next window starts if nothing breaks
    int untilLook_ = 0;
    std::vector<int> delaySounds_, delayBuses_; // being listened to; none: no search going on
    int delayed_ = 0;
    ShareMaker maker_;
    Shares shares_;
    std::vector<ShareMaker::Sound> partsNow_;
    std::vector<ShareMaker::Bus> busesNow_;
    Counts counts_;

    std::vector<const SoundSpectrum*> spectra_;
    std::vector<int> numbers_, holder_;
    std::vector<ParentSearch::Bus> buses_, askBuses_;
    std::vector<int> near_, nearNumbers_, nearHolder_;
    std::vector<const SoundSpectrum*> nearSpectra_;
    std::unique_ptr<SideFit[][2]> fits_, askFits_;
    size_t fitsFor_ = 0;
    std::vector<One*> kids_;
    std::vector<FaderPan> found_;
    std::vector<const float*> raw_;
};

} // namespace MixDome
