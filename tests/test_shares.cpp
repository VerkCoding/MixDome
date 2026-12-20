// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// What a bus does, learnt from its two ends and done again to its parts (core/stage/chain), and
// each part's share of the mix with its doubt (core/stage/shares), on made sessions whose every
// part is known all the way to the Stage. The rule that matters most: nothing sure is wrong.

#include "doctest/doctest.h"

#include "core/stage/chain.h"
#include "core/stage/shares.h"
#include "core/stage/sound_tree.h"
#include "made_session.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <vector>

using namespace MixDome;
using namespace Test;

namespace {

// A bus's processing by which each part's share of what comes out is known: one filter for all,
// and a gain that moves with the sum.
struct Effect
{
    double low, mix, push;
    double slow = 0.002;
    std::vector<double> gain;

    Stereo filtered (const Stereo& x) const
    {
        Stereo y (x.size ());
        double z[2] = {};
        for (size_t i = 0; i < x.size (); ++i)
        {
            z[i % 2] += low * (x[i] - z[i % 2]);
            y[i] = static_cast<float> ((1.0 - mix) * x[i] + mix * z[i % 2]);
        }
        return y;
    }
    Stereo sum (const Stereo& x) // what comes out, the gain kept for the parts
    {
        Stereo y = filtered (x);
        gain.resize (y.size () / 2);
        double level = 0.0;
        for (size_t i = 0; i < gain.size (); ++i)
        {
            level += slow * (std::fabs (y[2 * i]) + std::fabs (y[2 * i + 1]) - level);
            gain[i] = 1.0 / (1.0 + push * level);
        }
        return times (std::move (y));
    }
    Stereo part (const Stereo& x) const { return times (filtered (x)); }
    Stereo times (Stereo y) const
    {
        for (size_t i = 0; i < y.size (); ++i)
            y[i] = static_cast<float> (y[i] * gain[i / 2]);
        return y;
    }
};

Stereo mixOf (std::initializer_list<const Stereo*> all)
{
    Stereo x ((*all.begin ())->size (), 0.0f);
    for (const Stereo* one : all)
        mixInto (x, *one, 1.0, 1.0);
    return x;
}

Stereo faded (const Stereo& x, double left, double right)
{
    Stereo y (x.size (), 0.0f);
    mixInto (y, x, left, right);
    return y;
}

// Parts 1 to 3 in the inner bus (10, 11), it and part 4 in the outer (12, 13), that and part 5
// in the mix, which has processing of its own from its start (14) to the Stage (0).
struct Mixed
{
    static constexpr int kSeconds = 16;
    Stereo p[6], in[6]; // in: as the first bus of each hears it
    Stereo inner, innerOut, outer, outerOut, start, mix;
    std::map<int, Stereo> truth, atStart; // atStart: before the mix's own processing
    int hold = 0; // the inner bus's effects take this many samples that the host is not told of
    Stereo sendIn; // what part 2 sends to the outer bus besides

    Mixed ()
    {
        for (int k = 1; k <= 5; ++k)
            p[k] = part (static_cast<uint64_t> (k + 10), kSeconds * 48000);
        const double gain[6][2] = {{0, 0}, {0.5, 0.5}, {0.8, 0.3}, {0.4, 0.9}, {1.2, 0.6}, {0.4, 0.4}};
        for (int k = 1; k <= 5; ++k)
            in[k] = faded (p[k], gain[k][0], gain[k][1]);
    }
    void make ()
    {
        Effect a {0.35, 0.6, 3.0}, b {0.2, 0.5, 2.0}, c {0.5, 0.3, 1.5};
        inner = mixOf ({&in[1], &in[2], &in[3]});
        innerOut = later (a.sum (inner), hold);
        const Stereo up = faded (innerOut, 0.7, 0.7);
        outer = mixOf ({&up, &in[4]});
        if (!sendIn.empty ())
            mixInto (outer, sendIn, 1.0, 1.0);
        outerOut = b.sum (outer);
        const Stereo top = faded (outerOut, 0.9, 0.9);
        start = mixOf ({&top, &in[5]});
        mix = c.sum (start);
        for (int k = 1; k <= 4; ++k)
        {
            Stereo x = k <= 3 ? faded (later (a.part (in[k]), hold), 0.7, 0.7) : in[4];
            if (k == 2 && !sendIn.empty ())
                mixInto (x, sendIn, 1.0, 1.0);
            atStart[k] = faded (b.part (x), 0.9, 0.9);
            truth[k] = c.part (atStart[k]);
        }
        atStart[5] = in[5];
        truth[5] = c.part (in[5]);
    }
    void into (Session& s) const
    {
        for (int k = 1; k <= 5; ++k)
            s.add (k, SoundTree::Kind::kPart, -1, p[k], 0.05 * k, 128 * k);
        s.add (10, SoundTree::Kind::kBusFirst, 11, inner);
        s.add (11, SoundTree::Kind::kBusLast, 10, innerOut);
        s.add (12, SoundTree::Kind::kBusFirst, 13, outer);
        s.add (13, SoundTree::Kind::kBusLast, 12, outerOut);
        s.add (14, SoundTree::Kind::kBusFirst, -1, start);
        s.add (0, SoundTree::Kind::kMix, 14, mix);
    }
};

double total (SoundRuler& ruler, const Stereo& x, int64_t position, int frames)
{
    std::vector<float> l (static_cast<size_t> (ruler.frame ())), r (l);
    std::vector<BandPower> p (static_cast<size_t> (ruler.bands ()));
    double sum = 0.0;
    for (int f = 0; f < frames; ++f)
    {
        for (size_t i = 0; i < l.size (); ++i)
        {
            const int64_t t = (position + f * static_cast<int64_t> (l.size ()) + static_cast<int64_t> (i)) * 2;
            const bool in = t >= 0 && t + 1 < static_cast<int64_t> (x.size ());
            l[i] = in ? x[static_cast<size_t> (t)] : 0.0f;
            r[i] = in ? x[static_cast<size_t> (t + 1)] : 0.0f;
        }
        ruler.powers (l.data (), r.data (), p.data ());
        for (const BandPower& b : p)
            sum += b.sum ();
    }
    return sum;
}

struct Score
{
    int readings = 0, wrong = 0; // of those drawn as sure
    double worst = 0.0;          // dB
    std::map<int, int> sure;     // part by part
    int segments = 0;
};

// runs the session, and holds every sure share against the part's true one
Score follow (SoundTree& tree, Session& s, const std::map<int, Stereo>& truth, const Stereo& mix, double seconds)
{
    Score score;
    SoundRuler ruler;
    ruler.prepare (tree.sampleRate ());
    uint64_t seen = tree.counts ().shares;
    for (int k = 0; k < static_cast<int> (seconds * 20.0); ++k)
    {
        s.step ([&] (int number, const std::vector<SoundBlock>& b, const std::vector<float>& x) { tree.add (number, 0, b, x); });
        while (tree.work (s.now ()))
        {
            if (tree.counts ().shares == seen)
                continue;
            seen = tree.counts ().shares;
            const Shares& now = tree.shares ();
            ++score.segments;
            const double whole = total (ruler, mix, now.position, now.frames);
            for (const Share& one : now.parts)
            {
                if (!one.sure ())
                    continue;
                ++score.sure[one.number];
                ++score.readings;
                double sum = 0.0;
                for (const BandPower& p : one.power)
                    sum += p.sum ();
                const double its = total (ruler, truth.at (one.number), now.position, now.frames);
                // what cannot be heard may be read as anything that cannot be heard
                const double off = 10.0 * std::fabs (std::log10 (std::max (sum, 1e-4 * whole) / std::max (its, 1e-4 * whole)));
                score.worst = std::max (score.worst, off);
                if (off > 1.0)
                {
                    ++score.wrong;
                    MESSAGE ("part " << one.number << " at " << now.position / 48000.0 << " s: off by " << off << " dB, doubt " << one.doubt);
                }
            }
        }
    }
    return score;
}

const Mixed& scene ()
{
    static const Mixed s = [] { Mixed one; one.make (); return one; }();
    return s;
}

} // namespace

TEST_CASE ("chain: a filter by FFT is the filter")
{
    Noise noise (3);
    std::vector<double> taps (64), other (64);
    std::vector<float> l (1063), r (1063), outL (1000), outR (1000);
    for (auto* v : {&taps, &other})
        for (double& x : *v)
            x = noise.next ();
    for (auto* v : {&l, &r})
        for (float& x : *v)
            x = static_cast<float> (noise.next ());
    Convolver c;
    REQUIRE (c.prepare (64, 256));
    CHECK_FALSE (Convolver ().prepare (64, 100));
    for (const bool alike : {true, false}) // one filter for both channels, or one each
    {
        const std::vector<double>& second = alike ? taps : other;
        Convolver::Filter filter;
        c.set (filter, taps.data (), second.data ());
        c.run (filter, l.data (), r.data (), 1000, outL.data (), outR.data ());
        double worst = 0.0, most = 0.0;
        for (int i = 0; i < 1000; ++i)
        {
            double a = 0.0, b = 0.0;
            for (int k = 0; k < 64; ++k)
            {
                a += taps[static_cast<size_t> (k)] * l[static_cast<size_t> (i + 63 - k)];
                b += second[static_cast<size_t> (k)] * r[static_cast<size_t> (i + 63 - k)];
            }
            worst = std::max ({worst, std::fabs (a - outL[static_cast<size_t> (i)]), std::fabs (b - outR[static_cast<size_t> (i)])});
            most = std::max ({most, std::fabs (a), std::fabs (b)});
        }
        CHECK (worst < 2e-6 * most); // single precision
        // one for left plus right and one for left less right: the same as turning into them and back
        std::vector<float> m (l), side (l), outM (1000), outS (1000), acrossL (1000), acrossR (1000);
        for (size_t i = 0; i < l.size (); ++i)
        {
            m[i] = l[i] + r[i];
            side[i] = l[i] - r[i];
        }
        c.run (filter, m.data (), side.data (), 1000, outM.data (), outS.data ());
        c.setAcross (filter, taps.data (), second.data ());
        c.run (filter, l.data (), r.data (), 1000, acrossL.data (), acrossR.data ());
        worst = 0.0;
        for (size_t i = 0; i < 1000; ++i)
            worst = std::max ({worst, std::fabs (0.5 * (outM[i] + outS[i]) - acrossL[i]), std::fabs (0.5 * (outM[i] - outS[i]) - acrossR[i])});
        CHECK (worst < 4e-6 * most);
    }
}

TEST_CASE ("chain: what a bus does is learnt and done again to a part, a delay of its own read, the rest said")
{
    SoundRuler ruler;
    REQUIRE (ruler.prepare (48000.0));
    const int frame = ruler.frame (), seg = ChainFollower::kSegment * frame;
    const Stereo a = part (21, 8 * 48000), b = part (22, 8 * 48000), both = mixOf ({&a, &b});
    const auto wave = [] (const Stereo& x, int from, int n) {
        Wave w;
        w.assign (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            if (from + i >= 0)
            {
                w.l[static_cast<size_t> (i)] = x[static_cast<size_t> (2 * (from + i))];
                w.r[static_cast<size_t> (i)] = x[static_cast<size_t> (2 * (from + i) + 1)];
            }
        return w;
    };
    for (const int hold : {0, 5000})
        for (const double dirt : {0.0, 0.3})
        {
            CAPTURE (hold);
            CAPTURE (dirt);
            Effect e {0.3, 0.7, 4.0};
            Stereo out = later (e.sum (both), hold);
            const Stereo truth = later (e.part (a), hold);
            mixInto (out, part (30, 8 * 48000), dirt, dirt); // what no filter and gain make
            ChainRoom room;
            ChainFollower f;
            REQUIRE (f.prepare (ruler, room));
            Wave share;
            double off = 0.0, whole = 0.0;
            for (int s = 0; s < 6; ++s)
            {
                const int from = s * seg;
                if (s == 1)
                {
                    const Wave x = wave (both, from, seg), y = wave (out, from, seg);
                    const ChainFollower::Delay d = f.findDelay (x.l.data (), x.r.data (), y.l.data (), y.r.data (), seg);
                    CHECK (d.clear > 5.0);
                    CHECK (d.samples == hold);
                    if (hold)
                        f.setDelay (d.samples);
                }
                const int before = f.before () * frame, lead = ChainFollower::kLead * frame;
                f.listen (wave (both, from - lead - before, lead + before + seg + frame), wave (out, from - lead, lead + seg), true);
                f.apply (wave (a, from - before, before + seg + frame), share);
                for (int i = 0; s >= 3 && i < seg; ++i)
                {
                    const double t = truth[static_cast<size_t> (2 * (from + i))], d = t - share.l[static_cast<size_t> (i)];
                    off += d * d;
                    whole += t * t;
                }
            }
            CHECK_FALSE (f.many ());
            if (dirt == 0.0)
            {
                CHECK (off < 1e-3 * whole); // -30 dB: the part's own sound, not its level alone
                CHECK (f.leftOver () < 1e-3);
            }
            else
                CHECK (f.leftOver () > 0.02);
        }
}

TEST_CASE ("chain: a compressor of each band is followed band by band")
{
    SoundRuler ruler;
    REQUIRE (ruler.prepare (48000.0));
    const int frame = ruler.frame (), seg = ChainFollower::kSegment * frame;
    // rumble and hiss, far apart: the rumble alone rides up and down
    Stereo x (2 * 6 * 48000), y (x.size ());
    Noise noise (41);
    double z[2][3] = {}, last[2] = {};
    for (size_t i = 0; i < x.size (); ++i)
    {
        const size_t c = i % 2;
        const double n = noise.next ();
        z[c][0] += 0.01 * (n - z[c][0]);
        z[c][1] += 0.01 * (z[c][0] - z[c][1]);
        z[c][2] += 0.01 * (z[c][1] - z[c][2]);
        const double low = 4.0 * z[c][2], high = 0.02 * (n - last[c]);
        last[c] = n;
        x[i] = static_cast<float> (low + high);
        y[i] = static_cast<float> (high + low * (1.0 + 0.8 * std::sin (static_cast<double> (i / 2) * 2e-4)));
    }
    ChainRoom room;
    ChainFollower f;
    REQUIRE (f.prepare (ruler, room));
    const auto wave = [&] (const Stereo& from, int at, int n) {
        Wave w;
        w.assign (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            if (at + i >= 0)
            {
                w.l[static_cast<size_t> (i)] = from[static_cast<size_t> (2 * (at + i))];
                w.r[static_cast<size_t> (i)] = from[static_cast<size_t> (2 * (at + i) + 1)];
            }
        return w;
    };
    for (int s = 0; s < 4; ++s)
    {
        const int before = f.before () * frame, lead = ChainFollower::kLead * frame;
        f.listen (wave (x, s * seg - lead - before, lead + before + seg + frame), wave (y, s * seg - lead, lead + seg), true);
    }
    CHECK (f.many ());
    CHECK (f.leftOver () < 0.03); // the bands fade into each other: not all of it
    Wave out;
    const int before = f.before () * frame;
    f.apply (wave (x, 3 * seg - before, before + seg + frame), out);
    double off = 0.0, whole = 0.0;
    for (int i = 0; i < seg; ++i)
    {
        const double t = y[static_cast<size_t> (2 * (3 * seg + i))], d = t - out.l[static_cast<size_t> (i)];
        off += d * d;
        whole += t * t;
    }
    CHECK (off < 3e-3 * whole); // the whole sound sent the same way is what came out
}

namespace {

// what the follower leaves of a bus's end, and how far a part sent through it is from its true sound
void throughBus (const Stereo& in, const Stereo& out, const Stereo& one, const Stereo& truth, double& left, double& off, bool* fast = nullptr)
{
    SoundRuler ruler;
    REQUIRE (ruler.prepare (48000.0));
    const int frame = ruler.frame (), seg = ChainFollower::kSegment * frame;
    const auto wave = [] (const Stereo& x, int from, int n) {
        Wave w;
        w.assign (static_cast<size_t> (n));
        for (int i = std::max (0, -from); i < n; ++i)
        {
            w.l[static_cast<size_t> (i)] = x[static_cast<size_t> (2 * (from + i))];
            w.r[static_cast<size_t> (i)] = x[static_cast<size_t> (2 * (from + i) + 1)];
        }
        return w;
    };
    ChainRoom room;
    ChainFollower f;
    REQUIRE (f.prepare (ruler, room));
    const int before = f.before () * frame, lead = ChainFollower::kLead * frame, last = 5;
    for (int s = 0; s <= last; ++s)
        f.listen (wave (in, s * seg - lead - before, lead + before + seg + frame), wave (out, s * seg - lead, lead + seg), true);
    left = f.leftOver ();
    if (fast)
        *fast = f.fast ();
    Wave its;
    f.apply (wave (one, last * seg - before, before + seg + frame), its);
    double whole = 0.0;
    off = 0.0;
    for (int i = 0; i < seg; ++i)
        for (int c = 0; c < 2; ++c)
        {
            const double t = truth[static_cast<size_t> (2 * (last * seg + i) + c)], d = t - (c ? its.r : its.l)[static_cast<size_t> (i)];
            off += d * d;
            whole += t * t;
        }
    off /= whole;
}

} // namespace

TEST_CASE ("chain: a widener with a mono low end, and a clipper")
{
    const Stereo a = faded (part (71, 8 * 48000), 0.9, 0.3), b = faded (part (72, 8 * 48000), 0.2, 0.8), in = mixOf ({&a, &b});
    double left = 0.0, off = 0.0;
    SUBCASE ("wide")
    {
        const auto widened = [] (const Stereo& x) {
            Stereo y (x.size ());
            double low = 0.0;
            for (size_t i = 0; i < x.size (); i += 2)
            {
                const double middle = 0.5 * (x[i] + x[i + 1]), sides = 0.5 * (x[i] - x[i + 1]);
                low += 0.01 * (sides - low);
                y[i] = static_cast<float> (middle + 1.6 * (sides - low));
                y[i + 1] = static_cast<float> (middle - 1.6 * (sides - low));
            }
            return y;
        };
        throughBus (in, widened (in), a, widened (a), left, off);
        CHECK (left < 1e-3);
        CHECK (off < 1e-3);
    }
    SUBCASE ("clipped")
    {
        Stereo out = in, its = a;
        for (size_t i = 0; i < in.size (); i += 2)
        {
            const double level = std::max (std::fabs (in[i]), std::fabs (in[i + 1])), gain = level > 0.05 ? 0.05 / level : 1.0;
            for (size_t c = 0; c < 2; ++c)
            {
                out[i + c] = static_cast<float> (in[i + c] * gain);
                its[i + c] = static_cast<float> (a[i + c] * gain);
            }
        }
        throughBus (in, out, a, its, left, off);
        CHECK (left > 1e-3); // not all of it can be followed, and that is said
    }
    SUBCASE ("a limiter that moves within a millisecond")
    {
        Stereo out = in, its = a;
        for (size_t i = 0; i < in.size (); i += 2)
        {
            const double gain = 0.6 + 0.35 * std::sin (2.0 * 3.14159265358979 * 300.0 * static_cast<double> (i / 2) / 48000.0);
            for (size_t c = 0; c < 2; ++c)
            {
                out[i + c] = static_cast<float> (in[i + c] * gain);
                its[i + c] = static_cast<float> (a[i + c] * gain);
            }
        }
        bool fast = false;
        throughBus (in, out, a, its, left, off, &fast);
        CHECK (fast);
        CHECK (left < 0.01);
        CHECK (off < 0.01);
    }
}

TEST_CASE ("shares: a bus in a bus and a processed mix, every part's share known and sure")
{
    Session s;
    scene ().into (s);
    SoundTree tree;
    REQUIRE (tree.prepare (48000.0));
    tree.setMembers (s.members ());
    const Score score = follow (tree, s, scene ().truth, scene ().mix, 11.0);
    CHECK (score.wrong == 0);
    CHECK (score.worst < 0.5);
    CHECK (score.segments >= 9);
    for (int k = 1; k <= 5; ++k)
    {
        CAPTURE (k);
        CHECK (score.sure.at (k) >= score.segments - 4);
    }
    // the parts together are the whole
    const Shares& now = tree.shares ();
    double whole = 0.0, sum = 0.0;
    for (const BandPower& p : now.whole)
        whole += p.sum ();
    for (const Share& one : now.parts)
        for (const BandPower& p : one.power)
            sum += p.sum ();
    CHECK (10.0 * std::log10 (sum / whole) == doctest::Approx (0.0).epsilon (0.3));
}

TEST_CASE ("shares: a loop, jumps, and a delay inside a bus that nobody tells")
{
    SUBCASE ("a loop after a jump")
    {
        Session s;
        scene ().into (s);
        s.timeline = [] (int64_t clock) { return clock < 96000 ? clock + 300000 : 48000 + (clock - 96000) % 170000; };
        SoundTree tree;
        REQUIRE (tree.prepare (48000.0));
        tree.setMembers (s.members ());
        const Score score = follow (tree, s, scene ().truth, scene ().mix, 11.0);
        CHECK (score.wrong == 0);
        CHECK (tree.counts ().breaks >= 3);
        CHECK (score.segments >= 4);
        for (int k = 1; k <= 5; ++k)
            CHECK (score.sure.at (k) >= score.segments / 2);
    }
    SUBCASE ("5000 samples in the inner bus")
    {
        Mixed held;
        held.hold = 5000;
        held.make ();
        Session s;
        held.into (s);
        SoundTree tree;
        REQUIRE (tree.prepare (48000.0));
        tree.setMembers (s.members ());
        const Score score = follow (tree, s, held.truth, held.mix, 11.0);
        CHECK (score.wrong == 0);
        CHECK (tree.chain (10).delay == 5000);
        for (int k = 1; k <= 5; ++k)
            CHECK (score.sure.at (k) >= score.segments - 5);
    }
}

TEST_CASE ("shares: what is not known is not sure")
{
    Session s;
    SoundTree tree;
    REQUIRE (tree.prepare (48000.0));
    SUBCASE ("a part with no Node")
    {
        scene ().into (s);
        s.all.erase (s.all.begin () + 1); // part 2
        tree.setMembers (s.members ());
        const Score score = follow (tree, s, scene ().truth, scene ().mix, 11.0);
        CHECK (score.wrong == 0);
        CHECK (score.sure.count (1) == 0); // its bus never adds up
        CHECK (score.sure.count (3) == 0);
        CHECK (score.sure.at (4) >= score.segments - 5);
        CHECK (score.sure.at (5) >= score.segments - 5);
    }
    SUBCASE ("a part in two buses")
    {
        Mixed two;
        two.sendIn = faded (two.p[2], 0.5, 0.5);
        two.make ();
        two.into (s);
        tree.setMembers (s.members ());
        const Score score = follow (tree, s, two.truth, two.mix, 11.0);
        CHECK (score.wrong == 0);
        CHECK (score.readings > 0);
    }
    SUBCASE ("a Node that falls silent while its track plays on")
    {
        scene ().into (s);
        s.all[2].silentFrom = 48000 * 8;
        tree.setMembers (s.members ());
        follow (tree, s, scene ().truth, scene ().mix, 10.0);
        const Score after = follow (tree, s, scene ().truth, scene ().mix, 5.0);
        CHECK (after.wrong == 0);
        for (int k = 1; k <= 3; ++k)
            CHECK (after.sure.count (k) == 0);
        CHECK (after.sure.count (5) == 1);
    }
    SUBCASE ("a bus whose end has no plug-in")
    {
        scene ().into (s);
        s.all.erase (s.all.begin () + 6); // the inner bus's Last
        s.all[5].member.pair = -1;
        tree.setMembers (s.members ());
        const Score score = follow (tree, s, scene ().truth, scene ().mix, 11.0);
        CHECK (score.wrong == 0);
        for (int k = 1; k <= 3; ++k)
            CHECK (score.sure.count (k) == 0);
    }
}

TEST_CASE ("shares: a part moved to another bus while it plays")
{
    // part 5 goes from the mix into the inner bus at 7 s
    Mixed moved;
    const size_t cut = 2 * 48000 * 7;
    Stereo to (moved.in[5].size (), 0.0f), stay = moved.in[5];
    for (size_t i = cut; i < to.size (); ++i)
    {
        to[i] = moved.in[5][i];
        stay[i] = 0.0f;
    }
    Effect a {0.35, 0.6, 3.0}, b {0.2, 0.5, 2.0}, c {0.5, 0.3, 1.5};
    moved.inner = mixOf ({&moved.in[1], &moved.in[2], &moved.in[3], &to});
    moved.innerOut = a.sum (moved.inner);
    const Stereo up = faded (moved.innerOut, 0.7, 0.7);
    moved.outer = mixOf ({&up, &moved.in[4]});
    moved.outerOut = b.sum (moved.outer);
    const Stereo top = faded (moved.outerOut, 0.9, 0.9);
    moved.start = mixOf ({&top, &stay});
    moved.mix = c.sum (moved.start);
    for (int k = 1; k <= 5; ++k)
    {
        Stereo x = k == 4 ? moved.in[4] : faded (a.part (k == 5 ? to : moved.in[k]), 0.7, 0.7);
        x = faded (b.part (x), 0.9, 0.9);
        if (k == 5)
            mixInto (x, stay, 1.0, 1.0);
        moved.truth[k] = c.part (x);
    }
    Session s;
    moved.into (s);
    SoundTree tree;
    REQUIRE (tree.prepare (48000.0));
    tree.setMembers (s.members ());
    const Score before = follow (tree, s, moved.truth, moved.mix, 6.0), after = follow (tree, s, moved.truth, moved.mix, 10.0);
    CHECK (before.wrong == 0);
    CHECK (after.wrong == 0);
    CHECK (before.sure.count (5) == 1);
    const Score later = follow (tree, s, moved.truth, moved.mix, 1.0);
    CHECK (later.wrong == 0);
    CHECK (later.sure.count (5) == 1); // it is not held for long against where it was
}

TEST_CASE ("shares: the buses' plug-ins are put in while it plays")
{
    // a mix that was only the sum of its parts becomes one of buses in buses, with processing
    const size_t cut = 2 * 48000 * 7;
    const auto joined = [&] (const Stereo& before, const Stereo& after) {
        Stereo x = after;
        std::copy_n (before.begin (), cut, x.begin ());
        return x;
    };
    bool first = true;
    SUBCASE ("with a Bus First on the master") {}
    SUBCASE ("with nothing on the master but the Stage") { first = false; }
    Mixed two = scene ();
    two.mix = joined (mixOf ({&two.in[1], &two.in[2], &two.in[3], &two.in[4], &two.in[5]}), first ? two.mix : two.start);
    for (int k = 1; k <= 5; ++k)
        two.truth[k] = joined (two.in[k], first ? two.truth[k] : two.atStart[k]);
    Session s;
    two.into (s);
    std::vector<SoundTree::Member> all = s.members ();
    if (!first)
    {
        all.erase (all.end () - 2);
        all.back ().pair = -1;
    }
    std::vector<SoundTree::Member> parts {all.begin (), all.begin () + 5};
    parts.push_back (all.back ());
    parts.back ().pair = -1;
    SoundTree tree;
    REQUIRE (tree.prepare (48000.0));
    tree.setMembers (parts);
    const Score before = follow (tree, s, two.truth, two.mix, 7.0);
    CHECK (before.wrong == 0);
    CHECK (before.sure.count (1) == 1);
    tree.setMembers (all);
    const Score after = follow (tree, s, two.truth, two.mix, 8.5);
    CHECK (after.wrong == 0);
    for (int k = 1; k <= 5; ++k)
    {
        CAPTURE (k);
        CHECK (after.sure.count (k) == 1);
    }
}

TEST_CASE ("shares: a mix that was only a sum gets processing of its own while it plays")
{
    // until then no bus's parts are kept as sounds, for nothing is done to them further on
    const size_t cut = 2 * 48000 * 8;
    const auto joined = [&] (const Stereo& before, const Stereo& after) {
        Stereo x = after;
        std::copy_n (before.begin (), cut, x.begin ());
        return x;
    };
    Mixed two = scene ();
    two.mix = joined (two.start, two.mix);
    for (int k = 1; k <= 5; ++k)
        two.truth[k] = joined (two.atStart[k], two.truth[k]);
    Session s;
    two.into (s);
    std::vector<SoundTree::Member> sum = s.members ();
    sum.erase (sum.begin () + 9); // the mix's Bus First, which comes with the processing
    sum.back ().pair = -1;
    SoundTree tree;
    REQUIRE (tree.prepare (48000.0));
    tree.setMembers (sum);
    const Score before = follow (tree, s, two.truth, two.mix, 8.0);
    tree.setMembers (s.members ());
    const Score after = follow (tree, s, two.truth, two.mix, 8.0);
    CHECK (before.wrong == 0);
    CHECK (after.wrong == 0);
    for (int k = 1; k <= 5; ++k)
    {
        CAPTURE (k);
        CHECK (before.sure.at (k) >= before.segments - 4);
        CHECK (after.sure.count (k) == 1);
    }
}

TEST_CASE ("shares: parts that fall silent and sound again")
{
    // part 2 rests for longer than its sound is kept, part 4 for half a second
    Mixed rests;
    const auto rest = [] (Stereo& x, double from, double to) { std::fill (x.begin () + static_cast<int64_t> (from * 48000) * 2, x.begin () + static_cast<int64_t> (to * 48000) * 2, 0.0f); };
    for (Stereo* x : {&rests.p[2], &rests.in[2]})
        rest (*x, 5.0, 10.0);
    for (Stereo* x : {&rests.p[4], &rests.in[4]})
        rest (*x, 6.1, 6.6);
    rests.make ();
    Session s;
    rests.into (s);
    SoundTree tree;
    REQUIRE (tree.prepare (48000.0));
    tree.setMembers (s.members ());
    const Score score = follow (tree, s, rests.truth, rests.mix, 15.0);
    CHECK (score.wrong == 0);
    for (int k = 1; k <= 5; ++k)
    {
        CAPTURE (k);
        CHECK (score.sure.at (k) >= score.segments - (k == 2 ? 10 : 5));
    }
}

TEST_CASE ("shares: a bus that does next to nothing to the whole, and much to one quiet part")
{
    // a loud low part and a quiet high one; the bus takes most of the highs away, which of all
    // that passes through it is under a hundredth
    const int n = 12 * 48000;
    Noise low (5), high (6);
    Stereo a (static_cast<size_t> (n) * 2), b (a);
    double z = 0.0, before = 0.0;
    for (size_t i = 0; i < a.size (); i += 2)
    {
        z += 0.01 * (low.next () - z);
        const double h = high.next ();
        a[i] = a[i + 1] = static_cast<float> (1.5 * z);
        b[i] = b[i + 1] = static_cast<float> (0.004 * (h - before));
        before = h;
    }
    const Effect e {0.5, 0.9, 0.0, 0.002, std::vector<double> (static_cast<size_t> (n), 1.0)};
    const Stereo start = mixOf ({&a, &b}), end = e.part (start);
    double changed = 0.0, all = 0.0;
    for (size_t i = 0; i < start.size (); ++i)
    {
        changed += (start[i] - end[i]) * static_cast<double> (start[i] - end[i]);
        all += start[i] * static_cast<double> (start[i]);
    }
    CHECK (changed < 1e-2 * all);
    Session s;
    s.add (1, SoundTree::Kind::kPart, -1, a);
    s.add (2, SoundTree::Kind::kPart, -1, b);
    s.add (10, SoundTree::Kind::kBusFirst, 11, start);
    s.add (11, SoundTree::Kind::kBusLast, 10, end);
    s.add (0, SoundTree::Kind::kMix, -1, end);
    SoundTree tree;
    REQUIRE (tree.prepare (48000.0));
    tree.setMembers (s.members ());
    const Score score = follow (tree, s, {{1, e.part (a)}, {2, e.part (b)}}, end, 11.0);
    CHECK (score.wrong == 0);
    CHECK (score.worst < 0.3);
    CHECK (score.sure.count (1) == 1);
    CHECK (score.sure.count (2) == 1);
}

TEST_CASE ("shares: a very quiet session is not silence")
{
    const Mixed& m = scene ();
    const auto quiet = [] (const Stereo& x) { return faded (x, 1e-2, 1e-2); };
    Session s;
    m.into (s);
    for (Session::Instance& one : s.all)
        one.sound = quiet (one.sound);
    std::map<int, Stereo> truth;
    for (const auto& [number, x] : m.truth)
        truth[number] = quiet (x);
    SoundTree tree;
    REQUIRE (tree.prepare (48000.0));
    tree.setMembers (s.members ());
    const Score score = follow (tree, s, truth, quiet (m.mix), 8.0);
    CHECK (score.wrong == 0);
    for (int k = 1; k <= 5; ++k)
        CHECK (score.sure.count (k) == 1);
}

TEST_CASE ("shares: other rates, and nothing to hear")
{
    for (const double rate : {44100.0, 96000.0, 192000.0})
    {
        CAPTURE (rate);
        SoundRuler ruler;
        REQUIRE (ruler.prepare (rate));
        ChainRoom room;
        ChainFollower f;
        REQUIRE (f.prepare (ruler, room));
        Wave first, last, out;
        const size_t frame = static_cast<size_t> (ruler.frame ()), seg = ChainFollower::kSegment * frame;
        first.assign (frame * static_cast<size_t> (ChainFollower::kLead + f.before () + ChainFollower::kSegment + ChainFollower::kAfter));
        last.assign (frame * static_cast<size_t> (ChainFollower::kLead) + seg);
        f.listen (first, last, true);
        CHECK (f.leftOver () == 0.0);
        Noise noise (5);
        for (size_t i = 0; i < first.size (); ++i)
            first.l[i] = first.r[i] = static_cast<float> (0.1 * noise.next ());
        const size_t off = frame * static_cast<size_t> (f.before ());
        for (size_t i = 0; i < last.size (); ++i)
            last.l[i] = last.r[i] = 0.5f * first.l[i + off];
        f.listen (first, last, true);
        CHECK (f.leftOver () < 1e-3);
        Wave in;
        in.assign (frame * static_cast<size_t> (f.before () + ChainFollower::kSegment + ChainFollower::kAfter));
        in.l = std::vector<float> (first.l.begin () + static_cast<int64_t> (frame * ChainFollower::kLead), first.l.end ());
        in.r = in.l;
        f.apply (in, out);
        CHECK (out.l[seg / 2] == doctest::Approx (last.l[seg / 2 + frame * ChainFollower::kLead]).epsilon (0.05));
    }
    SoundTree tree;
    REQUIRE (tree.prepare (48000.0));
    Session s;
    s.add (0, SoundTree::Kind::kMix, -1, Stereo (48000 * 2 * 6, 0.0f));
    s.add (1, SoundTree::Kind::kPart, -1, Stereo (48000 * 2 * 6, 0.0f));
    tree.setMembers (s.members ());
    s.run (tree, 5.0);
    for (const Share& one : tree.shares ().parts)
        CHECK_FALSE (one.sure ());
    CHECK (tree.counts ().shares > 2);
}

namespace {

// Two parts (1, 2) in one bus (10), which is all that the Stage hears, handed over window by
// window with each thing that is known of them open to change.
struct Bench
{
    SoundRuler ruler;
    ShareMaker maker;
    Stereo a = part (51, 14 * 48000), b = part (52, 14 * 48000), start, end;
    std::vector<ShareMaker::Sound> sounds;
    std::vector<ShareMaker::Bus> buses {{10, nullptr, -1, true}};
    int64_t window = 0;

    Bench ()
    {
        ruler.prepare (48000.0);
        maker.prepare (ruler);
        start = mixOf ({&a, &b});
        end = Effect {0.3, 0.6, 2.0}.sum (start);
        FaderPan one {};
        one.gain[0][0] = one.gain[1][1] = 1.0f;
        for (int number : {1, 2})
            sounds.push_back ({number, nullptr, 10, true, one, false});
    }
    // seconds more of it; change: called before each window; how often each part was sure
    std::map<int, int> run (double seconds, int& segments, const std::function<void (const float*&)>& change = {})
    {
        std::map<int, int> sure {{1, 0}, {2, 0}};
        segments = 0;
        Shares out;
        const int64_t n = ruler.samples ();
        for (int64_t to = window + static_cast<int64_t> (seconds * 48000.0) / n; window < to; ++window)
        {
            const size_t at = static_cast<size_t> (window * n * 2);
            sounds[0].sound = a.data () + at;
            sounds[1].sound = b.data () + at;
            buses[0].first = start.data () + at;
            const float* stage = end.data () + at;
            if (change)
                change (stage);
            maker.add ({window * n, 0, &sounds, &buses, stage, false});
            while (maker.work (out))
            {
                ++segments;
                for (const Share& s : out.parts)
                    sure[s.number] += s.sure ();
            }
        }
        return sure;
    }
};

} // namespace

TEST_CASE ("shares: each thing that takes the sureness away, alone")
{
    Bench t;
    int n = 0;
    auto sure = t.run (4.0, n); // what the bus does is learnt
    CHECK (sure[1] >= n - 2);
    SUBCASE ("nothing")
    {
        sure = t.run (4.0, n);
        CHECK (n >= 3);
        CHECK (sure[1] == n);
        CHECK (sure[2] == n);
    }
    SUBCASE ("something in the bus that no filter and gain make")
    {
        mixInto (t.end, part (60, 14 * 48000), 0.5, 0.5);
        t.run (1.5, n);
        sure = t.run (4.0, n);
        CHECK (sure[1] + sure[2] == 0);
    }
    SUBCASE ("the same only at the sides: what is there is doubted, what is in the middle is not")
    {
        // part 1 all in the middle, part 2 all at the sides, and noise at the sides of the bus's end
        for (size_t i = 0; i < t.a.size (); i += 2)
        {
            t.a[i + 1] = t.a[i];
            t.b[i + 1] = -t.b[i];
        }
        t.start = mixOf ({&t.a, &t.b});
        t.end = Effect {0.3, 0.6, 2.0}.sum (t.start);
        const Stereo dirt = part (61, 14 * 48000);
        for (size_t i = 0; i < t.end.size (); i += 2)
        {
            t.end[i] += 0.2f * dirt[i];
            t.end[i + 1] -= 0.2f * dirt[i];
        }
        t.maker.clear ();
        t.run (2.0, n);
        sure = t.run (4.0, n);
        CHECK (sure[1] == n);
        CHECK (sure[2] == 0);
    }
    SUBCASE ("a quiet part takes more of what is not explained than a loud one")
    {
        for (float& v : t.b)
            v *= 0.03f;
        t.start = mixOf ({&t.a, &t.b});
        t.end = Effect {0.3, 0.6, 2.0}.sum (t.start);
        mixInto (t.end, part (62, 14 * 48000), 0.035, 0.035);
        t.maker.clear ();
        t.run (2.0, n);
        sure = t.run (4.0, n);
        CHECK (sure[1] == n);
        CHECK (sure[2] == 0);
    }
    SUBCASE ("a part heard in another bus too")
    {
        t.sounds[0].elsewhere = true;
        t.run (1.5, n);
        sure = t.run (4.0, n);
        CHECK (sure[1] == 0);
        CHECK (sure[2] == n);
    }
    SUBCASE ("a fader not read")
    {
        t.sounds[0].read = false;
        t.run (1.5, n);
        sure = t.run (4.0, n);
        CHECK (sure[1] == 0);
    }
    SUBCASE ("a part that sounds and brings its bus nothing")
    {
        // 66 dB down: its fader is shut, or it is in the wrong bus, and nobody knows which
        const Stereo hint = faded (t.a, 5e-4, 5e-4);
        t.start = mixOf ({&t.b, &hint});
        t.end = Effect {0.3, 0.6, 2.0}.sum (t.start);
        for (auto& row : t.sounds[0].fader.gain)
            for (float& g : row)
                g *= 5e-4f;
        t.run (1.5, n);
        sure = t.run (4.0, n);
        CHECK (sure[1] == 0);
        CHECK (sure[2] == n);
    }
    SUBCASE ("a window missing")
    {
        for (int which = 0; which < 3; ++which)
        {
            CAPTURE (which);
            sure = t.run (2.1, n, [&, k = 0] (const float*& stage) mutable {
                if (k++ != 6)
                    return;
                (which == 0 ? t.sounds[0].sound : which == 1 ? t.buses[0].first : stage) = nullptr;
            });
            CHECK (sure[1] < n);
            CHECK ((which == 0 || sure[2] < n));
        }
    }
    SUBCASE ("its end is another now")
    {
        Effect other {0.02, 1.0, 0.0};
        t.end = other.sum (t.start);
        t.buses[0].last = 99;
        t.maker.clear ();
        t.run (2.5, n);
        CHECK (t.maker.chain (10).leftAtEnd < 1e-3); // learnt anew, not mended bit by bit
        sure = t.run (3.0, n);
        CHECK (sure[1] == n);
    }
}

namespace {

// Bench with its bus's end made by hand: how often a part was sure after the first 2 s, and the
// farthest a sure part's level was from its truth, in dB
void sureAndRight (Bench& t, const Stereo truth[2], int& sure, double& worst)
{
    sure = 0;
    worst = 0.0;
    const int64_t n = t.ruler.samples ();
    std::vector<float> l (static_cast<size_t> (t.ruler.frame ())), r (l);
    std::vector<BandPower> p (static_cast<size_t> (t.ruler.bands ()));
    Shares out;
    for (int64_t to = static_cast<int64_t> (12.0 * 48000.0) / n; t.window < to; ++t.window)
    {
        const size_t at = static_cast<size_t> (t.window * n * 2);
        t.sounds[0].sound = t.a.data () + at;
        t.sounds[1].sound = t.b.data () + at;
        t.buses[0].first = t.start.data () + at;
        t.maker.add ({t.window * n, 0, &t.sounds, &t.buses, t.end.data () + at, false});
        while (t.maker.work (out))
            for (const Share& s : out.parts)
            {
                if (!s.sure () || s.power.empty () || out.position < 2 * 48000)
                    continue;
                ++sure;
                double got = 0.0, want = 0.0;
                for (const BandPower& b : s.power)
                    got += b.sum ();
                const Stereo& x = truth[s.number - 1];
                for (int f = 0; f < out.frames; ++f)
                {
                    const size_t from = static_cast<size_t> ((out.position + f * t.ruler.frame ()) * 2);
                    for (size_t i = 0; i < l.size (); ++i)
                    {
                        l[i] = x[from + 2 * i];
                        r[i] = x[from + 2 * i + 1];
                    }
                    t.ruler.powers (l.data (), r.data (), p.data ());
                    for (const BandPower& b : p)
                        want += b.sum ();
                }
                worst = std::max (worst, std::fabs (10.0 * std::log10 ((got + 1e-30) / (want + 1e-30))));
            }
    }
}

Stereo wowed (const Stereo& x, double depth) // a delay that wanders by depth samples, twice a second round
{
    Stereo y (x.size (), 0.0f);
    const size_t n = x.size () / 2;
    for (size_t i = 0; i < n; ++i)
    {
        const double at = static_cast<double> (i) - depth - depth * std::sin (2.0 * 3.14159265358979 * 0.5 * static_cast<double> (i) / 48000.0);
        if (at < 0.0)
            continue;
        const size_t k = static_cast<size_t> (at);
        const double u = at - static_cast<double> (k);
        for (size_t c = 0; c < 2 && k + 1 < n; ++c)
            y[2 * i + c] = static_cast<float> ((1.0 - u) * x[2 * k + c] + u * x[2 * (k + 1) + c]);
    }
    return y;
}

// a filter that moves, once round in 2 s: an auto-filter (a low-pass from 500 Hz to 8 kHz), or a
// phaser (four all-pass stages from 300 Hz to 3 kHz, half and half with what goes in)
Stereo swept (const Stereo& x, bool phaser)
{
    Stereo y (x.size (), 0.0f);
    const size_t n = x.size () / 2;
    const double pi = 3.14159265358979;
    double low[2] = {}, in[2][4] = {}, out[2][4] = {};
    for (size_t i = 0; i < n; ++i)
    {
        const double s = 0.5 - 0.5 * std::cos (2.0 * pi * 0.5 * static_cast<double> (i) / 48000.0);
        for (size_t c = 0; c < 2; ++c)
        {
            const double v = x[2 * i + c];
            if (!phaser)
            {
                low[c] += (1.0 - std::exp (-2.0 * pi * 500.0 * std::pow (16.0, s) / 48000.0)) * (v - low[c]);
                y[2 * i + c] = static_cast<float> (low[c]);
                continue;
            }
            const double t = std::tan (pi * 300.0 * std::pow (10.0, s) / 48000.0), k = (t - 1.0) / (t + 1.0);
            double w = v;
            for (int j = 0; j < 4; ++j)
            {
                const double o = k * w + in[c][j] - k * out[c][j];
                in[c][j] = w;
                out[c][j] = o;
                w = o;
            }
            y[2 * i + c] = static_cast<float> (0.5 * (v + w));
        }
    }
    return y;
}

} // namespace

TEST_CASE ("shares: a filter that moves after the bus's effects is followed, and whatever is sure is right")
{
    for (const bool phaser : {false, true})
    {
        CAPTURE (phaser);
        Bench t;
        Effect e {0.3, 0.6, 2.0};
        t.end = swept (e.sum (t.start), phaser);
        const Stereo truth[2] = {swept (e.part (t.a), phaser), swept (e.part (t.b), phaser)};
        int sure = 0;
        double worst = 0.0;
        sureAndRight (t, truth, sure, worst);
        CAPTURE (sure);
        CHECK (worst <= 1.0);
        CHECK (t.maker.chain (10).followsMoves);
        CHECK (sure >= 12);
    }
}

TEST_CASE ("shares: a fast gain in the bus, and a phase that moves: whatever is sure is right")
{
    // Part 1 deep, as a bass (where a wrong level showed once a fast gain had explained a moving
    // phase away), part 2 the whole range.
    Bench t;
    double z[4] = {};
    for (float& v : t.a)
    {
        z[0] += 0.03 * (v - z[0]);
        for (int k = 1; k < 4; ++k)
            z[k] += 0.03 * (z[k - 1] - z[k]);
        v = static_cast<float> (8.0 * z[3]);
    }
    t.start = mixOf ({&t.a, &t.b});
    Effect e {0.3, 0.6, 2.0};
    t.end = e.sum (t.start);
    Stereo truth[2] = {e.part (t.a), e.part (t.b)};
    int sure = 0;
    double worst = 0.0;
    SUBCASE ("a limiter that moves within a millisecond: the fast gain is right, and its parts are sure")
    {
        // the slow reading differs here, and the two readings' distance costs some sure segments
        for (Stereo* x : {&t.end, &truth[0], &truth[1]})
            for (size_t i = 0; i < x->size (); ++i)
                (*x)[i] = static_cast<float> ((*x)[i] * (0.7 + 0.25 * std::sin (2.0 * 3.14159265358979 * 300.0 * static_cast<double> (i / 2) / 48000.0)));
        sureAndRight (t, truth, sure, worst);
        CHECK (sure >= 8);
        CHECK (worst <= 1.0);
    }
    SUBCASE ("a tape's wow after the bus's effects: no level moves, the waves no longer add up")
    {
        for (const double depth : {2.0, 6.0, 15.0})
        {
            CAPTURE (depth);
            Bench b;
            b.a = t.a;
            b.start = t.start;
            b.end = wowed (t.end, depth);
            const Stereo moved[2] = {wowed (truth[0], depth), wowed (truth[1], depth)};
            sureAndRight (b, moved, sure, worst);
            CHECK (worst <= 1.0);
        }
    }
}

TEST_CASE ("shares: a saturator takes the most from the sum's peaks, and a part away from them is not read low")
{
    // Each part gets the sum's gain at each instant. Read over 5 ms, that gain is mostly the one at
    // the sum's peaks; a part away from them keeps more, and would read low. Made noise does not show
    // it beyond what the doubt says (music does, in its bass and its quiet parts): this holds what is
    // sure right, and a light saturator's parts sure.
    for (const double drive : {2.0, 1.2, 1.0}) // the sum's 99th percentile 0.5, 0.8 and 1.0 times this
    {
        CAPTURE (drive);
        Bench t;
        for (float& v : t.b)
            v *= 0.3f;
        t.start = mixOf ({&t.a, &t.b});
        std::vector<float> sorted (t.start.size ());
        for (size_t i = 0; i < sorted.size (); ++i)
            sorted[i] = std::fabs (t.start[i]);
        std::nth_element (sorted.begin (), sorted.begin () + static_cast<std::ptrdiff_t> (sorted.size () * 99 / 100), sorted.end ());
        const double ref = drive * sorted[sorted.size () * 99 / 100];
        Stereo truth[2] = {t.a, t.b};
        t.end = t.start;
        for (size_t i = 0; i < t.start.size (); i += 2)
        {
            const double x = 0.5 * (t.start[i] + t.start[i + 1]) / ref, g = std::fabs (x) > 1e-9 ? std::tanh (x) / x : 1.0;
            for (size_t c = 0; c < 2; ++c)
            {
                t.end[i + c] = static_cast<float> (g * t.start[i + c]);
                truth[0][i + c] = static_cast<float> (g * t.a[i + c]);
                truth[1][i + c] = static_cast<float> (g * t.b[i + c]);
            }
        }
        int sure = 0;
        double worst = 0.0;
        sureAndRight (t, truth, sure, worst);
        CAPTURE (sure);
        CHECK (worst <= 1.0);
        if (drive > 1.5)
            CHECK (sure >= 12); // a light one leaves its parts sure
    }
}

TEST_CASE ("shares: a delay or a filter that moves is told from sound the bus adds")
{
    // seconds of segments in which the bus is said to move, of all of them after the first 2 s; and
    // of those, how many had a moving delay taken out, and the most left at the bus's end
    int warped = 0;
    double most = 0.0;
    const auto moving = [&warped, &most] (Bench& t) {
        int said = 0, all = 0;
        warped = 0;
        most = 0.0;
        Shares out;
        const int64_t n = t.ruler.samples ();
        for (int64_t to = static_cast<int64_t> (12.0 * 48000.0) / n; t.window < to; ++t.window)
        {
            const size_t at = static_cast<size_t> (t.window * n * 2);
            t.sounds[0].sound = t.a.data () + at;
            t.sounds[1].sound = t.b.data () + at;
            t.buses[0].first = t.start.data () + at;
            t.maker.add ({t.window * n, 0, &t.sounds, &t.buses, t.end.data () + at, false});
            while (t.maker.work (out))
                if (out.position >= 2 * 48000)
                {
                    ++all;
                    const ShareMaker::Chain c = t.maker.chain (10);
                    said += c.moving;
                    warped += c.warp > 0.0;
                    most = std::max (most, c.leftAtEnd);
                }
        }
        return std::pair {said, all};
    };
    SUBCASE ("a tape's wow: taken out, and said only where much is still left")
    {
        // 2 to 15 samples: the delay is read and taken out. The made wow reads its noise between
        // samples by a straight line, which is a filter that moves too, up to 3 dB at 12 kHz (a
        // tape's own wow is smooth). Where that leaves more than a hundredth of the bus once it is
        // followed as well, the bus does move the sound in time, and may be said to.
        for (const double depth : {2.0, 4.0, 8.0, 15.0})
        {
            CAPTURE (depth);
            Bench t;
            t.end = wowed (t.end, depth);
            const auto [said, all] = moving (t);
            CAPTURE (all);
            CAPTURE (warped);
            CAPTURE (most);
            CHECK (all >= 8);
            CHECK (warped >= all * 3 / 4);
            CHECK ((said == 0 || most > 0.01));
            if (depth <= 4.0)
                CHECK (said == 0);
        }
    }
    SUBCASE ("nothing that moves: not said")
    {
        Bench t;
        const auto [said, all] = moving (t);
        CHECK (all >= 8);
        CHECK (said == 0);
    }
    SUBCASE ("a saturator: not said")
    {
        // its leftover rises with frequency too, and goes with the level, not with the reading
        for (const double drive : {2.0, 1.2, 1.0})
        {
            CAPTURE (drive);
            Bench t;
            std::vector<float> sorted (t.start.size ());
            for (size_t i = 0; i < sorted.size (); ++i)
                sorted[i] = std::fabs (t.start[i]);
            std::nth_element (sorted.begin (), sorted.begin () + static_cast<std::ptrdiff_t> (sorted.size () * 99 / 100), sorted.end ());
            const double ref = drive * sorted[sorted.size () * 99 / 100];
            t.end = t.start;
            for (size_t i = 0; i < t.start.size (); ++i)
                t.end[i] = static_cast<float> (ref * std::tanh (t.start[i] / ref));
            const auto [said, all] = moving (t);
            CHECK (all >= 8);
            CHECK (said == 0);
        }
    }
    SUBCASE ("sound of its own added, as a reverb's: not said")
    {
        Bench t;
        mixInto (t.end, part (60, 14 * 48000), 0.5, 0.5);
        const auto [said, all] = moving (t);
        CHECK (all >= 8);
        CHECK (said == 0);
    }
}

namespace {

// What a bus's end leaves, as it says, against what the whole of what came in leaves when it is sent
// the way a part is sent: the two must be the same measure of the same thing, band by band as the
// ruler weighs it, or a part can be read as sure when the way it went was never checked. Where a
// filter that moves is followed, what is said is the larger by the freedom it was given.
struct SameWay
{
    double low = 1e9, high = 0.0; // found over said, the least and the most
    double most = 0.0;            // the most said to be left
    bool nothing = false, plain = false, many = false, fast = false, curved = false, warped = false, follows = false, onInput = false;
};

void sameWay (const Stereo& in, const Stereo& out, int delay, SameWay& seen)
{
    SoundRuler ruler;
    REQUIRE (ruler.prepare (48000.0));
    const int frame = ruler.frame (), seg = ChainFollower::kSegment * frame;
    const auto wave = [] (const Stereo& x, int from, int n) {
        Wave w;
        w.assign (static_cast<size_t> (n));
        for (int i = std::max (0, -from); i < n; ++i)
        {
            w.l[static_cast<size_t> (i)] = x[static_cast<size_t> (2 * (from + i))];
            w.r[static_cast<size_t> (i)] = x[static_cast<size_t> (2 * (from + i) + 1)];
        }
        return w;
    };
    ChainRoom room;
    ChainFollower f;
    REQUIRE (f.prepare (ruler, room));
    f.setDelay (delay); // as the bus's own delay is found and given to it
    std::vector<float> l (static_cast<size_t> (frame)), r (l), dl (l), dr (l);
    std::vector<BandPower> po (static_cast<size_t> (ruler.bands ())), pd (po);
    const int segments = static_cast<int> (in.size () / 2) / seg - 1;
    for (int s = 0; s < segments; ++s)
    {
        const int from = s * seg, before = f.before () * frame, lead = ChainFollower::kLead * frame;
        f.listen (wave (in, from - lead - before, lead + before + seg + frame), wave (out, from - lead, lead + seg), true);
        if (s < 3)
            continue;
        Wave sent;
        f.apply (wave (in, from - before, before + seg + frame), sent);
        double whole = 0.0, rest = 0.0;
        for (int k = 0; k < ChainFollower::kSegment; ++k)
        {
            for (int i = 0; i < frame; ++i)
            {
                const size_t u = static_cast<size_t> (2 * (from + k * frame + i)), v = static_cast<size_t> (k * frame + i);
                l[static_cast<size_t> (i)] = out[u];
                r[static_cast<size_t> (i)] = out[u + 1];
                dl[static_cast<size_t> (i)] = out[u] - sent.l[v];
                dr[static_cast<size_t> (i)] = out[u + 1] - sent.r[v];
            }
            ruler.powers (l.data (), r.data (), po.data ());
            ruler.powers (dl.data (), dr.data (), pd.data ());
            for (size_t q = 0; q < po.size (); ++q)
            {
                whole += po[q].sum ();
                rest += pd[q].sum ();
            }
        }
        const double found = rest / std::max (whole, 1e-30), said = f.leftOver ();
        if (said > 1e-6 || found > 1e-6) // below that both are rounding
        {
            seen.low = std::min (seen.low, found / std::max (said, 1e-30));
            seen.high = std::max (seen.high, found / std::max (said, 1e-30));
        }
        seen.most = std::max (seen.most, said);
        seen.nothing |= f.nothing ();
        seen.plain |= !f.nothing () && !f.many () && !f.fast () && !f.followsMoves ();
        seen.many |= f.many ();
        seen.fast |= f.fast ();
        seen.curved |= f.curved ();
        seen.warped |= f.warp () > 0.0;
        seen.follows |= f.followsMoves () && !f.followsMovesOnInput ();
        seen.onInput |= f.followsMovesOnInput ();
    }
}

} // namespace

TEST_CASE ("chain: what is said to be left is what is left when the whole is sent the way a part is, on every way")
{
    const Stereo a = part (21, 10 * 48000), b = part (22, 10 * 48000), both = mixOf ({&a, &b});
    const auto effect = [] (const Stereo& x) { Effect e {0.3, 0.6, 2.0}; return e.sum (x); };
    // rumble and hiss, the rumble alone riding up and down: a gain for each band
    Stereo x (both.size ()), y (x.size ());
    {
        Noise noise (41);
        double z[2][3] = {}, last[2] = {};
        for (size_t i = 0; i < x.size (); ++i)
        {
            const size_t c = i % 2;
            const double n = noise.next ();
            z[c][0] += 0.01 * (n - z[c][0]);
            z[c][1] += 0.01 * (z[c][0] - z[c][1]);
            z[c][2] += 0.01 * (z[c][1] - z[c][2]);
            const double low = 4.0 * z[c][2], high = 0.02 * (n - last[c]);
            last[c] = n;
            x[i] = static_cast<float> (low + high);
            y[i] = static_cast<float> (high + low * (1.0 + 0.8 * std::sin (static_cast<double> (i / 2) * 2e-4)));
        }
    }
    Stereo held (both.size ()), quick = effect (both), bent (both.size ());
    for (size_t i = 0; i < both.size (); ++i)
    {
        held[i] = i >= 2 * 300 ? both[i - 2 * 300] : 0.0f;
        quick[i] = static_cast<float> (quick[i] * (0.7 + 0.25 * std::sin (2.0 * 3.14159265358979 * 300.0 * static_cast<double> (i / 2) / 48000.0)));
    }
    {
        std::vector<float> sorted (both.size ());
        for (size_t i = 0; i < sorted.size (); ++i)
            sorted[i] = std::fabs (both[i]);
        const size_t q = sorted.size () * 99 / 100;
        std::nth_element (sorted.begin (), sorted.begin () + static_cast<std::ptrdiff_t> (q), sorted.end ());
        const double ref = 1.2 * sorted[q];
        for (size_t i = 0; i < both.size (); ++i)
            bent[i] = static_cast<float> (ref * std::tanh (both[i] / ref));
    }
    const auto narrowed = [] (Stereo x) { // the sides a third as loud: not the same on the middle and the sides
        for (size_t i = 0; i < x.size (); i += 2)
        {
            const float m = 0.5f * (x[i] + x[i + 1]), d = 0.5f * (x[i] - x[i + 1]) / 3.0f;
            x[i] = m + d;
            x[i + 1] = m - d;
        }
        return x;
    };
    const auto thinned = [] (Stereo x) { // the lows taken away, below about 150 Hz
        double z[2] = {};
        for (size_t i = 0; i < x.size (); ++i)
        {
            z[i % 2] += 0.02 * (x[i] - z[i % 2]);
            x[i] -= static_cast<float> (z[i % 2]);
        }
        return x;
    };
    struct Case
    {
        const char* name;
        const Stereo* in;
        Stereo out;
        int delay = 0;
        double most = 1.0; // the most that may be said to be left, where a way is known to follow it closely
    };
    const Case cases[] = {
        {"held back only", &both, held, 300},
        {"gains, a filter, a delay", &both, effect (both)},
        {"a gain within a millisecond", &both, quick},
        {"a gain for each band", &x, y, 0, 0.001}, // the rumble in the lowest bin followed too
        {"a saturator", &both, bent},
        {"a tape's wow", &both, wowed (effect (both), 4.0)},
        {"an auto-filter", &both, swept (effect (both), false)},
        {"a phaser", &both, swept (effect (both), true)},
        {"a phaser alone", &both, swept (both, true)},
        {"an auto-filter alone", &both, swept (both, false)},
        {"a tape's wow and a phaser", &both, swept (wowed (effect (both), 4.0), true)},
        {"a gain for each band and a tape's wow", &x, wowed (y, 4.0)},
        {"the lows taken away, then a phaser", &x, swept (thinned (x), true)},
        {"narrowed, then a phaser", &both, swept (narrowed (effect (both)), true)},
        {"narrowed, then an auto-filter", &both, swept (narrowed (effect (both)), false)},
    };
    SameWay all;
    for (const Case& c : cases)
    {
        SameWay one;
        sameWay (*c.in, c.out, c.delay, one);
        INFO (std::string (c.name));
        CHECK (one.high <= 1.001); // never less said to be left than is
        CHECK (one.low >= 0.85);   // and what is said is this, not another measure
        CHECK (one.most <= c.most);
        all.nothing |= one.nothing;
        all.plain |= one.plain;
        all.many |= one.many;
        all.fast |= one.fast;
        all.curved |= one.curved;
        all.warped |= one.warped;
        all.follows |= one.follows;
        all.onInput |= one.onInput;
    }
    // every way a part can be sent was tried here
    CHECK (all.nothing);
    CHECK (all.plain);
    CHECK (all.many);
    CHECK (all.fast);
    CHECK (all.curved);
    CHECK (all.warped);
    CHECK (all.follows);
    CHECK (all.onInput);
}

TEST_CASE ("shares: a lone hit after silence, through a bus that presses and bends it within the frame: whatever is sure is right")
{
    // Part 1 a drum hit alone each second (most of its second in one frame, the frames before it
    // empty of it), part 2 a steady sound under it. The bus, driven by the sum within milliseconds of
    // the hit, takes lows away and presses and bends the rest: at the hit, what the bus does is read
    // from one frame, and what it leaves there is the hit's.
    // (Made sound does not show the wrong reading the lone hit's doubt was made for: there the bus is
    // followed closely enough without it. This keeps that whatever is sure stays right, and that the
    // doubt does not take every hit's second away.)
    const double cut = 0.8, thr = 0.6, attack = 0.010, push = 2.0;
    Bench t;
    Noise noise (77);
    double low[2] = {};
    for (size_t i = 0; i < t.a.size (); i += 2)
    {
        const double s = std::fmod (static_cast<double> (i / 2) / 48000.0, 1.0) - 0.5;
        const double v = s >= 0.0 && s < 0.25 ? 1.2 * std::exp (-s / 0.03) : 0.0;
        for (size_t c = 0; c < 2; ++c)
        {
            low[c] += 0.01 * (noise.next () - low[c]); // a hit's body is low
            t.a[i + c] = static_cast<float> (v * (8.0 * low[c] + 0.3 * noise.next ()));
        }
    }
    t.start = mixOf ({&t.a, &t.b});
    // what drives the bus: the sum's level, 10 ms in and 150 ms out
    std::vector<double> level (t.start.size () / 2);
    double l = 0.0;
    for (size_t i = 0; i < level.size (); ++i)
    {
        const double peak = std::max (std::fabs (t.start[2 * i]), std::fabs (t.start[2 * i + 1]));
        l += (peak > l ? 1.0 / (attack * 48000.0) : 1.0 / (0.150 * 48000.0)) * (peak - l);
        level[i] = l;
    }
    // one part (or the sum) through it: lows below about 250 Hz taken away as the level rises, the
    // rest pressed, then the peaks bent as the sum's are (each sample by the sum's own bend)
    std::vector<double> bend (t.start.size (), 1.0);
    const auto pressed = [&] (const Stereo& x) {
        Stereo y (x.size ());
        double z[2] = {};
        for (size_t i = 0; i < x.size (); i += 2)
        {
            const double k = cut * level[i / 2] / (level[i / 2] + 0.1), press = 1.0 / (1.0 + push * level[i / 2]);
            for (size_t c = 0; c < 2; ++c)
            {
                z[c] += 0.033 * (x[i + c] - z[c]);
                y[i + c] = static_cast<float> (press * (x[i + c] - k * z[c]));
            }
        }
        return y;
    };
    const Stereo sum = pressed (t.start);
    for (size_t i = 0; i < sum.size (); ++i)
        bend[i] = std::fabs (sum[i]) > 1e-9 ? thr * std::tanh (sum[i] / thr) / sum[i] : 1.0;
    const auto through = [&] (const Stereo& x) {
        Stereo y = pressed (x);
        for (size_t i = 0; i < y.size (); ++i)
            y[i] = static_cast<float> (bend[i] * y[i]);
        return y;
    };
    t.end = through (t.start);
    const Stereo truth[2] = {through (t.a), through (t.b)};
    int sure = 0;
    double worst = 0.0;
    sureAndRight (t, truth, sure, worst);
    CAPTURE (sure);
    CHECK (worst <= 1.0);
    CHECK (sure >= 10);
}

TEST_CASE ("shares: two parts that cancel in the lows, through a bus that presses its lows and highs apart: whatever is sure is right")
{
    // Part 2 carries most of part 1's lows upside down (two takes of one bass, opposite in phase),
    // and sounds of its own above them. The bus splits the sum at about 200 Hz and presses each side
    // by its own level within milliseconds: in the lows the sum is a fraction of each part.
    // (Made sound does not show the wrong reading the doubt for cancelling parts was made for: from
    // a tenth to a fiftieth of the lows left in the sum, and pressed harder or faster, it reads the
    // same with and without it. This keeps that whatever is sure stays right there.)
    Bench t;
    Noise noise (91);
    double z1[2] = {}, z2[2] = {};
    for (size_t i = 0; i < t.a.size (); i += 2)
        for (size_t c = 0; c < 2; ++c)
        {
            z1[c] += 0.02 * (noise.next () - z1[c]);
            const double own = noise.next ();
            z2[c] += 0.3 * (own - z2[c]);
            const double swell = 0.6 + 0.4 * std::sin (static_cast<double> (i / 2) / 48000.0 * 2.3);
            t.a[i + c] = static_cast<float> (swell * 10.0 * z1[c] + 0.05 * noise.next ());
            t.b[i + c] = static_cast<float> (-0.9 * swell * 10.0 * z1[c] + 0.3 * (own - z2[c]));
        }
    t.start = mixOf ({&t.a, &t.b});
    // each side's level, from the sum: 5 ms in, 100 ms out
    std::vector<double> lowLevel (t.start.size () / 2), highLevel (lowLevel.size ());
    {
        double z[2] = {}, ll = 0.0, hl = 0.0;
        for (size_t i = 0; i < lowLevel.size (); ++i)
        {
            double lo = 0.0, hi = 0.0;
            for (size_t c = 0; c < 2; ++c)
            {
                z[c] += 0.026 * (t.start[2 * i + c] - z[c]);
                lo = std::max (lo, std::fabs (z[c]));
                hi = std::max (hi, std::fabs (t.start[2 * i + c] - z[c]));
            }
            ll += (lo > ll ? 1.0 / 240.0 : 1.0 / 4800.0) * (lo - ll);
            hl += (hi > hl ? 1.0 / 240.0 : 1.0 / 4800.0) * (hi - hl);
            lowLevel[i] = ll;
            highLevel[i] = hl;
        }
    }
    const auto through = [&] (const Stereo& x) {
        Stereo y (x.size ());
        double z[2] = {};
        for (size_t i = 0; i < x.size (); i += 2)
        {
            const double gl = 1.0 / (1.0 + 6.0 * lowLevel[i / 2]), gh = 1.0 / (1.0 + 6.0 * highLevel[i / 2]);
            for (size_t c = 0; c < 2; ++c)
            {
                z[c] += 0.026 * (x[i + c] - z[c]);
                y[i + c] = static_cast<float> (gl * z[c] + gh * (x[i + c] - z[c]));
            }
        }
        return y;
    };
    t.end = through (t.start);
    const Stereo truth[2] = {through (t.a), through (t.b)};
    int sure = 0;
    double worst = 0.0;
    sureAndRight (t, truth, sure, worst);
    CAPTURE (sure);
    CHECK (worst <= 1.0);
    CHECK (sure >= 10);
}
