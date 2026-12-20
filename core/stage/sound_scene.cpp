// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "sound_scene.h"

#include "core/link/labels.h"
#include "core/link/os.h"
#include "core/stage/analyzer.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace MixDome {

namespace {

constexpr double kLookEvery = 5.0;   // seconds between looks at whether the instances' processes are there
constexpr double kTickStale = 3.0;   // with no tick of the window's timer for so long nobody looks
constexpr double kSpare = 0.1;       // seconds shown later than the answers have needed
constexpr double kLatest = 2.5;      // seconds: an answer that comes later is not shown (SoundWatch::kTooOld)
constexpr size_t kNeeds = 6;         // answers remembered for that
constexpr double kCovered = 0.6;     // of a window must have been worked out
constexpr double kAfterLast = 0.25;  // seconds the newest of it may end before what is shown does
constexpr double kPersists = 5.0;    // seconds something must be missing before it is said
constexpr double kSettles = 8.0;     // seconds in which everything is found out
constexpr double kLeftToTell = 0.002; // of a bus's sound: with less left at its end, what it looks like is not told
constexpr double kMuchLeft = 0.01;   // of a bus's sound: with more left unexplained its parts are more than about 1 dB off in all
constexpr double kUnderLoudest = 1e-6; // a frame this far (60 dB) under the part's loudest is none of its own
constexpr double kDb = 8.685889638;  // of a small share of an amplitude
constexpr float kSure = 1.0f;        // dB, as Share::sure ()
constexpr double kFolding = 4.0;     // seconds a bus that is one shape can be without figures before its parts are drawn instead
constexpr int kDeepest = 16;         // buses in buses

int bandOf (double hz) noexcept
{
    int b = kBands - 1;
    while (b > 0 && hz < kBandEdgesHz[b])
        --b;
    return b;
}

} // namespace

//-------------------------------------------------------------------------------------------------
// The instances: which Bus Last ends which Bus First, which buses are one shape, whose process has
// ended, and which bus ends the host has stopped calling (SoundWatch::stalled): those are not there.
void SoundScene::look (double seconds)
{
    sinceLook_ += seconds;
    sincePairs_ += seconds;
    bool changed = false;
    if (sinceLook_ >= kLookEvery)
    {
        sinceLook_ = 0.0;
        const uint32_t me = Os::currentProcessId ();
        std::map<std::pair<uint32_t, uint64_t>, bool> alive;
        std::vector<int> gone;
        for (uint32_t i = 1; i < kSlotCount; ++i)
        {
            const Slot& s = link_.slot (i);
            gone_[i] = 0;
            if (s.owner.load (std::memory_order_acquire) == 0)
                continue;
            const uint64_t generation = s.generation.load (std::memory_order_acquire);
            const uint32_t pid = s.pid.load (std::memory_order_acquire);
            const uint64_t start = s.processStart.load (std::memory_order_acquire);
            if (pid == me)
                continue;
            const auto [it, fresh] = alive.try_emplace ({pid, start}, true);
            if (fresh)
                it->second = Os::processAlive (pid, start);
            if (!it->second)
            {
                gone_[i] = generation;
                gone.push_back (static_cast<int> (i));
            }
        }
        watch_.setGone (gone);
    }
    const std::vector<int> stalled = watch_.stalled ();
    const auto isStalled = [&] (uint32_t i) { return std::find (stalled.begin (), stalled.end (), static_cast<int> (i)) != stalled.end (); };
    uint64_t mixed = 0;
    for (uint32_t i = 0; i < kSlotCount; ++i)
    {
        const Slot& s = link_.slot (i);
        const uint32_t kind = s.kind.load (std::memory_order_acquire);
        if (s.owner.load (std::memory_order_acquire) != 0 && (i == 0 || kind == kSlotFirst || kind == kSlotLast))
        {
            const uint64_t generation = s.generation.load (std::memory_order_acquire);
            mixed = mixed * 1099511628211ull + generation * kSlotCount + i + 1 + (gone_[i] == generation && generation != 0 ? 7919u : 0u) + (isStalled (i) ? 104729u : 0u);
        }
    }
    const uint64_t labels = link_.header ().labelsSeq.load (std::memory_order_acquire);
    changed = labels != labels_ || mixed != mixed_;
    if (!changed)
        return;
    if (mixed != mixed_)
        sincePairs_ = 0.0; // a host names the channels a moment after it loads the plug-ins
    labels_ = labels;
    mixed_ = mixed;
    firsts_.clear ();
    lasts_.clear ();
    const std::vector<int> before = std::exchange (whole_, {});
    BusEnd stage;
    bool staged = false;
    for (uint32_t i = 0; i < kSlotCount; ++i)
    {
        const Slot& s = link_.slot (i);
        const uint32_t kind = s.kind.load (std::memory_order_acquire);
        const uint64_t generation = s.generation.load (std::memory_order_acquire);
        if (s.owner.load (std::memory_order_acquire) == 0 || (gone_[i] != 0 && gone_[i] == generation) || (kind != kSlotStage && kind != kSlotFirst && kind != kSlotLast) || (kind != kSlotStage && isStalled (i)))
            continue;
        BusEnd end;
        end.slot = static_cast<int> (i);
        readHostLabels (link_, i, end.host);
        if (kind == kSlotStage)
        {
            stage = end;
            staged = true;
        }
        else
            (kind == kSlotFirst ? firsts_ : lasts_).push_back (end);
        PartSettings set {};
        if (kind == kSlotLast && readSettings (link_, i, set) && (set.flags & kSetWhole))
            whole_.push_back (static_cast<int> (i));
    }
    std::erase_if (folds_, [&] (const auto& w) { return std::find (whole_.begin (), whole_.end (), w.first) == whole_.end (); });
    for (int last : whole_)
        if (std::find (before.begin (), before.end (), last) == before.end ())
            folds_[last] = {0.0, !answers_.empty ()}; // seen to be folded: its parts stay until the whole is worked out
    any_ = !firsts_.empty () || !lasts_.empty ();
    pairs_ = pairBuses (firsts_, lasts_, staged ? &stage : nullptr);
    firstOfLast_.clear ();
    for (const auto& [first, last] : pairs_.lastOfFirst)
        firstOfLast_[last] = first;
    watch_.setPairs (pairs_.lastOfFirst);
    watch_.setWhole (whole_);
}

// The new answers, and how late they must be shown for the next ones to be there in time.
void SoundScene::take (int64_t now)
{
    for (auto& found : watch_.since (serial_))
    {
        Answer a;
        a.found = std::move (found);
        const SoundWatch::Found& f = *a.found;
        serial_ = f.serial;
        if (!answers_.empty () && (answers_.back ().found->frame != f.frame || answers_.back ().found->hz.size () != f.hz.size ()))
        {
            answers_.clear (); // another session's rate
            for (One& one : ones_)
                one = One ();
        }
        hz_ = f.hz;
        weight_ = f.weight;
        frame_ = f.frame;
        a.at.assign (kSlotCount, -1);
        for (size_t k = 0; k < f.shares.parts.size (); ++k)
            if (const int n = f.shares.parts[k].number; n >= 0 && n < static_cast<int> (kSlotCount))
                a.at[static_cast<size_t> (n)] = static_cast<int> (k);
        const size_t bands = static_cast<size_t> (f.shares.bands);
        a.whole.assign (static_cast<size_t> (f.shares.frames), 0.0);
        for (size_t i = 0; i < f.shares.whole.size () && bands > 0; ++i)
            a.whole[i / bands] += f.shares.whole[i].sum ();

        const double its = static_cast<double> (f.to - f.from) * 1e-9;
        const bool goesOn = !answers_.empty () && std::llabs (f.from - answers_.back ().found->to) < 200000000;
        needed_.push_back (static_cast<double> (now - (goesOn ? answers_.back ().found->to : f.from)) * 1e-9);
        if (needed_.size () > kNeeds)
            needed_.pop_front ();

        // what is missing, by the seconds it has been
        const auto count = [&] (double& seconds, bool missing) { seconds = missing ? std::min (seconds + its, 2.0 * kPersists) : std::max (seconds - 2.0 * its, 0.0); };
        for (auto it = buses_.begin (); it != buses_.end ();)
            it = f.buses.count (it->first) ? std::next (it) : buses_.erase (it);
        for (const auto& [bus, state] : f.buses)
        {
            BusState& b = buses_[bus];
            const auto chain = f.chains.find (bus);
            if (!state.heard || chain == f.chains.end ())
                continue;
            count (b.open, chain->second.leftAtStart > kMuchLeft);
            // the look of what its end leaves is said only where a five-hundredth of it or more is
            // left: with less it is kept, while what moves is still being taken out (Moves)
            b.moves.count (chain->second.moving, chain->second.warp != 0.0 || chain->second.followsMoves, chain->second.leftAtEnd, its);
            const auto last = pairs_.lastOfFirst.find (bus);
            const auto into = last != pairs_.lastOfFirst.end () && last->second != 0 ? f.into.find (last->second) : f.into.end ();
            count (b.lost, into != f.into.end () && into->second.bus < 0);
        }
        for (size_t i = 1; i < ones_.size (); ++i)
        {
            const auto into = f.into.find (static_cast<int> (i));
            if (into == f.into.end ())
                ones_[i].unplaced = std::min (ones_[i].unplaced + its, 2.0 * kSettles);
            else if (into->second.bus >= 0)
                ones_[i].unplaced = 0.0;
            else
                ones_[i].unplaced = std::min (ones_[i].unplaced + its, 2.0 * kSettles);
            count (ones_[i].twice, into != f.into.end () && into->second.also >= 0);
            ones_[i].leftOut = std::find (f.shares.leftOut.begin (), f.shares.leftOut.end (), static_cast<int> (i)) != f.shares.leftOut.end ();
        }
        watching_ += its;
        answers_.push_back (std::move (a));
    }
}

void SoundScene::step (int64_t now, double seconds, double shortSeconds, double longSeconds, bool afterMaster)
{
    look (seconds);
    const bool keeps = link_.slot (0).sound.load (std::memory_order_acquire) != 0;
    way_ = afterMaster || !keeps ? kWayEstimate : any_ ? kWayDecides : kWayAdds;

    const Viewer& viewer = link_.viewer ();
    const uint64_t ticks = viewer.ticks.load (std::memory_order_relaxed);
    sinceTick_ = ticks != ticks_ ? 0.0 : sinceTick_ + seconds;
    ticks_ = ticks;
    const bool open = viewer.opened.load (std::memory_order_relaxed) > viewer.closed.load (std::memory_order_relaxed) && sinceTick_ < kTickStale;
    if (const bool watched = open && way_ != kWayEstimate; watched != watched_)
    {
        watched_ = watched;
        watch_.setWatched (watched);
        answers_.clear ();
        needed_.clear ();
        watching_ = 0.0;
        for (auto& [last, fold] : folds_)
            fold = Fold ();
        for (One& one : ones_)
            one = One ();
        buses_.clear ();
    }
    if (!watched_)
        return;
    take (now);
    if (answers_.empty ())
        return;

    const double need = std::clamp (*std::max_element (needed_.begin (), needed_.end ()) + kSpare, 0.5, kLatest);
    late_ = late_ <= 0.0 ? need : late_ + std::clamp (need - late_, -0.1 * seconds, seconds); // never back
    end_ = now - static_cast<int64_t> (late_ * 1e9);
    const int64_t oldest = end_ - static_cast<int64_t> ((longSeconds + 0.5) * 1e9);
    while (answers_.size () > 1 && answers_.front ().found->to < oldest)
        answers_.pop_front ();
    for (size_t i = 1; i < ones_.size (); ++i)
    {
        Seen& seen = ones_[i].seen;
        seen.old += seconds;
        const bool there = std::any_of (answers_.begin (), answers_.end (), [&] (const Answer& a) { return a.at[i] >= 0; });
        if (there)
            window (static_cast<int> (i), end_, shortSeconds, longSeconds);
        if (!there || seen.old > kHold)
            seen.known = false;
    }
    // a bus that is one shape and sounds, with nothing known of it to draw: its parts are drawn instead
    for (auto& [last, fold] : folds_)
    {
        const auto first = firstOfLast_.find (last);
        const auto& found = answers_.back ().found->buses;
        const auto bus = first == firstOfLast_.end () ? found.end () : found.find (first->second);
        const bool heard = bus != found.end () && bus->second.heard;
        fold.missing += seconds;
        if (ones_[static_cast<size_t> (last)].seen.known)
            fold = Fold ();
        else if (heard && fold.missing >= kFolding)
            fold.parts = true;
        else if (!heard && (!fold.parts || fold.missing >= kFolding))
            fold = Fold ();
    }
}

// One sound over the windows that end at what is shown.
void SoundScene::window (int slot, int64_t end, double shortSeconds, double longSeconds)
{
    const size_t s = static_cast<size_t> (slot), bands = hz_.size ();
    const int64_t fromLong = end - static_cast<int64_t> (longSeconds * 1e9), fromShort = end - static_cast<int64_t> (shortSeconds * 1e9);
    sum_.assign (bands, 0.0);
    double loudest = 0.0;
    const auto frames = [&] (auto&& each) {
        for (const Answer& a : answers_)
        {
            const SoundWatch::Found& f = *a.found;
            const double dt = f.seconds * 1e9;
            const int first = std::max (0, static_cast<int> (std::floor (static_cast<double> (fromLong - f.from) / dt)));
            for (int k = first; k < f.shares.frames; ++k)
            {
                const int64_t at = f.from + static_cast<int64_t> ((k + 0.5) * dt);
                if (at > end)
                    break;
                if (at > fromLong)
                    each (a, k, at);
            }
        }
    };
    const auto power = [&] (const Answer& a, int k) -> const BandPower* {
        return a.at[s] < 0 ? nullptr : a.found->shares.parts[static_cast<size_t> (a.at[s])].power.data () + static_cast<size_t> (k) * bands;
    };
    const auto all = [&] (const BandPower* p) {
        double sum = 0.0;
        for (size_t b = 0; b < bands; ++b)
            sum += p[b].sum ();
        return sum;
    };
    int covered = 0, absent = 0;
    int64_t newest = 0;
    double dt = 0.0;
    frames ([&] (const Answer& a, int k, int64_t at) {
        ++covered;
        newest = at;
        dt = a.found->seconds;
        if (const BandPower* p = power (a, k))
            loudest = std::max (loudest, all (p));
        else
            ++absent;
    });
    if (covered * dt < kCovered * longSeconds || static_cast<double> (end - newest) * 1e-9 > kAfterLast + dt)
    {
        ones_[s].seen.known = false; // the work is behind, or the host went somewhere else
        return;
    }
    if (!(loudest > 1e-9))
    {
        if (absent > 0)
            ones_[s].seen.known = false;
        return; // silent: what it had holds for a while
    }
    Seen& seen = ones_[s].seen;
    double its = 0.0, mix = 0.0, off = 0.0;
    int sounding = 0;
    seen.left = seen.right = seen.both = 0.0;
    frames ([&] (const Answer& a, int k, int64_t at) {
        mix += a.whole[static_cast<size_t> (k)];
        const BandPower* p = power (a, k);
        if (!p)
            return;
        const double e = all (p), d = a.found->shares.parts[static_cast<size_t> (a.at[s])].doubt / kDb;
        its += e;
        off += e * d * d;
        if (e > kUnderLoudest * loudest)
            ++sounding;
        for (size_t b = 0; b < bands; ++b)
        {
            const double plain = 1.0 / weight_[b];
            sum_[b] += plain * p[b].sum ();
            if (at > fromShort)
            {
                seen.left += plain * p[b].left;
                seen.right += plain * p[b].right;
                seen.both += plain * p[b].both;
            }
        }
    });
    if (!(seen.left + seen.right > 0.0)) // nothing in the short window: where it was holds
        return;
    seen.known = true;
    seen.old = 0.0;
    seen.doubt = absent > 0 ? 99.0f : static_cast<float> (std::min (kDb * std::sqrt (off / its), 99.0));
    seen.level = mix > 0.0 ? 10.0 * std::log10 (its / std::max (sounding, 1) * covered / mix) : -200.0;
    seen.bands.resize (bands);
    for (size_t b = 0; b < bands; ++b)
        seen.bands[b] = sum_[b] / std::max (sounding, 1);
}

const SoundScene::Seen* SoundScene::seen (int slot) const noexcept
{
    if (way_ == kWayEstimate || !watched_ || slot <= 0 || slot >= static_cast<int> (ones_.size ()))
        return nullptr;
    const Seen& s = ones_[static_cast<size_t> (slot)].seen;
    return s.known && s.doubt <= kShown ? &s : nullptr;
}

// the bus a sound goes into, by the newest answer: a Bus First's slot, 0, or -1
int SoundScene::busOf (int slot) const
{
    if (answers_.empty ())
        return -1;
    const auto& into = answers_.back ().found->into;
    const auto at = into.find (slot);
    return at == into.end () ? -1 : at->second.bus;
}

bool SoundScene::oneShape (int last) const
{
    const auto fold = folds_.find (last);
    return fold != folds_.end () && !fold->second.parts;
}

bool SoundScene::folded (int slot) const
{
    int at = slot;
    for (int step = 0; step < kDeepest; ++step)
    {
        const auto last = pairs_.lastOfFirst.find (busOf (at));
        if (last == pairs_.lastOfFirst.end () || last->second == 0)
            return false;
        at = last->second;
        if (oneShape (at))
            return true;
    }
    return false;
}

void SoundScene::Moves::count (bool looks, bool takenOut, double left, double its) noexcept
{
    if (looks)
    {
        seconds = std::min (seconds + its, 2.0 * kPersists);
        still = 0.0;
        return;
    }
    still = takenOut ? 0.0 : still + its;
    if (left >= kLeftToTell || still > kStill)
        seconds = std::max (seconds - its, 0.0);
}

bool SoundScene::Moves::told () const noexcept { return seconds >= kPersists; }

// Why a sound is not sure: the first thing missing on its way to the Stage, or else the bus that
// leaves the most of it unexplained.
uint32_t SoundScene::why (int slot, uint32_t& bus) const
{
    bus = kSceneNoSlot;
    const One& one = ones_[static_cast<size_t> (slot)];
    if (answers_.empty ())
        return kWhyMeasuring;
    if (one.leftOut)
        return kWhyBehind;
    const SoundWatch::Found& f = *answers_.back ().found;
    if (f.to < end_ - static_cast<int64_t> (1e9))
        return kWhyBehind;
    int at = slot;
    double worst = 0.0;
    uint32_t its = 0;
    for (int step = 0; step < kDeepest; ++step)
    {
        const int into = busOf (at);
        if (const auto way = f.into.find (at); way != f.into.end () && way->second.also >= 0)
        {
            // a bus with no Bus Last: what leaves it is heard further on as its parts' own
            for (const int b : {into, way->second.also})
                if (b > 0 && !pairs_.lastOfFirst.count (b))
                {
                    bus = static_cast<uint32_t> (b);
                    return kWhyNoLast;
                }
            if (ones_[static_cast<size_t> (at)].twice >= kPersists)
                return kWhyTwice;
            bus = kSceneNoSlot;
            return kWhyMeasuring;
        }
        if (into < 0)
        {
            const bool settled = at == slot ? one.unplaced >= kSettles : true;
            if (!settled)
                return kWhyMeasuring;
            if (at != slot)
            {
                const auto state = buses_.find (static_cast<int> (bus));
                if (state == buses_.end () || state->second.lost < kPersists)
                    return kWhyMeasuring;
            }
            return kWhyNoPlace;
        }
        bus = static_cast<uint32_t> (into);
        const auto chain = f.chains.find (into);
        const auto last = pairs_.lastOfFirst.find (into);
        if (into != 0 && last == pairs_.lastOfFirst.end ())
            return kWhyNoLast;
        if (chain != f.chains.end ())
        {
            const double start = chain->second.leftAtStart, end = into == 0 ? 0.0 : chain->second.leftAtEnd;
            if (std::max (start, end) > worst)
            {
                worst = std::max (start, end);
                its = bus | (start >= end ? 0x10000u : 0u);
            }
        }
        if (into == 0 || last->second == 0)
            break;
        at = last->second;
    }
    if (watching_ < kSettles || !(worst > 1e-4))
    {
        bus = kSceneNoSlot;
        return kWhyMeasuring;
    }
    bus = its & 0xFFFFu;
    return its & 0x10000u ? kWhyBusStart : kWhyBusEnd;
}

// a sound's figures into its entry
void SoundScene::place (ScenePart& part, const Seen& seen, const Own* own) const
{
    part.flags |= kSceneEstimated | kSceneBySound;
    part.doubt = seen.doubt;
    part.ez = static_cast<float> (seen.level);
    part.ex = static_cast<float> (azimuthDegrees (seen.left, seen.right));
    const double both = std::sqrt (std::max (seen.left, 0.0) * std::max (seen.right, 0.0));
    part.ew = both > 0.0 ? static_cast<float> ((1.0 - std::clamp (seen.both / both, -1.0, 1.0)) * 100.0) : 0.0f;
    // the height: the power by the sound in each of the records' bands, and where in it the part's own
    // lies; a band where the part has nothing of its own (one of the shares' bands lies across two of
    // the records') has it at the middle of the shares' band
    double up = 0.0, down = 0.0;
    double most = 0.0;
    for (int b = 0; own && b < kBands; ++b)
        most = std::max (most, own->power[b]);
    for (size_t q = 0; q < seen.bands.size (); ++q)
    {
        const int b = bandOf (hz_[q]);
        const double middle = own && own->power[b] > 1e-4 * most ? own->middle[b] / own->power[b] : std::log2 (hz_[q]);
        up += seen.bands[q] * middle;
        down += seen.bands[q];
    }
    if (down > 0.0)
        part.ey = static_cast<float> (std::exp2 (up / down));
}

void SoundScene::put (ScenePart& part, const Own& own)
{
    if (way_ == kWayEstimate || !watched_)
        return;
    const int slot = static_cast<int> (part.slot);
    const int bus = busOf (slot);
    part.bus = bus < 0 ? kSceneNoSlot : static_cast<uint32_t> (bus);
    if (part.flags & kSceneSilent)
        ones_[static_cast<size_t> (slot)].unplaced = 0.0; // silence goes nowhere
    const Seen* s = seen (slot);
    const bool sure = s && s->doubt <= kSure;
    if (way_ == kWayAdds)
    {
        // the estimate is in use: what is sure by the sound takes its place, of a part it has as one
        if (!sure || !(part.flags & kSceneInSolve) || (part.flags & (kSceneFoundBus | kSceneLooksAfter)))
            return;
    }
    else
    {
        part.flags &= ~static_cast<uint32_t> (kSceneSure);
        part.sureBands = 0;
        if (folded (slot))
            part.flags |= kSceneFolded;
    }
    if (s)
        place (part, *s, &own);
    if (sure)
    {
        part.flags = (part.flags & ~static_cast<uint32_t> (kSceneFoundBus | kSceneLooksAfter)) | kSceneSure;
        part.why = 0;
        part.sharesWith = kSceneNoSlot;
        part.sureBands = (1u << kBands) - 1;
    }
    else if (way_ == kWayDecides)
        part.why = why (slot, part.whyBus);
}

void SoundScene::finish (Scene& scene)
{
    scene.way = way_;
    scene.late = watched_ && !answers_.empty () ? static_cast<float> (late_) : 0.0f;
    scene.buses = 0;
    const SoundWatch::Found* f = watched_ && !answers_.empty () ? answers_.back ().found.get () : nullptr;
    if (way_ == kWayEstimate)
        return;
    const auto add = [&] (int first, int last, uint32_t flags) {
        if (scene.buses >= kSceneBuses)
            return;
        SceneBus& b = scene.bus[scene.buses++];
        b = SceneBus {};
        b.first = first < 0 ? kSceneNoSlot : static_cast<uint32_t> (first);
        b.last = last < 0 ? kSceneNoSlot : static_cast<uint32_t> (last);
        b.into = kSceneNoSlot;
        b.flags = flags;
        if (last == 0)
            b.flags |= kBusMaster;
        if (last > 0 && std::find (whole_.begin (), whole_.end (), last) != whole_.end ())
            b.flags |= kBusWhole;
        if (!f)
            return;
        if (last > 0)
            if (const int into = busOf (last); into >= 0)
                b.into = static_cast<uint32_t> (into);
        if (const auto at = f->buses.find (first); first >= 0 && at != f->buses.end ())
        {
            b.children = static_cast<uint32_t> (at->second.children);
            b.flags |= at->second.heard ? kBusHeard : 0u;
        }
        if (const auto at = f->chains.find (first); first >= 0 && at != f->chains.end ())
        {
            b.leftAtStart = static_cast<float> (at->second.leftAtStart);
            b.leftAtEnd = static_cast<float> (at->second.leftAtEnd);
        }
        if (const auto at = buses_.find (first); first >= 0 && at != buses_.end ())
            b.flags |= (at->second.open >= kPersists ? kBusOpen : 0u) | (at->second.lost >= kPersists ? kBusLost : 0u) | (at->second.moves.told () ? kBusMoves : 0u);
    };
    const bool told = sincePairs_ >= kPersists;
    if (!firstOfLast_.count (0))
        add (0, 0, 0);
    for (const auto& [first, last] : pairs_.lastOfFirst)
        add (first, last, 0);
    for (int first : pairs_.firstsAlone)
        add (first, -1, told ? kBusNoLast : 0u);
    for (int last : pairs_.lastsAlone)
        add (-1, last, told ? kBusNoFirst : 0u);

    // a Bus Last alone is a part like any other, and one drawn as one shape stands for its parts
    for (const BusEnd& end : lasts_)
    {
        const bool alone = !firstOfLast_.count (end.slot);
        if (!alone && !oneShape (end.slot))
            continue;
        if (scene.parts >= kSlotCount)
            break;
        ScenePart& p = scene.part[scene.parts++];
        p = ScenePart {};
        p.slot = static_cast<uint32_t> (end.slot);
        p.flags = kSceneRunning | kSceneWhole | (folded (end.slot) ? kSceneFolded : 0u);
        p.y = p.ey = 1000.0f;
        p.z = p.ez = -200.0f;
        p.confidence = p.fit = 1.0f;
        if (const int into = busOf (end.slot); into >= 0)
            p.bus = static_cast<uint32_t> (into);
        // drawn with any doubt: with it faint, its parts are not drawn and nothing else tells of it
        const Seen* s = watched_ && ones_[static_cast<size_t> (end.slot)].seen.known ? &ones_[static_cast<size_t> (end.slot)].seen : nullptr;
        if (!s)
        {
            p.flags |= kSceneSilent; // nothing known to draw
            p.why = why (end.slot, p.whyBus);
            continue;
        }
        place (p, *s, nullptr);
        p.x = p.ex;
        p.y = p.ey;
        p.z = p.ez;
        p.width = p.ew;
        if (s->doubt <= kSure)
        {
            p.flags |= kSceneSure;
            p.sureBands = (1u << kBands) - 1;
        }
        else
            p.why = why (end.slot, p.whyBus);
    }
}

} // namespace MixDome
