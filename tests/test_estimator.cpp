// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The Estimated layer's solve: its kernels against plain sums, non-negative least squares
// against answers found by trying every passive set, and the estimator on made mixes whose
// answers are known by construction: faders and pans, crossfeed (a width and its pan), a
// polarity flip, a widener and an EQ after a Node, two nearly identical parts, a part with no
// Node, a mix later than its parts, a fader ride, a bus with a Node, the user's roles, parts
// coming and going; a frame that is not a number, and memory refused halfway. The master tap: a
// known transfer found, a gain that jumps every frame read as movement, and each part's sound
// carried through it; the detector: its latch, its cause, rides against a bus's gain, first entries
// and a prediction far off.

#include "doctest/doctest.h"

#include "core/measure/measurer.h"
#include "core/stage/estimator.h"
#include "core/stage/gram.h"
#include "core/stage/nnls.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>
#include <new>
#include <string>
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
    bool whole = true; // false: when due, the fast gain's solve alone, a piece a call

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
                spectra[i] = est.find (static_cast<uint32_t> (i + 1)) >= 0 && t < parts[i].size () ? &parts[i][t].bins[0][0] : nullptr; // (a part gone silent sends none)
            // the estimator's own order of parts
            std::vector<const float*> ordered (static_cast<size_t> (est.parts ()));
            for (int k = 0; k < est.parts (); ++k)
                ordered[static_cast<size_t> (k)] = spectra[est.key (k) - 1];
            est.addFrame (ordered.data (), &mix[t].bins[0][0], (mix[t].flags & kFlagOtherHalf) ? 1 : 0);
            if (est.solveDue ())
            {
                if (whole)
                    est.solveAll ();
                else
                    while (est.fast () && !est.fastStep ())
                    {
                    }
            }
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

// a peaking EQ (the cookbook's biquad) on both channels
Signal peaking (const Signal& s, double hz, double gainDb, double q)
{
    const double a = std::pow (10.0, gainDb / 40.0), w0 = 2.0 * 3.14159265358979323846 * hz / kRate;
    const double alpha = std::sin (w0) / (2.0 * q), c = std::cos (w0), a0 = 1.0 + alpha / a;
    const double b0 = (1.0 + alpha * a) / a0, b1 = -2.0 * c / a0, b2 = (1.0 - alpha * a) / a0;
    const double a1 = -2.0 * c / a0, a2 = (1.0 - alpha / a) / a0;
    Signal o = s;
    for (std::vector<float>* ch : {&o.l, &o.r})
    {
        double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
        for (float& v : *ch)
        {
            const double x = v, y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1;
            x1 = x;
            y2 = y1;
            y1 = y;
            v = static_cast<float> (y);
        }
    }
    return o;
}

// the signal later by whole samples
Signal delayed (const Signal& s, int samples)
{
    Signal o;
    o.l.assign (s.l.size (), 0.0f);
    o.r.assign (s.r.size (), 0.0f);
    for (size_t i = static_cast<size_t> (samples); i < s.l.size (); ++i)
    {
        o.l[i] = s.l[i - static_cast<size_t> (samples)];
        o.r[i] = s.r[i - static_cast<size_t> (samples)];
    }
    return o;
}

// the signal at gain g0 until t0 seconds, then a fader moving in dB at an even pace to g1 at t1
Signal ride (const Signal& s, double t0, double t1, double g0, double g1)
{
    Signal o = s;
    const double d0 = std::log10 (g0), d1 = std::log10 (g1);
    for (size_t i = 0; i < o.l.size (); ++i)
    {
        const double t = static_cast<double> (i) / kRate;
        const double u = std::clamp ((t - t0) / (t1 - t0), 0.0, 1.0);
        const float g = static_cast<float> (std::pow (10.0, d0 + u * (d1 - d0)));
        o.l[i] *= g;
        o.r[i] *= g;
    }
    return o;
}

} // namespace

TEST_CASE ("gram: every way gives the products of the rows")
{
    Test::Noise g (5);
    for (const int rows : {4, 8, 20})
        for (const int width : {2, 6, 30, 101})
        {
            const int len = (width + 7) & ~7, stride = len + 16; // the rows longer than the part used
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
                k (y.data (), rows, stride, len, out.data ());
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
    MESSAGE ("the estimator here uses " << std::string (Gram::name (Gram::best ())));
}

TEST_CASE ("gram: the Hermitian products and the complex inner product, every way")
{
    Test::Noise g (7);
    for (const int rows : {2, 6, 20})
        for (const int len : {8, 24, 104})
        {
            const int stride = len + 8; // the rows longer than the part used
            std::vector<float> y (static_cast<size_t> (rows) * stride, 0.0f);
            for (int r = 0; r < rows; ++r)
                for (int k = 0; k < len; k += 2)
                {
                    float* a = y.data () + static_cast<size_t> (r) * stride + k;
                    a[0] = static_cast<float> (g.next ());
                    a[1] = static_cast<float> (g.next ());
                }
            std::vector<Gram::HermKernel> ways = {&Gram::hermPlain};
            if (Gram::haveSse2 ())
                ways.push_back (&Gram::hermSse2);
            if (Gram::haveAvx2 ())
                ways.push_back (&Gram::hermAvx2);
            for (Gram::HermKernel k : ways)
            {
                std::vector<float> re (static_cast<size_t> (rows) * rows, 0.0f), im (re.size (), 0.0f);
                k (y.data (), rows, stride, len, re.data (), im.data ());
                INFO (Gram::name (k) << ", " << rows << " rows of " << len);
                for (int i = 0; i < rows; ++i)
                    for (int j = i; j < rows; ++j)
                    {
                        // Re and Im of sum conj (a_i) a_j
                        double wr = 0.0, wi = 0.0, size = 0.0;
                        const float* a = y.data () + static_cast<size_t> (i) * stride;
                        const float* b = y.data () + static_cast<size_t> (j) * stride;
                        for (int m = 0; m < len; m += 2)
                        {
                            wr += static_cast<double> (a[m]) * b[m] + static_cast<double> (a[m + 1]) * b[m + 1];
                            wi += static_cast<double> (a[m]) * b[m + 1] - static_cast<double> (a[m + 1]) * b[m];
                            size += std::fabs (a[m]) * (std::fabs (b[m]) + std::fabs (b[m + 1])) +
                                    std::fabs (a[m + 1]) * (std::fabs (b[m]) + std::fabs (b[m + 1]));
                        }
                        CHECK (std::fabs (re[static_cast<size_t> (i) * rows + j] - wr) <= 1e-6 * (size + 1e-30));
                        CHECK (std::fabs (im[static_cast<size_t> (i) * rows + j] - wi) <= 1e-6 * (size + 1e-30));
                    }
            }
        }
    for (const int n : {0, 1, 3, 4, 7, 8, 9, 31, 100})
    {
        std::vector<double> ar (static_cast<size_t> (n) + 1), ai (ar.size ()), br (ar.size ()), bi (ar.size ());
        double wr = 0.0, wi = 0.0, size = 0.0;
        for (int k = 0; k < n; ++k)
        {
            ar[static_cast<size_t> (k)] = g.next ();
            ai[static_cast<size_t> (k)] = g.next ();
            br[static_cast<size_t> (k)] = g.next ();
            bi[static_cast<size_t> (k)] = g.next ();
            const size_t u = static_cast<size_t> (k);
            wr += ar[u] * br[u] + ai[u] * bi[u];
            wi += ai[u] * br[u] - ar[u] * bi[u];
            size += (std::fabs (ar[u]) + std::fabs (ai[u])) * (std::fabs (br[u]) + std::fabs (bi[u]));
        }
        std::vector<Gram::CdotKernel> ways = {&Gram::cdotPlain};
        if (Gram::haveAvx2 ())
            ways.push_back (&Gram::cdotAvx2);
        for (Gram::CdotKernel k : ways)
        {
            double r = 1.0, m = 1.0;
            k (ar.data (), ai.data (), br.data (), bi.data (), n, &r, &m);
            INFO (n << " terms");
            CHECK (std::fabs (r - wr) <= 1e-12 * (size + 1e-30));
            CHECK (std::fabs (m - wi) <= 1e-12 * (size + 1e-30));
        }
    }
    // the real inner product (the real Cholesky's), every length about its blocks of 4 and 16
    for (int n = 0; n <= 70; ++n)
    {
        std::vector<double> a (static_cast<size_t> (n) + 1), b (a.size ());
        double want = 0.0, size = 0.0;
        for (size_t k = 0; k < static_cast<size_t> (n); ++k)
        {
            a[k] = g.next ();
            b[k] = g.next ();
            want += a[k] * b[k];
            size += std::fabs (a[k] * b[k]);
        }
        std::vector<Gram::DdotKernel> ways = {&Gram::ddotPlain};
        if (Gram::haveAvx2 ())
            ways.push_back (&Gram::ddotAvx2);
        for (Gram::DdotKernel k : ways)
        {
            INFO (n << " terms");
            CHECK (std::fabs (k (a.data (), b.data (), n) - want) <= 1e-13 * (size + 1e-30));
        }
    }
    MESSAGE ("the estimator's Gram here: " << std::string (Gram::name (Gram::bestHerm ())));
}

TEST_CASE ("gram: the sums forgotten and the products put in, every way the same to the bit")
{
    Test::Noise g (9);
    const int places = 30; // the products, the last a zero
    std::vector<float> dre (places + 1), dim (places + 1);
    for (int k = 0; k < places; ++k)
    {
        dre[static_cast<size_t> (k)] = static_cast<float> (g.next ());
        dim[static_cast<size_t> (k)] = static_cast<float> (g.next ());
    }
    dre[places] = dim[places] = 0.0f;
    for (const int count : {0, 1, 7, 8, 9, 23, 64, 101})
    {
        std::vector<int> idx (static_cast<size_t> (count)), neg (idx.size ());
        std::vector<float> re0 (idx.size ()), im0 (idx.size ());
        for (int k = 0; k < count; ++k)
        {
            const size_t u = static_cast<size_t> (k);
            idx[u] = static_cast<int> ((g.next () + 1.0) * 0.5 * (places + 1)) % (places + 1);
            neg[u] = g.next () > 0.0 ? static_cast<int> (0x80000000u) : 0;
            re0[u] = static_cast<float> (g.next ());
            im0[u] = static_cast<float> (g.next ());
        }
        const float ln = 0.93f;
        const double s = 0.9417;
        // what the estimator did entry by entry
        std::vector<float> wr = re0, wi = im0;
        for (size_t u = 0; u < wr.size (); ++u)
        {
            const double x = dre[static_cast<size_t> (idx[u])];
            const double y = neg[u] ? -static_cast<double> (dim[static_cast<size_t> (idx[u])]) : dim[static_cast<size_t> (idx[u])];
            wr[u] = ln * wr[u] + static_cast<float> (s * x);
            wi[u] = ln * wi[u] + static_cast<float> (s * y);
        }
        std::vector<Gram::FoldKernel> ways = {&Gram::foldPlain};
        if (Gram::haveAvx2 ())
            ways.push_back (&Gram::foldAvx2);
        for (Gram::FoldKernel k : ways)
        {
            std::vector<float> re = re0, im = im0;
            k (re.data (), im.data (), count, dre.data (), dim.data (), idx.data (), neg.data (), ln, s);
            INFO (count << " entries");
            CHECK (re == wr);
            CHECK (im == wi);
        }
    }
}

TEST_CASE ("gram: two answers taken from a row, and what they leave, every way")
{
    Test::Noise g (10);
    for (const int len : {0, 8, 16, 40, 136})
    {
        const size_t n = static_cast<size_t> (len);
        std::vector<float> x (n), a0 (n), b0 (n);
        for (size_t k = 0; k < n; ++k)
        {
            x[k] = static_cast<float> (g.next ());
            a0[k] = static_cast<float> (g.next ());
            b0[k] = static_cast<float> (g.next ());
        }
        const float p[2] = {0.7f, -0.3f}, q[2] = {-0.2f, 1.1f};
        const std::complex<double> cp (p[0], p[1]), cq (q[0], q[1]);
        std::vector<Gram::LessKernel> less = {&Gram::lessPlain};
        std::vector<Gram::LeftKernel> left = {&Gram::leftPlain};
        if (Gram::haveAvx2 ())
        {
            less.push_back (&Gram::lessAvx2);
            left.push_back (&Gram::leftAvx2);
        }
        for (size_t w = 0; w < less.size (); ++w)
        {
            INFO (len << " floats, way " << w);
            std::vector<float> a = a0, b = b0;
            less[w] (a.data (), b.data (), x.data (), len, p, q);
            double aa = 0.0, bb = 0.0, ab = 0.0;
            for (size_t k = 0; k + 1 < n; k += 2)
            {
                const std::complex<double> v (x[k], x[k + 1]);
                const std::complex<double> wa = std::complex<double> (a0[k], a0[k + 1]) - cp * v, wb = std::complex<double> (b0[k], b0[k + 1]) - cq * v;
                CHECK (std::abs (wa - std::complex<double> (a[k], a[k + 1])) < 1e-6);
                CHECK (std::abs (wb - std::complex<double> (b[k], b[k + 1])) < 1e-6);
                aa += std::norm (wa);
                bb += std::norm (wb);
                ab += (wa * std::conj (wb)).real ();
            }
            double e[3] = {-1.0, -1.0, -1.0};
            left[w] (a.data (), b.data (), len, e);
            CHECK (std::fabs (e[0] - aa) <= 1e-5 * (aa + 1e-30));
            CHECK (std::fabs (e[1] - bb) <= 1e-5 * (bb + 1e-30));
            CHECK (std::fabs (e[2] - ab) <= 1e-5 * (aa + bb + 1e-30));
        }
    }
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

TEST_CASE ("estimator: a polarity flip, mid/side and an EQ after the Node")
{
    const int n = static_cast<int> (6 * kRate);
    const Signal a = stereo (31, 0.3, n), b = mono (32, 0.3, n), c = stereo (33, 0.3, n), d = stereo (34, 0.3, n);
    // a: its polarity flipped; b: fader and pan; c: its side doubled (mid/side), turned down;
    // d: a peaking EQ, +6 dB at 1 kHz
    const Signal ta = scaled (a, -0.7, 0.0, 0.0, -0.6), tb = scaled (b, 0.5, 0.0, 0.0, 0.4);
    const Signal tc = scaled (c, 0.9, -0.3, -0.3, 0.9), td = peaking (scaled (d, 0.6, 0.0, 0.0, 0.6), 1000.0, 6.0, 1.0);
    Signal mx;
    addTo (mx, ta);
    addTo (mx, tb);
    addTo (mx, tc);
    addTo (mx, td);

    Run run;
    run.parts = {framesOf (a), framesOf (b), framesOf (c), framesOf (d)};
    run.truth = {framesOf (ta), framesOf (tb), framesOf (tc), framesOf (td)};
    run.mix = framesOf (mx);
    run.configure ();
    run.feed (0, run.mix.size ());
    for (size_t p = 0; p < 4; ++p)
    {
        double e[3], tr[3];
        run.compare (p, run.mix.size (), 23, e, tr);
        INFO ("part " << p);
        CHECK (std::fabs (db (e[0]) - db (tr[0])) < 0.1);
        CHECK (std::fabs (db (e[1]) - db (tr[1])) < 0.1);
        CHECK (std::fabs (e[2] / std::sqrt (e[0] * e[1]) - tr[2] / std::sqrt (tr[0] * tr[1])) < 0.02);
    }
    CHECK (run.est.unexplained () < 0.01);
}

TEST_CASE ("estimator: two nearly identical parts do not cancel")
{
    const int n = static_cast<int> (6 * kRate);
    const Signal a = mono (41, 0.3, n), c = stereo (43, 0.3, n);
    // b: a again, 0.5 dB louder, with noise 40 dB under it
    Signal b = scaled (a, 1.06, 0.0, 0.0, 1.06);
    addTo (b, mono (42, 0.003, n));
    const Signal ta = scaled (a, 0.5, 0.0, 0.0, 0.5), tb = scaled (b, 0.5, 0.0, 0.0, 0.5), tc = scaled (c, 0.4, 0.0, 0.0, 0.4);
    Signal mx;
    addTo (mx, ta);
    addTo (mx, tb);
    addTo (mx, tc);

    Run run;
    run.parts = {framesOf (a), framesOf (b), framesOf (c)};
    run.truth = {framesOf (ta), framesOf (tb), framesOf (tc)};
    run.mix = framesOf (mx);
    run.configure ();
    run.feed (0, run.mix.size ());
    double ea[3], ta3[3], eb[3], tb3[3];
    run.compare (0, run.mix.size (), 46, ea, ta3);
    run.compare (1, run.mix.size (), 46, eb, tb3);
    for (int s = 0; s < 2; ++s)
    {
        // the two as one sound: their sum right, and neither louder than it
        const double want = std::pow (std::sqrt (ta3[s]) + std::sqrt (tb3[s]), 2.0);
        const double got = std::pow (std::sqrt (ea[s]) + std::sqrt (eb[s]), 2.0);
        INFO ("side " << s << ": " << db (ea[s]) - db (want) << " and " << db (eb[s]) - db (want) << " dB against the sum");
        CHECK (std::fabs (db (got) - db (want)) < 0.5);
        CHECK (std::max (ea[s], eb[s]) <= want);
    }

    // the split between the two is the pull's: each names the other; the third stands on the data
    const int ia = run.est.find (1), ib = run.est.find (2), ic = run.est.find (3);
    INFO ("confidence " << run.est.confidence (ia) << ", " << run.est.confidence (ib) << ", " << run.est.confidence (ic) << "; the split's doubt "
                        << run.est.splitDoubt (ia) << ", " << run.est.splitDoubt (ib) << ", " << run.est.splitDoubt (ic));
    CHECK (run.est.sharesWith (ia) == ib);
    CHECK (run.est.sharesWith (ib) == ia);
    CHECK (run.est.splitDoubt (ia) >= 0.1);
    CHECK (run.est.splitDoubt (ib) >= 0.1);
    CHECK (run.est.confidence (ia) < 0.9);
    CHECK (run.est.confidence (ib) < 0.9);
    CHECK (run.est.confidence (ic) > 0.95);
    CHECK (run.est.splitDoubt (ic) < 0.1);
}

TEST_CASE ("estimator: many parts in a plain sum, each at its own level")
{
    // thirty-two parts, each a fader and a pan: enough for a free answer to fit what it was made from
    // and miss what comes next
    const int n = static_cast<int> (8 * kRate), count = 32;
    Test::Noise g (90);
    Run run;
    Signal mx;
    for (int p = 0; p < count; ++p)
    {
        const Signal a = stereo (static_cast<uint64_t> (900 + p), 0.2, n);
        const double fader = std::pow (10.0, (g.next () * 10.0 - 10.0) / 20.0), pan = 0.4 * g.next ();
        const Signal t = scaled (a, fader * (1.0 - pan), 0.0, 0.0, fader * (1.0 + pan));
        addTo (mx, t);
        run.parts.push_back (framesOf (a));
        run.truth.push_back (framesOf (t));
    }
    run.mix = framesOf (mx);
    run.configure ();
    run.feed (0, run.mix.size ());
    double worst = 0.0;
    for (int p = 0; p < count; ++p)
    {
        double e[3], tr[3];
        run.compare (static_cast<size_t> (p), run.mix.size (), 23, e, tr);
        INFO ("part " << p);
        const double off = std::fabs (db (e[0] + e[1]) - db (tr[0] + tr[1]));
        worst = std::max (worst, off);
        CHECK (off < 0.5);
        const Estimator::Check c = run.est.check (p);
        CHECK (c.ready);
        CHECK (c.off + 2.0 * c.spread + 3.0 * c.chance < 2.0);
    }
    MESSAGE ("the furthest off: " << worst << " dB");
}

TEST_CASE ("estimator: many parts that play notes: the answer is held back as far as sound it has not seen asks for")
{
    // twenty-eight parts on the same notes, each a fader and a pan, and a little sound from no Node: few
    // readings for each, so the answer fitted to the past alone misses what comes next
    const int n = static_cast<int> (10 * kRate), count = 28, note = 12000;
    Test::Noise g (90);
    Run run;
    Signal mx;
    for (int p = 0; p < count; ++p)
    {
        Signal a = stereo (static_cast<uint64_t> (900 + p), 0.0005, n);
        const double place = 0.5 * g.next ();
        for (int at = 0; at < n; at += note)
        {
            const double hz = 110.0 * std::pow (2.0, std::floor (18.0 * (g.next () + 1.0)) / 12.0);
            const double phase = 3.0 * g.next (), loud = 0.1 + 0.05 * g.next ();
            for (int h = 1; h <= 8; ++h)
                for (int i = at; i < std::min (n, at + note); ++i)
                {
                    const double t = (i - at) / kRate;
                    const double v = loud / h * std::exp (-4.0 * t) * std::min (1.0, t * 200.0) * std::sin (2.0 * Test::kPi * hz * h * t + phase * h);
                    a.l[static_cast<size_t> (i)] += static_cast<float> ((1.0 - place) * v);
                    a.r[static_cast<size_t> (i)] += static_cast<float> ((1.0 + place) * v);
                }
        }
        const double fader = std::pow (10.0, (g.next () * 8.0 - 8.0) / 20.0), pan = 0.4 * g.next ();
        const Signal t = scaled (a, fader * (1.0 - pan), 0.0, 0.0, fader * (1.0 + pan));
        addTo (mx, t);
        run.parts.push_back (framesOf (a));
        run.truth.push_back (framesOf (t));
    }
    addTo (mx, stereo (4242, 0.02, n));
    run.mix = framesOf (mx);
    run.configure ();
    run.feed (0, run.mix.size ());
    double most = 0.0;
    for (int p = 0; p < count; ++p)
    {
        double e[3], tr[3];
        run.compare (static_cast<size_t> (p), run.mix.size (), 23, e, tr);
        INFO ("part " << p);
        CHECK (std::fabs (db (e[0] + e[1]) - db (tr[0] + tr[1])) < 0.2);
        const Estimator::Check c = run.est.check (p);
        most = std::max (most, c.off + 2.0 * c.spread + 3.0 * c.chance);
    }
    CHECK (most < 6.0); // 3.7; 10 with the answer fitted to the past alone
}

TEST_CASE ("estimator: how far off a part can be: next to nothing in a plain sum, and what stands in the way where it is more")
{
    const int n = static_cast<int> (8 * kRate);
    const Signal a = stereo (61, 0.3, n), b = stereo (62, 0.3, n), c = stereo (63, 0.3, n);
    // c again with a little noise of its own: its twin
    Signal d = scaled (c, 0.9, 0.0, 0.0, 0.9);
    addTo (d, stereo (64, 0.003, n));
    for (const int what : {0, 1, 2})
    {
        CAPTURE (what);
        Signal ta = scaled (a, 0.6, 0.0, 0.0, 0.6);
        const Signal tb = scaled (b, 0.5, 0.0, 0.0, 0.5);
        if (what == 1) // a gain that moves 6 dB up and down three times a second: no one answer follows it
            for (size_t i = 0; i < ta.l.size (); ++i)
            {
                const double k = std::pow (10.0, 3.0 * std::sin (2.0 * Test::kPi * 3.0 * static_cast<double> (i) / kRate) / 20.0);
                ta.l[i] = static_cast<float> (ta.l[i] * k);
                ta.r[i] = static_cast<float> (ta.r[i] * k);
            }
        Signal mx;
        addTo (mx, ta);
        addTo (mx, tb);
        addTo (mx, scaled (c, 0.5, 0.0, 0.0, 0.5));
        Run run;
        run.parts = {framesOf (a), framesOf (b), framesOf (c)};
        if (what == 2)
        {
            addTo (mx, scaled (d, 0.5, 0.0, 0.0, 0.5));
            run.parts.push_back (framesOf (d));
        }
        run.mix = framesOf (mx);
        run.configure ();
        CHECK_FALSE (run.est.check (0).ready); // nothing heard yet
        CHECK_FALSE (run.est.check (-1).ready);
        CHECK_FALSE (run.est.check (99).ready);
        run.feed (0, run.mix.size ());
        const Estimator::Check ka = run.est.check (0), kb = run.est.check (1), kc = run.est.check (2);
        INFO ("a: off " << ka.off << ", spread " << ka.spread << ", chance " << ka.chance << ", move " << ka.move << ", apart " << ka.apart);
        INFO ("b: off " << kb.off << ", spread " << kb.spread << ", chance " << kb.chance << ", move " << kb.move << ", apart " << kb.apart);
        INFO ("c: off " << kc.off << ", spread " << kc.spread << ", chance " << kc.chance << ", move " << kc.move << ", apart " << kc.apart);
        REQUIRE (ka.ready);
        REQUIRE (kb.ready);
        REQUIRE (kc.ready);
        CHECK (kb.off + 2.0 * kb.spread + 3.0 * kb.chance < 0.5); // b is the same in all three
        CHECK (kb.move < 0.5);
        if (what == 0)
            CHECK (ka.off + 2.0 * ka.spread + 3.0 * ka.chance < 0.1);
        CHECK ((what == 1) == (ka.move > 1.0));
        CHECK ((what == 2) == (kc.chance > 10.0 * kb.chance + 0.02)); // the twin can take up its level
    }
}

TEST_CASE ("estimator: how far off a part can be, as its fader moves, its sound goes and its path is its own")
{
    const int n = static_cast<int> (12 * kRate), moved = static_cast<int> (6 * kRate), gone = static_cast<int> (8 * kRate);
    const Signal a = stereo (65, 0.3, n), b = stereo (66, 0.3, n), d = stereo (68, 0.3, n);
    Signal c = stereo (67, 0.3, n);
    for (size_t i = static_cast<size_t> (gone); i < c.l.size (); ++i)
        c.l[i] = c.r[i] = 0.0f;
    const Signal quiet = stereo (69, 0.01, n);
    Signal ta = scaled (a, 0.6, 0.0, 0.0, 0.6);
    for (size_t i = static_cast<size_t> (moved); i < ta.l.size (); ++i) // 3 dB down at once
    {
        ta.l[i] *= 0.708f;
        ta.r[i] *= 0.708f;
    }
    Signal mx;
    addTo (mx, ta);
    addTo (mx, scaled (b, 0.5, 0.0, 0.0, 0.5));
    addTo (mx, scaled (c, 0.5, 0.0, 0.0, 0.5));
    addTo (mx, scaled (peaking (d, 2000.0, 12.0, 0.7), 0.3, 0.0, 0.0, 0.3)); // an equaliser on it alone
    addTo (mx, scaled (quiet, 0.5, 0.0, 0.0, 0.5));
    addTo (mx, stereo (70, 0.03, n)); // and sound from no Node
    Run run;
    run.parts = {framesOf (a), framesOf (b), framesOf (c), framesOf (d), framesOf (quiet)};
    run.mix = framesOf (mx);
    run.configure ();
    const auto at = [] (double seconds) { return static_cast<size_t> (seconds * kRate / 2048.0); };
    run.feed (0, at (5.8));
    const Estimator::Check before = run.est.check (0);
    run.feed (at (5.8), at (7.2));
    const Estimator::Check after = run.est.check (0), still = run.est.check (1), own = run.est.check (3), little = run.est.check (4);
    INFO ("before: off " << before.off << ", after: " << after.off << "; b: off " << still.off << ", spread " << still.spread << ", apart " << still.apart
                         << "; the equalised: apart " << own.apart << "; the quiet: spread " << little.spread << ", chance " << little.chance);
    CHECK (before.off < 0.15);
    CHECK (after.off > 0.8); // the answer follows the past, and the mix has it 3 dB lower
    CHECK (still.off < 0.15);
    CHECK (still.apart < 0.3);
    CHECK (own.apart > 0.3);
    CHECK (own.apart > 5.0 * still.apart);
    CHECK (little.spread > 10.0 * still.spread);
    CHECK (little.chance > 10.0 * still.chance);
    CHECK (run.est.check (2).ready);
    run.feed (at (7.2), at (10.8));
    CHECK_FALSE (run.est.check (2).ready); // two seconds of nothing: nothing to say of it
    CHECK (run.est.check (1).ready);
}

TEST_CASE ("estimator: what each part stands on is read at every fourth solve, and at the next when asked")
{
    const int n = static_cast<int> (16 * kRate);
    const Signal a = stereo (71, 0.3, n), b = stereo (72, 0.3, n);
    Signal mx;
    addTo (mx, scaled (a, 0.6, 0.0, 0.0, 0.6));
    addTo (mx, scaled (b, 0.5, 0.0, 0.0, 0.5));
    Run run;
    run.parts = {framesOf (a), framesOf (b)};
    run.mix = framesOf (mx);
    run.configure ();
    size_t at = 0;
    const auto solve = [&] { // to the next solve's end; true: the confidence was read again
        const uint64_t before = run.est.solves ();
        const double was = run.est.confidence (0);
        while (run.est.solves () == before && at < run.mix.size ())
        {
            run.feed (at, at + 1);
            ++at;
        }
        return run.est.confidence (0) != was;
    };
    run.feed (0, 70);
    at = 70;
    while (!solve ())
        REQUIRE (at < run.mix.size ());
    CHECK_FALSE (solve ());
    CHECK_FALSE (solve ());
    CHECK_FALSE (solve ());
    CHECK (solve ());
    run.est.readConfidence ();
    CHECK (solve ());
    REQUIRE (at < run.mix.size ());
}

TEST_CASE ("estimator: a part with no Node is the share no Node explains")
{
    const int n = static_cast<int> (6 * kRate);
    const Signal a = stereo (51, 0.3, n), b = mono (52, 0.3, n), c = stereo (53, 0.3, n);
    const Signal ta = scaled (a, 0.6, 0.0, 0.0, 0.6), tb = scaled (b, 0.5, 0.0, 0.0, 0.5), tc = scaled (c, 0.45, 0.0, 0.0, 0.45);
    Signal mx;
    addTo (mx, ta);
    addTo (mx, tb);
    addTo (mx, tc); // c has no Node
    double share = 0.0, all = 0.0;
    for (size_t i = static_cast<size_t> (2 * kRate); i < mx.l.size (); ++i)
    {
        share += tc.l[i] * tc.l[i] + tc.r[i] * tc.r[i];
        all += mx.l[i] * mx.l[i] + mx.r[i] * mx.r[i];
    }
    share /= all;

    Run run;
    run.parts = {framesOf (a), framesOf (b)};
    run.truth = {framesOf (ta), framesOf (tb)};
    run.mix = framesOf (mx);
    run.configure ();
    run.feed (0, run.mix.size ());
    INFO ("unexplained " << run.est.unexplained () << ", c's share " << share);
    CHECK (std::fabs (run.est.unexplained () - share) < 0.02);
    // two parts unlike each other: each stands on the data, its split in no doubt
    for (int k = 0; k < 2; ++k)
    {
        CHECK (run.est.confidence (k) > 0.95);
        CHECK (run.est.splitDoubt (k) < 0.1);
    }
    for (size_t p = 0; p < 2; ++p)
    {
        double e[3], tr[3];
        run.compare (p, run.mix.size (), 23, e, tr);
        INFO ("part " << p);
        CHECK (std::fabs (db (e[0]) - db (tr[0])) < 0.2);
        CHECK (std::fabs (db (e[1]) - db (tr[1])) < 0.2);
    }
}

TEST_CASE ("estimator: a mix later than its parts is turned back")
{
    const int n = static_cast<int> (6 * kRate);
    const Signal a = stereo (61, 0.3, n), b = mono (62, 0.3, n);
    // a chain after every Node that is three samples late
    const Signal ta = delayed (scaled (a, 0.6, 0.1, 0.0, 0.5), 3), tb = delayed (scaled (b, 0.3, 0.0, 0.0, 0.7), 3);
    Signal mx;
    addTo (mx, ta);
    addTo (mx, tb);

    Run run;
    run.parts = {framesOf (a), framesOf (b)};
    run.truth = {framesOf (ta), framesOf (tb)};
    run.mix = framesOf (mx);
    run.configure ();
    std::vector<double> shifts;
    for (size_t t = 0; t < run.mix.size (); ++t)
    {
        run.feed (t, t + 1);
        if (t + 46 >= run.mix.size ())
            shifts.push_back (run.est.shift ());
    }
    std::sort (shifts.begin (), shifts.end ());
    INFO ("the shift's median " << shifts[shifts.size () / 2]);
    CHECK (std::fabs (shifts[shifts.size () / 2] - 3.0) < 0.1);
    for (size_t p = 0; p < 2; ++p)
    {
        double e[3], tr[3];
        run.compare (p, run.mix.size (), 23, e, tr);
        INFO ("part " << p);
        CHECK (std::fabs (db (e[0]) - db (tr[0])) < 0.1);
        CHECK (std::fabs (db (e[1]) - db (tr[1])) < 0.1);
    }
}

TEST_CASE ("estimator: the fast gain follows a fader ride; without it the filters' memory alone")
{
    const int n = static_cast<int> (11 * kRate);
    const Signal a = stereo (71, 0.3, n), b = mono (72, 0.3, n), c = stereo (73, 0.3, n);
    // a: its fader 10 dB down, from 3 s to 7 s
    const Signal ta = ride (scaled (a, 0.6, 0.0, 0.0, 0.6), 3.0, 7.0, 1.0, std::pow (10.0, -0.5));
    const Signal tb = scaled (b, 0.5, 0.0, 0.0, 0.4), tc = scaled (c, 0.4, 0.1, 0.1, 0.4);
    Signal mx;
    addTo (mx, ta);
    addTo (mx, tb);
    addTo (mx, tc);
    const std::vector<FrameRecord> fa = framesOf (a), fb = framesOf (b), fc = framesOf (c);
    const std::vector<FrameRecord> fta = framesOf (ta), ftb = framesOf (tb), ftc = framesOf (tc), fm = framesOf (mx);
    for (int fast = 0; fast < 2; ++fast)
    {
        Run run;
        run.parts = {fa, fb, fc};
        run.truth = {fta, ftb, ftc};
        run.mix = fm;
        run.configure ();
        run.est.setFast (fast != 0);
        CHECK (run.est.fast () == (fast != 0));
        // 2.5 s after the ride
        const size_t at = static_cast<size_t> (9.5 * kRate / run.mix.front ().size);
        run.feed (0, at);
        double e[3], tr[3];
        run.compare (0, at, 6, e, tr);
        const double off = db (e[0] + e[1]) - db (tr[0] + tr[1]);
        INFO ("the fast gain " << std::string (fast ? "on" : "off") << ": " << off << " dB 2.5 s after the ride");
        if (fast)
            CHECK (std::fabs (off) < 1.0);
        else
            CHECK (off > 1.0); // the long memory still holds some of the old level
    }
}

TEST_CASE ("estimator: the fast gain solved on its own follows a ride while no whole solve comes")
{
    // as the analysis thread has it with many parts, where a whole solve takes longer than the
    // ride: the whole solve and the fast gain's until 2.5 s, then the fast gain's alone
    const int n = static_cast<int> (11 * kRate);
    const Signal a = stereo (71, 0.3, n), b = mono (72, 0.3, n), c = stereo (73, 0.3, n);
    const Signal ta = ride (scaled (a, 0.6, 0.0, 0.0, 0.6), 3.0, 7.0, 1.0, std::pow (10.0, -0.5));
    const Signal tb = scaled (b, 0.5, 0.0, 0.0, 0.4), tc = scaled (c, 0.4, 0.1, 0.1, 0.4);
    Signal mx;
    addTo (mx, ta);
    addTo (mx, tb);
    addTo (mx, tc);
    Run run;
    run.parts = {framesOf (a), framesOf (b), framesOf (c)};
    run.truth = {framesOf (ta), framesOf (tb), framesOf (tc)};
    run.mix = framesOf (mx);
    run.configure ();
    REQUIRE (run.est.fast ());
    const double fps = kRate / run.mix.front ().size;
    const size_t from = static_cast<size_t> (2.5 * fps), at = static_cast<size_t> (9.5 * fps);
    run.feed (0, from);
    const int solves = run.est.solves (), fastSolves = run.est.fastSolves ();
    run.whole = false;
    run.feed (from, at);
    CHECK (run.est.solves () == solves);
    CHECK (run.est.fastSolves () - fastSolves >= 13); // twice a second over 7 s
    double e[3], tr[3];
    run.compare (0, at, 6, e, tr);
    const double off = db (e[0] + e[1]) - db (tr[0] + tr[1]);
    INFO (off << " dB 2.5 s after the ride");
    CHECK (std::fabs (off) < 1.0);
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
            // the solve and the look beside it, as the analysis thread takes them (a look begins
            // at a solve's start, once the frames waiting are in)
            bool was = est.looking ();
            est.solveStep ();
            for (bool lookTurn = true; est.solving () || est.looking (); lookTurn = !lookTurn)
            {
                if (est.looking () && !was)
                    looks.push_back (static_cast<int64_t> (est.frames ()));
                was = est.looking ();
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
        {
            double pw[3];
            run.est.power (run.est.find (1), s, bnd, pw);
            CHECK (pw[0] == 0.0);
            CHECK (pw[1] == 0.0);
        }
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

TEST_CASE ("estimator: a frame that is not a number is let go, and the estimate comes back")
{
    // the analysis leaves such frames out where they come in; this is the estimator's own guard
    const int n = static_cast<int> (8 * kRate);
    const Signal a = mono (91, 0.3, n), b = stereo (92, 0.3, n), c = stereo (93, 0.3, n);
    const Signal ta = scaled (a, 0.8, 0.0, 0.0, 0.3), tb = scaled (b, 0.5, 0.0, 0.0, 0.5), tc = scaled (c, 0.6, 0.25, 0.15, 0.5);
    Signal mx;
    addTo (mx, ta);
    addTo (mx, tb);
    addTo (mx, tc);
    Run run;
    run.parts = {framesOf (a), framesOf (b), framesOf (c)};
    run.truth = {framesOf (ta), framesOf (tb), framesOf (tc)};
    run.mix = framesOf (mx);
    // a part's frame with a value that is not a number at 1 s, the mix's with an infinite one at 2 s
    const size_t second = run.mix.size () / 8;
    run.parts[1][second].bins[5][0] = std::numeric_limits<float>::quiet_NaN ();
    run.mix[2 * second].bins[40][2] = std::numeric_limits<float>::infinity ();
    run.configure ();
    run.feed (0, run.mix.size ());
    CHECK (run.est.cleared () > 0);
    CHECK (std::isfinite (run.est.unexplained ()));
    CHECK (std::isfinite (run.est.shift ()));
    for (size_t p = 0; p < 3; ++p)
    {
        double e[3], tr[3];
        run.compare (p, run.mix.size (), 23, e, tr);
        INFO ("part " << p);
        CHECK (std::isfinite (e[0] + e[1] + e[2]));
        CHECK (std::fabs (db (e[0]) - db (tr[0])) < 0.1);
        CHECK (std::fabs (db (e[1]) - db (tr[1])) < 0.1);
        for (int s = 0; s < 2; ++s)
            for (int bnd = 0; bnd < kBands; ++bnd)
            {
                double pw[3];
                run.est.power (static_cast<int> (p), s, bnd, pw);
                CHECK (std::isfinite (pw[0] + pw[1] + pw[2]));
            }
    }
    for (int s = 0; s < 2; ++s)
        for (int bnd = 1; bnd < kBands; ++bnd)
            CHECK (run.est.explained (s, bnd) > 0.99);
}

TEST_CASE ("estimator: let go after memory was refused halfway, it is made again and reads as before")
{
    const int n = static_cast<int> (4 * kRate);
    const Signal a = mono (95, 0.3, n), b = stereo (96, 0.3, n), c = stereo (97, 0.3, n);
    Signal mx;
    addTo (mx, scaled (a, 0.7, 0.0, 0.0, 0.4));
    addTo (mx, scaled (b, 0.5, 0.1, 0.0, 0.5));
    addTo (mx, scaled (c, 0.3, 0.0, 0.2, 0.6));
    Run run, fresh;
    run.parts = fresh.parts = {framesOf (a), framesOf (b), framesOf (c)};
    run.mix = fresh.mix = framesOf (mx);
    run.configure ();
    run.feed (0, run.mix.size () / 2);

    // a fourth part added with an allocation halfway through refused: the estimator is left half
    // made (some arrays for four parts, some for three), and let go
    long long count = 0;
    {
        Estimator probe = run.est;
        const long long before = gAllocations.load ();
        probe.add (99);
        count = gAllocations.load () - before;
    }
    REQUIRE (count > 4);
    gRefuseAt = gAllocations.load () + count / 2;
    bool threw = false;
    try
    {
        run.est.add (99);
    }
    catch (const std::bad_alloc&)
    {
        threw = true;
    }
    gRefuseAt = 0;
    CHECK (threw);
    run.est.clear ();
    CHECK_FALSE (run.est.configured ());
    CHECK (run.est.parts () == 0);
    CHECK (run.est.memoryBytes () == 0);

    // made again and fed the same frames: the same answer, to the bit, as one never interrupted
    run.configure ();
    run.feed (0, run.mix.size ());
    fresh.configure ();
    fresh.feed (0, fresh.mix.size ());
    REQUIRE (run.est.solves () == fresh.est.solves ());
    for (int p = 0; p < 3; ++p)
        for (int s = 0; s < 2; ++s)
            for (int bnd = 0; bnd < kBands; ++bnd)
            {
                double x[3], y[3];
                run.est.power (p, s, bnd, x);
                fresh.est.power (p, s, bnd, y);
                CHECK (x[0] == y[0]);
                CHECK (x[1] == y[1]);
                CHECK (x[2] == y[2]);
            }
}

TEST_CASE ("tap: a known transfer is found, leaves nothing, and a gain that jumps every frame is its movement")
{
    const int n = static_cast<int> (8 * kRate);
    const Signal m = stereo (51, 0.3, n);
    // the processing: left = 0.7 L + 0.2 R, right = -0.1 L + 0.9 R
    const std::vector<FrameRecord> before = framesOf (m), after = framesOf (scaled (m, 0.7, 0.2, -0.1, 0.9));
    REQUIRE (before.size () == after.size ());
    const FrameRecord& f = before.front ();
    Tap tap;
    tap.configure (kRate, f.size, f.firstBin - ((f.flags & kFlagOtherHalf) ? 1u : 0u), f.binStep, f.binCount);
    REQUIRE (tap.bands () > 10);
    for (size_t t = 0; t < before.size (); ++t)
        tap.frame (&before[t].bins[0][0], &after[t].bins[0][0], (before[t].flags & kFlagOtherHalf) ? 1 : 0);
    CHECK (tap.frames () == before.size ());
    CHECK (tap.added () < 1e-4);
    const double want[8] = {0.7, 0.0, 0.2, 0.0, -0.1, 0.0, 0.9, 0.0};
    for (int b = 2; b < tap.bands (); ++b)
    {
        INFO ("band " << b);
        const double* tr = tap.transfer (b);
        for (int k = 0; k < 8; ++k)
            CHECK (std::fabs (tr[k] - want[k]) < 0.02);
    }

    // a gain of 1 and 2 by turns, frame after frame: 6 dB of movement in every band; a steady
    // gain: none
    Tap jumps, steady;
    for (Tap* x : {&jumps, &steady})
        x->configure (kRate, f.size, f.firstBin - ((f.flags & kFlagOtherHalf) ? 1u : 0u), f.binStep, f.binCount);
    std::vector<float> scaledBins (static_cast<size_t> (f.binCount) * 4), halfBins (scaledBins.size ());
    for (size_t t = 0; t < before.size (); ++t)
    {
        const float* x = &before[t].bins[0][0];
        const float g = (t % 2) ? 2.0f : 1.0f;
        for (size_t k = 0; k < scaledBins.size (); ++k)
        {
            scaledBins[k] = g * x[k];
            halfBins[k] = 0.5f * x[k];
        }
        const int half = (before[t].flags & kFlagOtherHalf) ? 1 : 0;
        jumps.frame (x, scaledBins.data (), half);
        steady.frame (x, halfBins.data (), half);
    }
    for (int b = 1; b < kBands; ++b)
    {
        INFO ("band " << b);
        CHECK (std::fabs (jumps.movement (b) - 20.0 * std::log10 (2.0)) < 0.01);
        CHECK (steady.movement (b) < 1e-3);
    }
}

TEST_CASE ("tap: an equaliser's shape within a band is found bin by bin")
{
    // a narrow bell of 9 dB at 90 Hz, where a band is a handful of bins, and one that moves nothing at
    // the top; then a gain on top of it all, which the band's transfer takes
    const int n = static_cast<int> (14 * kRate);
    const Signal m = stereo (55, 0.3, n);
    const std::vector<FrameRecord> before = framesOf (m), after = framesOf (scaled (peaking (m, 90.0, 9.0, 3.0), 0.5, 0.0, 0.0, 0.5));
    const FrameRecord& f = before.front ();
    Tap tap;
    tap.configure (kRate, f.size, f.firstBin - ((f.flags & kFlagOtherHalf) ? 1u : 0u), f.binStep, f.binCount);
    double left = 0.0, flat = 0.0, all = 0.0;
    for (size_t t = 0; t < before.size (); ++t)
    {
        const int half = (before[t].flags & kFlagOtherHalf) ? 1 : 0;
        const float* x = &before[t].bins[0][0];
        const float* y = &after[t].bins[0][0];
        tap.frame (x, y, half);
        if (t + 60 < before.size ())
            continue;
        for (uint32_t k = 0; k < f.binCount; ++k)
        {
            const int b = tap.bandOf (half)[k];
            if (b < 0 || b > 4)
                continue;
            const double* tr = tap.transfer (b);
            const float* s = tap.shape (half) + 4 * k;
            for (int side = 0; side < 2; ++side)
            {
                const double* r = tr + 4 * side;
                const std::complex<double> in0 (x[4 * k], x[4 * k + 1]), in1 (x[4 * k + 2], x[4 * k + 3]), out (y[4 * k + 2 * static_cast<uint32_t> (side)], y[4 * k + 2 * static_cast<uint32_t> (side) + 1]);
                const std::complex<double> through = std::complex<double> (r[0], r[1]) * in0 + std::complex<double> (r[2], r[3]) * in1;
                left += std::norm (out - std::complex<double> (s[2 * side], s[2 * side + 1]) * through);
                flat += std::norm (out - through);
                all += std::norm (out);
            }
        }
    }
    INFO ("left under the shape " << left / all << ", without it " << flat / all);
    CHECK (left < 0.02 * all);
    CHECK (flat > 4.0 * left);
}

namespace {

// one frame of the detector's input: the mix's power in band 0 alone, e0 and e1 as shares of it
struct DetFrame
{
    double band[kBands][4] {};
    std::vector<double> part, own;

    DetFrame (int parts, double e0, double e1, double chance = 1e-7) : part (static_cast<size_t> (parts), 0.0), own (static_cast<size_t> (parts), 1.0)
    {
        band[0][0] = e0;
        band[0][1] = e1;
        band[0][2] = 1.0;
        band[0][3] = chance;
    }
};

constexpr double kFps = kRate / 2048.0;

int framesIn (double seconds)
{
    return static_cast<int> (std::lround (seconds * kFps));
}

void feedDet (Detector& d, const DetFrame& f, int count)
{
    for (int i = 0; i < count; ++i)
        d.frame (f.band, f.part.data (), f.own.data ());
}

} // namespace

TEST_CASE ("detector: on after 2 s of a shared gain, off 30 s after it ends, and its cause")
{
    Detector d;
    d.configure (kFps);
    for (int i = 0; i < 3; ++i)
        d.addPart ();
    // a shared gain explaining 0.8 % of the mix: on 2 s after the first 4 s
    const DetFrame shared (3, 0.01, 0.002);
    feedDet (d, shared, framesIn (5.9));
    CHECK_FALSE (d.on ());
    CHECK (d.armed ());
    feedDet (d, shared, framesIn (0.2));
    CHECK (d.on ());
    CHECK (d.cause () == kDetectorProcessing);
    CHECK (d.evidence () == doctest::Approx (0.008).epsilon (0.01));
    // gone: the evidence falls under the threshold as its memory lets go (about 9 s here), then
    // the detector holds 30 s, its name as it was, and lets go
    const DetFrame clean (3, 1e-4, 1e-4);
    int heldFor = 0;
    while (d.on () && heldFor < framesIn (60.0))
    {
        feedDet (d, clean, 1);
        ++heldFor;
        if (d.on ())
            CHECK (d.cause () == kDetectorProcessing);
    }
    CHECK (heldFor / kFps > 37.0);
    CHECK (heldFor / kFps < 41.0);
    CHECK_FALSE (d.on ());
    CHECK_FALSE (d.armed ());
    CHECK (d.cause () == kDetectorQuiet);

    // sound no gain explains: named as sound from no Node
    Detector u;
    u.configure (kFps);
    for (int i = 0; i < 3; ++i)
        u.addPart ();
    feedDet (u, DetFrame (3, 0.05, 0.049), framesIn (7.0));
    CHECK (u.on ());
    CHECK (u.cause () == kDetectorNoNode);
}

TEST_CASE ("detector: one part's own gain is a ride; two moving together are a bus")
{
    // one part's gain explains twice the shared gain's: a ride on it, never processing
    Detector d;
    d.configure (kFps);
    for (int i = 0; i < 3; ++i)
        d.addPart ();
    DetFrame ride (3, 0.01, 0.002);
    ride.part[1] = 0.016;
    ride.part[2] = 0.001;
    feedDet (d, ride, framesIn (12.0));
    CHECK_FALSE (d.on ());
    CHECK_FALSE (d.armed ());
    CHECK (d.ridePart () == 1);
    CHECK (d.ridingPart () == 1);

    // a second part explains more than half as much: a bus's gain, processing
    Detector b;
    b.configure (kFps);
    for (int i = 0; i < 3; ++i)
        b.addPart ();
    DetFrame bus (3, 0.01, 0.002);
    bus.part[1] = 0.016;
    bus.part[2] = 0.006;
    feedDet (b, bus, framesIn (6.2));
    CHECK (b.on ());
    CHECK (b.ridePart () == -1);
    CHECK (b.cause () == kDetectorProcessing);
}

TEST_CASE ("detector: a part's first seconds of sound hold its memory still")
{
    Detector d;
    d.configure (kFps);
    for (int i = 0; i < 3; ++i)
        d.addPart ();
    DetFrame shared (3, 0.01, 0.002);
    shared.own[2] = 0.0; // the third part silent so far
    feedDet (d, shared, framesIn (5.0));
    CHECK_FALSE (d.entering ());
    // it comes in at 5 s: for 4 s nothing counts, the evidence held as it was
    const double held = d.evidence ();
    shared.own[2] = 1.0;
    feedDet (d, shared, framesIn (3.9));
    CHECK (d.entering ());
    CHECK (d.evidence () == held);
    CHECK_FALSE (d.on ());
    // then counted again: 1 s above before it came, 1 s after it settled, on
    feedDet (d, shared, framesIn (1.3));
    CHECK_FALSE (d.entering ());
    CHECK (d.on ());

    // nothing before the memory starts counts; after it, a band's frame at most as all unexplained:
    // a prediction a thousand times off leaves little behind
    Detector f;
    f.configure (kFps);
    f.addPart ();
    feedDet (f, DetFrame (1, 1000.0, 1000.0), framesIn (3.0));
    feedDet (f, DetFrame (1, 1e-4, 1e-4), framesIn (5.0));
    CHECK (f.unexplained () < 1e-3);
    feedDet (f, DetFrame (1, 1000.0, 1000.0), 1);
    feedDet (f, DetFrame (1, 1e-4, 1e-4), framesIn (10.0));
    CHECK (f.unexplained () < 0.01);
    CHECK_FALSE (f.armed ());
}

TEST_CASE ("estimator: with the tap, each part's sound after the processing is its sound through the transfer")
{
    const int n = static_cast<int> (8 * kRate);
    const Signal a = mono (61, 0.3, n), b = stereo (62, 0.3, n);
    const Signal ta = scaled (a, 0.8, 0.0, 0.0, 0.4), tb = scaled (b, 0.5, 0.1, 0.1, 0.6);
    Signal mx;
    addTo (mx, ta);
    addTo (mx, tb);
    // the master's processing: half the level, both sides
    const std::vector<FrameRecord> tapFrames = framesOf (scaled (mx, 0.5, 0.0, 0.0, 0.5));

    Run run;
    run.parts = {framesOf (a), framesOf (b)};
    run.truth = {framesOf (ta), framesOf (tb)};
    run.mix = framesOf (mx);
    REQUIRE (tapFrames.size () == run.mix.size ());
    run.configure ();
    run.est.setTap (true);
    CHECK (run.est.tapOn ());
    std::vector<const float*> ordered (2);
    for (size_t t = 0; t < run.mix.size (); ++t)
    {
        for (int k = 0; k < run.est.parts (); ++k)
            ordered[static_cast<size_t> (k)] = &run.parts[run.est.key (k) - 1][t].bins[0][0];
        const int half = (run.mix[t].flags & kFlagOtherHalf) ? 1 : 0;
        run.est.addFrame (ordered.data (), &run.mix[t].bins[0][0], half, &tapFrames[t].bins[0][0]);
        if (run.est.solveDue ())
            run.est.solveAll ();
    }
    CHECK (run.est.lastHadTap ());
    CHECK (run.est.tap ().added () < 1e-3);
    const uint32_t bins = run.mix.front ().binCount;
    const int* bandOf = run.est.tap ().bandOf (run.est.lastHalf ());
    for (int i = 0; i < run.est.parts (); ++i)
    {
        INFO ("part " << i);
        const float* c = run.est.contribution (i);
        const float* af = run.est.after (i);
        REQUIRE (c != nullptr);
        REQUIRE (af != nullptr);
        double pc = 0.0, pa = 0.0, xc = 0.0, xa = 0.0;
        for (uint32_t j = 0; j < bins; ++j)
        {
            if (bandOf[j] < 0)
                continue;
            const float* q = c + 4 * j;
            pc += static_cast<double> (q[0]) * q[0] + static_cast<double> (q[1]) * q[1] + static_cast<double> (q[2]) * q[2] + static_cast<double> (q[3]) * q[3];
            xc += static_cast<double> (q[0]) * q[2] + static_cast<double> (q[1]) * q[3];
            pa += static_cast<double> (af[3 * j]) + af[3 * j + 1];
            xa += af[3 * j + 2];
        }
        REQUIRE (pc > 0.0);
        CHECK (pa / pc == doctest::Approx (0.25).epsilon (0.01));
        CHECK (xa / (0.25 * xc) == doctest::Approx (1.0).epsilon (0.02));
    }
}
