// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// What the work by the sound (sound_watch) says, as the scene has it (DESIGN.md section 5.11): where
// each part is in the mix and whether that is sure, why it is not, the buses and what is missing at
// them, and a bus drawn as one shape. It belongs to the analysis and is called from its thread alone.
//
// The answers come a second at a time and late. They are shown frame by frame behind what is
// heard, always as far behind (late ()), so that what is drawn moves on evenly.

#pragma once

#include "core/measure/records.h"
#include "core/stage/bus_pairs.h"
#include "core/stage/sound_watch.h"

#include <array>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <vector>

namespace MixDome {

class SoundScene
{
public:
    // What is known of one sound in the mix, over the windows of the user's response
    struct Seen
    {
        bool known = false;   // it sounded, and was worked out
        float doubt = 99.0f;  // dB
        double left = 0.0, right = 0.0, both = 0.0; // powers over the short window, all bands
        std::vector<double> bands; // the shares' bands over the long one, both sides, a frame's mean
        double level = -200.0;     // against the mix, dB
        double old = 0.0;          // seconds since it last sounded (it keeps what it had for kHold)
    };
    static constexpr double kHold = 2.5;
    static constexpr float kShown = 6.0f; // dB: with more doubt than this its figures are not used at all

    explicit SoundScene (Link& link, double share = WorkBudget::kShare) : link_ (link), watch_ (link, share) {}
    void start () { watch_.start (); }
    void stop () noexcept { watch_.stop (); }
    SoundWatch& watch () noexcept { return watch_; }

    // Once a step of the analysis, before its parts. now: soundNanos (). afterMaster: a Node after the
    // master's processing is in use, and nothing here is.
    void step (int64_t now, double seconds, double shortSeconds, double longSeconds, bool afterMaster);

    uint32_t way () const noexcept { return way_; } // SceneWay
    double late () const noexcept { return late_; }
    // a part's entry, as the analysis has filled it: its place, sure or not, and why.
    // own: the part's own power in each band (records.h), and times the middle of it as log2 Hz
    struct Own
    {
        double power[kBands] = {}, middle[kBands] = {};
    };
    void put (ScenePart& part, const Own& own);
    // the buses, and an entry for each that is drawn as one shape; after all the parts
    void finish (Scene& scene);

    const Seen* seen (int slot) const noexcept; // what put () took its figures from, or null
    const std::vector<double>& hz () const noexcept { return hz_; } // the bands' middles
    int frame () const noexcept { return frame_; }                  // samples in what a power is of

    // How long a bus has looked as if what it does moves the sound in time (kBusMoves at kPersists
    // seconds): up where what its end leaves looks like a delay or a filter that moves, down where much
    // is left that does not. Where little is left it is kept, since what moves may be taken out well;
    // but only while something that moves was taken out within the last kStill seconds, so that it
    // goes once the effect does.
    struct Moves
    {
        double seconds = 0.0, still = 0.0;
        void count (bool looks, bool takenOut, double left, double its) noexcept;
        bool told () const noexcept;
    };
    static constexpr double kStill = 10.0;

private:
    struct Answer
    {
        std::shared_ptr<const SoundWatch::Found> found;
        std::vector<int> at; // by slot: which of its shares, or -1
        std::vector<double> whole; // the mix in each frame
    };
    struct One // a slot
    {
        Seen seen;
        double unplaced = 0.0; // seconds it has sounded and gone nowhere
        double twice = 0.0;    // seconds it has been heard in more than one bus
        bool leftOut = false;
    };
    struct BusState
    {
        double open = 0.0, lost = 0.0; // seconds
        Moves moves;
    };
    void look (double seconds);
    void take (int64_t now);
    void window (int slot, int64_t end, double shortSeconds, double longSeconds);
    uint32_t why (int slot, uint32_t& bus) const;
    bool folded (int slot) const;
    bool oneShape (int last) const;
    int busOf (int slot) const;
    void place (ScenePart& part, const Seen& seen, const Own* own) const;

    Link& link_;
    SoundWatch watch_;
    uint32_t way_ = 0;

    // the instances
    uint64_t labels_ = ~uint64_t (0), mixed_ = 0;
    double sinceLook_ = 0.0, sincePairs_ = 0.0;
    std::vector<uint64_t> gone_ = std::vector<uint64_t> (kSlotCount, 0); // the generation whose process ended
    std::vector<BusEnd> firsts_, lasts_;
    BusPairs pairs_;
    std::map<int, int> firstOfLast_;
    std::vector<int> whole_; // the Bus Lasts to be drawn as one shape
    struct Fold
    {
        double missing = 0.0; // seconds without figures of the whole
        bool parts = false;   // its parts are drawn meanwhile
    };
    std::map<int, Fold> folds_; // of each of them
    bool any_ = false;       // there are Bus Firsts or Bus Lasts

    // whether the Stage's window is open
    uint64_t ticks_ = 0;
    double sinceTick_ = 1e9;
    bool watched_ = true;

    // the answers
    std::deque<Answer> answers_;
    uint64_t serial_ = 0;
    std::deque<double> needed_; // how late the last ones would have had to be shown
    double late_ = 0.0;
    double watching_ = 0.0;     // seconds since the answers began
    int64_t end_ = 0;           // what is shown ends here
    std::vector<double> hz_, weight_;
    int frame_ = 0;
    std::vector<One> ones_ = std::vector<One> (kSlotCount);
    std::map<int, BusState> buses_; // as found by the sound
    std::vector<double> sum_;
};

} // namespace MixDome
