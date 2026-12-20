// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "line_up.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace MixDome {

LineUp::LineUp (double sampleRate, double secondsKept) : rate_ (sampleRate), kept_ (1024)
{
    while (static_cast<double> (kept_) < sampleRate * secondsKept)
        kept_ *= 2;
}

const LineUp::Who* LineUp::find (int who) const noexcept
{
    return who >= 0 && static_cast<size_t> (who) < who_.size () && who_[static_cast<size_t> (who)].known ? &who_[static_cast<size_t> (who)] : nullptr;
}

void LineUp::forget (int who)
{
    if (find (who))
        who_[static_cast<size_t> (who)] = Who ();
}

// Whether a block that puts the sound's start there belongs to the open run: where most of its
// blocks put it, or a sample off. Counted, so that the run's place follows most of them.
bool LineUp::goesOn (Who& w, int64_t origin) noexcept
{
    if (std::llabs (origin - w.name[0]) > 1)
        return false;
    int k = 0;
    while (k < 2 && w.votes[k] > 0 && w.name[k] != origin)
        ++k;
    if (w.votes[k] == 0 || w.name[k] != origin)
    {
        w.name[k] = origin;
        w.votes[k] = 0;
    }
    if (++w.votes[k] > 1024) // old blocks count less and less
        for (uint32_t& v : w.votes)
            v /= 2;
    if (k > 0 && w.votes[k] > w.votes[0])
    {
        std::swap (w.votes[k], w.votes[0]);
        std::swap (w.name[k], w.name[0]);
    }
    return true;
}

void LineUp::add (int who, uint64_t lost, const std::vector<SoundBlock>& blocks, const std::vector<float>& sound)
{
    if (who < 0 || blocks.empty ())
        return;
    if (who_.size () <= static_cast<size_t> (who))
        who_.resize (static_cast<size_t> (who) + 1);
    Who& w = who_[static_cast<size_t> (who)];
    if (!w.known)
    {
        w.known = true;
        w.sound.assign (kept_ * 2, 0.0f);
    }
    if (lost > 0)
        w.open = false;
    size_t from = 0;
    for (const SoundBlock& b : blocks)
    {
        const size_t n = b.frames;
        if (from + n > sound.size () / 2 || n > kept_)
        {
            w.open = false;
            break;
        }
        if (!(b.flags & kSoundPlaying) || (b.flags & kSoundOffline))
        {
            w.open = false;
            from += n;
            continue;
        }
        if (b.flags & kSoundFresh)
            w.open = false;
        const int64_t origin0 = b.position - static_cast<int64_t> (w.end);
        if (!w.open || !goesOn (w, origin0))
        {
            ++w.run;
            w.name[0] = origin0;
            w.votes[0] = 1;
            w.votes[1] = w.votes[2] = 0;
        }
        w.open = true;
        w.pieces.push_back ({w.end, b.position, b.nanos, b.frames, w.run});
        const size_t at = static_cast<size_t> (w.end) & (kept_ - 1), first = std::min (n, kept_ - at);
        std::memcpy (w.sound.data () + 2 * at, sound.data () + 2 * from, first * 2 * sizeof (float));
        std::memcpy (w.sound.data (), sound.data () + 2 * (from + first), (n - first) * 2 * sizeof (float));
        w.end += n;
        from += n;
    }
    // what was written over
    while (!w.pieces.empty () && w.pieces.front ().at + kept_ < w.end)
        w.pieces.pop_front ();
}

int64_t LineUp::origin (const Who& w, uint32_t run, uint64_t from, uint64_t to) const
{
    // the origins a run's pieces name lie within a sample or two of one another
    constexpr int kMost = 8;
    int64_t name[kMost];
    uint64_t votes[kMost];
    int names = 0;
    auto p = std::lower_bound (w.pieces.begin (), w.pieces.end (), from, [] (const Piece& a, uint64_t x) { return a.at + a.frames <= x; });
    for (; p != w.pieces.end () && p->at < to; ++p)
    {
        if (p->run != run)
            continue;
        const int64_t o = p->position - static_cast<int64_t> (p->at);
        int k = 0;
        while (k < names && name[k] != o)
            ++k;
        if (k == names)
        {
            if (names == kMost)
                continue;
            name[names] = o;
            votes[names++] = 0;
        }
        ++votes[k];
    }
    int best = 0;
    for (int k = 1; k < names; ++k)
        if (votes[k] > votes[best])
            best = k;
    return names ? name[best] : 0;
}

int64_t LineUp::heardAt (const Who& w, uint64_t at) const
{
    const auto p = std::lower_bound (w.pieces.begin (), w.pieces.end (), at, [] (const Piece& a, uint64_t x) { return a.at + a.frames <= x; });
    if (p == w.pieces.end ())
        return 0;
    return p->nanos + static_cast<int64_t> (static_cast<double> (at - p->at) / rate_ * 1e9);
}

bool LineUp::next (int who, int n, int hop, Place& at)
{
    if (!find (who) || n <= 0 || hop <= 0 || static_cast<size_t> (n) > kept_ / 2)
        return false;
    Who& w = who_[static_cast<size_t> (who)];
    const uint64_t size = static_cast<uint64_t> (n), oldest = w.end > kept_ ? w.end - kept_ : 0;
    const auto firstOf = [&] (uint32_t run) {
        return std::lower_bound (w.pieces.begin (), w.pieces.end (), run, [] (const Piece& a, uint32_t r) { return a.run < r; });
    };
    for (;;)
    {
        auto p = firstOf (w.cursorRun);
        if (p == w.pieces.end ())
            return false;
        if (p->run != w.cursorRun)
        {
            w.cursorRun = p->run;
            w.cursor = kStart;
        }
        const auto after = firstOf (w.cursorRun + 1);
        const uint64_t end = after == w.pieces.end () ? w.end : after->at;
        if (w.cursor == kStart || w.cursor < oldest)
        {
            while (p != after && p->at < oldest)
                ++p;
            w.cursor = p != after ? p->at : end;
        }
        if (w.cursor + size <= end)
        {
            const uint64_t near = static_cast<uint64_t> (rate_ / 2);
            at.position = origin (w, w.cursorRun, w.cursor > near ? w.cursor - near : 0, w.cursor + size + near) + static_cast<int64_t> (w.cursor);
            at.nanos = heardAt (w, w.cursor);
            w.cursor += static_cast<uint64_t> (hop);
            return true;
        }
        if (w.cursorRun == w.run)
            return false; // it may go on
        ++w.cursorRun;
        w.cursor = kStart;
    }
}

LineUp::Found LineUp::get (int who, const Place& at, int n, float* out, int shift) const
{
    const Who* w = find (who);
    if (!w || w->pieces.empty () || n <= 0)
        return Found::kNotYet;
    const int64_t position = at.position + shift;
    const uint64_t size = static_cast<uint64_t> (n), near = static_cast<uint64_t> (rate_ / 2), oldest = w->end > kept_ ? w->end - kept_ : 0;
    int64_t bestApart = kApart;
    uint64_t best = 0;
    bool here = false;
    // run by run: does it hold the place, and when was that heard?
    for (size_t i = 0; i < w->pieces.size ();)
    {
        const uint32_t run = w->pieces[i].run;
        const uint64_t start = std::max (w->pieces[i].at, oldest);
        const int64_t origin0 = w->pieces[i].position - static_cast<int64_t> (w->pieces[i].at);
        size_t j = i;
        while (j < w->pieces.size () && w->pieces[j].run == run)
            ++j;
        const uint64_t end = w->pieces[j - 1].at + w->pieces[j - 1].frames;
        i = j;
        const int64_t rough = position - origin0;
        if (rough + 8 < static_cast<int64_t> (start) || rough - 8 > static_cast<int64_t> (end))
            continue;
        const uint64_t about = static_cast<uint64_t> (std::max<int64_t> (rough, 0));
        const int64_t from = position - origin (*w, run, about > near ? about - near : 0, about + size + near);
        if (from < static_cast<int64_t> (start) || static_cast<uint64_t> (from) + size > end)
            continue;
        const int64_t apart = std::llabs (heardAt (*w, static_cast<uint64_t> (from)) - at.nanos);
        if (apart < bestApart)
        {
            bestApart = apart;
            best = static_cast<uint64_t> (from);
            here = true;
        }
    }
    const Piece& last = w->pieces.back ();
    const bool mayCome = last.nanos < at.nanos + kApart;
    if (!here)
        return mayCome ? Found::kNotYet : Found::kNone;
    const size_t a = static_cast<size_t> (best) & (kept_ - 1), first = std::min (static_cast<size_t> (n), kept_ - a);
    std::memcpy (out, w->sound.data () + 2 * a, first * 2 * sizeof (float));
    std::memcpy (out + 2 * first, w->sound.data (), (static_cast<size_t> (n) - first) * 2 * sizeof (float));
    return Found::kHere;
}

} // namespace MixDome
