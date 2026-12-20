// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "sound_watch.h"

#include "core/link/labels.h"
#include "core/link/os.h"

#include <algorithm>
#include <chrono>

namespace MixDome {

namespace {

constexpr double kSettle = 4.0;   // seconds looked at before more or fewer parts are worked out
constexpr double kStart = 8.0;    // seconds in which everything is found out, which costs more than keeping it
constexpr double kEase = 0.84;    // of the share: under it there is time for an eighth more parts, with some left over
constexpr double kHeavy = 1.5;    // times the share: too much even for a start
constexpr double kStretch = 10.0; // seconds worked at least between two rests
constexpr double kLongest = 60.0; // of a rest, seconds
constexpr double kStep = 0.1;     // seconds from one step to the next
constexpr double kStopped = 0.5;  // and while the host is stopped
constexpr double kBetween = 1.0;  // seconds with nothing to work on that may lie between two windows: counted
constexpr double kIdle = 10.0;    // after so many the host had stopped: what follows is a start again

double seconds () noexcept
{
    return std::chrono::duration<double> (std::chrono::steady_clock::now ().time_since_epoch ()).count ();
}

} // namespace

//-------------------------------------------------------------------------------------------------
void WorkBudget::took (double worked, double passed, int parts, bool any) noexcept
{
    if (!(passed > 0.0) || worked < 0.0)
        return;
    idle_ = any ? 0.0 : idle_ + passed;
    if (idle_ > kIdle)
    {
        begun_ = false;
        load_ = worked_ = passed_ = stretch_ = 0.0;
    }
    if (idle_ > kBetween)
        return;
    worked_ += worked;
    passed_ += passed;
    stretch_ += passed;
    if (passed_ < (begun_ ? kSettle : kStart))
        return;
    load_ = worked_ / passed_;
    const double most = begun_ ? share_ : kHeavy * share_;
    begun_ = true;
    worked_ = passed_ = 0.0;
    const int now = most_ < 0 ? parts : std::min (most_, parts);
    if (load_ > most)
    {
        if (now > kFewest)
            most_ = std::max (kFewest, static_cast<int> (now * std::clamp (share_ / load_, 0.5, 0.9)));
        else if (stretch_ >= kStretch)
        {
            rest_ = std::clamp (stretch_ * (load_ / share_ - 1.0), kRest, kLongest);
            stretch_ = 0.0;
        }
    }
    else if (most_ >= 0 && load_ < kEase * share_)
        most_ = now + std::max (1, now / 8);
    if (most_ >= parts)
        most_ = -1;
}

double WorkBudget::rest () noexcept
{
    const double now = rest_;
    rest_ = 0.0;
    return now;
}

//-------------------------------------------------------------------------------------------------
SoundWatch::SoundWatch (Link& link, double share) : link_ (link), budget_ (share)
{
    tree_.setStop (&stop_);
}

void SoundWatch::setPairs (std::map<int, int> lastOfFirst)
{
    const std::lock_guard<std::mutex> lock (pairsGuard_);
    pairs_ = std::move (lastOfFirst);
}

void SoundWatch::setWhole (std::vector<int> lasts)
{
    const std::lock_guard<std::mutex> lock (pairsGuard_);
    whole_ = std::move (lasts);
}

std::shared_ptr<const SoundWatch::Found> SoundWatch::newest () const
{
    const std::lock_guard<std::mutex> lock (foundGuard_);
    return found_.empty () ? nullptr : found_.back ();
}

std::vector<std::shared_ptr<const SoundWatch::Found>> SoundWatch::since (uint64_t serial) const
{
    std::vector<std::shared_ptr<const Found>> later;
    const std::lock_guard<std::mutex> lock (foundGuard_);
    for (const auto& f : found_)
        if (f->serial > serial)
            later.push_back (f);
    return later;
}

void SoundWatch::setGone (std::vector<int> slots)
{
    const std::lock_guard<std::mutex> lock (pairsGuard_);
    gone_ = std::move (slots);
}

std::vector<int> SoundWatch::stalled () const
{
    const std::lock_guard<std::mutex> lock (pairsGuard_);
    return stalledOut_;
}

// the instances there are now, and what each of them heard since the last time
void SoundWatch::gather ()
{
    {
        const std::lock_guard<std::mutex> lock (pairsGuard_);
        goneNow_ = gone_;
    }
    for (uint32_t i = 0; i < kSlotCount; ++i)
    {
        Slot& slot = link_.slot (i);
        const uint32_t kind = slot.kind.load (std::memory_order_acquire);
        uint64_t key = kind == kSlotNone ? 0 : slot.sound.load (std::memory_order_acquire);
        PartSettings set {};
        if (key != 0 && kind == kSlotNode && readSettings (link_, i, set) && (set.flags & kSetRole) && (set.role == kRoleAfter || set.role == kRoleBus))
            key = 0; // the whole mix again, after the master, or a bus that holds other parts: no part of it
        const int number = static_cast<int> (i);
        if (std::find (goneNow_.begin (), goneNow_.end (), number) != goneNow_.end ())
            key = 0;
        auto at = ones_.find (number);
        if (key == 0)
        {
            if (at != ones_.end ())
                ones_.erase (at);
            continue;
        }
        if (at == ones_.end ())
            at = ones_.emplace (number, std::make_unique<One> ()).first;
        One& one = *at->second;
        if (key != one.tried || kind != one.kind)
        {
            if (one.tried != 0)
                tree_.forget (number); // another instance has the slot
            one.tried = key;
            one.kind = kind;
            one.broken = true;
            one.newest = heard_.load (std::memory_order_relaxed); // given as long as any other to begin
            one.reader.open (key);
        }
    }
    // the Stage's rate is the session's
    const auto stage = ones_.find (0);
    const double rate = stage == ones_.end () ? 0.0 : stage->second->reader.sampleRate ();
    if (rate != rate_)
    {
        rate_ = rate > 0.0 && tree_.prepare (rate) ? rate : 0.0;
        members_.clear ();
        seen_ = 0;
    }
    if (rate_ <= 0.0)
        return;
    std::map<int, int> last;
    {
        const std::lock_guard<std::mutex> lock (pairsGuard_);
        last = pairs_;
        tree_.setWhole (whole_);
    }
    // the instances the host has stopped calling while it calls the Stage (both by the sound's own clock)
    stalled_.clear ();
    const int64_t heard = heard_.load (std::memory_order_relaxed);
    for (const auto& [number, one] : ones_)
        if (one->kind != kSlotStage && heard - one->newest > kStalled)
            stalled_.push_back (number);
    {
        const std::lock_guard<std::mutex> lock (pairsGuard_);
        stalledOut_ = stalled_;
    }
    const auto isStalled = [&] (int number) { return std::find (stalled_.begin (), stalled_.end (), number) != stalled_.end (); };
    membersNow_.clear ();
    for (const auto& [number, one] : ones_)
    {
        if (one->reader.key () == 0 || one->reader.sampleRate () != rate_ || isStalled (number))
            continue;
        const auto kind = one->kind == kSlotStage ? SoundTree::Kind::kMix : one->kind == kSlotFirst ? SoundTree::Kind::kBusFirst : one->kind == kSlotLast ? SoundTree::Kind::kBusLast : SoundTree::Kind::kPart;
        int pair = -1;
        const auto there = [&] (int other) { return ones_.count (other) && !isStalled (other) ? other : -1; };
        for (const auto& [first, end] : last)
        {
            if (first == number && end != 0)
                pair = there (end);
            if (end == number)
                pair = there (first);
        }
        membersNow_.push_back ({number, kind, pair});
    }
    const auto same = [] (const SoundTree::Member& a, const SoundTree::Member& b) { return a.number == b.number && a.kind == b.kind && a.pair == b.pair; };
    if (!std::equal (membersNow_.begin (), membersNow_.end (), members_.begin (), members_.end (), same))
    {
        members_ = membersNow_;
        tree_.setMembers (members_);
    }
    for (const SoundTree::Member& m : members_)
    {
        One& one = *ones_.at (m.number);
        const uint64_t lost = one.reader.take (blocks_, sound_) + (one.broken ? 1 : 0);
        if (blocks_.empty ())
            continue;
        one.broken = false;
        one.newest = blocks_.back ().nanos;
        tree_.add (m.number, lost, blocks_, sound_);
        if (m.number == 0)
            heard_.store (blocks_.back ().nanos, std::memory_order_release);
    }
    for (int number : stalled_) // only to know when it is called again
    {
        One& one = *ones_.at (number);
        one.reader.take (blocks_, sound_);
        if (blocks_.empty ())
            continue;
        one.broken = true;
        one.newest = blocks_.back ().nanos;
    }
}

void SoundWatch::step (int64_t now)
{
    const double began = seconds ();
    const double passed = last_ ? static_cast<double> (now - last_) * 1e-9 : 0.0;
    last_ = now;
    if (const bool light = !watched_.load (std::memory_order_acquire); light != light_)
    {
        light_ = light;
        lightDue_ = now;
        last_ = now; // what is there now came in before: not this step's time
    }
    if (now < restUntil_ || (light_ && now < lightDue_))
        return;
    if (light_)
        lightDue_ = now + static_cast<int64_t> (kLight * 1e9);
    tree_.setMost (light_ ? 0 : budget_.most ());
    if (restUntil_ != 0)
    {
        restUntil_ = 0;
        for (const auto& [number, one] : ones_) // from what is written now on
        {
            one->reader.open (one->tried);
            one->broken = true;
        }
    }
    gather ();
    if (rate_ <= 0.0)
        return;
    while (!stop_.load (std::memory_order_acquire) && tree_.work (now))
    {
        if (tree_.counts ().shares == seen_)
            continue;
        seen_ = tree_.counts ().shares;
        if (light_)
            continue;
        auto found = std::make_shared<Found> ();
        found->serial = ++serial_;
        found->shares = tree_.shares ();
        found->from = found->shares.nanos;
        found->to = found->from + static_cast<int64_t> (static_cast<double> (found->shares.frames) * tree_.frame () / rate_ * 1e9);
        for (const SoundTree::Member& m : members_)
            if (m.kind == SoundTree::Kind::kBusFirst || (m.kind == SoundTree::Kind::kMix && m.pair < 0))
            {
                found->buses[m.number] = tree_.bus (m.number);
                found->chains[m.number] = tree_.chain (m.number);
            }
            else if (m.kind != SoundTree::Kind::kMix)
                found->into[m.number] = tree_.into (m.number);
        found->frame = tree_.frame ();
        found->seconds = tree_.frame () / rate_;
        for (int b = 0; b < tree_.ruler ().bands (); ++b)
        {
            found->weight.push_back (tree_.ruler ().weight (b));
            found->hz.push_back (tree_.ruler ().hz (b));
        }
        found->load = budget_.load ();
        const std::lock_guard<std::mutex> lock (foundGuard_);
        if (watched_.load (std::memory_order_acquire)) // or setWatched () has taken the last one away
        {
            found_.push_back (std::move (found));
            if (found_.size () > kKept)
                found_.pop_front ();
        }
    }
    const bool any = tree_.counts ().windows != windows_;
    windows_ = tree_.counts ().windows;
    if (any)
        lastWindow_ = now;
    if (light_)
        return; // what it takes now says nothing of what it takes when watched
    budget_.took (seconds () - began, passed, static_cast<int> (std::count_if (members_.begin (), members_.end (), [] (const SoundTree::Member& m) { return m.kind == SoundTree::Kind::kPart; })), any);
    if (const double rest = budget_.rest (); rest > 0.0)
    {
        restUntil_ = now + static_cast<int64_t> (rest * 1e9);
        rests_.fetch_add (1, std::memory_order_relaxed);
    }
}

double SoundWatch::pause (int64_t now) const noexcept
{
    const int64_t until = std::max (restUntil_, light_ ? lightDue_ : 0);
    if (until > now)
        return static_cast<double> (until - now) * 1e-9;
    return now - lastWindow_ > static_cast<int64_t> (kBetween * 1e9) ? kStopped : kStep;
}

void SoundWatch::setWatched (bool watched)
{
    {
        const std::lock_guard<std::mutex> lock (foundGuard_);
        watched_.store (watched, std::memory_order_release);
        if (!watched)
            found_.clear ();
    }
    {
        const std::lock_guard<std::mutex> lock (napGuard_);
        wake_ = true;
    }
    nap_.notify_all ();
}

void SoundWatch::run ()
{
    Os::lowerThisThread ();
    while (!stop_.load (std::memory_order_acquire))
    {
        try
        {
            step (soundNanos ());
        }
        catch (...) // no memory to be had: from the start again, after a while
        {
            rate_ = 0.0;
            restUntil_ = soundNanos () + static_cast<int64_t> (WorkBudget::kRest * 1e9);
        }
        std::unique_lock<std::mutex> lock (napGuard_);
        nap_.wait_for (lock, std::chrono::duration<double> (pause (soundNanos ())), [this] { return wake_; });
        wake_ = false;
    }
}

void SoundWatch::start ()
{
    stop ();
    stop_.store (false, std::memory_order_release);
    thread_ = std::thread ([this] { run (); });
}

void SoundWatch::stop () noexcept
{
    {
        const std::lock_guard<std::mutex> lock (napGuard_);
        stop_.store (true, std::memory_order_release);
        wake_ = true;
    }
    nap_.notify_all ();
    if (thread_.joinable ())
    {
        Os::raiseThread (thread_.native_handle ()); // on a busy computer it might not come to its end for seconds
        thread_.join ();
    }
    stop_.store (false, std::memory_order_release);
}

} // namespace MixDome
