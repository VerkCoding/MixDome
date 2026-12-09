// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "nnls.h"

#include "gram.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace MixDome {
namespace Nnls {

namespace {

// the rows' products, the processor's fastest way (the factor's inner loops)
double dot (const double* a, const double* b, int n) noexcept
{
    static const Gram::DdotKernel kernel = Gram::bestDdot ();
    return kernel (a, b, n);
}

} // namespace

void Workspace::reserve (int n)
{
    const size_t u = static_cast<size_t> (n);
    if (inSet.size () < u)
    {
        // inSet's size says how far the rest reaches, so it grows last: if anything before it is
        // refused, all of it is asked for again next time
        passive.reserve (u);
        sub.resize (u * u);
        s.resize (u);
        w.resize (u);
        inSet.resize (u);
    }
}

bool cholesky (double* a, int n, int lda) noexcept
{
    for (int j = 0; j < n; ++j)
    {
        double* rj = a + static_cast<size_t> (j) * lda;
        double d = rj[j] - dot (rj, rj, j);
        if (!(d > 0.0))
            return false;
        d = std::sqrt (d);
        rj[j] = d;
        for (int i = j + 1; i < n; ++i)
        {
            double* ri = a + static_cast<size_t> (i) * lda;
            ri[j] = (ri[j] - dot (ri, rj, j)) / d;
        }
    }
    return true;
}

void cholSolve (const double* l, int n, int lda, double* x) noexcept
{
    for (int i = 0; i < n; ++i)
    {
        const double* ri = l + static_cast<size_t> (i) * lda;
        x[i] = (x[i] - dot (ri, x, i)) / ri[i];
    }
    for (int i = n - 1; i >= 0; --i)
    {
        double v = x[i];
        for (int k = i + 1; k < n; ++k)
            v -= l[static_cast<size_t> (k) * lda + i] * x[k];
        x[i] = v / l[static_cast<size_t> (i) * lda + i];
    }
}

int solve (const double* m, const double* b, int n, double* h, Workspace& ws)
{
    if (n <= 0)
        return 0;
    ws.reserve (n);
    std::vector<int>& set = ws.passive; // in the order of the factor's rows
    char* in = ws.inSet.data ();
    double* fac = ws.sub.data ();       // L with L L' = M on the set: row r for set[r], leading dimension n
    double* s = ws.s.data ();
    double* x = ws.w.data ();
    const size_t lda = static_cast<size_t> (n);
    auto row = [&] (size_t r) { return fac + r * lda; };
    set.clear ();
    double bmax = 0.0;
    for (int i = 0; i < n; ++i)
    {
        bmax = std::max (bmax, std::fabs (b[i]));
        in[i] = 0;
        if (!(h[i] > 0.0))
            h[i] = 0.0;
    }
    if (bmax <= 0.0)
    {
        std::fill (h, h + n, 0.0);
        return 0;
    }
    // A gradient counts when it stands above its own rounding: each index's against the size of
    // the terms it is made of. One tolerance for all, from the largest of b (Bro and de Jong's),
    // fails here: the pull toward gain 1 on a part with little data makes its b many orders
    // larger than the others', and the others then stop short (a gain left at 0
    // that should be 0.005, and the solves after it parting from the reference).
    const double roundoff = 10.0 * DBL_EPSILON * (n + 1);
    const int most = 3 * n + 30;
    int changes = 0;

    // index j into the set, its row of the factor added: O(p^2). False when M on the set is not
    // positive definite.
    auto append = [&] (int j) -> bool {
        const size_t p = set.size ();
        double* lp = row (p);
        const double* mj = m + static_cast<size_t> (j) * lda;
        double d = mj[j];
        for (size_t c = 0; c < p; ++c)
        {
            const double* lc = row (c);
            const double v = (mj[set[c]] - dot (lp, lc, static_cast<int> (c))) / lc[c];
            lp[c] = v;
            d -= v * v;
        }
        if (!(d > 0.0))
            return false;
        lp[p] = std::sqrt (d);
        set.push_back (j);
        in[j] = 1;
        return true;
    };

    // the index at position r out of the set: the rows below fold their column r into the block
    // under it (a rank-one update, by rotations), then move up one. O(p^2).
    auto takeOut = [&] (size_t r) {
        const size_t p = set.size ();
        in[set[r]] = 0;
        for (size_t k = r + 1; k < p; ++k)
        {
            double* lk = row (k);
            const double a = lk[k], v = lk[r];
            const double rr = std::hypot (a, v);
            const double c = rr / a, sn = v / a;
            lk[k] = rr;
            for (size_t i = k + 1; i < p; ++i)
            {
                double* li = row (i);
                const double t = (li[k] + sn * li[r]) / c;
                li[r] = c * li[r] - sn * t;
                li[k] = t;
            }
        }
        for (size_t i = r + 1; i < p; ++i)
        {
            const double* src = row (i);
            double* dst = row (i - 1);
            for (size_t k = 0; k < r; ++k)
                dst[k] = src[k];
            for (size_t k = r + 1; k <= i; ++k)
                dst[k - 1] = src[k];
        }
        set.erase (set.begin () + static_cast<std::ptrdiff_t> (r));
    };

    // s: the unconstrained solution on the passive set, zero elsewhere
    auto solveSet = [&] () {
        const size_t p = set.size ();
        for (size_t r = 0; r < p; ++r)
        {
            const double* lr = row (r);
            x[r] = (b[set[r]] - dot (lr, x, static_cast<int> (r))) / lr[r];
        }
        for (size_t r = p; r-- > 0;)
        {
            double v = x[r];
            for (size_t k = r + 1; k < p; ++k)
                v -= row (k)[r] * x[k];
            x[r] = v / row (r)[r];
        }
        std::fill (s, s + n, 0.0);
        for (size_t r = 0; r < p; ++r)
            s[set[r]] = x[r];
    };

    // from a feasible h with h > 0 on the set: to the set's solution, dropping what reaches 0
    auto settle = [&] () {
        for (;;)
        {
            solveSet ();
            double alpha = 1.0;
            int first = -1;
            for (int i : set)
                if (s[i] <= 0.0)
                {
                    const double gap = h[i] - s[i];
                    const double a = gap > 0.0 ? h[i] / gap : 0.0;
                    if (a < alpha || first < 0)
                    {
                        alpha = std::min (alpha, a);
                        first = i;
                    }
                }
            if (first < 0)
            {
                for (int i = 0; i < n; ++i)
                    h[i] = s[i];
                return;
            }
            for (int i : set)
                h[i] += alpha * (s[i] - h[i]);
            h[first] = 0.0;
            for (size_t r = set.size (); r-- > 0;)
                if (!(h[set[r]] > 0.0))
                {
                    h[set[r]] = 0.0;
                    takeOut (r);
                }
            if (++changes > most)
                return;
        }
    };

    for (int i = 0; i < n; ++i)
        if (h[i] > 0.0 && !append (i))
            return -1;
    if (!set.empty ())
        settle ();
    while (changes <= most)
    {
        int best = -1;
        double top = 0.0;
        for (int i = 0; i < n; ++i)
        {
            if (in[i])
                continue;
            const double* mi = m + static_cast<size_t> (i) * lda;
            double g = b[i], size = std::fabs (b[i]);
            for (int k : set)
            {
                const double t = mi[k] * h[k];
                g -= t;
                size += std::fabs (t);
            }
            if (g > roundoff * size && g > top)
            {
                top = g;
                best = i;
            }
        }
        if (best < 0)
            break;
        if (!append (best))
            return -1;
        ++changes;
        settle ();
        if (!in[best])
            break; // dropped at once: only rounding can do that, and it would come back forever
    }
    return changes;
}

} // namespace Nnls
} // namespace MixDome
