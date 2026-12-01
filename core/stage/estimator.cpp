// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "estimator.h"

#include "gram.h"

#include <algorithm>
#include <cmath>
#include <utility>

#if defined(_M_X64) || defined(__x86_64__)
#include <emmintrin.h>
#define MIXDOME_EST_SSE2 1
#endif

namespace MixDome {

namespace {

template <typename T>
void grow (std::vector<T>& v, size_t n)
{
    if (v.size () < n)
        v.resize (n);
}

// A spectrum's left and right are one signal (bins x {Re L, Im L, Re R, Im R}): sixteen bins at a
// time, two side by side, as == compares floats (a stereo part differs within the first sixteen)
bool sameChannels (const float* s, uint32_t bins) noexcept
{
    uint32_t j = 0;
#if MIXDOME_EST_SSE2
    for (; j + 16 <= bins; j += 16)
    {
        __m128 all = _mm_castsi128_ps (_mm_set1_epi32 (-1));
        for (uint32_t k = j; k < j + 16; k += 2)
        {
            const __m128 a = _mm_loadu_ps (s + 4 * k), b = _mm_loadu_ps (s + 4 * k + 4);
            const __m128 left = _mm_shuffle_ps (a, b, _MM_SHUFFLE (1, 0, 1, 0));
            const __m128 right = _mm_shuffle_ps (a, b, _MM_SHUFFLE (3, 2, 3, 2));
            all = _mm_and_ps (all, _mm_cmpeq_ps (left, right));
        }
        if (_mm_movemask_ps (all) != 0xF)
            return false;
    }
#endif
    for (; j < bins; ++j)
        if (!(s[4 * j] == s[4 * j + 2] && s[4 * j + 1] == s[4 * j + 3]))
            return false;
    return true;
}

} // namespace

Estimator::Estimator () : kernel_ (Gram::best ())
{
}

const char* Estimator::kernelName () const noexcept
{
    return Gram::name (kernel_);
}

void Estimator::configure (double sampleRate, uint32_t frameSize, uint32_t firstBin, uint32_t binStep, uint32_t binCount,
                           const EstimatorSettings& settings)
{
    settings_ = settings;
    fps_ = sampleRate / frameSize;
    lambda_ = std::exp (-1.0 / (fps_ * settings_.tau));
    solveEvery_ = std::max (1, static_cast<int> (std::lround (settings_.solveSeconds * fps_)));
    busFirst_ = static_cast<int> (std::lround (settings_.busFirstSeconds * fps_));
    busEvery_ = std::max (1, static_cast<int> (std::lround (settings_.busEverySeconds * fps_)));
    gainMax_ = std::pow (10.0, settings_.gainMaxDb / 20.0);
    binCount_ = binCount;
    // each half's bins by band: the even half from firstBin, the odd one from the next bin (a band
    // edge may fall between a bin of one half and the next of the other)
    for (int h = 0; h < 2; ++h)
    {
        for (int b = 0; b < kBands; ++b)
            bandLo_[h][b] = bandHi_[h][b] = 0;
        bool seen[kBands] = {};
        for (uint32_t j = 0; j < binCount; ++j)
        {
            const double f = static_cast<double> (firstBin + static_cast<uint32_t> (h) + j * binStep) * sampleRate / frameSize;
            if (f < kBandEdgesHz[0] || f >= kBandEdgesHz[kBands])
                continue;
            int b = kBands - 1;
            while (b > 0 && f < kBandEdgesHz[b])
                --b;
            if (!seen[b])
            {
                seen[b] = true;
                bandLo_[h][b] = static_cast<int> (j);
            }
            bandHi_[h][b] = static_cast<int> (j) + 1;
        }
    }
    keys_.clear ();
    userBus_.clear ();
    userPart_.clear ();
    found_.clear ();
    mono_.clear ();
    keep_.clear ();
    resize (0, -1);
    for (double& p : mixPow_)
        p = 0.0;
    for (double& f : fit_)
        f = 0.0;
    frames_ = 0;
    nextBus_ = busFirst_;
    solves_ = 0;
    phase_ = 0;
    looking_ = lookDone_ = false;
}

int Estimator::find (uint32_t key) const noexcept
{
    for (size_t i = 0; i < keys_.size (); ++i)
        if (keys_[i] == key)
            return static_cast<int> (i);
    return -1;
}

int Estimator::add (uint32_t key)
{
    const int there = find (key);
    if (there >= 0)
        return there;
    const size_t old = keys_.size ();
    keys_.push_back (key);
    userBus_.push_back (0);
    userPart_.push_back (0);
    found_.push_back (0);
    mono_.push_back (0);
    keep_.push_back (1);
    resize (old, -1);
    phase_ = 0; // a solve under way starts again with the new shape
    looking_ = lookDone_ = false; // and a look under way is given up (the next comes when due)
    return static_cast<int> (old);
}

void Estimator::remove (uint32_t key)
{
    const int i = find (key);
    if (i < 0)
        return;
    const size_t old = keys_.size ();
    const auto at = static_cast<std::ptrdiff_t> (i);
    keys_.erase (keys_.begin () + at);
    userBus_.erase (userBus_.begin () + at);
    userPart_.erase (userPart_.begin () + at);
    found_.erase (found_.begin () + at);
    mono_.erase (mono_.begin () + at);
    keep_.erase (keep_.begin () + at);
    resize (old, i);
    phase_ = 0;
    looking_ = lookDone_ = false;
}

void Estimator::setUserBus (int i, bool on) noexcept
{
    userBus_[static_cast<size_t> (i)] = on ? 1 : 0;
}

void Estimator::setUserPart (int i, bool on) noexcept
{
    userPart_[static_cast<size_t> (i)] = on ? 1 : 0;
    if (on)
        found_[static_cast<size_t> (i)] = 0; // "it is a part": back in the solve
}

// Every array to the new number of parts, the kept parts' history carried over. removed: the
// part taken out (its old index), or -1 when one was added at the end.
void Estimator::resize (size_t oldParts, int removed)
{
    const size_t n = keys_.size (), d = 2 * n, od = 2 * oldParts;
    auto oldPart = [&] (size_t p) -> long long {
        if (removed < 0)
            return p < oldParts ? static_cast<long long> (p) : -1;
        return p < static_cast<size_t> (removed) ? static_cast<long long> (p) : static_cast<long long> (p) + 1;
    };
    auto oldCol = [&] (size_t c) -> long long {
        const long long p = oldPart (c / 2);
        return p < 0 ? -1 : 2 * p + static_cast<long long> (c % 2);
    };
    for (int b = 0; b < kBands; ++b)
    {
        std::vector<double> ng (d * d, 0.0);
        for (size_t r = 0; r < d; ++r)
        {
            const long long orow = oldCol (r);
            if (orow < 0)
                continue;
            for (size_t c = r & ~size_t {1}; c < d; ++c) // the kept blocks (gram_): the parts keep their order
            {
                const long long ocol = oldCol (c);
                if (ocol >= 0)
                    ng[r * d + c] = gram_[b][static_cast<size_t> (orow) * od + static_cast<size_t> (ocol)];
            }
        }
        gram_[b].swap (ng);
    }
    for (int sb = 0; sb < 2 * kBands; ++sb)
    {
        const size_t side = static_cast<size_t> (sb / kBands);
        std::vector<double> nv (d, 0.0), ng (d, 0.0), nb (n, 1.0);
        for (size_t c = 0; c < d; ++c)
        {
            const long long oc = oldCol (c);
            if (oc >= 0)
            {
                nv[c] = vec_[sb][static_cast<size_t> (oc)];
                ng[c] = g_[sb][static_cast<size_t> (oc)];
            }
            else
                ng[c] = (c % 2 == side) ? 1.0 : 0.0; // a new part: its own channel at gain 1
        }
        for (size_t p = 0; p < n; ++p)
        {
            const long long op = oldPart (p);
            if (op >= 0)
                nb[p] = gb_[sb][static_cast<size_t> (op)];
        }
        vec_[sb].swap (nv);
        g_[sb].swap (ng);
        gb_[sb].swap (nb);
    }
    for (size_t side = 0; side < 2; ++side)
    {
        std::vector<double> ng (d, 0.0), na (n, 1.0), nbe (n, 0.0);
        for (size_t c = 0; c < d; ++c)
        {
            const long long oc = oldCol (c);
            ng[c] = oc >= 0 ? gw_[side][static_cast<size_t> (oc)] : ((c % 2 == side) ? 1.0 : 0.0);
        }
        for (size_t p = 0; p < n; ++p)
        {
            const long long op = oldPart (p);
            if (op >= 0)
            {
                na[p] = al_[side][static_cast<size_t> (op)];
                nbe[p] = be_[side][static_cast<size_t> (op)];
            }
        }
        gw_[side].swap (ng);
        al_[side].swap (na);
        be_[side].swap (nbe);
    }
}

void Estimator::addFrame (const float* const* parts, const float* mix, int half)
{
    if (!configured () || mix == nullptr)
        return;
    half = half ? 1 : 0;
    const size_t n = keys_.size (), d = 2 * n;
    for (int b = 0; b < kBands; ++b)
        for (size_t r = 0; r < d; ++r)
        {
            double* row = gram_[b].data () + r * d;
            for (size_t c = r & ~size_t {1}; c < d; ++c)
                row[c] *= lambda_;
        }
    for (int sb = 0; sb < 2 * kBands; ++sb)
    {
        for (double& x : vec_[sb])
            x *= lambda_;
        mixPow_[sb] *= lambda_;
    }

    // the rows of this frame: each sounding part's left, and its right unless it is the same
    // signal (then the right's row is the left's); the mix's two last
    grow (rowOf_, d);
    active_.clear ();
    std::vector<std::pair<const float*, int>>& src = rowSrc_;
    src.clear ();
    for (size_t i = 0; i < n; ++i)
    {
        rowOf_[2 * i] = rowOf_[2 * i + 1] = -1;
        const float* s = parts ? parts[i] : nullptr;
        if (!s)
            continue;
        const bool same = sameChannels (s, binCount_);
        rowOf_[2 * i] = static_cast<int> (src.size ());
        src.emplace_back (s, 0);
        if (same)
            rowOf_[2 * i + 1] = rowOf_[2 * i];
        else
        {
            rowOf_[2 * i + 1] = static_cast<int> (src.size ());
            src.emplace_back (s, 1);
        }
        active_.push_back (static_cast<int> (i)); // the sounding parts, in order: their rows rise with them
    }
    const int mixRow = static_cast<int> (src.size ());
    src.emplace_back (mix, 0);
    src.emplace_back (mix, 1);
    const int rows = static_cast<int> (src.size ());
    const int padded = (rows + 3) & ~3;

    for (int b = 0; b < kBands; ++b)
    {
        const int lo = bandLo_[half][b], hi = bandHi_[half][b];
        if (hi <= lo)
            continue;
        const int width = 2 * (hi - lo);
        const int stride = (width + 7) & ~7; // Gram's kernels take rows of eights
        grow (rows_, static_cast<size_t> (padded) * stride);
        grow (dots_, static_cast<size_t> (padded) * padded);
        for (int r = 0; r < padded; ++r)
        {
            float* row = rows_.data () + static_cast<size_t> (r) * stride;
            if (r < rows)
            {
                const float* s = src[static_cast<size_t> (r)].first;
                const int ch = src[static_cast<size_t> (r)].second;
                for (int k = lo; k < hi; ++k)
                {
                    row[2 * (k - lo)] = s[4 * k + 2 * ch];
                    row[2 * (k - lo) + 1] = s[4 * k + 2 * ch + 1];
                }
                for (int k = width; k < stride; ++k)
                    row[k] = 0.0f;
            }
            else
                std::fill (row, row + stride, 0.0f);
        }
        kernel_ (rows_.data (), padded, stride, dots_.data ());
        // into the Gram matrix, a 2 x 2 block per pair of sounding parts (p before q, the block
        // kept: gram_): p's rows lie before q's and the mix's after all, so every product read is
        // in the kernel's upper half
        const float* dt = dots_.data ();
        const size_t pd = static_cast<size_t> (padded);
        auto up = [&] (int r, int s) -> double { return dt[static_cast<size_t> (r) * pd + static_cast<size_t> (s)]; };
        double* g = gram_[b].data ();
        double* v0 = vec_[b].data ();
        double* v1 = vec_[kBands + b].data ();
        const size_t np = active_.size ();
        for (size_t p = 0; p < np; ++p)
        {
            const size_t i = static_cast<size_t> (active_[p]);
            const int ra = rowOf_[2 * i], rb = rowOf_[2 * i + 1];
            double* gi0 = g + 2 * i * d;
            double* gi1 = gi0 + d;
            const double self = up (ra, rb);
            gi0[2 * i] += up (ra, ra);
            gi0[2 * i + 1] += self;
            gi1[2 * i] += self;
            gi1[2 * i + 1] += up (rb, rb);
            for (size_t q = p + 1; q < np; ++q)
            {
                const size_t k = static_cast<size_t> (active_[q]);
                const int sa = rowOf_[2 * k], sb = rowOf_[2 * k + 1];
                const double aa = up (ra, sa), ab = up (ra, sb), ba = up (rb, sa), bb = up (rb, sb);
                gi0[2 * k] += aa;
                gi0[2 * k + 1] += ab;
                gi1[2 * k] += ba;
                gi1[2 * k + 1] += bb;
            }
            v0[2 * i] += up (ra, mixRow);
            v0[2 * i + 1] += up (rb, mixRow);
            v1[2 * i] += up (ra, mixRow + 1);
            v1[2 * i + 1] += up (rb, mixRow + 1);
        }
        mixPow_[b] += up (mixRow, mixRow);
        mixPow_[kBands + b] += up (mixRow + 1, mixRow + 1);
    }
    ++frames_;
}

void Estimator::regularised (double* m, const double* v, int n, const double* g0, const double* gp, double* g)
{
    grow (d_, static_cast<size_t> (n));
    grow (okIdx_, static_cast<size_t> (n));
    int p = 0;
    double mean = 0.0;
    for (int k = 0; k < n; ++k)
    {
        const double dk = std::sqrt (std::max (m[static_cast<size_t> (k) * n + k], 0.0));
        d_[static_cast<size_t> (k)] = dk;
        if (dk > 0.0)
        {
            okIdx_[static_cast<size_t> (p++)] = k;
            mean += dk * dk;
        }
    }
    for (int k = 0; k < n; ++k)
        g[k] = gp[k]; // a column with no data keeps its prior (its own level, the Own layer)
    if (p == 0)
    {
        for (int k = 0; k < n; ++k)
            g[k] = std::min (g[k], gainMax_);
        return;
    }
    mean /= p;
    grow (sub_, static_cast<size_t> (p) * p);
    grow (subVec_, static_cast<size_t> (p));
    grow (h_, static_cast<size_t> (p));
    for (int r = 0; r < p; ++r)
    {
        const int kr = okIdx_[static_cast<size_t> (r)];
        const double dr = d_[static_cast<size_t> (kr)];
        const double w = settings_.muPrior * mean / std::max (dr * dr, 1e-300 * mean + 1e-300);
        const double* mr = m + static_cast<size_t> (kr) * n;
        double* sr = sub_.data () + static_cast<size_t> (r) * p;
        for (int c = 0; c < p; ++c)
        {
            const int kc = okIdx_[static_cast<size_t> (c)];
            sr[c] = mr[kc] / (dr * d_[static_cast<size_t> (kc)]);
        }
        sr[r] += settings_.mu + w;
        subVec_[static_cast<size_t> (r)] = v[kr] / dr + settings_.mu * g0[kr] * dr + w * gp[kr] * dr;
        h_[static_cast<size_t> (r)] = std::max (g0[kr] * dr, 0.0);
    }
    Nnls::solve (sub_.data (), subVec_.data (), p, h_.data (), ws_);
    for (int r = 0; r < p; ++r)
    {
        const int kr = okIdx_[static_cast<size_t> (r)];
        g[kr] = h_[static_cast<size_t> (r)] / d_[static_cast<size_t> (kr)];
    }
    for (int k = 0; k < n; ++k)
        g[k] = std::min (g[k], gainMax_);
}

void Estimator::explain (const double* m, int n, int j, const std::vector<int>& others, double& r2, int& members)
{
    r2 = 0.0;
    members = 0;
    auto dOf = [&] (int k) { return std::sqrt (std::max (m[static_cast<size_t> (k) * n + k], 0.0)); };
    const double dj = dOf (j);
    if (dj <= 0.0)
        return;
    grow (okIdx_, static_cast<size_t> (n));
    int p = 0;
    for (int k : others)
        if (dOf (k) > 0.0)
            okIdx_[static_cast<size_t> (p++)] = k;
    if (p == 0)
        return;
    grow (sub_, static_cast<size_t> (p) * p);
    grow (subVec_, static_cast<size_t> (p));
    grow (h_, static_cast<size_t> (p));
    grow (d_, static_cast<size_t> (p));
    for (int r = 0; r < p; ++r)
        d_[static_cast<size_t> (r)] = dOf (okIdx_[static_cast<size_t> (r)]);
    for (int r = 0; r < p; ++r)
    {
        const int kr = okIdx_[static_cast<size_t> (r)];
        const double* mr = m + static_cast<size_t> (kr) * n;
        double* sr = sub_.data () + static_cast<size_t> (r) * p;
        for (int c = 0; c < p; ++c)
            sr[c] = mr[okIdx_[static_cast<size_t> (c)]] / (d_[static_cast<size_t> (r)] * d_[static_cast<size_t> (c)]);
        sr[r] += 1e-9;
        subVec_[static_cast<size_t> (r)] = mr[j] / d_[static_cast<size_t> (r)] / dj;
        h_[static_cast<size_t> (r)] = 0.0;
    }
    Nnls::solve (sub_.data (), subVec_.data (), p, h_.data (), ws_);
    double lin = 0.0, quad = 0.0, energy = 0.0;
    for (int r = 0; r < p; ++r)
    {
        const double hr = h_[static_cast<size_t> (r)];
        lin += hr * subVec_[static_cast<size_t> (r)];
        double row = 0.0;
        for (int c = 0; c < p; ++c)
            row += sub_[static_cast<size_t> (r) * p + c] * h_[static_cast<size_t> (c)];
        quad += hr * row;
        energy += hr * hr;
    }
    r2 = 2.0 * lin - quad;
    energy = std::max (energy, 1e-300);
    for (int r = 0; r < p; ++r)
        if (h_[static_cast<size_t> (r)] * h_[static_cast<size_t> (r)] / energy >= 0.05)
            ++members;
}

// The look for buses, the reference's _bus_sticky: a part is a bus when, on each side, the others not
// yet found explain it with non-negative weights per band to R squared at least busR2 (averaged
// over the bands by its energy), at least two of them carrying 5 % or more on the Gram pooled
// over the bands. The best explained is taken first; once a bus, always a bus.
void Estimator::lookForBus (int j)
{
    const size_t n = keys_.size ();
    busR2_[static_cast<size_t> (j)] = -1.0;
    if (found_[static_cast<size_t> (j)] || userBus_[static_cast<size_t> (j)] || userPart_[static_cast<size_t> (j)])
        return;
    double r2min = 1e300;
    int memMin = 1 << 30;
    others_.clear ();
    for (size_t k = 0; k < n; ++k)
        if (static_cast<int> (k) != j && !found_[k] && !userBus_[k])
            others_.push_back (static_cast<int> (k));
    for (int c = 0; c < 2; ++c)
    {
        // the bands by the part's energy in them, the largest first: R squared is at most 1, so
        // once the bands left cannot lift the mean to busR2 the part is no bus, and most parts
        // are told after a band or two (the answer the same as asking every band)
        double e[kBands], esum = 0.0;
        int order[kBands];
        for (int b = 0; b < kBands; ++b)
        {
            e[b] = blocks_[static_cast<size_t> (c * kBands + b)][static_cast<size_t> (j) * n + static_cast<size_t> (j)];
            esum += e[b];
            order[b] = b;
        }
        if (esum <= 0.0)
            return;
        std::stable_sort (order, order + kBands, [&] (int x, int y) { return e[x] > e[y]; });
        double rsum = 0.0, left = esum;
        for (int k = 0; k < kBands; ++k)
        {
            const int b = order[k];
            if (!(e[b] > 0.0))
                break;
            double r2;
            int mem;
            explain (blocks_[static_cast<size_t> (c * kBands + b)].data (), static_cast<int> (n), j, others_, r2, mem);
            rsum += e[b] * r2;
            left -= e[b];
            if (rsum + std::max (left, 0.0) * (1.0 + 1e-9) < settings_.busR2 * esum)
                return;
        }
        if (rsum < settings_.busR2 * esum)
            return;
        double pr2;
        int mem;
        explain (blocks_[static_cast<size_t> (2 * kBands + c)].data (), static_cast<int> (n), j, others_, pr2, mem);
        r2min = std::min (r2min, rsum / esum);
        memMin = std::min (memMin, mem);
    }
    if (r2min >= settings_.busR2 && memMin >= 2)
        busR2_[static_cast<size_t> (j)] = r2min;
}

void Estimator::finishBusLook ()
{
    const size_t n = keys_.size ();
    busCandidates_.clear ();
    for (size_t j = 0; j < n; ++j)
        if (busR2_[j] >= 0.0)
            busCandidates_.push_back (static_cast<int> (j));
    std::stable_sort (busCandidates_.begin (), busCandidates_.end (), [&] (int x, int y) {
        // the reference sorts (R squared, index) pairs from the largest: equal R squared, larger index first
        const double rx = busR2_[static_cast<size_t> (x)], ry = busR2_[static_cast<size_t> (y)];
        return rx != ry ? rx > ry : x > y;
    });
    for (int j : busCandidates_)
    {
        lookForBus (j); // again, with the buses found meanwhile no longer explaining
        if (busR2_[static_cast<size_t> (j)] >= 0.0)
            found_[static_cast<size_t> (j)] = 1;
    }
}

void Estimator::prepareSolve ()
{
    const size_t n = keys_.size (), d = 2 * n;
    for (size_t i = 0; i < n; ++i)
        keep_[i] = (found_[i] || userBus_[i]) ? 0 : 1;
    grow (pooled_, d * d);
    std::fill (pooled_.begin (), pooled_.begin () + static_cast<std::ptrdiff_t> (d * d), 0.0);
    for (int c = 0; c < 2; ++c)
    {
        grow (pooledVec_[c], d);
        std::fill (pooledVec_[c].begin (), pooledVec_[c].begin () + static_cast<std::ptrdiff_t> (d), 0.0);
    }
    for (int b = 0; b < kBands; ++b)
    {
        for (size_t r = 0; r < d; ++r)
        {
            const double* gr = gram_[b].data () + r * d;
            double* pr = pooled_.data () + r * d;
            for (size_t c = r & ~size_t {1}; c < d; ++c)
                pr[c] += gr[c];
        }
        for (int c = 0; c < 2; ++c)
            for (size_t k = 0; k < d; ++k)
                pooledVec_[c][k] += vec_[c * kBands + b][k];
    }
    for (size_t r = 2; r < d; ++r) // the blocks not kept: the matrix is symmetric
        for (size_t c = 0; c < (r & ~size_t {1}); ++c)
            pooled_[r * d + c] = pooled_[c * d + r];
    for (size_t i = 0; i < n; ++i)
    {
        const double aL = pooled_[(2 * i) * d + 2 * i], aR = pooled_[(2 * i + 1) * d + 2 * i + 1], aC = pooled_[(2 * i) * d + 2 * i + 1];
        mono_[i] = (aC > 0.0 && aC * aC >= (1.0 - 1e-6) * aL * aR) ? 1 : 0;
    }
}

// Side c's pooled solve: each part's mix of its own channel and the other into this side.
void Estimator::solveSide (int c)
{
    const size_t n = keys_.size (), d = 2 * n;
    cols_.clear ();
    for (size_t i = 0; i < n; ++i)
    {
        if (!keep_[i])
            continue;
        cols_.push_back (static_cast<int> (2 * i));
        if (!mono_[i])
            cols_.push_back (static_cast<int> (2 * i + 1));
    }
    const int m = static_cast<int> (cols_.size ());
    std::vector<double>& gw = gw_[c];
    grow (work_, static_cast<size_t> (m) * m);
    grow (workVec_, static_cast<size_t> (m));
    grow (workG0_, static_cast<size_t> (m));
    grow (workGp_, static_cast<size_t> (m));
    grow (workG_, static_cast<size_t> (m));
    for (int r = 0; r < m; ++r)
    {
        const int x = cols_[static_cast<size_t> (r)];
        const size_t part = static_cast<size_t> (x / 2);
        for (int s = 0; s < m; ++s)
            work_[static_cast<size_t> (r) * m + s] = pooled_[static_cast<size_t> (x) * d + static_cast<size_t> (cols_[static_cast<size_t> (s)])];
        workVec_[static_cast<size_t> (r)] = pooledVec_[c][static_cast<size_t> (x)];
        if (mono_[part])
        {
            workG0_[static_cast<size_t> (r)] = gw[2 * part] + gw[2 * part + 1]; // its left column carries both
            workGp_[static_cast<size_t> (r)] = 1.0;
        }
        else
        {
            workG0_[static_cast<size_t> (r)] = gw[static_cast<size_t> (x)];
            workGp_[static_cast<size_t> (r)] = (x % 2 == c) ? 1.0 : 0.0;
        }
    }
    regularised (work_.data (), workVec_.data (), m, workG0_.data (), workGp_.data (), workG_.data ());
    std::fill (gw.begin (), gw.end (), 0.0);
    for (int r = 0; r < m; ++r)
        gw[static_cast<size_t> (cols_[static_cast<size_t> (r)])] = workG_[static_cast<size_t> (r)];
    idx_.clear ();
    for (size_t i = 0; i < n; ++i)
    {
        double own, other;
        if (mono_[i])
        {
            own = gw[2 * i];
            other = 0.0;
        }
        else
        {
            own = gw[2 * i + static_cast<size_t> (c)];
            other = gw[2 * i + 1 - static_cast<size_t> (c)];
        }
        const double top = std::max (own, other);
        al_[c][i] = top > 0.0 ? own / top : 1.0;
        be_[c][i] = top > 0.0 ? other / top : 0.0;
        if (keep_[i])
            idx_.push_back (static_cast<int> (i));
    }
}

// Side c, band b: one column per part, its mix of its two channels, and its gain.
void Estimator::solveBand (int c, int b)
{
    const size_t d = dim ();
    const int m = static_cast<int> (idx_.size ());
    const int sb = c * kBands + b;
    const std::vector<double>& gram = gram_[b];
    const std::vector<double>& vec = vec_[sb];
    grow (work_, static_cast<size_t> (m) * m);
    grow (workVec_, static_cast<size_t> (m));
    grow (workG0_, static_cast<size_t> (m));
    grow (workGp_, static_cast<size_t> (m));
    grow (workG_, static_cast<size_t> (m));
    // each part's two rows into this side: its own channel (the left for a mono part), the other
    auto rowOwn = [&] (size_t i) { return mono_[i] ? 2 * i : 2 * i + static_cast<size_t> (c); };
    auto rowOther = [&] (size_t i) { return 2 * i + 1 - static_cast<size_t> (c); };
    for (int p = 0; p < m; ++p)
    {
        const size_t i = static_cast<size_t> (idx_[static_cast<size_t> (p)]);
        const size_t ri0 = rowOwn (i), ri1 = rowOther (i);
        const double ai = al_[c][i], bi = mono_[i] ? 0.0 : be_[c][i];
        for (int q = p; q < m; ++q)
        {
            const size_t k = static_cast<size_t> (idx_[static_cast<size_t> (q)]);
            const size_t rk0 = rowOwn (k), rk1 = rowOther (k);
            const double ak = al_[c][k], bk = mono_[k] ? 0.0 : be_[c][k];
            double x = ai * ak * gram[ri0 * d + rk0];
            if (bk != 0.0)
                x += ai * bk * gram[ri0 * d + rk1];
            if (bi != 0.0)
            {
                x += bi * ak * gram[ri1 * d + rk0];
                if (bk != 0.0)
                    x += bi * bk * gram[ri1 * d + rk1];
            }
            work_[static_cast<size_t> (p) * m + q] = x;
            work_[static_cast<size_t> (q) * m + p] = x;
        }
        workVec_[static_cast<size_t> (p)] = ai * vec[ri0] + (bi != 0.0 ? bi * vec[ri1] : 0.0);
        workG0_[static_cast<size_t> (p)] = gb_[sb][i];
        workGp_[static_cast<size_t> (p)] = 1.0;
    }
    regularised (work_.data (), workVec_.data (), m, workG0_.data (), workGp_.data (), workG_.data ());
    std::vector<double>& gb = gb_[sb];
    std::vector<double>& g = g_[sb];
    std::fill (gb.begin (), gb.end (), 0.0);
    std::fill (g.begin (), g.end (), 0.0);
    for (int p = 0; p < m; ++p)
    {
        const size_t i = static_cast<size_t> (idx_[static_cast<size_t> (p)]);
        const double gi = workG_[static_cast<size_t> (p)];
        gb[i] = gi;
        g[rowOwn (i)] = al_[c][i] * gi;
        if (!mono_[i])
            g[rowOther (i)] = be_[c][i] * gi;
    }
}

void Estimator::updateFit ()
{
    const size_t d = dim ();
    for (int sb = 0; sb < 2 * kBands; ++sb)
    {
        const int b = sb % kBands;
        const std::vector<double>& g = g_[sb];
        const std::vector<double>& v = vec_[sb];
        double lin = 0.0, quad = 0.0;
        for (size_t x = 0; x < d; ++x)
        {
            if (g[x] == 0.0)
                continue;
            lin += g[x] * v[x];
            const double* gram = gram_[b].data ();
            const size_t kept = x & ~size_t {1}; // row x's places from here on are kept; before it, column x's
            for (size_t y = 0; y < kept; ++y)
                if (g[y] != 0.0)
                    quad += g[x] * g[y] * gram[y * d + x];
            for (size_t y = kept; y < d; ++y)
                if (g[y] != 0.0)
                    quad += g[x] * g[y] * gram[x * d + y];
        }
        const double p = mixPow_[sb];
        fit_[sb] = p > 0.0 ? std::clamp (1.0 - (p - 2.0 * lin + quad) / p, 0.0, 1.0) : 0.0;
    }
}

bool Estimator::solveStep ()
{
    const size_t n = keys_.size ();
    if (phase_ == 0)
    {
        if (!configured () || frames_ == 0)
            return false;
        phaseItem_ = 0;
        const int64_t t = static_cast<int64_t> (frames_) - 1;
        if (settings_.detectBuses && n > 2 && t >= nextBus_ && !looking_ && !lookDone_)
        {
            const double over = static_cast<double> (n) / std::max (1, settings_.busScaleParts);
            nextBus_ = over > 1.0 ? t + std::max<int64_t> (1, std::llround (settings_.busEverySeconds * over * over * fps_)) : t + busEvery_;
            // the channel blocks of every band, and pooled, as they stand now
            for (int c = 0; c < 2; ++c)
            {
                std::vector<double>& pool = blocks_[static_cast<size_t> (2 * kBands + c)];
                pool.assign (n * n, 0.0);
                for (int b = 0; b < kBands; ++b)
                {
                    std::vector<double>& blk = blocks_[static_cast<size_t> (c * kBands + b)];
                    blk.resize (n * n);
                    for (size_t r = 0; r < n; ++r)
                        for (size_t s = 0; s < n; ++s)
                        {
                            const double x = sym (b, 2 * r + static_cast<size_t> (c), 2 * s + static_cast<size_t> (c));
                            blk[r * n + s] = x;
                            pool[r * n + s] += x;
                        }
                }
            }
            busR2_.assign (n, -1.0);
            looking_ = true;
            lookItem_ = 0;
            phase_ = 2;
            return false;
        }
        phase_ = 2;
    }
    switch (phase_)
    {
        case 2:
            if (lookDone_)
            {
                // a look ended since the last solve: its buses leave this one
                finishBusLook ();
                lookDone_ = false;
            }
            prepareSolve ();
            solveSide (0);
            phase_ = 3;
            phaseItem_ = 0;
            return false;
        case 3:
            solveBand (0, phaseItem_++);
            if (phaseItem_ == kBands)
                phase_ = 4;
            return false;
        case 4:
            solveSide (1);
            phase_ = 5;
            phaseItem_ = 0;
            return false;
        case 5:
            solveBand (1, phaseItem_++);
            if (phaseItem_ < kBands)
                return false;
            updateFit ();
            ++solves_;
            phase_ = 0;
            return true;
        default:
            phase_ = 0;
            return false;
    }
}

void Estimator::lookStep ()
{
    if (!looking_)
        return;
    lookForBus (lookItem_++);
    if (lookItem_ >= static_cast<int> (keys_.size ()))
    {
        looking_ = false;
        lookDone_ = true;
    }
}

void Estimator::solveAll ()
{
    if (!configured () || frames_ == 0)
        return;
    // the look begun at the solve's start ends before the solve goes on
    while (!solveStep ())
        while (looking_)
            lookStep ();
}

void Estimator::heard (int i, const double (*bandSums)[3], double out[3]) const noexcept
{
    out[0] = out[1] = out[2] = 0.0;
    const size_t l = 2 * static_cast<size_t> (i), r = l + 1;
    for (int b = 0; b < kBands; ++b)
    {
        const double a0 = g_[b][l], b0 = g_[b][r], a1 = g_[kBands + b][l], b1 = g_[kBands + b][r];
        const double pl = bandSums[b][0], pr = bandSums[b][1], cr = bandSums[b][2];
        out[0] += a0 * a0 * pl + b0 * b0 * pr + 2.0 * a0 * b0 * cr;
        out[1] += a1 * a1 * pl + b1 * b1 * pr + 2.0 * a1 * b1 * cr;
        out[2] += a0 * a1 * pl + b0 * b1 * pr + (a0 * b1 + b0 * a1) * cr;
    }
}

} // namespace MixDome
