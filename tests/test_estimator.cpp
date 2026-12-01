// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The Estimated layer's solve: non-negative least squares against answers found by
// trying every passive set, and the estimator on made mixes whose gains are known by
// construction: faders and pans, crossfeed (a width and its pan), a bus with a Node, the
// user's roles, parts coming and going.

#include "doctest/doctest.h"

#include "core/measure/measurer.h"
#include "core/stage/estimator.h"
#include "core/stage/gram.h"
#include "core/stage/nnls.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace MixDome;

namespace {

constexpr double kRate = 48000.0;

struct Signal
{
    std::vector<float> l, r;
};

Signal scaled (const Signal& s, double ll, double rl, double lr, double rr)
{
    // out left = ll * L + rl * R, out right = lr * L + rr * R
    Signal o;
    o.l.resize (s.l.size ());
    o.r.resize (s.l.size ());
    for (size_t i = 0; i < s.l.size (); ++i)
    {
        o.l[i] = static_cast<float> (ll * s.l[i] + rl * s.r[i]);
        o.r[i] = static_cast<float> (lr * s.l[i] + rr * s.r[i]);
    }
    return o;
}

void addTo (Signal& mix, const Signal& s)
{
    if (mix.l.empty ())
    {
        mix = s;
        return;
    }
    for (size_t i = 0; i < s.l.size (); ++i)
    {
        mix.l[i] += s.l[i];
        mix.r[i] += s.r[i];
    }
}

Signal mono (uint64_t seed, double amplitude, int samples)
{
    Signal s;
    s.l = Test::noise (seed, amplitude, samples);
    s.r = s.l;
    return s;
}

Signal stereo (uint64_t seed, double amplitude, int samples)
{
    Signal s;
    s.l = Test::noise (seed, amplitude, samples);
    s.r = Test::noise (seed + 1000, amplitude, samples);
    return s;
}

std::vector<FrameRecord> framesOf (const Signal& s)
{
    Measurer m;
    REQUIRE (m.prepare (kRate));
    Test::KeepAll keep;
    Test::feed (m, keep, s.l, s.r, 512);
    return keep.frames;
}

void sums (const FrameRecord& f, double out[kBands][3])
{
    for (int b = 0; b < kBands; ++b)
    {
        out[b][0] = f.bands[b].pL;
        out[b][1] = f.bands[b].pR;
        out[b][2] = f.bands[b].c;
    }
}

// Parts and a mix, measured; the estimator fed frame by frame and solved when due. Afterwards,
// each part's heard sums over the last `tail` frames, beside the truth's (its contribution).
struct Run
{
    Estimator est;
    std::vector<std::vector<FrameRecord>> parts, truth;
    std::vector<FrameRecord> mix;

    void configure ()
    {
        const FrameRecord& f = mix.front ();
        est.configure (kRate, f.size, f.firstBin - ((f.flags & kFlagOtherHalf) ? 1u : 0u), f.binStep, f.binCount);
        for (size_t i = 0; i < parts.size (); ++i)
            est.add (static_cast<uint32_t> (i + 1));
    }

    void feed (size_t from, size_t to)
    {
        std::vector<const float*> spectra (parts.size ());
        for (size_t t = from; t < to && t < mix.size (); ++t)
        {
            for (size_t i = 0; i < parts.size (); ++i)
                spectra[i] = est.find (static_cast<uint32_t> (i + 1)) >= 0 ? &parts[i][t].bins[0][0] : nullptr;
            // the estimator's own order of parts
            std::vector<const float*> ordered (static_cast<size_t> (est.parts ()));
            for (int k = 0; k < est.parts (); ++k)
                ordered[static_cast<size_t> (k)] = spectra[est.key (k) - 1];
            est.addFrame (ordered.data (), &mix[t].bins[0][0], (mix[t].flags & kFlagOtherHalf) ? 1 : 0);
            if (est.solveDue ())
                est.solveAll ();
        }
    }

    // {side L, side R, cross}: estimated and true, over the last `tail` frames before `end`
    void compare (size_t part, size_t end, size_t tail, double e[3], double tr[3])
    {
        e[0] = e[1] = e[2] = tr[0] = tr[1] = tr[2] = 0.0;
        const int k = est.find (static_cast<uint32_t> (part + 1));
        REQUIRE (k >= 0);
        for (size_t t = end - tail; t < end; ++t)
        {
            double s[kBands][3], o[3];
            sums (parts[part][t], s);
            est.heard (k, s, o);
            for (int j = 0; j < 3; ++j)
                e[j] += o[j];
            for (int b = 0; b < kBands; ++b)
            {
                tr[0] += truth[part][t].bands[b].pL;
                tr[1] += truth[part][t].bands[b].pR;
                tr[2] += truth[part][t].bands[b].c;
            }
        }
    }
};

double db (double p)
{
    return 10.0 * std::log10 (std::max (p, 1e-300));
}

} // namespace

TEST_CASE ("gram: every way gives the products of the rows")
{
    Test::Noise g (5);
    for (const int rows : {4, 8, 20})
        for (const int width : {2, 6, 30, 101})
        {
            const int stride = (width + 7) & ~7;
            std::vector<float> y (static_cast<size_t> (rows) * stride, 0.0f);
            for (int r = 0; r < rows; ++r)
                for (int k = 0; k < width; ++k)
                    y[static_cast<size_t> (r) * stride + k] = static_cast<float> (g.next ());
            std::vector<Gram::Kernel> ways = {&Gram::dotsPlain};
            if (Gram::haveSse2 ())
                ways.push_back (&Gram::dotsSse2);
            if (Gram::haveAvx2 ())
                ways.push_back (&Gram::dotsAvx2);
            for (Gram::Kernel k : ways)
            {
                std::vector<float> out (static_cast<size_t> (rows) * rows, 0.0f);
                k (y.data (), rows, stride, out.data ());
                INFO (Gram::name (k) << ", " << rows << " rows of " << width);
                for (int i = 0; i < rows; ++i)
                    for (int j = i; j < rows; ++j)
                    {
                        double want = 0.0, size = 0.0;
                        for (int t = 0; t < width; ++t)
                        {
                            const double p = static_cast<double> (y[static_cast<size_t> (i) * stride + t]) * y[static_cast<size_t> (j) * stride + t];
                            want += p;
                            size += std::fabs (p);
                        }
                        CHECK (std::fabs (out[static_cast<size_t> (i) * rows + j] - want) <= 1e-6 * (size + 1e-30));
                    }
            }
        }
    MESSAGE ("the estimator here uses " << Gram::name (Gram::best ()));
}

TEST_CASE ("nnls: the unique answer, from any start")
{
    Test::Noise g (11);
    Nnls::Workspace ws;
    for (int trial = 0; trial < 300; ++trial)
    {
        const int n = 1 + trial % 7;
        std::vector<double> x (static_cast<size_t> (n * (n + 2))), m (static_cast<size_t> (n * n)), b (static_cast<size_t> (n));
        for (double& v : x)
            v = g.next ();
        for (int i = 0; i < n; ++i)
        {
            for (int j = 0; j < n; ++j)
            {
                double s = i == j ? 0.05 : 0.0;
                for (int k = 0; k < n + 2; ++k)
                    s += x[static_cast<size_t> (i * (n + 2) + k)] * x[static_cast<size_t> (j * (n + 2) + k)];
                m[static_cast<size_t> (i * n + j)] = s;
            }
            b[static_cast<size_t> (i)] = g.next ();
        }
        // every passive set: the one whose solution is positive and whose gradient elsewhere is not
        std::vector<double> best (static_cast<size_t> (n), 0.0);
        bool seen = false;
        for (int mask = 0; mask < (1 << n); ++mask)
        {
            std::vector<int> set;
            for (int i = 0; i < n; ++i)
                if (mask & (1 << i))
                    set.push_back (i);
            const int p = static_cast<int> (set.size ());
            std::vector<double> a (static_cast<size_t> (p * p)), s (static_cast<size_t> (p)), h (static_cast<size_t> (n), 0.0);
            for (int r = 0; r < p; ++r)
            {
                for (int c = 0; c < p; ++c)
                    a[static_cast<size_t> (r * p + c)] = m[static_cast<size_t> (set[static_cast<size_t> (r)] * n + set[static_cast<size_t> (c)])];
                s[static_cast<size_t> (r)] = b[static_cast<size_t> (set[static_cast<size_t> (r)])];
            }
            if (p > 0)
            {
                REQUIRE (Nnls::cholesky (a.data (), p, p));
                Nnls::cholSolve (a.data (), p, p, s.data ());
            }
            bool ok = true;
            for (int r = 0; r < p; ++r)
            {
                ok = ok && s[static_cast<size_t> (r)] > 0.0;
                h[static_cast<size_t> (set[static_cast<size_t> (r)])] = s[static_cast<size_t> (r)];
            }
            for (int i = 0; i < n && ok; ++i)
            {
                if (mask & (1 << i))
                    continue;
                double grad = b[static_cast<size_t> (i)];
                for (int k = 0; k < n; ++k)
                    grad -= m[static_cast<size_t> (i * n + k)] * h[static_cast<size_t> (k)];
                ok = grad <= 1e-12;
            }
            if (ok)
            {
                best = h;
                seen = true;
            }
        }
        REQUIRE (seen);
        for (int start = 0; start < 2; ++start)
        {
            std::vector<double> h (static_cast<size_t> (n));
            for (double& v : h)
                v = start == 0 ? 0.0 : std::fabs (g.next ()) + 0.01;
            REQUIRE (Nnls::solve (m.data (), b.data (), n, h.data (), ws) >= 0);
            for (int i = 0; i < n; ++i)
                CHECK (h[static_cast<size_t> (i)] == doctest::Approx (best[static_cast<size_t> (i)]).epsilon (1e-9).scale (1.0));
        }
    }
}

TEST_CASE ("nnls: larger problems end where the optimum's conditions hold, from any start")
{
    // too many sets to try them all: the answer is checked by what makes it the optimum (each h
    // at least 0; where h > 0 no gradient, where h = 0 none pointing up), many indices coming
    // and going on the way (the factor kept by adding rows and taking them out)
    Test::Noise g (17);
    Nnls::Workspace ws;
    for (int trial = 0; trial < 40; ++trial)
    {
        const int n = 10 + (trial * 7) % 70, k = n + 5;
        std::vector<double> x (static_cast<size_t> (n * k)), m (static_cast<size_t> (n * n)), b (static_cast<size_t> (n)), h (static_cast<size_t> (n));
        for (double& v : x)
            v = g.next ();
        // columns that are close to one another, as microphones that hear the same drums
        for (int i = 1; i < n; i += 3)
            for (int t = 0; t < k; ++t)
                x[static_cast<size_t> (i * k + t)] = 0.9 * x[static_cast<size_t> ((i - 1) * k + t)] + 0.1 * x[static_cast<size_t> (i * k + t)];
        double scale = 0.0;
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j)
            {
                double s = 0.0;
                for (int t = 0; t < k; ++t)
                    s += x[static_cast<size_t> (i * k + t)] * x[static_cast<size_t> (j * k + t)];
                m[static_cast<size_t> (i * n + j)] = s;
                scale = std::max (scale, std::fabs (s));
            }
        for (int i = 0; i < n; ++i)
        {
            m[static_cast<size_t> (i * n + i)] += 1e-3 * scale;
            b[static_cast<size_t> (i)] = g.next () * scale;
        }
        for (int start = 0; start < 2; ++start)
        {
            for (double& v : h)
                v = start == 0 ? 0.0 : std::max (0.0, static_cast<double> (g.next ()));
            REQUIRE (Nnls::solve (m.data (), b.data (), n, h.data (), ws) >= 0);
            for (int i = 0; i < n; ++i)
            {
                double grad = b[static_cast<size_t> (i)];
                for (int j = 0; j < n; ++j)
                    grad -= m[static_cast<size_t> (i * n + j)] * h[static_cast<size_t> (j)];
                INFO ("n " << n << ", index " << i << ", h " << h[static_cast<size_t> (i)]);
                CHECK (h[static_cast<size_t> (i)] >= 0.0);
                if (h[static_cast<size_t> (i)] > 0.0)
                    CHECK (std::fabs (grad) <= 1e-9 * scale);
                else
                    CHECK (grad <= 1e-9 * scale);
            }
        }
    }
}

TEST_CASE ("nnls: one index far larger than the others does not stop them short")
{
    // the pull toward gain 1 on a part with little data: its diagonal and its b many orders above
    // the rest (one tolerance for all, from the largest b, left the small gains at 0)
    const int n = 4;
    const double big = 1e12;
    const double m[n * n] = {big, 0.0, 0.0, 0.0, //
                             0.0, 1.0, 0.5, 0.0, //
                             0.0, 0.5, 1.0, 0.2, //
                             0.0, 0.0, 0.2, 1.0};
    const double b[n] = {big, 0.012, 0.002, -0.5};
    // the answer: h0 = 1; h1 and h2 from their 2 x 2 block if both stay positive, h3 = 0
    const double det = 1.0 - 0.25;
    const double h1 = (0.012 - 0.5 * 0.002) / det, h2 = (0.002 - 0.5 * 0.012) / det;
    REQUIRE (h2 < 0.0); // so h2 = 0 and h1 = 0.012
    (void) h1;
    Nnls::Workspace ws;
    for (int start = 0; start < 2; ++start)
    {
        double h[n] = {start ? 1.0 : 0.0, 0.0, start ? 0.3 : 0.0, 0.0};
        REQUIRE (Nnls::solve (m, b, n, h, ws) >= 0);
        CHECK (h[0] == doctest::Approx (1.0).epsilon (1e-12));
        CHECK (h[1] == doctest::Approx (0.012).epsilon (1e-9));
        CHECK (h[2] == 0.0);
        CHECK (h[3] == 0.0);
    }
}

TEST_CASE ("estimator: faders, pans and a width, read from the mix")
{
    const int n = static_cast<int> (6 * kRate);
    const Signal a = mono (1, 0.3, n), b = mono (2, 0.3, n), c = stereo (3, 0.3, n);
    // a: fader and pan to the left; b: to the right; c: width 0.4 panned left (crossfeed both ways)
    const Signal ta = scaled (a, 0.8, 0.0, 0.0, 0.3), tb = scaled (b, 0.35, 0.0, 0.0, 0.7), tc = scaled (c, 0.6, 0.25, 0.15, 0.5);
    Signal mx;
    addTo (mx, ta);
    addTo (mx, tb);
    addTo (mx, tc);

    Run run;
    run.parts = {framesOf (a), framesOf (b), framesOf (c)};
    run.truth = {framesOf (ta), framesOf (tb), framesOf (tc)};
    run.mix = framesOf (mx);
    REQUIRE (run.mix.size () > 100);
    run.configure ();
    run.feed (0, run.mix.size ());
    CHECK (run.est.solves () > 10);
    CHECK (run.est.mono (0));
    CHECK (run.est.mono (1));
    CHECK_FALSE (run.est.mono (2));
    for (size_t p = 0; p < 3; ++p)
    {
        double e[3], tr[3];
        run.compare (p, run.mix.size (), 23, e, tr);
        INFO ("part " << p);
        CHECK (std::fabs (db (e[0]) - db (tr[0])) < 0.05);
        CHECK (std::fabs (db (e[1]) - db (tr[1])) < 0.05);
        CHECK (std::fabs (e[2] / std::sqrt (e[0] * e[1]) - tr[2] / std::sqrt (tr[0] * tr[1])) < 0.01);
    }
    for (int s = 0; s < 2; ++s)
        for (int bnd = 1; bnd < kBands; ++bnd)
            CHECK (run.est.explained (s, bnd) > 0.999);
}

TEST_CASE ("estimator: a bus with a Node is found, and the user's word overrides it")
{
    const int n = static_cast<int> (8 * kRate);
    const Signal a = mono (21, 0.3, n), b = mono (22, 0.3, n), c = mono (23, 0.3, n);
    Signal bus;
    addTo (bus, scaled (a, 0.7, 0.0, 0.0, 0.7));
    addTo (bus, scaled (b, 0.5, 0.0, 0.0, 0.5));
    const Signal tbus = scaled (bus, 0.8, 0.0, 0.0, 0.8), tc = scaled (c, 0.6, 0.0, 0.0, 0.4);
    Signal mx;
    addTo (mx, tbus);
    addTo (mx, tc);
    const Signal ta = scaled (a, 0.56, 0.0, 0.0, 0.56), tb = scaled (b, 0.4, 0.0, 0.0, 0.4);

    for (int userPart = 0; userPart < 2; ++userPart)
    {
        Run run;
        run.parts = {framesOf (a), framesOf (b), framesOf (c), framesOf (bus)};
        run.truth = {framesOf (ta), framesOf (tb), framesOf (tc), framesOf (tbus)};
        run.mix = framesOf (mx);
        run.configure ();
        if (userPart)
            run.est.setUserPart (3, true);
        run.feed (0, run.mix.size ());
        INFO ("the user says it is a part: " << userPart);
        CHECK (run.est.foundBus (3) == (userPart == 0));
        CHECK_FALSE (run.est.foundBus (0));
        CHECK_FALSE (run.est.foundBus (1));
        CHECK_FALSE (run.est.foundBus (2));
        if (!userPart)
        {
            CHECK_FALSE (run.est.inSolve (3));
            double e[3], tr[3];
            for (size_t p = 0; p < 3; ++p)
            {
                run.compare (p, run.mix.size (), 23, e, tr);
                INFO ("part " << p);
                CHECK (std::fabs (db (e[0]) - db (tr[0])) < 0.05);
                CHECK (std::fabs (db (e[1]) - db (tr[1])) < 0.05);
            }
        }
    }
}

TEST_CASE ("estimator: past 64 parts the look for buses comes less often")
{
    // the rule's parts / 64 made parts / 2 here, so that four parts stand for 128: after the first
    // look (2 s) one every 5 s, or every 5 s x (4 / 2) squared
    const int n = static_cast<int> (6 * kRate);
    std::vector<std::vector<FrameRecord>> parts;
    Signal mx;
    for (uint64_t i = 0; i < 4; ++i)
    {
        const Signal s = mono (41 + i, 0.3, n);
        parts.push_back (framesOf (s));
        addTo (mx, s);
    }
    const std::vector<FrameRecord> mix = framesOf (mx);
    REQUIRE (mix.size () > 100);
    const FrameRecord& f = mix.front ();
    const double fps = kRate / f.size;
    for (const int scaleParts : {64, 2})
    {
        CAPTURE (scaleParts);
        EstimatorSettings settings;
        settings.busScaleParts = scaleParts;
        Estimator est;
        est.configure (kRate, f.size, f.firstBin - ((f.flags & kFlagOtherHalf) ? 1u : 0u), f.binStep, f.binCount, settings);
        for (uint32_t i = 1; i <= 4; ++i)
            est.add (i);
        std::vector<int64_t> looks; // the frame count at each look's start
        std::vector<const float*> sp (4);
        for (size_t k = 0; k < 1100; ++k)
        {
            const size_t t = k % mix.size ();
            for (size_t i = 0; i < 4; ++i)
                sp[i] = &parts[i][t].bins[0][0];
            est.addFrame (sp.data (), &mix[t].bins[0][0], (mix[t].flags & kFlagOtherHalf) ? 1 : 0);
            if (!est.solveDue ())
                continue;
            const bool before = est.looking ();
            est.solveStep ();
            if (est.looking () && !before)
                looks.push_back (static_cast<int64_t> (est.frames ()));
            // the solve and the look beside it, as the analysis thread takes them
            for (bool lookTurn = true; est.solving () || est.looking (); lookTurn = !lookTurn)
            {
                if (est.looking () && (lookTurn || !est.solving ()))
                    est.lookStep ();
                else
                    est.solveStep ();
            }
        }
        const int64_t first = std::llround (2.0 * fps), every = std::llround (5.0 * (scaleParts == 2 ? 4.0 : 1.0) * fps);
        REQUIRE (looks.size () >= 3);
        CHECK (looks[0] - 1 >= first);
        CHECK (looks[0] - 1 < first + 12);
        for (size_t i = 1; i < looks.size (); ++i)
        {
            CAPTURE (i);
            CHECK (looks[i] - looks[i - 1] >= every);
            CHECK (looks[i] - looks[i - 1] < every + 12); // the next solve after it is due (every 12 frames)
        }
        CHECK (looks.size () == (scaleParts == 2 ? 3u : 9u));
    }
}

TEST_CASE ("estimator: a part the user marks a bus leaves the solve; parts come and go")
{
    const int n = static_cast<int> (6 * kRate);
    const Signal a = mono (31, 0.3, n), b = stereo (32, 0.3, n), c = mono (33, 0.3, n);
    const Signal ta = scaled (a, 0.5, 0.0, 0.0, 0.5), tb = scaled (b, 0.9, 0.0, 0.0, 0.4), tc = scaled (c, 0.2, 0.0, 0.0, 0.6);
    Signal mx;
    addTo (mx, ta);
    addTo (mx, tb);
    addTo (mx, tc);
    Run run;
    run.parts = {framesOf (a), framesOf (b), framesOf (c)};
    run.truth = {framesOf (ta), framesOf (tb), framesOf (tc)};
    run.mix = framesOf (mx);
    run.configure ();
    const size_t half = run.mix.size () / 2;
    run.feed (0, half);

    run.est.setUserBus (run.est.find (1), true);
    run.feed (half, half + 24);
    CHECK_FALSE (run.est.inSolve (run.est.find (1)));
    for (int s = 0; s < 2; ++s)
        for (int bnd = 0; bnd < kBands; ++bnd)
            CHECK (run.est.gain (run.est.find (1), s, bnd, 0) == 0.0);
    run.est.setUserBus (run.est.find (1), false);

    // part c leaves, then comes back with no history
    run.est.remove (3);
    run.feed (half + 24, half + 48);
    CHECK (run.est.parts () == 2);
    double e[3], tr[3];
    run.compare (1, half + 48, 12, e, tr);
    CHECK (std::fabs (db (e[0]) - db (tr[0])) < 0.3); // c's sound now unexplained, a little goes to the others
    run.est.add (3);
    run.feed (half + 48, run.mix.size ());
    for (size_t p = 0; p < 3; ++p)
    {
        run.compare (p, run.mix.size (), 23, e, tr);
        INFO ("part " << p);
        CHECK (std::fabs (db (e[0]) - db (tr[0])) < 0.05);
        CHECK (std::fabs (db (e[1]) - db (tr[1])) < 0.05);
    }
}
