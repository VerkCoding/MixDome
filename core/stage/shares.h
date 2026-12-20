// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// How much of what the Stage hears is each part's, and how sure that is (DESIGN.md section 5.9).
//
// From the leaves up: each bus's children through their faders and pans (parents) make what the
// bus hears at its start; what the bus does to that (chain) is done again to every part inside it;
// what leaves the bus goes on to the next one; at the top is what the Stage hears. A part is then
// there as a sound of its own, and its level in each band is measured, not estimated.
//
// What is not explained on the way is kept with each part, as a share of the part's own sound:
//   - at a bus's start, all that its children do not add up to, held against each child whole
//     (it could all be that child's);
//   - at its end, what the filter and the gain do not explain, in the bands where the part is, the
//     middle and the sides apart, and more of it for a part that is quiet there.
// Their sum says how far off the part's level can be: the doubt, in dB. Up to 1 dB is sure.
// A part not found in a bus, or with a hole in a sound on its way, has no share and is not sure.
//
// For a background thread. Levels of buses are worked out one frame behind each other, so that a
// filter can look a frame ahead at every one.

#pragma once

#include <array>
#include <unordered_map>
#include "core/stage/chain.h"
#include "core/stage/parents.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace MixDome {

struct Share
{
    int number = 0;                // the part's
    float doubt = 99.0f;           // dB
    std::vector<BandPower> power;  // frame by frame, band by band; empty: it does not reach the Stage
    bool sure () const noexcept { return doubt <= 1.0f; }
};

struct Shares
{
    int64_t position = 0; // of the first frame, in the project's time
    int64_t nanos = 0;    // when the Stage heard it
    int frames = 0, bands = 0;
    std::vector<BandPower> whole; // what the Stage heard
    std::vector<Share> parts;
    std::vector<int> leftOut; // parts with a place that were not worked out, for want of time (ShareMaker::setMost)
};

class ShareMaker
{
public:
    // a window of SoundRuler::samples (), as the tree has found it
    struct Sound // a part's, or what leaves a bus
    {
        int number;
        const float* sound; // null: not there
        int bus;            // the bus it goes into, or -1
        bool read;          // its fader there is known (none where the bus is silent)
        FaderPan fader;
        bool elsewhere;     // heard in another bus too: then its one share is not all of it
        SoundSpectrum* spectrum = nullptr; // of sound, if it is there already; what is in it afterwards is not
    };
    struct Bus
    {
        int number;
        const float* first; // what it hears at its start; null: not there
        int last;           // the Sound that is its end, or -1
        bool top;           // what leaves it is what the Stage hears
        SoundSpectrum* spectrum = nullptr; // of first
    };
    struct Window
    {
        int64_t position, nanos;
        const std::vector<Sound>* sounds;
        const std::vector<Bus>* buses;
        const float* stage; // what the Stage hears; null: not there
        bool stageIsTop;    // no Bus First stands for it: its children go straight into it (the top Bus's first is stage)
        SoundSpectrum* stageSpectrum = nullptr;
    };

    bool prepare (SoundRuler& ruler); // the ruler outlives this
    void clear ();                    // the windows do not go on from the last one; what the buses do is remembered
    void forget (int number);         // another instance has that number now

    void add (const Window& w);

    // One segment's work, when there is sound for it. False: none to do.
    bool work (Shares& out);

    // At most so many parts are worked out from the next segment on, the loudest in the mix first; the
    // others have no share, and so are not sure. Negative: all of them.
    void setMost (int parts) noexcept { most_ = parts; }

    // Buses that are to have a share of their own, each as one sound: all that leaves it, whatever it is
    // made of. By the number of its end (Bus::last); its share has that number. From the next segment on.
    void setWhole (std::vector<int> lasts) { whole_ = std::move (lasts); }

    // Where this becomes true work () ends at once, with nothing found, and the windows are begun again.
    void setStop (const std::atomic<bool>* stop) noexcept { stop_ = stop; }

    static constexpr int kDeepest = 8; // buses in each other

    struct Chain // a bus, for whoever wants to look
    {
        double leftAtStart = 0.0, leftAtEnd = 0.0; // of its last segment, 0 to 1
        bool many = false;
        bool moving = false; // what is left looks like a delay or a filter that moves, and the bus is loud enough in the mix to tell
        double warp = 0.0;   // samples a delay that moves was taken out by, in its last segment (0: it held still)
        bool followsMoves = false; // a filter that moves was followed in its last segment
        int delay = 0;
        uint64_t learnt = 0; // times what it does was learnt, of the seconds it was listened to
    };
    Chain chain (int bus) const;

private:
    static constexpr int kRing = 64; // frames of sound kept of each
    static constexpr int kStage = -1000000; // the Stage's own sound among the others
    struct Note // what was known of an instance in one window
    {
        bool here = false, read = false, elsewhere = false;
        int bus = -1;
        FaderPan fader {};
    };
    struct Past // one instance's last sound
    {
        int number = 0;
        std::vector<float> ring; // empty while all of it is silence
        int silent = 0;          // windows of nothing but zeros, the newest ones
        Note notes[kRing / SoundRuler::kFrames];
        bool named = false; // in this window
        double loud = 0.0;  // about how loud it is in what the Stage hears: falls slowly
        bool chosen = true; // it is worked out
        // frame by frame, like the ring, and band by band
        std::vector<BandPower> power;  // a part's or a Last's: what it brings to its bus; a bus's: what it hears
        std::vector<double> rest;      // a bus's: what its children do not add up to
        double raw[kRing] = {}, brought[kRing] = {}; // all of the sound, and all of it that reaches its bus
        SoundSpectrum before, own;     // the last window's; own: where the caller has none
        SoundSpectrum* now = nullptr;  // this window's
    };
    struct Stream // a part as it leaves a bus
    {
        int part = 0;
        int64_t from = 0;          // its first frame
        std::vector<float> sound;     // empty: silence, or (not kept) the bus it goes into is only a sum and needs none
        bool kept = true;
        std::vector<double> doubt;    // frame by frame, as a share of its energy
        std::vector<BandPower> power; // frame by frame, band by band
    };
    struct Node
    {
        int number = 0, last = -1, level = 0;
        bool top = false, same = false; // same: nothing happens between its start and its end
        bool named = false;
        int back = 0;                   // frames before the segment that the bus around it looks at
        int wait = 0;                   // segments till its delay is looked at again
        ChainFollower follower;
        std::vector<Stream> streams, next; // streams: the last frames of the segment before, as many as the next bus needs
        Chain chain;
    };
    struct Kid
    {
        const Past* past;
        const Node* inner; // the bus that ends in it, or null: a part
        double own;        // its doubt at this bus's start
    };
    Past& past (int number);
    const Past* findPast (int number) const;
    void push (Past& p, const float* sound, const Note& n, SoundSpectrum* spectrum);
    void explain (); // the frames whose faders the newest window makes known: what each bus's children bring it, and what they do not
    Stream take ();  // one to fill, its room kept from an earlier one
    const Note* note (const Past& p, int64_t frame) const; // null: before the first window, or long past
    bool here (const Past* p, int64_t frame) const { const Note* n = p ? note (*p, frame) : nullptr; return n && n->here; }
    void hear (const Past* p, int64_t from, int count, Wave& out) const;
    bool gains (const Past& kid, int bus, int64_t frame, FaderPan& from, FaderPan& to) const;
    // count frames of a sound as the bus hears it; doubt: added to, frame by frame
    void fade (const Past& kid, int bus, const Stream* inner, int64_t from, int count, Wave& out, std::vector<double>* doubt) const;
    void order ();
    void choose (); // the parts worked out in this segment
    void bus (Node& b, int64_t first, Shares& out);
    void itself (Node& b, int64_t first, int back, bool heard, const Past& end);
    void follow (Node& b, const Kid& kid, const Stream* inner, int64_t first, int before, int margin, int back, bool heard, const Past* start, const Past* end, Shares& out);

    SoundRuler* ruler_ = nullptr;
    int frame_ = 0, bands_ = 0;
    bool stopped () const noexcept { return stop_ && stop_->load (std::memory_order_acquire); }
    const std::atomic<bool>* stop_ = nullptr;
    int most_ = -1;
    std::vector<int> whole_;
    std::vector<Past*> ranked_;
    int64_t windows_ = 0;              // taken since the last clear ()
    int64_t next_ = 0;                 // the next segment's first frame, for the lowest buses
    int64_t position_ = 0, nanos_ = 0; // of the first window, and of the last one
    std::vector<std::unique_ptr<Past>> pasts_;
    std::vector<std::unique_ptr<Node>> nodes_;
    std::vector<Node*> order_;

    std::vector<Kid> kids_;
    Wave first_, last_, in_, out_, slow_, curved_;
    std::vector<BandPower> quickPower_, slowPower_;
    std::unordered_map<uint64_t, std::array<double, 8>> lastFrames_; // a part's energy, as it left a bus, in the last frames of its last segment
    ChainRoom room_;
    std::vector<BandPower> power_;
    std::vector<double> doubt_, restLeft_, restRight_;
    std::vector<Stream> spare_; // rooms for streams, done with
};

} // namespace MixDome
