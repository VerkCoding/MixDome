// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "shares.h"

#include "sound_math.h"

#include <algorithm>
#include <cmath>

namespace MixDome {

namespace {

constexpr double kLoudInMix = 1e-4; // a bus at least this much of the Stage's power (-40 dB) can be told to move
constexpr double kNever = 1e6;     // a doubt no figure comes back from
constexpr double kTooFar = 0.05;   // left at a bus's end (-13 dB): perhaps it comes later than named
constexpr double kClear = 5.0;     // a delay's peak: lower ones are chance
constexpr double kClosed = 1e-6;   // a part that sounds and brings its bus less than this (-60 dB) is not followed
constexpr double kSilent = 1e-6;   // a frame's power (about -120 dB under full scale): nothing to follow
constexpr int kSeg = ChainFollower::kSegment;
constexpr int kWindow = SoundRuler::kFrames;
// A lone hit (a fifth or more of a part's segment in one frame, after eight frames of next to nothing of it)
// through a bus that does something: the bus's state at the hit (a compressor let go of, a gain read
// from frames on both sides) is followed worst there, and what is left of the whole bus says too
// little of it. Measured on 123 mixes with a known answer: such readings were 5 % of the sure ones and
// 6 of the 7 off by more than 1 dB, off by twice what their doubt said (DESIGN.md section 5.9).
constexpr double kLoneMost = 0.2, kLoneBefore = 0.05; // of the segment's energy in the frame; of that frame's, in each of the eight before
constexpr double kLoneDoubt = 2.5;                    // what the bus leaves counts this many times in that frame
// Parts of a bus that cancel in its sum (two takes of one bass, opposite in phase in a band): the sum
// says little of what was done to each there, and what it leaves shows nothing of it. Where a part
// in a band is louder than the whole it is in, what it has beyond the whole is taken this many times
// as left, on the buses read fast or by band. Measured on 123 mixes with a known answer: it took away
// the one reading still off by more than 1 dB (1.08), and lowered the share sure by 0.2 points at most (DESIGN.md
// section 5.9).
constexpr double kHiddenDoubt = 0.01;
constexpr int kMaxWait = 60, kShortWait = 5; // segments between looks at a bus's own delay

size_t at (int64_t i) noexcept { return static_cast<size_t> (i); }

double square (const Wave& w, size_t i) noexcept { return static_cast<double> (w.l[i]) * w.l[i] + static_cast<double> (w.r[i]) * w.r[i]; }

int64_t windowOf (int64_t frame) noexcept { return frame >= 0 ? frame / kWindow : -1; }

bool zero (const FaderPan& f) noexcept { return f.gain[0][0] == 0.0f && f.gain[0][1] == 0.0f && f.gain[1][0] == 0.0f && f.gain[1][1] == 0.0f; }

// What a bus's end leaves unexplained is not shared out evenly: under a clipper the quiet part takes
// more of it than it brings. By how much, from the bus's power in a band and the part's there: the
// fourth root, which keeps right what is sure under hard clipping.
double lean (double whole, double its) noexcept { return std::sqrt (std::sqrt (std::max (whole / std::max (its, 1e-15), 1.0))); }

FaderPan between (const FaderPan& a, const FaderPan& b, float t) noexcept
{
    FaderPan f;
    for (int c = 0; c < 2; ++c)
        for (int d = 0; d < 2; ++d)
            f.gain[c][d] = a.gain[c][d] + t * (b.gain[c][d] - a.gain[c][d]);
    return f;
}

// what is left of a power through a fader
BandPower through (const BandPower& p, const FaderPan& f) noexcept
{
    const double a = f.gain[0][0], b = f.gain[0][1], c = f.gain[1][0], d = f.gain[1][1];
    return {a * a * p.left + b * b * p.right + 2.0 * a * b * p.both, c * c * p.left + d * d * p.right + 2.0 * c * d * p.both, a * c * p.left + b * d * p.right + (a * d + b * c) * p.both};
}

} // namespace

bool ShareMaker::prepare (SoundRuler& ruler)
{
    ruler_ = &ruler;
    frame_ = ruler.frame ();
    bands_ = ruler.bands ();
    pasts_.clear ();
    nodes_.clear ();
    order_.clear ();
    clear ();
    ChainFollower trial;
    return trial.prepare (ruler, room_);
}

void ShareMaker::clear ()
{
    windows_ = next_ = 0;
    for (const auto& p : pasts_)
        std::fill (std::begin (p->notes), std::end (p->notes), Note ());
    for (const auto& b : nodes_)
    {
        b->streams.clear ();
        b->next.clear ();
    }
    lastFrames_.clear ();
}

void ShareMaker::forget (int number)
{
    pasts_.erase (std::remove_if (pasts_.begin (), pasts_.end (), [&] (const auto& p) { return p->number == number; }), pasts_.end ());
    nodes_.erase (std::remove_if (nodes_.begin (), nodes_.end (), [&] (const auto& b) { return b->number == number || b->last == number; }), nodes_.end ());
    order_.clear ();
    for (auto i = lastFrames_.begin (); i != lastFrames_.end ();)
        i = static_cast<int> (i->first >> 32) == number || static_cast<int> (static_cast<uint32_t> (i->first)) == number ? lastFrames_.erase (i) : std::next (i);
}

const ShareMaker::Past* ShareMaker::findPast (int number) const
{
    for (const auto& p : pasts_)
        if (p->number == number)
            return p.get ();
    return nullptr;
}

ShareMaker::Past& ShareMaker::past (int number)
{
    if (const Past* p = findPast (number))
        return *const_cast<Past*> (p);
    pasts_.push_back (std::make_unique<Past> ());
    pasts_.back ()->number = number;
    pasts_.back ()->power.assign (at (kRing * bands_), BandPower ());
    return *pasts_.back ();
}

void ShareMaker::push (Past& p, const float* sound, const Note& n, SoundSpectrum* spectrum)
{
    p.now = spectrum ? spectrum : &p.own;
    if (sound && !spectrum)
        ruler_->spectrum (sound, p.own);
    const size_t slot = at (windows_ % (kRing / kWindow)), length = at (kWindow) * at (frame_) * 2;
    const bool silent = !sound || std::all_of (sound, sound + length, [] (float v) { return v == 0.0f; });
    p.silent = silent ? p.silent + 1 : 0;
    if (p.silent >= kRing / kWindow)
        std::vector<float> ().swap (p.ring);
    if (!silent && p.ring.empty ())
        p.ring.assign (at (kRing) * at (frame_) * 2, 0.0f);
    if (!p.ring.empty ())
    {
        float* to = p.ring.data () + slot * length;
        if (silent)
            std::fill (to, to + length, 0.0f);
        else
            std::copy (sound, sound + length, to);
    }
    p.notes[slot] = n;
    p.named = true;
}

void ShareMaker::add (const Window& w)
{
    if (windows_ == 0)
        position_ = w.position;
    nanos_ = w.nanos;
    for (const auto& p : pasts_)
        p->named = false;
    for (const auto& b : nodes_)
        b->named = false;
    for (const Sound& s : *w.sounds)
        push (past (s.number), s.sound, {s.sound != nullptr, s.read, s.elsewhere, s.bus, s.fader}, s.spectrum);
    for (const Bus& b : *w.buses)
    {
        push (past (b.number), b.first, {b.first != nullptr, false, false, -1, {}}, b.spectrum);
        Node* n = nullptr;
        for (const auto& one : nodes_)
            if (one->number == b.number)
                n = one.get ();
        if (!n)
        {
            nodes_.push_back (std::make_unique<Node> ());
            n = nodes_.back ().get ();
            n->number = b.number;
            n->follower.prepare (*ruler_, room_);
        }
        const bool same = b.top && w.stageIsTop;
        if (n->last != b.last || n->top != b.top || n->same != same)
        {
            n->follower.forget (); // what leaves it is heard elsewhere now
            n->streams.clear ();
            n->wait = 0;
        }
        n->last = b.last;
        n->top = b.top;
        n->same = same;
        n->named = true;
    }
    push (past (kStage), w.stage, {w.stage != nullptr, false, false, -1, {}}, w.stageIsTop ? nullptr : w.stageSpectrum);
    pasts_.erase (std::remove_if (pasts_.begin (), pasts_.end (), [] (const auto& p) { return !p->named; }), pasts_.end ());
    nodes_.erase (std::remove_if (nodes_.begin (), nodes_.end (), [] (const auto& b) { return !b->named; }), nodes_.end ());
    ++windows_;
    explain ();
    for (const auto& p : pasts_)
        std::swap (p->before, *p->now);
}

// A fader is known from the middle of one window to the middle of the next. Over those frames, as
// spectra: each child through it, and what the children do not make up of what the bus hears.
void ShareMaker::explain ()
{
    const int64_t middle = (windows_ - 1) * kWindow;
    for (int64_t f = std::max<int64_t> (middle - kWindow / 2, 0); f < middle + kWindow / 2; ++f)
    {
        const int slot = static_cast<int> (f % kRing), in = static_cast<int> (f % kWindow);
        const auto of = [&] (const Past& p) -> const SoundSpectrum& { return f < middle ? p.before : *p.now; };
        const auto band = [&] (int b) { return (ruler_->bandStart (b + 1) - ruler_->bandStart (b)) / kWindow; }; // its length in one frame
        for (const auto& p : pasts_)
        {
            p->raw[slot] = p->brought[slot] = 0.0;
            std::fill_n (p->power.begin () + slot * bands_, bands_, BandPower ());
        }
        const auto itself = [&] (Past& p) {
            for (int b = 0; here (&p, f) && b < bands_; ++b)
            {
                double power[3] = {};
                const size_t from = at (ruler_->bandStart (b) + in * band (b));
                SoundMath::powers (of (p).left.data () + from, of (p).right.data () + from, band (b), power);
                const double w = ruler_->weight (b);
                p.power[at (slot * bands_ + b)] = {w * power[0], w * power[1], w * power[2]};
            }
        };
        itself (past (kStage));
        for (const auto& node : nodes_)
        {
            Past& bus = past (node->number);
            itself (bus);
            bus.rest.resize (at (kRing * bands_));
            if (here (&bus, f))
            {
                restLeft_ = of (bus).left;
                restRight_ = of (bus).right;
            }
            else
            {
                restLeft_.assign (at (ruler_->bandStart (bands_)), 0.0);
                restRight_.assign (at (ruler_->bandStart (bands_)), 0.0);
            }
            for (const auto& kid : pasts_)
            {
                FaderPan a, b;
                if (!gains (*kid, bus.number, f, a, b))
                    continue;
                const FaderPan g = between (a, b, 0.5f);
                const double by[4] = {g.gain[0][0], g.gain[0][1], g.gain[1][0], g.gain[1][1]};
                const SoundSpectrum& x = of (*kid);
                for (int q = 0; q < bands_; ++q)
                {
                    double all[3] = {};
                    const size_t from = at (ruler_->bandStart (q) + in * band (q));
                    SoundMath::fadeAndTake (x.left.data () + from, x.right.data () + from, band (q), by, restLeft_.data () + from, restRight_.data () + from, all);
                    const double w = ruler_->weight (q);
                    BandPower& power = kid->power[at (slot * bands_ + q)];
                    power = through ({w * all[0], w * all[1], w * all[2]}, g);
                    kid->raw[slot] += all[0] + all[1];
                    kid->brought[slot] += power.sum () / w;
                }
            }
            for (int q = 0; q < bands_; ++q)
            {
                double power[3] = {};
                const size_t from = at (ruler_->bandStart (q) + in * band (q));
                SoundMath::powers (restLeft_.data () + from, restRight_.data () + from, band (q), power);
                bus.rest[at (slot * bands_ + q)] = ruler_->weight (q) * (power[0] + power[1]);
            }
        }
    }
}

ShareMaker::Stream ShareMaker::take ()
{
    if (spare_.empty ())
        return {};
    Stream s = std::move (spare_.back ());
    spare_.pop_back ();
    return s;
}

const ShareMaker::Note* ShareMaker::note (const Past& p, int64_t frame) const
{
    const int64_t w = windowOf (frame);
    return w < 0 || w >= windows_ || w < windows_ - kRing / kWindow ? nullptr : &p.notes[w % (kRing / kWindow)];
}

void ShareMaker::hear (const Past* p, int64_t from, int count, Wave& out) const
{
    out.assign (at (count) * at (frame_));
    for (int f = 0; f < count; ++f)
    {
        if (!here (p, from + f) || p->ring.empty ())
            continue;
        const float* x = p->ring.data () + at ((from + f) % kRing) * at (frame_) * 2;
        float *l = out.l.data () + at (f) * at (frame_), *r = out.r.data () + at (f) * at (frame_);
        for (int i = 0; i < frame_; ++i)
        {
            l[i] = x[2 * i];
            r[i] = x[2 * i + 1];
        }
    }
}

// A fader was read over a window: it stands for the window's middle, and runs straight from one
// middle to the next. Where one of the two is nothing (silence says nothing of a fader), the other.
bool ShareMaker::gains (const Past& kid, int bus, int64_t frame, FaderPan& from, FaderPan& to) const
{
    const int64_t half = kWindow / 2, w = frame >= half ? (frame - half) / kWindow : -1;
    const Note *a = note (kid, std::max<int64_t> (w, 0) * kWindow), *b = note (kid, (w + 1) * kWindow);
    const auto good = [&] (const Note* n) { return n && n->here && n->read && n->bus == bus; };
    if (!good (a) || !good (b))
        return false;
    const FaderPan& fa = zero (a->fader) ? b->fader : a->fader;
    const FaderPan& fb = zero (b->fader) ? a->fader : b->fader;
    const float t = static_cast<float> (frame - half - w * kWindow) / kWindow;
    from = between (fa, fb, t);
    to = between (fa, fb, t + 1.0f / kWindow);
    return true;
}

void ShareMaker::fade (const Past& kid, int bus, const Stream* inner, int64_t from, int count, Wave& out, std::vector<double>* doubt) const
{
    out.assign (at (count) * at (frame_));
    for (int f = 0; f < count; ++f)
    {
        const int64_t frame = from + f;
        const float* x = nullptr; // null where it is silent, too
        double own = 0.0;
        bool there = false;
        if (!inner)
        {
            there = here (&kid, frame);
            x = there && !kid.ring.empty () ? kid.ring.data () + at (frame % kRing) * at (frame_) * 2 : nullptr;
        }
        else if (frame >= inner->from && frame < inner->from + static_cast<int64_t> (inner->doubt.size ()))
        {
            there = true;
            x = inner->sound.empty () ? nullptr : inner->sound.data () + at (frame - inner->from) * at (frame_) * 2;
            own = inner->doubt[at (frame - inner->from)];
        }
        const Note* n = note (kid, frame);
        FaderPan a, b;
        const bool known = there && gains (kid, bus, frame, a, b);
        if (doubt)
            (*doubt)[at (f)] += known && !(n && n->elsewhere) ? own : kNever;
        if (!known || !x)
            continue;
        float *l = out.l.data () + at (f) * at (frame_), *r = out.r.data () + at (f) * at (frame_);
        float g[4], d[4];
        for (int c = 0; c < 4; ++c)
        {
            g[c] = a.gain[c / 2][c % 2];
            d[c] = (b.gain[c / 2][c % 2] - g[c]) / static_cast<float> (frame_);
        }
        SoundMath::fade (x, frame_, g, d, l, r);
    }
}

// the buses from the innermost out, as the last window has them
void ShareMaker::order ()
{
    order_.clear ();
    for (const auto& b : nodes_)
        b->level = 0;
    for (int round = 0; round <= kDeepest; ++round)
    {
        bool moved = false;
        for (const auto& b : nodes_)
        {
            const Past* end = b->last >= 0 ? findPast (b->last) : nullptr;
            const Note* n = end ? note (*end, (windows_ - 1) * kWindow) : nullptr;
            for (const auto& up : nodes_)
                if (n && n->bus == up->number && up->level <= b->level)
                {
                    up->level = b->level + 1;
                    moved = true;
                }
        }
        if (!moved)
            break;
    }
    for (const auto& b : nodes_)
        if (b->level <= kDeepest)
            order_.push_back (b.get ());
    std::stable_sort (order_.begin (), order_.end (), [] (const Node* a, const Node* b) { return a->level < b->level; });
}

// The parts by how loud they are in the mix, as far as that is known before they are worked out: what
// they bring their bus, times what each bus on the way makes of what it hears. One that was
// worked out keeps its place against others up to 3 dB louder, and for some seconds of silence.
void ShareMaker::choose ()
{
    ranked_.clear ();
    const int64_t known = (windows_ - 1) * kWindow, last = windows_ * kWindow - kWindow / 2;
    const auto power = [&] (const Past& p) {
        double sum = 0.0;
        for (int64_t f = std::max<int64_t> (last - kSeg, 0); f < last; ++f)
            for (int q = 0; q < bands_; ++q)
                sum += p.power[at ((f % kRing) * bands_ + q)].sum ();
        return sum;
    };
    for (const auto& p : pasts_)
    {
        const bool end = std::any_of (nodes_.begin (), nodes_.end (), [&] (const auto& b) { return b->last == p->number; });
        const Note* n = note (*p, known);
        if (end || !n || n->bus < 0)
            continue;
        double loud = power (*p);
        int bus = n->bus;
        for (int step = 0; step <= kDeepest && bus >= 0; ++step)
        {
            const Node* at = nullptr;
            for (const auto& b : nodes_)
                if (b->number == bus)
                    at = b.get ();
            const Past *start = findPast (bus), *out = at && at->last >= 0 ? findPast (at->last) : nullptr;
            const Note* on = out ? note (*out, known) : nullptr;
            bus = on && !at->top ? on->bus : -1;
            if (bus >= 0)
                loud *= power (*out) / std::max (power (*start), 1e-9);
        }
        p->loud = std::max (loud, 0.8 * p->loud);
        ranked_.push_back (p.get ());
    }
    if (most_ >= 0 && ranked_.size () > at (most_))
        std::stable_sort (ranked_.begin (), ranked_.end (), [] (const Past* a, const Past* b) { return a->loud * (a->chosen ? 2.0 : 1.0) > b->loud * (b->chosen ? 2.0 : 1.0); });
    for (size_t k = 0; k < ranked_.size (); ++k)
        ranked_[k]->chosen = most_ < 0 || k < at (most_);
}

bool ShareMaker::work (Shares& out)
{
    // a fader is known up to the middle of the last window
    if (!ruler_ || next_ + kSeg + ChainFollower::kAfter > windows_ * kWindow - kWindow / 2)
        return false;
    order ();
    out.frames = 0;
    out.whole.clear ();
    out.parts.clear ();
    out.leftOut.clear ();
    choose ();
    for (const Past* p : ranked_)
        if (!p->chosen)
            out.leftOut.push_back (p->number);
    for (Node* b : order_)
        bus (*b, next_ - b->level, out);
    if (stopped ())
    {
        clear ();
        return false;
    }
    for (Node* b : order_)
    {
        // of each only what the next segment looks back at is kept; the rooms go to the next ones
        b->streams.clear ();
        for (Stream& one : b->next)
        {
            const size_t all = one.doubt.size (), keep = std::min (all, at (b->back)), cut = all - keep, pairs = at (frame_) * 2, cells = at (bands_);
            Stream tail;
            tail.part = one.part;
            tail.kept = one.kept;
            tail.from = one.from + static_cast<int64_t> (cut);
            tail.doubt.assign (one.doubt.begin () + static_cast<std::ptrdiff_t> (cut), one.doubt.end ());
            tail.power.assign (one.power.begin () + static_cast<std::ptrdiff_t> (cut * cells), one.power.end ());
            if (!one.sound.empty ())
                tail.sound.assign (one.sound.begin () + static_cast<std::ptrdiff_t> (cut * pairs), one.sound.end ());
            b->streams.push_back (std::move (tail));
            spare_.push_back (std::move (one));
        }
        b->next.clear ();
    }
    next_ += kSeg;
    return true;
}

void ShareMaker::bus (Node& b, int64_t first, Shares& out)
{
    if (stopped ())
        return;
    const int seg = kSeg * frame_, after = ChainFollower::kAfter, lead = ChainFollower::kLead;
    const Past *start = findPast (b.number), *end = b.top ? findPast (kStage) : b.last >= 0 ? findPast (b.last) : nullptr;
    const int64_t known = (windows_ - 1) * kWindow;
    kids_.clear ();
    for (const auto& p : pasts_)
        if (const Note* n = note (*p, known); n && n->bus == b.number)
        {
            const Node* inner = nullptr;
            for (const Node* q : order_)
                if (q != &b && q->last == p->number)
                    inner = q;
            kids_.push_back ({p.get (), inner, kNever});
        }

    // what its children do not add up to, at its start, held against each of them whole
    const size_t cells = at (kSeg) * at (bands_);
    power_.resize (at (bands_));
    const auto slot = [&] (int64_t frame) { return at (frame % kRing); };
    double restAll = 0.0, heard = 0.0;
    for (int f = 0; f < kSeg; ++f)
        for (int q = 0; first + f >= 0 && q < bands_; ++q)
        {
            const size_t c = slot (first + f) * at (bands_) + at (q);
            restAll += start->rest[c];
            heard += start->power[c].sum ();
        }
    for (Kid& kid : kids_)
    {
        double up = 0.0, down = 0.0, raw = 0.0, brought = 0.0;
        for (int f = 0; f < kSeg; ++f)
        {
            if (first + f < 0)
                continue;
            const size_t t = slot (first + f);
            raw += kid.past->raw[t];
            brought += kid.past->brought[t];
            for (size_t q = 0; q < at (bands_); ++q)
            {
                const double p = kid.past->power[t * at (bands_) + q].sum ();
                up += start->rest[t * at (bands_) + q] * p;
                down += p * p;
            }
        }
        kid.own = down > 1e-12 && brought > kClosed * raw ? up / down : kNever;
    }
    b.chain.leftAtStart = heard > 1e-9 ? restAll / heard : 0.0;

    // what the bus does
    const bool follows = !b.same && end;
    ChainFollower& chain = b.follower;
    double startAll = 0.0;
    if (follows)
    {
        bool whole = true;
        for (int64_t f = std::max<int64_t> (0, first - lead - chain.before ()); f < first + kSeg + after; ++f)
            whole = whole && here (start, f) && (f >= first + kSeg || here (end, f));
        hear (start, first - lead - chain.before (), lead + chain.before () + kSeg + after, first_);
        hear (end, first - lead, lead + kSeg, last_);
        const size_t x = at (lead + chain.before ()) * at (frame_), y = at (lead) * at (frame_);
        for (int i = 0; i < seg; ++i)
            startAll += square (first_, x + at (i));
        if (whole && startAll > 1e-6 && --b.wait < 0)
        {
            const ChainFollower::Delay d = chain.findDelay (first_.l.data () + x, first_.r.data () + x, last_.l.data () + y, last_.r.data () + y, seg);
            b.wait = kMaxWait;
            if (d.clear >= kClear && std::abs (std::max (d.samples, 0) - chain.delay ()) > frame_ / 8)
            {
                chain.setDelay (d.samples > frame_ / 8 ? d.samples : 0);
                hear (start, first - lead - chain.before (), lead + chain.before () + kSeg + after, first_);
            }
        }
        chain.listen (first_, last_, whole);
        if (chain.leftOver () > kTooFar)
            b.wait = std::min (b.wait, kShortWait);
        b.chain.leftAtEnd = chain.leftOver ();
        b.chain.many = chain.many ();
        double stage = 0.0;
        if (const Past* mix = findPast (kStage))
            for (int f = 0; f < kSeg; ++f)
                for (int q = 0; first + f >= 0 && q < bands_; ++q)
                    stage += mix->power[slot (first + f) * at (bands_) + at (q)].sum ();
        b.chain.moving = chain.moving () && heard >= kLoudInMix * stage;
        b.chain.delay = chain.delay ();
        b.chain.warp = chain.warp ();
        b.chain.followsMoves = chain.followsMoves ();
        b.chain.learnt = chain.learnt ();
    }
    if (!follows && !b.same)
        return; // what leaves it is not heard: its parts go no further

    // the bus it goes into, for how much of what leaves must be kept
    // what leaves the bus as a sound is needed where more is done to it
    int back = 0;
    bool heardOn = false;
    if (const Note* n = !b.top && b.last >= 0 ? note (*findPast (b.last), known) : nullptr)
        for (const Node* up : order_)
            if (up->number == n->bus && up != &b)
            {
                back = up->level - b.level + (up->same ? 0 : up->follower.before ());
                heardOn = !up->same;
            }
    b.back = back;
    const int before = follows ? chain.before () : 0, margin = follows ? after : 0;
    for (const Kid& kid : kids_)
    {
        if (!kid.inner && !kid.past->chosen)
            continue;
        const size_t parts = kid.inner ? kid.inner->next.size () : 1;
        for (size_t s = 0; s < parts && !stopped (); ++s)
            follow (b, kid, kid.inner ? &kid.inner->next[s] : nullptr, first, before, margin, back, heardOn, start, end, out);
    }
    if (!b.top && b.last >= 0 && std::find (whole_.begin (), whole_.end (), b.last) != whole_.end ())
        itself (b, first, back, heardOn, *end);
    if (!b.top)
        return;
    out.frames = kSeg;
    out.bands = bands_;
    out.position = position_ + first * frame_;
    out.nanos = nanos_ - static_cast<int64_t> (static_cast<double> ((windows_ - 1) * kWindow - first) * frame_ / ruler_->sampleRate () * 1e9);
    const std::vector<BandPower>& whole = findPast (kStage)->power;
    out.whole.assign (cells, BandPower ());
    for (int f = 0; f < kSeg; ++f)
        if (first + f >= 0)
            std::copy_n (whole.begin () + static_cast<std::ptrdiff_t> (slot (first + f) * at (bands_)), bands_, out.whole.begin () + f * bands_);
}

// all that leaves a bus, on its way to the next one like a part of it: it is heard there itself, so
// there is no doubt of it yet
void ShareMaker::itself (Node& b, int64_t first, int back, bool heard, const Past& end)
{
    const int count = back + kSeg;
    Stream made = take ();
    made.part = b.last;
    made.from = first - back;
    made.kept = true;
    made.doubt.assign (at (count), kNever);
    made.power.assign (at (count * bands_), BandPower ());
    made.sound.clear ();
    hear (&end, made.from, count, out_);
    bool any = false;
    for (int f = 0; f < count; ++f)
    {
        if (!here (&end, made.from + f))
            continue;
        made.doubt[at (f)] = 0.0;
        BandPower* p = made.power.data () + f * bands_;
        ruler_->powers (out_.l.data () + at (f) * at (frame_), out_.r.data () + at (f) * at (frame_), p);
        for (int q = 0; q < bands_; ++q)
            any = any || p[q].sum () > 0.0;
    }
    if (heard && any)
    {
        made.sound.resize (out_.l.size () * 2);
        for (size_t i = 0; i < out_.l.size (); ++i)
        {
            made.sound[2 * i] = out_.l[i];
            made.sound[2 * i + 1] = out_.r[i];
        }
    }
    b.next.push_back (std::move (made));
}

// one part through one bus: from the bus's start to what leaves it, with its doubt
void ShareMaker::follow (Node& b, const Kid& kid, const Stream* inner, int64_t first, int before, int margin, int back, bool heard, const Past* start, const Past* end, Shares& out)
{
    const int count = before + kSeg + margin, seg = kSeg * frame_;
    const ChainFollower& chain = b.follower;
    // its power in each band as the bus hears it, frame by frame: null where there is none
    const auto power = [&] (int64_t f) -> const BandPower* {
        if (!inner)
            return f >= 0 ? kid.past->power.data () + (f % kRing) * bands_ : nullptr;
        return f >= inner->from && f < inner->from + static_cast<int64_t> (inner->doubt.size ()) ? inner->power.data () + (f - inner->from) * bands_ : nullptr;
    };
    bool silent = true;
    for (int64_t f = first - before; silent && f < first + kSeg + margin; ++f)
    {
        double all = 0.0;
        if (const BandPower* p = power (f))
            for (int q = 0; q < bands_; ++q)
                all += p[q].sum ();
        silent = all < kSilent;
    }
    doubt_.assign (at (count), 0.0);
    const bool sounds = !silent && !b.same; // or else nothing is worked out on the sound itself
    if (!sounds) // only whether its place is known
    {
        in_.assign (0);
        for (int f = 0; f < count; ++f)
        {
            FaderPan x, y;
            const Note* n = note (*kid.past, first - before + f);
            const bool known = n && !n->elsewhere && gains (*kid.past, b.number, first - before + f, x, y) && (!inner || power (first - before + f));
            doubt_[at (f)] = !known ? kNever : inner ? inner->doubt[at (first - before + f - inner->from)] : 0.0;
        }
    }
    else
        fade (*kid.past, b.number, inner, first - before, count, in_, &doubt_);
    const bool does = b.follower.nothing () ? before > 2 : !b.same; // a bus that only holds the sound back is followed for that
    const Wave& gone = out_;
    if (sounds)
        b.follower.apply (in_, out_);
    // Where a faster gain read the bus, the part is also made by the slow one, and where a gain that
    // follows the sum's instants explains much more of it, by that one too: how far the readings are
    // apart is doubt, however little either leaves.
    const bool bySlow = sounds && !b.follower.nothing () && b.follower.quick ();
    const bool byCurve = sounds && !b.follower.nothing () && b.follower.curved ();
    if (bySlow)
        b.follower.applySlow (in_, slow_);
    if (byCurve)
        b.follower.applyCurve (in_, curved_);
    quickPower_.resize (at (bands_));
    slowPower_.resize (at (bands_));
    // as a share of its energy: a level off by x dB is (x / 8.69) squared, as the doubt is read
    const auto apart = [&] (const Wave& other, int f) {
        ruler_->powers (gone.l.data () + at (f) * at (frame_), gone.r.data () + at (f) * at (frame_), quickPower_.data ());
        ruler_->powers (other.l.data () + at (f) * at (frame_), other.r.data () + at (f) * at (frame_), slowPower_.data ());
        double off = 0.0, energy = 0.0;
        for (int q = 0; q < bands_; ++q)
        {
            const BandPower &a = quickPower_[at (q)], &c = slowPower_[at (q)];
            const double l = std::sqrt (a.left) - std::sqrt (c.left), r = std::sqrt (a.right) - std::sqrt (c.right);
            off += l * l + r * r;
            energy += a.sum ();
        }
        return off / std::max (energy, 1e-12);
    };

    Share share;
    Stream made;
    std::vector<BandPower>* to = &share.power;
    if (b.top)
    {
        share.number = inner ? inner->part : kid.past->number;
        share.power.assign (at (kSeg * bands_), BandPower ());
    }
    else
    {
        made = take ();
        made.part = inner ? inner->part : kid.past->number;
        made.from = first - back;
        made.doubt.assign (at (back + kSeg), kNever);
        made.power.assign (at ((back + kSeg) * bands_), BandPower ());
        to = &made.power;
        const size_t pairs = at (frame_) * 2;
        bool any = !silent;
        made.kept = heard || silent;
        for (const Stream& old : b.streams)
            any = any || (old.part == made.part && !old.sound.empty ());
        if (heard && any)
        {
            made.sound.resize (at (back + kSeg) * pairs);
            std::fill_n (made.sound.begin (), at (back) * pairs, 0.0f);
        }
        else
            made.sound.clear ();
        for (const Stream& old : b.streams)
            if (old.part == made.part)
                for (int f = 0; f < back; ++f)
                    if (const int64_t o = made.from + f - old.from; o >= 0 && o < static_cast<int64_t> (old.doubt.size ()))
                    {
                        made.kept = made.kept && (heard || old.kept);
                        made.doubt[at (f)] = heard && !old.kept ? kNever : old.doubt[at (o)]; // the sound is wanted from now on, and was not kept
                        std::copy_n (old.power.begin () + o * bands_, bands_, made.power.begin () + f * bands_);
                        if (!made.sound.empty () && !old.sound.empty ())
                            std::copy_n (old.sound.data () + at (o) * pairs, pairs, made.sound.data () + at (f) * pairs);
                    }
        float* x = made.sound.empty () ? nullptr : made.sound.data () + at (back) * pairs;
        if (x && silent)
            std::fill_n (x, at (seg) * 2, 0.0f);
        else if (x)
            for (int i = 0; i < seg; ++i)
            {
                x[2 * i] = gone.l[at (i)];
                x[2 * i + 1] = gone.r[at (i)];
            }
    }
    double all = 0.0, off = 0.0;
    bool hole = false; // nothing is known of it for some of the time: that is not silence
    bool lone[kSeg] = {}; // the frames of lone hits in this part, as it leaves this bus
    if (sounds && !b.same)
    {
        double energy[kSeg], whole = 0.0;
        for (int f = 0; f < kSeg; ++f)
        {
            energy[f] = SoundMath::energy (gone.l.data () + at (f) * at (frame_), gone.r.data () + at (f) * at (frame_), frame_);
            whole += energy[f];
        }
        const uint64_t key = (static_cast<uint64_t> (static_cast<uint32_t> (b.number)) << 32) | static_cast<uint32_t> (inner ? inner->part : kid.past->number);
        std::array<double, 8>& last = lastFrames_[key];
        for (int j = 0; j < kSeg && whole > 0.0; ++j)
        {
            double before8 = 0.0;
            for (int k = 1; k <= 8; ++k)
                before8 = std::max (before8, j - k >= 0 ? energy[j - k] : last[at (8 + j - k)]);
            lone[j] = energy[j] > kLoneMost * whole && before8 < kLoneBefore * energy[j];
        }
        for (int k = 0; k < 8; ++k)
            last[at (k)] = energy[kSeg - 8 + k];
    }
    for (int f = 0; f < kSeg; ++f)
    {
        double d = doubt_[at (before + f)] + kid.own;
        // its power as the bus hears it
        const BandPower* its = silent || first + f < 0 || doubt_[at (before + f)] >= kNever ? nullptr : power (first + f);
        FaderPan x, y;
        if (its && inner && gains (*kid.past, b.number, first + f, x, y))
        {
            const FaderPan g = between (x, y, 0.5f);
            for (int q = 0; q < bands_; ++q)
                power_[at (q)] = through (its[q], g);
            its = power_.data ();
        }
        if (!b.same)
        {
            if (its && does)
            {
                const BandPower* whole = start->power.data () + ((first + f) % kRing) * bands_;
                double up = 0.0, down = 0.0;
                for (int q = 0; q < bands_; ++q)
                {
                    const BandPower& p = its[q];
                    up += p.middle () * std::min (chain.left (f, q, 0) * lean (whole[q].middle (), p.middle ()), 1.0) + p.sides () * std::min (chain.left (f, q, 1) * lean (whole[q].sides (), p.sides ()), 1.0);
                    down += p.sum ();
                }
                d += (lone[f] ? kLoneDoubt : 1.0) * up / std::max (down, 1e-12);
                if (chain.quick ())
                {
                    double hidden = 0.0;
                    for (int q = 0; q < bands_; ++q)
                        hidden += std::max (its[q].sum () - whole[q].sum (), 0.0);
                    d += kHiddenDoubt * hidden / std::max (down, 1e-12);
                }
            }
            if (bySlow)
                d += apart (slow_, f);
            if (byCurve)
                d += apart (curved_, f);
            // a filter reaches one frame to both sides
            for (int64_t g = first + f - 1; g <= first + f + 1; ++g)
                if (doubt_[at (before + g - first)] >= kNever || !here (start, g) || (g < first + kSeg && !here (end, g)))
                    d = kNever;
        }
        else if (!here (start, first + f))
            d = kNever;
        d = std::min (d, kNever);
        hole = hole || doubt_[at (before + f)] >= kNever;
        BandPower* p = to->data () + (b.top ? f : back + f) * bands_;
        if (sounds)
            ruler_->powers (gone.l.data () + at (f) * at (frame_), gone.r.data () + at (f) * at (frame_), p);
        else if (its && b.same) // a fader was all
            std::copy_n (its, bands_, p);
        double e = 0.0;
        for (int q = 0; q < bands_; ++q)
            e += p[q].sum ();
        all += e;
        off += e * d;
        if (!b.top)
            made.doubt[at (back + f)] = d;
    }
    if (!b.top)
    {
        b.next.push_back (std::move (made));
        return;
    }
    // a share d of a sound's energy not explained: its level may be off by so much, in dB
    if (all > 1e-6)
        share.doubt = hole ? 99.0f : static_cast<float> (std::min (8.685889638 * std::sqrt (off / all), 99.0));
    out.parts.push_back (std::move (share));
}

ShareMaker::Chain ShareMaker::chain (int bus) const
{
    for (const auto& b : nodes_)
        if (b->number == bus)
            return b->chain;
    return {};
}

} // namespace MixDome
