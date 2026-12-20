// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The work by the sound (sound_tree) on a thread of its own, beside the audio and below it in
// priority: it takes what the instances kept (core/link/sound.h), and leaves its newest answer for
// whoever draws (DESIGN.md section 5.10). Nothing ever waits for it. When it is late, what it
// missed is a gap, and what it says is old: told by the moment each answer carries.
//
// It keeps to a share of one core. Where the work would take more (a slow computer, a busy one, a
// very large project), fewer parts are worked out, the loudest in the mix first; the others are
// not sure until there is time for them. Where even that is too much it rests between stretches.
// What makes a part sure is the same at all times.

#pragma once

#include "core/link/link.h"
#include "core/link/sound.h"
#include "core/stage/sound_tree.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace MixDome {

// How many parts there is time for: told once a second what the work took.
class WorkBudget
{
public:
    static constexpr double kShare = 0.20;  // of one core, at most, over some seconds
    static constexpr int kFewest = 4;       // parts: with fewer it is better to rest
    static constexpr double kRest = 4.0;    // seconds at least, longer than a ring holds sound

    explicit WorkBudget (double share = kShare) noexcept : share_ (share) {}
    // seconds worked in the last so many seconds, with this many parts to work out; any: there was
    // something to work on. Time without is not counted, and after some of it all begins again.
    void took (double worked, double passed, int parts, bool any) noexcept;
    int most () const noexcept { return most_; }       // parts, or -1: all
    double rest () noexcept;                           // seconds to rest now (0: none); asked once
    double load () const noexcept { return load_; }    // of one core, over the last seconds

private:
    double share_;
    double load_ = 0.0, rest_ = 0.0;
    double worked_ = 0.0, passed_ = 0.0, stretch_ = 0.0; // since the last look, and since the last rest
    double idle_ = 0.0;
    int most_ = -1;
    bool begun_ = false;
};

class SoundWatch
{
public:
    // One answer: a second of the mix, worked out.
    struct Found
    {
        uint64_t serial = 0;  // 1 for the first
        int64_t from = 0, to = 0; // when the Stage heard its sound (soundNanos ())
        Shares shares;        // numbers are slots
        std::map<int, SoundTree::Into> into;    // each part's and each Bus Last's place
        std::map<int, SoundTree::Bus> buses;    // by Bus First, and the Stage where none stands for it
        std::map<int, ShareMaker::Chain> chains; // what each of them does, as last heard
        std::vector<double> weight, hz;         // of the shares' bands: the ear's weight in their powers, their middles
        double seconds = 0.0;                   // of one of the shares' frames
        int frame = 0;                          // the same, in samples
        double load = 0.0;    // what the work takes of one core
    };

    explicit SoundWatch (Link& link, double share = WorkBudget::kShare); // the link outlives this
    ~SoundWatch () { stop (); }
    SoundWatch (const SoundWatch&) = delete;
    SoundWatch& operator= (const SoundWatch&) = delete;

    // Which Bus Last ends the bus that a Bus First begins, slot by slot; the Bus First at the start of
    // what is done to the whole mix has the Stage's slot (0). From the next step on.
    void setPairs (std::map<int, int> lastOfFirst);

    // The buses to be worked out as one sound as well, by Bus Last (ShareMaker::setWhole).
    void setWhole (std::vector<int> lasts);

    // Instances whose process has ended without giving their slots back: as good as gone.
    void setGone (std::vector<int> slots);

    // Nodes, Bus Firsts and Bus Lasts the host has not called for kStalled seconds while it called
    // the Stage, by slot: bypassed in a host that then leaves a plug-in out (REAPER, Studio Pro), on
    // a muted track a host does not process, or in a project tab that does not play. Left out until
    // their sound comes again, as if not there: what they would have explained is then sound from
    // no Node, which is said, where waiting for it held up everything that goes the same way.
    std::vector<int> stalled () const;
    static constexpr int64_t kStalled = 2000000000;

    void start (); // the thread; not for an audio thread
    void stop () noexcept; // when it has ended: after the part being worked on

    // Whether anyone looks at the answers (the Stage's window is open). While nobody does, the thread
    // looks once in kLight seconds at the last two that the instances kept, only to know who is in
    // which bus and what each bus does when somebody looks again; it leaves no answer, and the
    // last one is taken away, since it would be old by then. Watched at first.
    void setWatched (bool watched);
    static constexpr double kLight = 10.0;

    // One step of the thread's, for tests and tools that bring their own: takes what is there and
    // works until nothing is left to do. now: soundNanos ().
    void step (int64_t now);
    double pause (int64_t now) const noexcept; // seconds the thread rests after a step

    // The newest answer, or null. It is not changed any more. For any thread but an audio one.
    std::shared_ptr<const Found> newest () const;
    // All later than that one that are still kept (the last kKept), the oldest first.
    std::vector<std::shared_ptr<const Found>> since (uint64_t serial) const;
    static constexpr size_t kKept = 6;

    // Sound the Stage heard this much after an answer's is no longer what the answer speaks of.
    static constexpr int64_t kTooOld = 2500000000;
    int64_t heard () const noexcept { return heard_.load (std::memory_order_acquire); } // the newest sound of the Stage's, when it was heard
    // Whether a part is to be drawn as sure: its own doubt, and the answer's age.
    bool sure (const Found& found, const Share& share) const noexcept { return share.sure () && heard () - found.to <= kTooOld; }

    double load () const noexcept { return budget_.load (); } // from the thread that steps
    uint64_t rests () const noexcept { return rests_.load (std::memory_order_relaxed); }

private:
    struct One
    {
        SoundReader reader;
        uint64_t tried = 0;   // the key that was opened last, or could not be
        uint32_t kind = 0;
        bool broken = true;   // what comes next does not go on from what came before
        int64_t newest = 0;   // when its newest sound was written, or it was opened
    };
    void gather ();
    void run ();

    Link& link_;
    SoundTree tree_;
    double rate_ = 0.0;
    std::map<int, std::unique_ptr<One>> ones_; // by slot
    std::vector<SoundTree::Member> members_, membersNow_;
    std::map<int, int> pairs_;
    std::vector<int> whole_, gone_, goneNow_;
    std::vector<int> stalled_, stalledOut_; // the thread's own, and the copy for others
    mutable std::mutex pairsGuard_;
    std::vector<SoundBlock> blocks_;
    std::vector<float> sound_;

    WorkBudget budget_;
    int64_t last_ = 0, restUntil_ = 0;
    uint64_t serial_ = 0, seen_ = 0, windows_ = 0;
    std::atomic<int64_t> heard_ {0};
    std::atomic<uint64_t> rests_ {0};

    mutable std::mutex foundGuard_;
    std::deque<std::shared_ptr<const Found>> found_;
    std::atomic<bool> watched_ {true};
    bool light_ = false;     // the thread's own: how it works now
    int64_t lightDue_ = 0;   // when it looks next, while light
    int64_t lastWindow_ = 0; // when there last was something to work on

    std::thread thread_;
    std::mutex napGuard_;
    std::condition_variable nap_; // ends a pause: somebody looks, or the end
    bool wake_ = false;
    std::atomic<bool> stop_ {false};
};

} // namespace MixDome
