// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "sound_tree.h"

#include <algorithm>
#include <cstdlib>

namespace MixDome {

namespace {

constexpr double kTooLittle = 1e-7; // left of a bus's sound (-70 dB): more or less of that says nothing

double leftIn (const SideFit (&fit)[2]) noexcept // the worse side's; 0 where neither was heard
{
    return std::max (fit[0].heard ? fit[0].left : 0.0, fit[1].heard ? fit[1].left : 0.0);
}

} // namespace

bool SoundTree::prepare (double sampleRate)
{
    all_.clear ();
    book_.clear ();
    alone_.clear ();
    stopDelays ();
    lined_.reset ();
    waiting_ = false;
    untilLook_ = 0;
    counts_ = {};
    shares_ = {};
    if (!ruler_.prepare (sampleRate) || !maker_.prepare (ruler_))
        return false;
    lined_ = std::make_unique<LineUp> (sampleRate);
    return true;
}

const SoundTree::One* SoundTree::find (int number) const noexcept
{
    for (const auto& one : all_)
        if (one->member.number == number)
            return one.get ();
    return nullptr;
}

void SoundTree::forget (int number)
{
    if (lined_)
        lined_->forget (number);
    book_.forgetBus (number);
    book_.forgetSound (number);
    maker_.forget (number);
    if (One* one = find (number))
    {
        const Member member = one->member;
        *one = One ();
        one->member = member;
        if (member.kind == Kind::kMix)
            waiting_ = false;
    }
    const auto has = [&] (const std::vector<int>& v) { return std::find (v.begin (), v.end (), number) != v.end (); };
    if (has (delaySounds_) || has (delayBuses_))
        stopDelays ();
}

void SoundTree::setMembers (const std::vector<Member>& members)
{
    // a Bus First whose Bus Last leaves: since the search after the last one its Last was in (a host
    // that stops calling it is told some seconds later, and meanwhile its members were heard above)
    std::map<int, uint64_t> since;
    for (const auto& one : all_)
        if (one->member.kind == Kind::kBusFirst && one->member.pair >= 0)
        {
            const auto now = std::find_if (members.begin (), members.end (), [&] (const Member& m) { return m.number == one->member.number; });
            if (now == members.end () || now->pair < 0)
                if (const One* last = find (one->member.pair))
                    since[one->member.number] = last->hereAt + 1;
        }
    std::vector<int> gone;
    for (const auto& one : all_)
    {
        const auto same = [&] (const Member& m) { return m.number == one->member.number && m.kind == one->member.kind; };
        if (std::none_of (members.begin (), members.end (), same))
            gone.push_back (one->member.number);
    }
    for (int number : gone)
    {
        alone_.erase (number);
        forget (number);
        all_.erase (std::remove_if (all_.begin (), all_.end (), [&] (const auto& one) { return one->member.number == number; }), all_.end ());
    }
    for (const Member& m : members)
    {
        if (One* one = find (m.number))
        {
            if (one->member.kind == Kind::kMix && one->member.pair < 0 && m.pair >= 0)
                book_.forgetBus (m.number); // its Bus First stands for it now
            one->member.pair = m.pair;
        }
        else
        {
            all_.push_back (std::make_unique<One> ());
            all_.back ()->member = m;
        }
        // a Bus First without its Bus Last, since when (taken back in place () once it is whole)
        if (m.kind == Kind::kBusFirst && m.pair < 0)
            alone_.try_emplace (m.number, since.count (m.number) ? since[m.number] : book_.now ());
    }
}

void SoundTree::add (int number, uint64_t lost, const std::vector<SoundBlock>& blocks, const std::vector<float>& sound)
{
    One* one = lined_ ? find (number) : nullptr;
    if (!one)
        return;
    lined_->add (number, lost, blocks, sound);
    one->got += !blocks.empty ();
}

bool SoundTree::work (int64_t now)
{
    if (!lined_)
        return false;
    const One* clock = nullptr; // the mix, which comes last of all; without one, any bus
    for (const auto& one : all_)
        if (one->member.kind == Kind::kMix || (!clock && one->member.kind == Kind::kBusFirst))
            clock = one.get ();
    const int n = ruler_.samples ();
    if (!clock || (!waiting_ && !lined_->next (clock->member.number, n, n, at_)))
        return false;
    waiting_ = true;
    for (const auto& one : all_)
    {
        if (stop_ && stop_->load (std::memory_order_acquire))
            return false; // the window is still to be done
        one->sound.resize (static_cast<size_t> (n) * 2);
        const LineUp::Found found = lined_->get (one->member.number, at_, n, one->sound.data (), one->into.late);
        if (found == LineUp::Found::kNotYet && !(one->gone && one->got == one->gotThen))
        {
            if (now < at_.nanos + LineUp::kApart)
                return false;
            one->gotThen = one->got;
        }
        one->gone = found == LineUp::Found::kNotYet;
        one->here = found == LineUp::Found::kHere && ruler_.spectrum (one->sound.data (), one->spectrum);
    }
    waiting_ = false;
    ++counts_.windows;
    if (untilLook_-- <= 0)
    {
        untilLook_ = kEvery - 1;
        look ();
    }
    place ();
    readFaders (at_.nanos);
    makeShares ();
    lookForDelays ();
    return true;
}

const SoundTree::One* SoundTree::around (const One& bus) const noexcept
{
    const One* last = bus.member.kind == Kind::kBusFirst && bus.member.pair >= 0 ? find (bus.member.pair) : nullptr;
    const One* next = last && last->into.bus >= 0 ? find (last->into.bus) : nullptr;
    return next && next->member.kind == Kind::kBusFirst && next->member.pair >= 0 ? find (next->member.pair) : nullptr;
}

bool SoundTree::within (const One& bus, const One& last) const noexcept
{
    if (bus.member.pair == last.member.number)
        return true;
    const One* at = &bus;
    for (size_t step = 0; at && step <= all_.size (); ++step)
    {
        const One* up = around (*at);
        if (up == &last)
            return true;
        at = up ? find (up->member.pair) : nullptr;
    }
    return false;
}

// The sounds likely in a bus: those found there, those found nowhere, those heard there now and
// then, and the bus's own end with what holds it (the search must know which those are). When the
// bus adds up with them as well as it did with all, no other needs to be asked.
SoundTree::Near SoundTree::lookNear (const One& bus, size_t b)
{
    near_.clear ();
    const int number = bus.member.number, count = static_cast<int> (numbers_.size ());
    for (int k = 0; k < count; ++k)
    {
        const int into = find (numbers_[static_cast<size_t> (k)])->into.bus;
        if (into == number || into < 0 || book_.seen (numbers_[static_cast<size_t> (k)], number) > 0)
            near_.push_back (k);
    }
    for (int k = buses_[b].own, step = 0; k >= 0 && step < count; k = holder_[static_cast<size_t> (k)], ++step)
        near_.push_back (k);
    std::sort (near_.begin (), near_.end ());
    near_.erase (std::unique (near_.begin (), near_.end ()), near_.end ());
    if (4 * near_.size () > 3 * numbers_.size ())
        return Near::kNotAsked; // nearly all of them: asked together with the other buses they cost less
    const auto here = [&] (int k) {
        const auto i = std::lower_bound (near_.begin (), near_.end (), k);
        return k < 0 || i == near_.end () || *i != k ? -1 : static_cast<int> (i - near_.begin ());
    };
    nearSpectra_.clear ();
    nearNumbers_.clear ();
    nearHolder_.clear ();
    for (int k : near_)
    {
        nearSpectra_.push_back (spectra_[static_cast<size_t> (k)]);
        nearNumbers_.push_back (numbers_[static_cast<size_t> (k)]);
        nearHolder_.push_back (here (holder_[static_cast<size_t> (k)]));
    }
    const ParentSearch::Bus one {buses_[b].first, here (buses_[b].own)};
    search_.look (ruler_, nearSpectra_.data (), static_cast<int> (near_.size ()), nearHolder_.data (), &one, 1, &fits_[b]);
    for (SideFit& side : fits_[b])
        for (SideFit::Sound& s : side.sounds)
            s.node = near_[static_cast<size_t> (s.node)];
    const double left = leftIn (fits_[b]);
    return left < ParentBook::kAddsUp && left <= kMoreLeft * std::max (bus.asked, kTooLittle) ? Near::kDoes : Near::kDoesNot;
}

// who is in which bus, asked of this window
void SoundTree::look ()
{
    spectra_.clear ();
    numbers_.clear ();
    buses_.clear ();
    for (const auto& one : all_)
        if (one->here && isSound (*one))
        {
            spectra_.push_back (&one->spectrum);
            numbers_.push_back (one->member.number);
        }
    std::vector<One*> of;
    for (const auto& one : all_)
        if (one->here && isBus (*one))
        {
            const auto own = std::find (numbers_.begin (), numbers_.end (), one->member.pair);
            buses_.push_back ({&one->spectrum, own == numbers_.end () ? -1 : static_cast<int> (own - numbers_.begin ())});
            of.push_back (one.get ());
        }
    if (fitsFor_ < buses_.size ())
    {
        fits_.reset (new SideFit[buses_.size ()][2]);
        askFits_.reset (new SideFit[buses_.size ()][2]);
        fitsFor_ = buses_.size ();
    }
    if (spectra_.empty () || buses_.empty ())
        return;
    ++counts_.searches;
    book_.turn ();
    for (const auto& one : all_)
        if (one->here)
            one->hereAt = book_.now ();
    holder_.clear ();
    for (int number : numbers_)
    {
        const One* bus = find (find (number)->into.bus);
        const auto last = bus && bus->member.kind == Kind::kBusFirst ? std::find (numbers_.begin (), numbers_.end (), bus->member.pair) : numbers_.end ();
        holder_.push_back (last == numbers_.end () ? -1 : static_cast<int> (last - numbers_.begin ()));
    }
    // each bus with the sounds likely in it first; with all of them where that does not do, and now and then
    std::vector<size_t> ask;
    std::vector<Near> near (of.size ());
    askBuses_.clear ();
    for (size_t b = 0; b < of.size (); ++b)
    {
        if (stop_ && stop_->load (std::memory_order_acquire))
            return;
        One& bus = *of[b];
        near[b] = lookNear (bus, b);
        if (--bus.untilAll <= 0 || (near[b] != Near::kDoes && bus.astray < kPatience))
        {
            ask.push_back (b);
            askBuses_.push_back (buses_[b]);
        }
    }
    if (!ask.empty ())
        search_.look (ruler_, spectra_.data (), static_cast<int> (spectra_.size ()), holder_.data (), askBuses_.data (), static_cast<int> (ask.size ()), askFits_.get ());
    counts_.all += ask.size ();
    for (size_t b = 0, a = 0; b < of.size (); ++b)
    {
        One& bus = *of[b];
        const bool all = a < ask.size () && ask[a] == b;
        if (!all && near[b] == Near::kNotAsked)
            continue;
        const SideFit (&fit)[2] = all ? askFits_[a++] : fits_[b];
        const double left = leftIn (fit);
        if (all)
        {
            bus.asked = left;
            bus.untilAll = left < ParentBook::kAddsUp ? kAskAll : kAskLost;
        }
        if (left >= ParentBook::kAddsUp)
            ++bus.astray;
        else if (fit[0].heard || fit[1].heard)
            bus.astray = 0;
        book_.add (bus.member.number, fit, numbers_.data ());
    }
    for (const auto& one : all_)
        if (one->here && isSound (*one) && one->into.bus < 0 && one->spectrum.energy > 1e-4)
            ++one->unfound;
}

// each one's bus, from the book; a bus inside itself is no answer
void SoundTree::place ()
{
    // a bus whole again: what its members were found in meanwhile is taken back, search after search,
    // until its Last is placed. Till then its Last is not heard, and they are not known to be inside it.
    for (auto at = alone_.begin (); at != alone_.end ();)
    {
        const One* first = find (at->first);
        const One* last = first && first->member.pair >= 0 ? find (first->member.pair) : nullptr;
        if (!last)
        {
            ++at;
            continue;
        }
        book_.undoSince (at->first, at->second);
        at = last->into.bus >= 0 ? alone_.erase (at) : std::next (at);
    }
    for (const auto& one : all_)
        if (isSound (*one))
        {
            const int bus = book_.parentOf (one->member.number);
            if (bus != one->into.bus)
                one->into.read = false;
            one->into.bus = bus;
            one->into.also = book_.elsewhere (one->member.number, bus);
            if (bus >= 0)
                one->unfound = 0;
        }
    for (const auto& one : all_)
    {
        if (one->member.kind != Kind::kBusLast || one->into.bus < 0)
            continue;
        if (const One* bus = find (one->into.bus); bus && within (*bus, *one))
        {
            one->into.bus = -1;
            one->into.read = false;
        }
    }
}

void SoundTree::readFaders (int64_t nanos)
{
    for (const auto& one : all_)
        one->held = false;
    for (const auto& bus : all_)
    {
        if (!isBus (*bus))
            continue;
        kids_.clear ();
        spectra_.clear ();
        bool whole = bus->here;
        for (const auto& one : all_)
            if (isSound (*one) && one->into.bus == bus->member.number)
            {
                kids_.push_back (one.get ());
                spectra_.push_back (&one->spectrum);
                whole = whole && one->here;
            }
        bus->bus.children = static_cast<int> (kids_.size ());
        if (!whole)
        {
            // one child's sound missing, the others' gains would take its place
            ++counts_.gaps;
            for (One* one : kids_)
                one->into.read = false;
            bus->bus.heard = false;
            bus->bus.left = 1.0;
            continue;
        }
        found_.resize (kids_.size ());
        bus->bus.heard = bus->spectrum.energy > 1e-7;
        bus->bus.left = reader_.read (ruler_, bus->spectrum, spectra_.data (), static_cast<int> (kids_.size ()), found_.data ());
        for (size_t k = 0; k < kids_.size (); ++k)
        {
            Into& into = kids_[k]->into;
            into.read = bus->bus.heard;
            kids_[k]->held = true;
            into.fader = found_[k];
            into.nanos = nanos;
        }
    }
}

void SoundTree::makeShares ()
{
    One* mix = nullptr;
    for (const auto& one : all_)
        if (one->member.kind == Kind::kMix)
            mix = one.get ();
    if (!mix)
        return;
    const int64_t n = ruler_.samples ();
    if (counts_.windows > 1 && at_.position != due_)
    {
        ++counts_.breaks;
        maker_.clear ();
    }
    due_ = at_.position + n;
    const One* top = mix->member.pair >= 0 ? find (mix->member.pair) : nullptr;
    if (!top)
        top = mix;
    partsNow_.clear ();
    busesNow_.clear ();
    for (const auto& one : all_)
    {
        const float* sound = one->here ? one->sound.data () : nullptr;
        const int number = one->member.number;
        if (isSound (*one))
            partsNow_.push_back ({number, sound, one->into.bus, one->into.bus >= 0 && one->held, one->into.fader, one->into.also >= 0, sound ? &one->spectrum : nullptr});
        else if (one.get () == top || one->member.kind == Kind::kBusFirst)
            busesNow_.push_back ({number, sound, one->member.kind == Kind::kBusFirst ? one->member.pair : -1, one.get () == top, sound ? &one->spectrum : nullptr});
    }
    maker_.add ({at_.position, at_.nanos, &partsNow_, &busesNow_, mix->here ? mix->sound.data () : nullptr, top == mix, mix->here ? &find (mix->member.number)->spectrum : nullptr});
    while (maker_.work (shares_))
        ++counts_.shares;
}

void SoundTree::stopDelays ()
{
    delaySounds_.clear ();
    delayBuses_.clear ();
    delayed_ = 0;
}

// A host may leave its tracks out of line, or a plug-in not say its latency. Then no bus with such
// a part in it adds up, and the part is found in none.
void SoundTree::lookForDelays ()
{
    if (delaySounds_.empty ())
    {
        std::vector<int> sounds, buses;
        bool due = false;
        for (const auto& one : all_)
        {
            if (isSound (*one) && one->into.bus < 0 && one->unfound > 0 && sounds.size () < static_cast<size_t> (kDelaySounds))
            {
                sounds.push_back (one->member.number);
                due = due || one->unfound >= one->patience;
            }
            if (isBus (*one) && one->here && one->astray >= kPatience)
                buses.push_back (one->member.number);
        }
        if (!due || buses.empty () || !delay_.prepare (ruler_, static_cast<int> (sounds.size ()), static_cast<int> (buses.size ())))
            return;
        delaySounds_ = std::move (sounds);
        delayBuses_ = std::move (buses);
        delayed_ = 0;
        return; // from the next window on
    }
    raw_.clear ();
    for (const std::vector<int>* group : {&delaySounds_, &delayBuses_})
        for (int number : *group)
        {
            const One* one = find (number);
            raw_.push_back (one && one->here ? one->sound.data () : nullptr);
        }
    delay_.add (raw_.data (), raw_.data () + delaySounds_.size ());
    if (++delayed_ < kDelayWindows)
        return;
    bool found = false;
    for (size_t k = 0; k < delaySounds_.size (); ++k)
    {
        One* one = find (delaySounds_[k]);
        if (!one || one->into.bus >= 0)
            continue;
        DelaySearch::Delay best;
        for (size_t b = 0; b < delayBuses_.size (); ++b)
        {
            const One* bus = find (delayBuses_[b]);
            if (!bus || within (*bus, *one))
                continue; // a bus does not go into itself, nor into one inside it
            const DelaySearch::Delay d = delay_.of (static_cast<int> (k), static_cast<int> (b));
            if (d.clear > best.clear)
                best = d;
        }
        one->unfound = 0;
        one->patience = std::min (one->patience * 2, 256); // not found again: asked more seldom
        // further off than a search reaches, it is not one late sound any more
        if (best.clear >= kClear && best.samples != 0 && std::abs (one->into.late - best.samples) <= 4 * delay_.reach ())
        {
            one->into.late -= best.samples;
            ++counts_.delays;
            found = true;
        }
    }
    if (found) // the host does leave sounds out of line: the others may be late as well
        for (int number : delaySounds_)
            if (One* one = find (number))
                one->patience = kPatience;
    stopDelays ();
}

SoundTree::Into SoundTree::into (int number) const
{
    const One* one = find (number);
    return one ? one->into : Into ();
}

SoundTree::Bus SoundTree::bus (int number) const
{
    const One* one = find (number);
    return one ? one->bus : Bus ();
}

} // namespace MixDome
