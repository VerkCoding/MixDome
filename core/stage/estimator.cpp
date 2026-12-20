// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "estimator.h"

#include <algorithm>
#include <cmath>
#include <type_traits>
#include <utility>

#if defined(_M_X64) || defined(__x86_64__)
#include <emmintrin.h>
#define MIXDOME_EST_SSE2 1
#endif

namespace MixDome {

namespace {

constexpr int kFastBatchFrames = 8; // the fast gain's frames put in at once, at most

constexpr double kPi = 3.14159265358979323846;

// K-weighting's power gain in each band, about: the weight of a band's power in a part's level (the check)
constexpr double kBandLoud[kBands] = {0.35, 0.8, 0.97, 1.0, 1.15, 1.7, 2.3, 2.5};

template <typename T>
void grow (std::vector<T>& v, size_t n)
{
    if (v.size () < n)
        v.resize (n);
}

inline size_t z (int i) noexcept
{
    return static_cast<size_t> (i);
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

// The Cholesky of the n x n Hermitian matrix held as its real and imaginary parts (row-major,
// leading dimension n; the lower triangle read), in place: the lower triangle becomes L with
// A = L L^H (L's diagonal real). False when A is not positive definite.
bool choleskyComplex (double* re, double* im, int n, Gram::CdotKernel dot) noexcept
{
    for (int i = 0; i < n; ++i)
    {
        double* ri = re + z (i) * z (n);
        double* ii = im + z (i) * z (n);
        for (int j = 0; j <= i; ++j)
        {
            double dr, di;
            dot (ri, ii, re + z (j) * z (n), im + z (j) * z (n), j, &dr, &di); // sum over k < j of L_ik conj (L_jk)
            const double sr = ri[j] - dr, si = ii[j] - di;
            if (j == i)
            {
                if (!(sr > 0.0))
                    return false;
                ri[i] = std::sqrt (sr);
                ii[i] = 0.0;
            }
            else
            {
                const double l = re[z (j) * z (n) + z (j)];
                ri[j] = sr / l;
                ii[j] = si / l;
            }
        }
    }
    return true;
}

// Solves L L^H x = x in place, L from choleskyComplex
void cholSolveComplex (const double* re, const double* im, int n, double* xr, double* xi) noexcept
{
    for (int i = 0; i < n; ++i) // L y = b
    {
        const double* ri = re + z (i) * z (n);
        const double* ii = im + z (i) * z (n);
        double sr = xr[i], si = xi[i];
        for (int k = 0; k < i; ++k)
        {
            sr -= ri[k] * xr[k] - ii[k] * xi[k];
            si -= ri[k] * xi[k] + ii[k] * xr[k];
        }
        xr[i] = sr / ri[i];
        xi[i] = si / ri[i];
    }
    for (int k = n - 1; k >= 0; --k) // L^H x = y, a row of L at a time
    {
        const double* rk = re + z (k) * z (n);
        const double* ik = im + z (k) * z (n);
        xr[k] /= rk[k];
        xi[k] /= rk[k];
        const double ar = xr[k], ai = xi[k];
        for (int i = 0; i < k; ++i)
        {
            xr[i] -= rk[i] * ar + ik[i] * ai;
            xi[i] -= rk[i] * ai - ik[i] * ar;
        }
    }
}

int bandOfHz (double f) noexcept
{
    if (f < kBandEdgesHz[0] || f >= kBandEdgesHz[kBands])
        return -1;
    int b = kBands - 1;
    while (b > 0 && f < kBandEdgesHz[b])
        --b;
    return b;
}

} // namespace

Estimator::Estimator () noexcept
    : kernel_ (Gram::best ()), herm_ (Gram::bestHerm ()), fold_ (Gram::bestFold ()), cdot_ (Gram::bestCdot ()), ddot_ (Gram::bestDdot ()), less_ (Gram::bestLess ()),
      left_ (Gram::bestLeft ())
{
}

void Estimator::clear () noexcept
{
    static_assert (std::is_nothrow_move_assignable_v<Estimator>, "clear () lets everything go without allocating");
    *this = Estimator ();
}

const char* Estimator::kernelName () const noexcept
{
    return Gram::name (herm_);
}

void Estimator::configure (double sampleRate, uint32_t frameSize, uint32_t firstBin, uint32_t binStep, uint32_t binCount,
                           const EstimatorSettings& settings)
{
    settings_ = settings;
    sampleRate_ = sampleRate;
    frameSize_ = frameSize;
    firstBin_ = firstBin;
    binStep_ = binStep;
    fps_ = sampleRate / frameSize;
    lambda_ = std::exp (-1.0 / (fps_ * settings_.tau));
    lambdaFast_ = settings_.fastSeconds > 0.0 ? std::exp (-1.0 / (fps_ * settings_.fastSeconds)) : 0.0;
    solveEvery_ = std::max (1, static_cast<int> (std::lround (settings_.solveSeconds * fps_)));
    busFirst_ = static_cast<int> (std::lround (settings_.busFirstSeconds * fps_));
    busEvery_ = std::max (1, static_cast<int> (std::lround (settings_.busEverySeconds * fps_)));
    gainMax_ = std::pow (10.0, settings_.gainMaxDb / 20.0);
    settings_.batchFrames = std::clamp (settings_.batchFrames, 1, 64);
    binCount_ = binCount;
    auto hz = [&] (double bin) { return bin * sampleRate / frameSize; };

    // the 8 bands on every bin (the reference's: from each band's lower edge, below 20 kHz), then
    // the narrow bands within each: from a bin k, round (k x share) bins (at least 1, at most the
    // most), the band's last ones joined to the one before when they would be fewer than half that
    int lo[kBands], hi[kBands];
    std::fill (lo, lo + kBands, -1);
    std::fill (hi, hi + kBands, -1);
    for (uint32_t k = firstBin;; ++k)
    {
        const double f = hz (k);
        if (f >= kBandEdgesHz[kBands])
            break;
        const int b = bandOfHz (f);
        if (b < 0)
            continue;
        if (lo[b] < 0)
            lo[b] = static_cast<int> (k);
        hi[b] = static_cast<int> (k) + 1;
    }
    std::vector<int> nlo, nhi;
    nbBand_.clear ();
    for (int b = 0; b < kBands; ++b)
    {
        if (lo[b] < 0)
            continue;
        int k = lo[b];
        while (k < hi[b])
        {
            // rounding half to even, as the reference's round (no bin lands on a half: 0.24 k never does)
            const int w = static_cast<int> (std::min (static_cast<double> (settings_.bandMaxBins),
                                                      std::max (1.0, std::nearbyint (k * settings_.bandShare))));
            int e = std::min (hi[b], k + w);
            if (hi[b] - e < std::max (1, w / 2))
                e = hi[b];
            nlo.push_back (k);
            nhi.push_back (e);
            nbBand_.push_back (b);
            k = e;
        }
    }
    nbCount_ = static_cast<int> (nbBand_.size ());
    const size_t nb = z (nbCount_);

    // each half's sent bins: their narrow band and band (the even half from firstBin, the odd one
    // from the next bin), the end below 20 kHz, the first at or above 1 kHz (the shift's), and the
    // shift's turn of each of those on the grid
    for (int h = 0; h < 2; ++h)
    {
        nbOfSlot_[h].assign (binCount, -1);
        nbLo_[h].assign (nb, 0);
        nbHi_[h].assign (nb, 0);
        for (int b = 0; b < kBands; ++b)
            bandLo_[h][b] = bandHi_[h][b] = 0;
        validEnd_[h] = 0;
        shiftLo_[h] = -1;
        std::vector<char> seenNb (nb, 0);
        bool seen[kBands] = {};
        size_t q = 0;
        for (uint32_t j = 0; j < binCount; ++j)
        {
            const double bin = static_cast<double> (firstBin + static_cast<uint32_t> (h) + j * binStep);
            const double f = hz (bin);
            const int b = bandOfHz (f);
            if (b < 0)
                continue;
            while (q + 1 < nb && bin >= nhi[q])
                ++q;
            nbOfSlot_[h][j] = static_cast<int> (q);
            if (!seenNb[q])
            {
                seenNb[q] = 1;
                nbLo_[h][q] = static_cast<int> (j);
            }
            nbHi_[h][q] = static_cast<int> (j) + 1;
            if (!seen[b])
            {
                seen[b] = true;
                bandLo_[h][b] = static_cast<int> (j);
            }
            bandHi_[h][b] = static_cast<int> (j) + 1;
            validEnd_[h] = static_cast<int> (j) + 1;
            if (f >= 1000.0 && shiftLo_[h] < 0)
                shiftLo_[h] = static_cast<int> (j);
        }
        if (shiftLo_[h] < 0)
            shiftLo_[h] = validEnd_[h];
        slotTurn_[h][0] = static_cast<double> (firstBin + static_cast<uint32_t> (h)) / frameSize;
        slotTurn_[h][1] = static_cast<double> (binStep) / frameSize;
        const int ns = validEnd_[h] - shiftLo_[h];
        shiftE_[h].assign (z (kTaus) * z (std::max (ns, 0)) * 2, 0.0f);
        for (int t = 0; t < kTaus; ++t)
        {
            const double tau = -8.0 + 0.125 * t;
            for (int j = 0; j < ns; ++j)
            {
                const double bin = static_cast<double> (firstBin + static_cast<uint32_t> (h) + static_cast<uint32_t> (shiftLo_[h] + j) * binStep);
                const double a = 2.0 * kPi * tau * hz (bin) / sampleRate;
                float* e = shiftE_[h].data () + (z (t) * z (ns) + z (j)) * 2;
                e[0] = static_cast<float> (std::cos (a));
                e[1] = static_cast<float> (std::sin (a));
            }
        }
    }
    // the frames put in at once: per narrow band, room for its wider half in each
    batchCap_.assign (nb, 0);
    batchLen_.assign (nb, 0);
    batchCnt_.assign (nb, 0.0);
    for (size_t q = 0; q < nb; ++q)
    {
        const int w = std::max (nbHi_[0][q] - nbLo_[0][q], nbHi_[1][q] - nbLo_[1][q]);
        batchCap_[q] = std::max (8, (settings_.batchFrames * 2 * w + 7) & ~7);
    }
    // and the fast gain's, per band
    fbMost_ = std::min (settings_.batchFrames, kFastBatchFrames);
    for (int b = 0; b < kBands; ++b)
    {
        const int w = std::max (bandHi_[0][b] - bandLo_[0][b], bandHi_[1][b] - bandLo_[1][b]);
        fbCap_[b] = std::max (8, (fbMost_ * 2 * w + 7) & ~7);
    }

    keys_.clear ();
    userBus_.clear ();
    userPart_.clear ();
    found_.clear ();
    mono_.clear ();
    keep_.clear ();
    are_.clear ();
    aim_.clear ();
    v_.clear ();
    h_.clear ();
    shape_.clear ();
    free_.clear ();
    unseen_.assign (2 * nb * 3, 0.0);
    checked_.clear ();
    hPat_.clear ();
    zScale_.clear ();
    hp_.clear ();
    gz_.clear ();
    vz_.clear ();
    gam_.clear ();
    x2_.clear ();
    lev_.clear ();
    sf_.clear ();
    conf_.clear ();
    split_.clear ();
    partner_.clear ();
    for (auto& g : g_)
        g.clear ();
    for (int c = 0; c < 2; ++c)
    {
        gw_[c].clear ();
        al_[c].clear ();
        be_[c].clear ();
    }
    yy_.assign (2 * nb, 0.0);
    cnt_.assign (nb, 0.0);
    tp_.assign (2 * nb * 2, 0.0);
    for (size_t k = 0; k < 2 * nb; ++k)
        tp_[2 * k] = 1.0;
    a2_.assign (nb, 1.0);
    resize (0, -1);
    sizeBatch ();
    for (double& p : mixPow_)
        p = 0.0;
    for (double& f : fit_)
        f = 0.0;
    for (double& y : yyf_)
        y = 0.0;
    for (double& c : cntf_)
        c = 0.0;
    unexplained_ = shift_ = 0.0;
    fastOn_ = settings_.fast && lambdaFast_ > 0.0;
    sizeFast ();
    frames_ = 0;
    nextBus_ = busFirst_;
    solves_ = 0;
    phase_ = 0;
    fastPhase_ = 0;
    looking_ = lookDone_ = false;
    // the master tap and the detector, afresh
    tap_.configure (sampleRate, frameSize, firstBin, binStep, binCount);
    detector_ = Detector ();
    detector_.configure (fps_);
    tapOn_ = lastTap_ = false;
    lastHalf_ = 0;
    contribRow_.clear ();
    detPart_.clear ();
    detOwn_.clear ();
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
    flushBatch (); // the frames waiting, put in with the parts they were taken with
    const size_t old = keys_.size ();
    keys_.push_back (key);
    userBus_.push_back (0);
    userPart_.push_back (0);
    found_.push_back (0);
    mono_.push_back (0);
    keep_.push_back (1);
    checked_.emplace_back ();
    resize (old, -1);
    sizeBatch ();
    detector_.addPart ();
    contribRow_.assign (keys_.size (), -1);
    detPart_.assign (keys_.size (), 0.0);
    detOwn_.assign (keys_.size (), 0.0);
    phase_ = 0; // a solve under way starts again with the new shape
    fastPhase_ = 0;
    looking_ = lookDone_ = false; // and a look under way is given up (the next comes when due)
    return static_cast<int> (old);
}

void Estimator::remove (uint32_t key)
{
    const int i = find (key);
    if (i < 0)
        return;
    flushBatch ();
    const size_t old = keys_.size ();
    const auto at = static_cast<std::ptrdiff_t> (i);
    keys_.erase (keys_.begin () + at);
    userBus_.erase (userBus_.begin () + at);
    userPart_.erase (userPart_.begin () + at);
    found_.erase (found_.begin () + at);
    mono_.erase (mono_.begin () + at);
    keep_.erase (keep_.begin () + at);
    checked_.erase (checked_.begin () + at);
    resize (old, i);
    sizeBatch ();
    detector_.removePart (i);
    contribRow_.assign (keys_.size (), -1);
    detPart_.assign (keys_.size (), 0.0);
    detOwn_.assign (keys_.size (), 0.0);
    phase_ = 0;
    fastPhase_ = 0;
    looking_ = lookDone_ = false;
}

void Estimator::setUserBus (int i, bool on) noexcept
{
    userBus_[z (i)] = on ? 1 : 0;
}

void Estimator::setUserPart (int i, bool on) noexcept
{
    userPart_[z (i)] = on ? 1 : 0;
    if (on)
        found_[z (i)] = 0; // "it is a part": back in the solve
}

void Estimator::setFast (bool on)
{
    on = on && lambdaFast_ > 0.0;
    if (on == fastOn_)
        return;
    fastOn_ = on;
    fastPhase_ = 0;
    clearFast (); // frames waiting with the fast gain off are let go
    sizeFast ();
    if (!on)
        return;
    // no history: each part at its filters' own level
    std::fill (gz_.begin (), gz_.end (), 0.0f);
    std::fill (vz_.begin (), vz_.end (), 0.0);
    for (double& y : yyf_)
        y = 0.0;
    for (double& c : cntf_)
        c = 0.0;
    for (size_t k = 0; k < sf_.size (); ++k)
        sf_[k] = std::sqrt (lev_[k]);
}

// The filters in use as filterParts () takes them: per part and narrow band, each side's as two SSE
// patterns, (Re, Re, Re', Re') and (-Im, Im, -Im', Im') of its left and right ('); and per part and
// band, one over the square root of its level in each side (the fast gain's rows).
void Estimator::refreshPatterns ()
{
    const size_t n = keys_.size (), nb = z (nbCount_), d = 2 * n;
    hPat_.assign (n * nb * 16, 0.0f);
    for (size_t i = 0; i < n; ++i)
        for (size_t q = 0; q < nb; ++q)
            for (size_t c = 0; c < 2; ++c)
            {
                const double* h = h_.data () + ((c * nb + q) * d + 2 * i) * 2;
                float* p = hPat_.data () + (i * nb + q) * 16 + c * 8;
                p[0] = p[1] = static_cast<float> (h[0]);
                p[2] = p[3] = static_cast<float> (h[2]);
                p[4] = static_cast<float> (-h[1]);
                p[5] = static_cast<float> (h[1]);
                p[6] = static_cast<float> (-h[3]);
                p[7] = static_cast<float> (h[3]);
            }
    zScale_.assign (n * kBands * 2, 1.0f);
    for (size_t i = 0; i < n; ++i)
        for (size_t b = 0; b < kBands; ++b)
            for (size_t c = 0; c < 2; ++c)
                zScale_[(i * kBands + b) * 2 + c] = static_cast<float> (1.0 / std::sqrt (lev_[(c * n + i) * kBands + b]));
}

void Estimator::entry (int q, size_t i, size_t j, double& re, double& im) const noexcept
{
    const size_t base = z (q) * packedSize ();
    if (i / 2 <= j / 2)
    {
        const size_t k = base + at (i, j);
        re = are_[k];
        im = aim_[k];
    }
    else
    {
        const size_t k = base + at (j, i);
        re = are_[k];
        im = -aim_[k];
    }
}

// Every array to the new number of parts, the kept parts' history carried over. removed: the
// part taken out (its old index), or -1 when one was added at the end.
void Estimator::resize (size_t oldParts, int removed)
{
    const size_t n = keys_.size (), d = 2 * n, on = oldParts, od = 2 * on, nb = z (nbCount_);
    auto oldPart = [&] (size_t p) -> long long {
        if (removed < 0)
            return p < oldParts ? static_cast<long long> (p) : -1;
        return p < static_cast<size_t> (removed) ? static_cast<long long> (p) : static_cast<long long> (p) + 1;
    };
    auto oldCol = [&] (size_t c) -> long long {
        const long long p = oldPart (c / 2);
        return p < 0 ? -1 : 2 * p + static_cast<long long> (c % 2);
    };
    auto rowAtFor = [] (size_t r, size_t m) {
        const size_t p = r / 2;
        return 2 * p * m - 2 * p * (p ? p - 1 : 0) + (r % 2) * (m - 2 * p);
    };

    // the Gram of each narrow band, packed: the parts keep their order, so a kept place stays kept
    const size_t np = n * (2 * n + 2), op = on * (2 * on + 2);
    {
        std::vector<float> nre (nb * np, 0.0f), nim (nb * np, 0.0f);
        if (op > 0)
            for (size_t q = 0; q < nb; ++q)
                for (size_t r = 0; r < d; ++r)
                {
                    const long long orow = oldCol (r);
                    if (orow < 0)
                        continue;
                    const size_t orr = static_cast<size_t> (orow);
                    for (size_t c = 2 * (r / 2); c < d; ++c)
                    {
                        const long long ocol = oldCol (c);
                        if (ocol < 0)
                            continue;
                        const size_t occ = static_cast<size_t> (ocol);
                        const size_t from = q * op + rowAtFor (orr, od) + occ - 2 * (orr / 2);
                        const size_t to = q * np + rowAtFor (r, d) + c - 2 * (r / 2);
                        nre[to] = are_[from];
                        nim[to] = aim_[from];
                    }
                }
        are_.swap (nre);
        aim_.swap (nim);
    }

    // per side and narrow band, a complex value per column: the vector against the mix (a new
    // part's 0), the filters (a new part's own channel at 1, and divided by its level), the path's shape
    auto columns = [&] (std::vector<double>& a, double own) {
        std::vector<double> na (2 * nb * d * 2, 0.0);
        for (size_t c = 0; c < 2; ++c)
            for (size_t q = 0; q < nb; ++q)
                for (size_t m = 0; m < d; ++m)
                {
                    const long long om = oldCol (m);
                    double* t = na.data () + ((c * nb + q) * d + m) * 2;
                    if (om >= 0)
                    {
                        const double* f = a.data () + ((c * nb + q) * od + static_cast<size_t> (om)) * 2;
                        t[0] = f[0];
                        t[1] = f[1];
                    }
                    else if (m % 2 == c)
                        t[0] = own;
                }
        a.swap (na);
    };
    columns (v_, 0.0);
    columns (h_, 1.0);
    columns (shape_, 1.0);
    columns (free_, 1.0);
    columns (hp_, 1.0);

    // the path's gains
    for (int sb = 0; sb < 2 * kBands; ++sb)
    {
        const size_t side = static_cast<size_t> (sb / kBands);
        std::vector<double> ng (d, 0.0);
        for (size_t c = 0; c < d; ++c)
        {
            const long long oc = oldCol (c);
            ng[c] = oc >= 0 ? g_[sb][static_cast<size_t> (oc)] : ((c % 2 == side) ? 1.0 : 0.0); // a new part: its own channel at gain 1
        }
        g_[sb].swap (ng);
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
            const long long o = oldPart (p);
            if (o >= 0)
            {
                na[p] = al_[side][static_cast<size_t> (o)];
                nbe[p] = be_[side][static_cast<size_t> (o)];
            }
        }
        gw_[side].swap (ng);
        al_[side].swap (na);
        be_[side].swap (nbe);
    }

    // the powers: a new part as its own channels at gain 1, its level a half (one of its two
    // channels, of equal power, in each side)
    {
        std::vector<double> ngam (2 * n * kBands * 3, 0.0), nx2 (n * kBands * 3, 0.0), nlev (2 * n * kBands, 0.5),
            nsf (2 * n * kBands, std::sqrt (0.5));
        for (size_t c = 0; c < 2; ++c)
            for (size_t p = 0; p < n; ++p)
            {
                const long long o = oldPart (p);
                for (size_t b = 0; b < kBands; ++b)
                {
                    const size_t k = (c * n + p) * kBands + b;
                    if (o >= 0)
                    {
                        const size_t ok = (c * on + static_cast<size_t> (o)) * kBands + b;
                        for (size_t e = 0; e < 3; ++e)
                            ngam[3 * k + e] = gam_[3 * ok + e];
                        nlev[k] = lev_[ok];
                        nsf[k] = sf_[ok];
                    }
                    else
                        ngam[3 * k + c] = 1.0;
                }
            }
        for (size_t p = 0; p < n; ++p)
        {
            const long long o = oldPart (p);
            if (o >= 0)
                for (size_t e = 0; e < 3 * kBands; ++e)
                    nx2[3 * kBands * p + e] = x2_[3 * kBands * static_cast<size_t> (o) + e];
        }
        gam_.swap (ngam);
        x2_.swap (nx2);
        lev_.swap (nlev);
        sf_.swap (nsf);
    }
    // the confidence unknown until the next solve, which reads it (its indices are the old parts')
    conf_.assign (n, 0.0);
    split_.assign (n, 0.0);
    partner_.assign (n, -1);
    confWanted_ = true;
    refreshPatterns ();

    // the fast gain's sums
    {
        const size_t pf = n * (n + 1) / 2, opf = on * (on + 1) / 2;
        std::vector<float> ngz (2 * kBands * pf, 0.0f);
        std::vector<double> nvz (2 * kBands * n, 0.0);
        auto oldFastAt = [&] (size_t i, size_t j) { return i * on - i * (i ? i - 1 : 0) / 2 + (j - i); };
        for (size_t s = 0; s < 2 * kBands; ++s)
            for (size_t i = 0; i < n; ++i)
            {
                const long long oi = oldPart (i);
                if (oi < 0)
                    continue;
                nvz[s * n + i] = vz_[s * on + static_cast<size_t> (oi)];
                for (size_t j = i; j < n; ++j)
                {
                    const long long oj = oldPart (j);
                    if (oj >= 0)
                        ngz[s * pf + fastAt (i, j)] = gz_[s * opf + oldFastAt (static_cast<size_t> (oi), static_cast<size_t> (oj))];
                }
            }
        gz_.swap (ngz);
        vz_.swap (nvz);
    }
}

// The rows of the frames put in at once, empty (the batch is put in before parts come or go)
void Estimator::sizeBatch ()
{
    const size_t n = keys_.size (), nb = z (nbCount_);
    rowsMax_ = static_cast<int> (2 * n + 2);
    batchBase_.assign (nb + 1, 0);
    for (size_t q = 0; q < nb; ++q)
        batchBase_[q + 1] = batchBase_[q] + z (rowsMax_) * z (batchCap_[q]);
    batch_.assign (batchBase_[nb], 0.0f);
    std::fill (batchLen_.begin (), batchLen_.end (), 0);
    std::fill (batchCnt_.begin (), batchCnt_.end (), 0.0);
    groups_ = std::max (1, std::min (settings_.batchFrames, nbCount_));
    turn_ = 0;
    grpFrames_.assign (z (groups_), 0);
    grpRows_.assign (z (groups_), 2);
    grpSw_.assign (z (groups_), 1.0f);
    rowL_.assign (z (groups_) * n, -1);
    rowR_.assign (z (groups_) * n, -1);
    rowOfCol_.assign (2 * n, -1);
    foldCols_.clear ();
    foldRows_ = -1;
    sizeFast ();
}

void Estimator::sizeFast ()
{
    const size_t n = keys_.size ();
    const size_t rows = fastOn_ ? (n + 1 + 3) & ~size_t {3} : 0;
    fbBase_[0] = 0;
    for (int s = 0; s < 2 * kBands; ++s)
        fbBase_[s + 1] = fbBase_[s] + rows * z (fbCap_[s % kBands]);
    if (rows == 0)
        std::vector<float> ().swap (fb_);
    else
        fb_.assign (fbBase_[2 * kBands], 0.0f);
    fbRowsMax_ = static_cast<int> (rows);
    fbRow_.assign (z (kBands) * n, -1);
    fbPart_.assign (z (kBands) * rows, -1);
    std::fill (fbLen_, fbLen_ + kBands, 0);
    std::fill (fbRows_, fbRows_ + kBands, 1);
    std::fill (fbFrames_, fbFrames_ + kBands, 0);
    fbTurn_ = 0;
}

void Estimator::clearFast ()
{
    const size_t n = keys_.size ();
    for (int b = 0; b < kBands && !fb_.empty (); ++b)
    {
        for (int c = 0; c < 2; ++c)
        {
            float* block = fb_.data () + fbBase_[z (c * kBands + b)];
            for (int r = 0; r < fbRows_[b]; ++r)
                std::fill (block + z (r) * z (fbCap_[b]), block + z (r) * z (fbCap_[b]) + z (fbLen_[b]), 0.0f);
        }
        const int* part = fbPart_.data () + z (b) * z (fbRowsMax_);
        for (int a = 1; a < fbRows_[b]; ++a)
            fbRow_[z (b) * n + z (part[a])] = -1;
    }
    std::fill (fbLen_, fbLen_ + kBands, 0);
    std::fill (fbRows_, fbRows_ + kBands, 1);
    std::fill (fbFrames_, fbFrames_ + kBands, 0);
}

// The fast gain's frames waiting into its sums, every band's.
void Estimator::flushFast ()
{
    for (int b = 0; b < kBands; ++b)
        flushFastBand (b);
}

// A band's frames waiting into its sums, both sides: the products of every pair of rows (each
// frame weighted by its age), the old sums forgotten by the frames' count, both at once, as the
// Gram's (flushGroup).
void Estimator::flushFastBand (int b)
{
    const size_t bi = z (b);
    const int nf = fbFrames_[bi];
    if (nf == 0 || fb_.empty ())
        return;
    const size_t n = keys_.size (), pf = n * (n + 1) / 2;
    const double lnd = std::pow (lambdaFast_, nf), s = std::pow (lambdaFast_, nf - 1);
    const float ln = static_cast<float> (lnd);
    const int used = fbRows_[bi], rows = (used + 3) & ~3; // the padding rows are empty
    const int* part = fbPart_.data () + bi * z (fbRowsMax_);
    const int len = fbLen_[bi];
    grow (dotsF_, z (rows) * z (rows));
    const float* dt = dotsF_.data ();
    for (int c = 0; c < 2; ++c)
    {
        const size_t sb = z (c * kBands + b);
        float* g = gz_.data () + sb * pf;
        double* vz = vz_.data () + sb * n;
        for (size_t k = 0; k < pf; ++k)
            g[k] *= ln;
        for (size_t i = 0; i < n; ++i)
            vz[i] *= lnd;
        yyf_[sb] *= lnd;
        if (len == 0)
            continue;
        float* block = fb_.data () + fbBase_[sb];
        kernel_ (block, rows, fbCap_[bi], (len + 7) & ~7, dotsF_.data ());
        for (int a = 1; a < used; ++a)
        {
            const size_t i = z (part[a]);
            for (int e = a; e < used; ++e)
            {
                const size_t j = z (part[e]);
                g[i <= j ? fastAt (i, j) : fastAt (j, i)] += static_cast<float> (s * dt[z (a) * z (rows) + z (e)]);
            }
            vz[i] += s * dt[z (a)]; // the mix (row 0) against the part
        }
        yyf_[sb] += s * dt[0];
        // the band's rows emptied for its next frames
        for (int r = 0; r < used; ++r)
            std::fill (block + z (r) * z (fbCap_[bi]), block + z (r) * z (fbCap_[bi]) + z (len), 0.0f);
    }
    for (int a = 1; a < used; ++a)
        fbRow_[bi * n + z (part[a])] = -1;
    fbLen_[bi] = 0;
    fbRows_[bi] = 1;
    fbFrames_[bi] = 0;
}

size_t Estimator::memoryBytes () const noexcept
{
    size_t b = (are_.capacity () + aim_.capacity () + batch_.capacity () + gz_.capacity () + dotsRe_.capacity () +
                dotsIm_.capacity () + fb_.capacity () + dotsF_.capacity () + mixS_.capacity () +
                hPat_.capacity () + zScale_.capacity () + pred_.capacity () + corr_.capacity () + shiftE_[0].capacity () +
                shiftE_[1].capacity ()) *
               sizeof (float);
    b += (v_.capacity () + h_.capacity () + hNext_.capacity () + hp_.capacity () + vz_.capacity () +
          gam_.capacity () + x2_.capacity () + lev_.capacity () + sf_.capacity () + pooled_.capacity () + bandM_.capacity () +
          work_.capacity () + sub_.capacity () + lre_.capacity () + lim_.capacity () + gamAcc_.capacity () +
          gamPlain_.capacity () + levAcc_.capacity () + x2Acc_.capacity () + wAcc_.capacity () + fastWork_.capacity () +
          fastVec_.capacity () + fastG0_.capacity () + fastGp_.capacity () + fastG_.capacity () + conf_.capacity () +
          split_.capacity () + confW_.capacity () + confAcc_.capacity () + splitAcc_.capacity () + pairAcc_.capacity () +
          like_.capacity () + pullAlone_.capacity () + pullWith_.capacity ()) *
         sizeof (double);
    for (const auto& blk : blocks_)
        b += blk.capacity () * sizeof (double);
    b += (foldAt_.capacity () + foldNeg_.capacity () + foldCols_.capacity () + rowL_.capacity () + rowR_.capacity () +
          partner_.capacity () + likeOf_.capacity () + unkOf_.capacity ()) *
         sizeof (int);
    return b;
}

// Each sounding part through its filters, once per frame, both sides at once (the filters of a
// narrow band as SSE patterns, hPat_): above 1 kHz summed into the prediction the shift is looked
// for against, and with the fast gain on, divided by the part's level per band into that band's
// rows of the fast sums' frames waiting (fb_, each part's row from its first sound in them; the
// mix's row 0 put in by addFast).
void Estimator::filterParts (const float* const* parts, int half, bool keep)
{
    const size_t n = keys_.size (), nb = z (nbCount_);
    sounding_.clear ();
    for (size_t i = 0; i < n; ++i)
        if (parts && parts[i])
            sounding_.push_back (static_cast<int> (i));
    const int ns = static_cast<int> (sounding_.size ());
    // with keep, each sounding part's sound in the mix per sent bin: its row of contrib_, nothing
    // outside the bands
    const size_t rowLen = z (binCount_) * 4;
    if (keep)
    {
        grow (contrib_, z (ns) * rowLen);
        std::fill (contrib_.begin (), contrib_.begin () + static_cast<std::ptrdiff_t> (z (ns) * rowLen), 0.0f);
        for (int r = 0; r < ns; ++r)
            contribRow_[z (sounding_[z (r)])] = r;
    }
    const bool doShift = settings_.shift, doFast = fastOn_;
    const int lo0 = shiftLo_[half], end = validEnd_[half], nsh = std::max (0, end - lo0);
    if (doShift)
    {
        grow (pred_, z (nsh) * 4);
        std::fill (pred_.begin (), pred_.begin () + static_cast<std::ptrdiff_t> (nsh) * 4, 0.0f);
    }
    // the frame's weight for its age in each band's frames waiting for the fast sums
    float swf[kBands];
    for (int b = 0; b < kBands; ++b)
        swf[b] = doFast ? static_cast<float> (std::pow (lambdaFast_, -0.5 * fbFrames_[b])) : 1.0f;
    const int* nbOf = nbOfSlot_[half].data ();
    for (int r = 0; r < ns; ++r)
    {
        const size_t i = z (sounding_[z (r)]);
        const float* s = parts[i];
        const float* pat = hPat_.data () + i * nb * 16;
        float* kept = keep ? contrib_.data () + z (r) * rowLen : nullptr;
        for (int b = 0; b < kBands; ++b)
        {
            const int lo = bandLo_[half][b], hi = bandHi_[half][b];
            if (hi <= lo)
                continue;
            const bool shiftHere = doShift && hi > lo0;
            if (!doFast && !shiftHere && !keep)
                continue;
            // the part's sound in the mix: through its filters (y) and its fast gain, per side
            float k0 = 1.0f, k1 = 1.0f;
            if (keep && doFast)
            {
                k0 = static_cast<float> (std::abs (sf_[i * kBands + z (b)])) * zScale_[(i * kBands + z (b)) * 2];
                k1 = static_cast<float> (std::abs (sf_[(n + i) * kBands + z (b)])) * zScale_[(i * kBands + z (b)) * 2 + 1];
            }
            int fr = 0;
            if (doFast)
            {
                int& row = fbRow_[z (b) * n + i];
                if (row < 0)
                {
                    row = fbRows_[b]++;
                    fbPart_[z (b) * z (fbRowsMax_) + z (row)] = static_cast<int> (i);
                }
                fr = row;
            }
            const size_t at = z (fr) * z (fbCap_[b]) + z (fbLen_[b]);
            float* row0 = doFast ? fb_.data () + fbBase_[b] + at : nullptr;
            float* row1 = doFast ? fb_.data () + fbBase_[kBands + b] + at : nullptr;
            const float s0 = swf[b] * zScale_[(i * kBands + z (b)) * 2], s1 = swf[b] * zScale_[(i * kBands + z (b)) * 2 + 1];
#if MIXDOME_EST_SSE2
            const __m128 sv = _mm_setr_ps (s0, s0, s1, s1);
#endif
            for (int t = lo; t < hi; ++t)
            {
                const int q = nbOf[t];
                const float* x = s + 4 * t;
#if MIXDOME_EST_SSE2
                __m128 y = _mm_setzero_ps ();
                if (q >= 0)
                {
                    const float* pq = pat + z (q) * 16;
                    const __m128 xv = _mm_loadu_ps (x);
                    const __m128 xs = _mm_shuffle_ps (xv, xv, _MM_SHUFFLE (2, 3, 0, 1));
                    const __m128 a = _mm_add_ps (_mm_mul_ps (xv, _mm_loadu_ps (pq)), _mm_mul_ps (xs, _mm_loadu_ps (pq + 4)));
                    const __m128 c = _mm_add_ps (_mm_mul_ps (xv, _mm_loadu_ps (pq + 8)), _mm_mul_ps (xs, _mm_loadu_ps (pq + 12)));
                    // (L re, L im) of each side's two halves added: (side L re, im, side R re, im)
                    y = _mm_add_ps (_mm_movelh_ps (a, c), _mm_movehl_ps (c, a));
                }
                if (shiftHere && t >= lo0)
                {
                    float* pr = pred_.data () + z (t - lo0) * 4;
                    _mm_storeu_ps (pr, _mm_add_ps (_mm_loadu_ps (pr), y));
                }
                if (doFast)
                {
                    const __m128 zv = _mm_mul_ps (y, sv);
                    _mm_storel_pi (reinterpret_cast<__m64*> (row0 + 2 * (t - lo)), zv);
                    _mm_storeh_pi (reinterpret_cast<__m64*> (row1 + 2 * (t - lo)), zv);
                }
                if (kept)
                    _mm_storeu_ps (kept + 4 * t, _mm_mul_ps (y, _mm_setr_ps (k0, k0, k1, k1)));
#else
                float y[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                if (q >= 0)
                {
                    const float* pq = pat + z (q) * 16;
                    for (int c = 0; c < 2; ++c)
                    {
                        const float* A = pq + 8 * c;
                        const float* B = A + 4;
                        y[2 * c] = A[0] * x[0] + B[0] * x[1] + A[2] * x[2] + B[2] * x[3];
                        y[2 * c + 1] = A[1] * x[1] + B[1] * x[0] + A[3] * x[3] + B[3] * x[2];
                    }
                }
                if (shiftHere && t >= lo0)
                {
                    float* pr = pred_.data () + z (t - lo0) * 4;
                    for (int k = 0; k < 4; ++k)
                        pr[k] += y[k];
                }
                if (doFast)
                {
                    row0[2 * (t - lo)] = y[0] * s0;
                    row0[2 * (t - lo) + 1] = y[1] * s0;
                    row1[2 * (t - lo)] = y[2] * s1;
                    row1[2 * (t - lo) + 1] = y[3] * s1;
                }
                if (kept)
                {
                    kept[4 * t] = y[0] * k0;
                    kept[4 * t + 1] = y[1] * k0;
                    kept[4 * t + 2] = y[2] * k1;
                    kept[4 * t + 3] = y[3] * k1;
                }
#endif
            }
        }
    }
}

// The mix's time shift in this frame: the filters' prediction above 1 kHz (filterParts) against
// the mix, on a grid of an eighth of a sample within 8 samples, the best refined by a parabola;
// taken only where it matches the mix clearly better than no shift (a mix with no flutter keeps 0
// rather than noise).
double Estimator::findShift (const float* mix, int half)
{
    const int lo = shiftLo_[half], hi = validEnd_[half], ns = hi - lo;
    if (ns <= 0)
        return 0.0;
    // the mix against the prediction, both sides: y conj (p), kept as (Re, -Im) so that each
    // shift's match is one plain product with its turns
    grow (corr_, z (ns) * 2);
    bool any = false;
    for (int t = 0; t < ns; ++t)
    {
        const float* y = mix + 4 * (lo + t);
        const float* p = pred_.data () + z (t) * 4;
        const float cr = y[0] * p[0] + y[1] * p[1] + y[2] * p[2] + y[3] * p[3];
        const float ci = y[1] * p[0] - y[0] * p[1] + y[3] * p[2] - y[2] * p[3];
        corr_[z (t) * 2] = cr;
        corr_[z (t) * 2 + 1] = -ci;
        any = any || cr != 0.0f || ci != 0.0f;
    }
    if (!any)
        return 0.0;
    const int len = 2 * ns;
    double sc[kTaus];
    int best = 0;
    for (int k = 0; k < kTaus; ++k)
    {
        const float* e = shiftE_[half].data () + z (k) * z (len);
        const float* c = corr_.data ();
        double s = 0.0;
        int j = 0;
#if MIXDOME_EST_SSE2
        __m128 s0 = _mm_setzero_ps (), s1 = s0, s2 = s0, s3 = s0;
        for (; j + 16 <= len; j += 16)
        {
            s0 = _mm_add_ps (s0, _mm_mul_ps (_mm_loadu_ps (e + j), _mm_loadu_ps (c + j)));
            s1 = _mm_add_ps (s1, _mm_mul_ps (_mm_loadu_ps (e + j + 4), _mm_loadu_ps (c + j + 4)));
            s2 = _mm_add_ps (s2, _mm_mul_ps (_mm_loadu_ps (e + j + 8), _mm_loadu_ps (c + j + 8)));
            s3 = _mm_add_ps (s3, _mm_mul_ps (_mm_loadu_ps (e + j + 12), _mm_loadu_ps (c + j + 12)));
        }
        float part[4];
        _mm_storeu_ps (part, _mm_add_ps (_mm_add_ps (s0, s1), _mm_add_ps (s2, s3)));
        s = static_cast<double> (part[0]) + part[1] + part[2] + part[3];
#endif
        for (; j < len; ++j)
            s += static_cast<double> (e[j]) * c[j];
        sc[k] = s;
        if (s > sc[best])
            best = k;
    }
    const double s0 = sc[kTaus / 2];
    if (!(sc[best] > 0.0 && sc[best] - s0 > settings_.shiftMin * sc[best] && best > 0 && best < kTaus - 1))
        return 0.0;
    const double a = sc[best - 1], b = sc[best], c = sc[best + 1], den = a - 2.0 * b + c;
    return -8.0 + 0.125 * best + (den < 0.0 ? 0.5 * (a - c) / den * 0.125 : 0.0);
}

// The fast gain's frame: the mix's row of each side and band into the frames waiting, beside the
// parts' (put there by filterParts), weighted for its age as theirs; the observations' weight.
void Estimator::addFast (int half)
{
    for (int b = 0; b < kBands; ++b)
    {
        const int lo = bandLo_[half][b], hi = bandHi_[half][b];
        cntf_[b] = lambdaFast_ * cntf_[b] + (hi - lo);
        if (hi <= lo)
            continue;
        const float swf = static_cast<float> (std::pow (lambdaFast_, -0.5 * fbFrames_[b]));
        for (int c = 0; c < 2; ++c)
        {
            float* mr = fb_.data () + fbBase_[z (c * kBands + b)] + z (fbLen_[b]);
            for (int t = lo; t < hi; ++t)
            {
                mr[2 * (t - lo)] = swf * mixS_[z (4 * t + 2 * c)];
                mr[2 * (t - lo) + 1] = swf * mixS_[z (4 * t + 2 * c + 1)];
            }
        }
        fbLen_[b] += 2 * (hi - lo);
    }
    for (int b = 0; b < kBands; ++b)
        ++fbFrames_[b];
    // a band's turn, and any band whose frames fill its room
    const int turn = fbTurn_;
    fbTurn_ = (fbTurn_ + 1) % kBands;
    flushFastBand (turn);
    for (int b = 0; b < kBands; ++b)
        if (fbFrames_[b] >= fbMost_)
            flushFastBand (b);
}

void Estimator::addFrame (const float* const* parts, const float* mix, int half, const float* tap)
{
    if (!configured () || mix == nullptr)
        return;
    half = half ? 1 : 0;
    const size_t n = keys_.size (), nb = z (nbCount_);
    lastHalf_ = half;
    lastTap_ = false;
    std::fill (contribRow_.begin (), contribRow_.end (), -1);

    // the parts through their filters (the shift's prediction, the fast gain's rows, each part's
    // sound kept for the detector and the tap), then the mix's shift, undone: each bin turned back
    // by its frequency times the shift
    const bool keep = n > 0 && (settings_.detect || tapOn_);
    if (n > 0 && (settings_.shift || fastOn_ || keep))
        filterParts (parts, half, keep);
    shift_ = (settings_.shift && n > 0) ? findShift (mix, half) : 0.0;
    grow (mixS_, z (binCount_) * 4);
    const int end = validEnd_[half];
    if (shift_ != 0.0)
    {
        const double a0 = 2.0 * kPi * shift_ * slotTurn_[half][0], da = 2.0 * kPi * shift_ * slotTurn_[half][1];
        double cr = std::cos (a0), ci = std::sin (a0);
        const double sr = std::cos (da), si = std::sin (da);
        for (int t = 0; t < end; ++t)
        {
            const float* y = mix + 4 * t;
            float* o = mixS_.data () + 4 * t;
            o[0] = static_cast<float> (y[0] * cr - y[1] * ci);
            o[1] = static_cast<float> (y[0] * ci + y[1] * cr);
            o[2] = static_cast<float> (y[2] * cr - y[3] * ci);
            o[3] = static_cast<float> (y[2] * ci + y[3] * cr);
            const double nr = cr * sr - ci * si;
            ci = cr * si + ci * sr;
            cr = nr;
        }
    }
    else
        std::copy (mix, mix + 4 * end, mixS_.begin ());

    if (keep && settings_.detect)
        detectFrame (half);
    if (keep && tapOn_ && tap != nullptr)
        tapFrame (mix, tap, half);

    if (fastOn_ && n > 0)
        addFast (half);

    // the frame's rows, weighted so that each group's products carry each frame's age in its
    // batch: the mix's two, then each sounding part's left, and its right unless it has been the
    // same signal so far in the group's batch (then the right's row is the left's there)
    const size_t groups = z (groups_);
    for (size_t g = 0; g < groups; ++g)
        grpSw_[g] = static_cast<float> (std::pow (lambda_, -0.5 * grpFrames_[g]));
    // rows[g x stride]: the row in group g (not where skip[g x stride] is the same row)
    auto put = [&] (const int* rows, const int* skip, size_t stride, const float* s, int ch) {
        for (size_t g = 0; g < groups; ++g)
        {
            const int row = rows[g * stride];
            if (skip && skip[g * stride] == row)
                continue;
            const float sw = grpSw_[g];
            for (size_t q = g; q < nb; q += groups)
            {
                const int lo = nbLo_[half][q], hi = nbHi_[half][q];
                float* dst = batch_.data () + batchBase_[q] + z (row) * z (batchCap_[q]) + z (batchLen_[q]);
                for (int t = lo; t < hi; ++t)
                {
                    dst[2 * (t - lo)] = sw * s[4 * t + 2 * ch];
                    dst[2 * (t - lo) + 1] = sw * s[4 * t + 2 * ch + 1];
                }
            }
        }
    };
    const int mixRows[2] = {0, 1};
    put (mixRows, nullptr, 0, mixS_.data (), 0);
    put (mixRows + 1, nullptr, 0, mixS_.data (), 1);
    for (size_t i = 0; i < n; ++i)
    {
        const float* s = parts ? parts[i] : nullptr;
        if (!s)
            continue;
        const bool same = sameChannels (s, binCount_);
        for (size_t g = 0; g < groups; ++g)
        {
            int& rl = rowL_[g * n + i];
            int& rr = rowR_[g * n + i];
            if (rl < 0)
            {
                rl = grpRows_[g]++;
                rr = same ? rl : grpRows_[g]++;
            }
            else if (!same && rr == rl)
            {
                // the right a row of its own from here on, the left's so far
                rr = grpRows_[g]++;
                for (size_t q = g; q < nb; q += groups)
                {
                    const float* from = batch_.data () + batchBase_[q] + z (rl) * z (batchCap_[q]);
                    float* to = batch_.data () + batchBase_[q] + z (rr) * z (batchCap_[q]);
                    std::copy (from, from + batchLen_[q], to);
                }
            }
        }
        put (rowL_.data () + i, nullptr, n, s, 0);
        put (rowR_.data () + i, rowL_.data () + i, n, s, 1);
    }
    for (size_t g = 0; g < groups; ++g)
    {
        const double wj = std::pow (lambda_, -static_cast<double> (grpFrames_[g]));
        for (size_t q = g; q < nb; q += groups)
        {
            const int w = nbHi_[half][q] - nbLo_[half][q];
            batchLen_[q] += 2 * w;
            batchCnt_[q] += wj * w;
        }
        ++grpFrames_[g];
    }
    ++frames_;
    // a group's turn: its frames into its narrow bands' sums
    const int g = turn_;
    turn_ = (turn_ + 1) % groups_;
    flushGroup (g);
}

// The detector's frame: per band, the mix as aligned (mixS_) against the sum of the parts' sound
// kept (contrib_), and with one complex gain shared by all; per part, what a gain of its own
// explains of what is left beyond chance (the Python reference's detector_stats).
void Estimator::detectFrame (int half)
{
    const size_t rowLen = z (binCount_) * 4;
    const int ns = static_cast<int> (sounding_.size ());
    grow (predAll_, rowLen);
    std::fill (predAll_.begin (), predAll_.begin () + static_cast<std::ptrdiff_t> (rowLen), 0.0f);
    for (int r = 0; r < ns; ++r)
    {
        const float* c = contrib_.data () + z (r) * rowLen;
        for (size_t k = 0; k < rowLen; ++k)
            predAll_[k] += c[k];
    }
    std::fill (detPart_.begin (), detPart_.end (), 0.0);
    std::fill (detOwn_.begin (), detOwn_.end (), 0.0);
    // the check's next frame, for every part (a silent one's is empty)
    const size_t span = z (std::max (1, static_cast<int> (std::lround (settings_.checkSeconds * fps_))));
    for (Checked& k : checked_)
    {
        if (k.frame.size () != span)
        {
            k.frame.assign (span, {0.0, 0.0, 0.0, 0.0});
            k.at = 0;
        }
        else
            k.at = (k.at + 1) % span;
        k.frame[k.at] = {0.0, 0.0, 0.0, 0.0};
    }
    double band[kBands][4] = {};
    for (int b = 0; b < kBands; ++b)
    {
        const int lo = bandLo_[half][b], hi = bandHi_[half][b];
        if (hi <= lo)
            continue;
        double e0 = 0.0, pp = 0.0, prr = 0.0, pri = 0.0, y2 = 0.0;
        for (int t = lo; t < hi; ++t)
        {
            const float* y = mixS_.data () + 4 * t;
            const float* p = predAll_.data () + 4 * t;
            for (int c = 0; c < 2; ++c)
            {
                const double yr = y[2 * c], yi = y[2 * c + 1], pr = p[2 * c], pi = p[2 * c + 1];
                const double rr = yr - pr, ri = yi - pi;
                e0 += rr * rr + ri * ri;
                pp += pr * pr + pi * pi;
                y2 += yr * yr + yi * yi;
                prr += pr * rr + pi * ri;
                pri += pr * ri - pi * rr;
            }
        }
        const double chance = e0 / (2.0 * (hi - lo));
        band[b][0] = e0;
        band[b][1] = e0 - (pp > 0.0 ? (prr * prr + pri * pri) / pp : 0.0);
        band[b][2] = y2;
        band[b][3] = chance;
        for (int r = 0; r < ns; ++r)
        {
            const float* cr = contrib_.data () + z (r) * rowLen;
            double own = 0.0, dr = 0.0, di = 0.0;
            for (int t = lo; t < hi; ++t)
            {
                const float* y = mixS_.data () + 4 * t;
                const float* p = predAll_.data () + 4 * t;
                const float* q = cr + 4 * t;
                for (int c = 0; c < 2; ++c)
                {
                    const double qr = q[2 * c], qi = q[2 * c + 1];
                    const double rr = static_cast<double> (y[2 * c]) - p[2 * c], ri = static_cast<double> (y[2 * c + 1]) - p[2 * c + 1];
                    own += qr * qr + qi * qi;
                    dr += qr * rr + qi * ri;
                    di += qr * ri - qi * rr;
                }
            }
            if (own > 0.0)
            {
                const size_t i = z (sounding_[z (r)]);
                const double more = (dr * dr + di * di) / own - chance, w = kBandLoud[b];
                detPart_[i] += more;
                detOwn_[i] += own;
                std::array<double, 4>& k = checked_[i].frame[checked_[i].at];
                k[0] += w * dr;
                k[1] += w * own;
                k[2] += w * w * own * chance;
                k[3] += w * more;
            }
        }
    }
    detector_.frame (band, detPart_.data (), detOwn_.data ());
}

// The tap's frame (the Stage's own mix, not the shift undone: the transfer is the same in power),
// and each sounding part's sound carried through its transfer: per sent bin, the powers of its
// sides after and their cross.
void Estimator::tapFrame (const float* mix, const float* tap, int half)
{
    tap_.frame (mix, tap, half);
    const size_t rowLen = z (binCount_) * 4, outLen = z (binCount_) * 3;
    const int ns = static_cast<int> (sounding_.size ());
    grow (after_, z (ns) * outLen);
    const int* tb = tap_.bandOf (half);
    const float* shape = tap_.shape (half);
    const int end = validEnd_[half];
    for (int r = 0; r < ns; ++r)
    {
        const float* c = contrib_.data () + z (r) * rowLen;
        float* o = after_.data () + z (r) * outLen;
        std::fill (o, o + outLen, 0.0f);
        for (int t = 0; t < end; ++t)
        {
            const float* x = c + 4 * t;
            double ar = x[0], ai = x[1], br = x[2], bi = x[3];
            if (tb[t] >= 0)
            {
                const double* m = tap_.transfer (tb[t]);
                const double lr = m[0] * ar - m[1] * ai + m[2] * br - m[3] * bi;
                const double li = m[0] * ai + m[1] * ar + m[2] * bi + m[3] * br;
                const double rr = m[4] * ar - m[5] * ai + m[6] * br - m[7] * bi;
                const double ri = m[4] * ai + m[5] * ar + m[6] * bi + m[7] * br;
                const float* h = shape + 4 * t;
                ar = h[0] * lr - h[1] * li;
                ai = h[0] * li + h[1] * lr;
                br = h[2] * rr - h[3] * ri;
                bi = h[2] * ri + h[3] * rr;
            }
            o[3 * t] = static_cast<float> (ar * ar + ai * ai);
            o[3 * t + 1] = static_cast<float> (br * br + bi * bi);
            o[3 * t + 2] = static_cast<float> (ar * br + ai * bi);
        }
    }
    lastTap_ = true;
}

void Estimator::setTap (bool on) noexcept
{
    if (on == tapOn_)
        return;
    tapOn_ = on;
    tap_.reset ();
    lastTap_ = false;
}

const float* Estimator::contribution (int i) const noexcept
{
    if (i < 0 || z (i) >= contribRow_.size () || contribRow_[z (i)] < 0)
        return nullptr;
    return contrib_.data () + z (contribRow_[z (i)]) * z (binCount_) * 4;
}

const float* Estimator::after (int i) const noexcept
{
    if (!lastTap_ || i < 0 || z (i) >= contribRow_.size () || contribRow_[z (i)] < 0)
        return nullptr;
    return after_.data () + z (contribRow_[z (i)]) * z (binCount_) * 3;
}

// Every group's frames waiting into the sums (a part come or gone).
void Estimator::flushBatch ()
{
    flushFast ();
    for (int g = 0; g < groups_; ++g)
        flushGroup (g);
}

// A group's frames waiting into its narrow bands' sums: per narrow band, the products of every
// pair of rows (each frame weighted by its age), the old sums forgotten by the frames' count, both
// at once.
bool Estimator::flushGroup (int g)
{
    const size_t gi = z (g), groups = z (groups_);
    const int nf = grpFrames_[gi];
    if (nf == 0)
        return false;
    const size_t n = keys_.size (), d = 2 * n, nb = z (nbCount_), pk = packedSize ();
    const double lnd = std::pow (lambda_, nf), s = std::pow (lambda_, nf - 1);
    const float ln = static_cast<float> (lnd);
    int* rowL = rowL_.data () + gi * n;
    int* rowR = rowR_.data () + gi * n;
    for (size_t i = 0; i < n; ++i)
    {
        rowOfCol_[2 * i] = rowL[i];
        rowOfCol_[2 * i + 1] = rowR[i];
    }
    const int rows = (grpRows_[gi] + 1) & ~1; // the padding row is empty
    const size_t zero = z (rows) * z (rows);
    grow (dotsRe_, zero + 1);
    grow (dotsIm_, zero + 1);
    dotsRe_[zero] = dotsIm_[zero] = 0.0f;
    const float* dre = dotsRe_.data ();
    const float* dim = dotsIm_.data ();
    // each packed entry's product: the same places in every narrow band
    if (rows != foldRows_ || foldCols_ != rowOfCol_)
    {
        grow (foldAt_, pk);
        grow (foldNeg_, pk);
        for (size_t r = 0; r < d; ++r)
        {
            const int ra = rowOfCol_[r];
            const size_t from = 2 * (r / 2), at = rowAt (r);
            for (size_t c = 0; c < d - from; ++c)
            {
                const int rb = rowOfCol_[from + c];
                size_t place = zero;
                int neg = 0;
                if (ra >= 0 && rb >= 0)
                {
                    place = ra <= rb ? z (ra) * z (rows) + z (rb) : z (rb) * z (rows) + z (ra);
                    neg = ra <= rb ? 0 : static_cast<int> (0x80000000u);
                }
                foldAt_[at + c] = static_cast<int> (place);
                foldNeg_[at + c] = neg;
            }
        }
        foldCols_ = rowOfCol_;
        foldRows_ = rows;
    }
    auto dot = [&] (int a, int b, double& x, double& y) {
        if (a <= b)
        {
            x = dre[z (a) * z (rows) + z (b)];
            y = dim[z (a) * z (rows) + z (b)];
        }
        else
        {
            x = dre[z (b) * z (rows) + z (a)];
            y = -dim[z (b) * z (rows) + z (a)];
        }
    };
    for (size_t q = gi; q < nb; q += groups)
    {
        const int len = (batchLen_[q] + 7) & ~7, cap = batchCap_[q];
        float* y = batch_.data () + batchBase_[q];
        if (len > 0)
        {
            scoreBand (q, y, cap, len, lnd);
            herm_ (y, rows, cap, len, dotsRe_.data (), dotsIm_.data ());
        }
        float* re = are_.data () + q * pk;
        float* im = aim_.data () + q * pk;
        if (len > 0)
            fold_ (re, im, static_cast<int> (pk), dre, dim, foldAt_.data (), foldNeg_.data (), ln, s);
        else
            for (size_t k = 0; k < pk; ++k)
            {
                re[k] *= ln;
                im[k] *= ln;
            }
        for (size_t c = 0; c < 2; ++c)
        {
            double* v = v_.data () + (c * nb + q) * d * 2;
            for (size_t m = 0; m < d; ++m)
            {
                v[2 * m] *= lnd;
                v[2 * m + 1] *= lnd;
                const int rb = len > 0 ? rowOfCol_[m] : -1;
                if (rb >= 0)
                {
                    double x, w;
                    dot (rb, static_cast<int> (c), x, w); // sum of conj (x_m) y_c
                    v[2 * m] += s * x;
                    v[2 * m + 1] += s * w;
                }
            }
            yy_[c * nb + q] = lnd * yy_[c * nb + q] + (len > 0 ? s * dre[c * z (rows) + c] : 0.0);
        }
        cnt_[q] = lnd * cnt_[q] + s * batchCnt_[q];
        // the rows emptied for the next batch
        if (len > 0)
            for (int r = 0; r < grpRows_[gi]; ++r)
                std::fill (y + z (r) * z (cap), y + z (r) * z (cap) + z (len), 0.0f);
        batchLen_[q] = 0;
        batchCnt_[q] = 0.0;
    }
    std::fill (rowL, rowL + n, -1);
    std::fill (rowR, rowR + n, -1);
    grpRows_[gi] = 2;
    grpFrames_[gi] = 0;
    return true;
}

void Estimator::scoreBand (size_t q, const float* y, int cap, int len, double keep)
{
    const size_t d = dim (), nb = z (nbCount_), count = z (len);
    grow (leftShape_, count);
    grow (leftFree_, count);
    for (size_t c = 0; c < 2; ++c)
    {
        const double* hs = shape_.data () + (c * nb + q) * d * 2;
        const double* hf = free_.data () + (c * nb + q) * d * 2;
        const float* m = y + c * z (cap);
        std::copy (m, m + count, leftShape_.begin ());
        std::copy (m, m + count, leftFree_.begin ());
        for (size_t k = 0; k < d; ++k)
        {
            if (rowOfCol_[k] < 0)
                continue;
            const float a[2] = {static_cast<float> (hs[2 * k]), static_cast<float> (hs[2 * k + 1])};
            const float b[2] = {static_cast<float> (hf[2 * k]), static_cast<float> (hf[2 * k + 1])};
            less_ (leftShape_.data (), leftFree_.data (), y + z (rowOfCol_[k]) * z (cap), len, a, b);
        }
        double e[3];
        left_ (leftShape_.data (), leftFree_.data (), len, e);
        double* u = unseen_.data () + (c * nb + q) * 3;
        for (int v = 0; v < 3; ++v)
            u[v] = keep * u[v] + e[v];
    }
}

// The mix a of the two that has left least: |shape's + a (free's - shape's)|^2 at its least, over the
// band's narrow bands and both sides.
double Estimator::freeShare (int b) const noexcept
{
    const size_t nb = z (nbCount_);
    double e[3] = {0.0, 0.0, 0.0};
    for (size_t q = 0; q < nb; ++q)
        if (nbBand_[q] == b)
            for (size_t c = 0; c < 2; ++c)
                for (size_t v = 0; v < 3; ++v)
                    e[v] += unseen_[(c * nb + q) * 3 + v];
    const double den = e[0] + e[1] - 2.0 * e[2];
    return den > 0.0 ? std::clamp ((e[0] - e[2]) / den, 0.0, 1.0) : 0.0;
}

// The chance error of each part's level in side c, band b: what the answer in use leaves of sound it
// has not seen, spread over the band's readings, times the inverse of the parts' Gram (on columns
// scaled to unit power, its diagonal: how much of a part's error the others can take up).
void Estimator::chanceBand (int c, int b, const double* gram, int m)
{
    if (m == 0)
        return;
    const size_t nb = z (nbCount_), mm = z (m);
    const double a = freeShare (b);
    double left = 0.0, count = 0.0;
    for (size_t q = 0; q < nb; ++q)
        if (nbBand_[q] == b)
        {
            const double* e = unseen_.data () + (z (c) * nb + q) * 3;
            left += (1.0 - a) * (1.0 - a) * e[0] + a * a * e[1] + 2.0 * a * (1.0 - a) * e[2];
            count += cnt_[q];
        }
    grow (chol_, mm * mm);
    grow (inv_, mm * mm);
    grow (invRow_, mm);
    grow (d_, mm);
    for (size_t r = 0; r < mm; ++r)
    {
        d_[r] = std::sqrt (std::max (gram[r * mm + r], 0.0));
        invRow_[r] = 0.0;
    }
    // the Cholesky L, row by row, and L's inverse beside it: the sums of its columns' squares are the
    // diagonal wanted
    for (size_t r = 0; r < mm; ++r)
    {
        double* l = chol_.data () + r * mm;
        for (size_t s = 0; s <= r; ++s)
        {
            double v = r == s ? 1.0 + 1e-6 : (d_[r] > 0.0 && d_[s] > 0.0 ? gram[r * mm + s] / (d_[r] * d_[s]) : 0.0);
            v -= ddot_ (l, chol_.data () + s * mm, static_cast<int> (s));
            l[s] = r == s ? std::sqrt (std::max (v, 1e-12)) : v / chol_[s * mm + s];
        }
        double* x = inv_.data () + r * mm;
        std::fill (x, x + r, 0.0);
        for (size_t k = 0; k < r; ++k)
        {
            const double f = l[k];
            const double* w = inv_.data () + k * mm;
            for (size_t j = 0; j <= k; ++j)
                x[j] -= f * w[j];
        }
        const double inv = 1.0 / l[r];
        for (size_t j = 0; j < r; ++j)
        {
            x[j] *= inv;
            invRow_[j] += x[j] * x[j];
        }
        x[r] = inv;
        invRow_[r] += inv * inv;
    }
    for (size_t r = 0; r < mm; ++r)
    {
        if (!(d_[r] > 0.0))
            continue;
        const size_t i = z (idx_[r]);
        const double level = workG_[r] * d_[r]; // in the mix's amplitude
        const double err = std::sqrt (std::max (left, 0.0) * invRow_[r] / std::max (count, 1.0));
        levelAcc_[i] += kBandLoud[b] * level * level;
        chanceAcc_[i] += kBandLoud[b] * (2.0 * level * err + err * err);
    }
}

Estimator::Check Estimator::check (int i) const noexcept
{
    Check out;
    if (i < 0 || z (i) >= checked_.size ())
        return out;
    const Checked& k = checked_[z (i)];
    double s[4] = {0.0, 0.0, 0.0, 0.0};
    for (const auto& f : k.frame)
        for (size_t v = 0; v < 4; ++v)
            s[v] += f[v];
    if (!k.solved || !(s[1] > 0.0))
        return out;
    constexpr double kDb = 8.685889638065037; // dB of a small share of an amplitude
    out.ready = true;
    out.off = std::fabs (20.0 * std::log10 (std::max (1.0 + s[0] / s[1], 1e-3)));
    out.spread = kDb * std::sqrt (s[2]) / s[1];
    out.move = kDb * std::sqrt (std::max (s[3], 0.0) / s[1]);
    out.chance = k.chance;
    out.apart = k.apart;
    return out;
}

void Estimator::bandGram (int b, const double* w, double* m) const
{
    const size_t d = dim (), pk = packedSize ();
    for (size_t r = 0; r < d; ++r)
        std::fill (m + r * d + 2 * (r / 2), m + r * d + d, 0.0);
    for (int q = 0; q < nbCount_; ++q)
    {
        if (nbBand_[z (q)] != b)
            continue;
        const double wq = w ? w[q] : 1.0;
        const float* re = are_.data () + z (q) * pk;
        for (size_t r = 0; r < d; ++r)
        {
            const size_t from = 2 * (r / 2);
            const float* pr = re + rowAt (r);
            double* mr = m + r * d + from;
            for (size_t c = 0; c < d - from; ++c)
                mr[c] += wq * pr[c];
        }
    }
}

double Estimator::quad (int q, const double* x, const int* cols, size_t m) const noexcept
{
    const size_t pk = packedSize ();
    const float* re = are_.data () + z (q) * pk;
    const float* im = aim_.data () + z (q) * pk;
    double s = 0.0, off = 0.0;
    for (size_t a = 0; a < m; ++a)
    {
        const double xar = x[2 * a], xai = x[2 * a + 1];
        if (xar == 0.0 && xai == 0.0)
            continue;
        const size_t ca = z (cols[a]), base = rowAt (ca) - 2 * (ca / 2);
        s += (xar * xar + xai * xai) * re[base + ca];
        double tr = 0.0, ti = 0.0; // sum over b > a of A_ab x_b
        for (size_t b = a + 1; b < m; ++b)
        {
            const double xbr = x[2 * b], xbi = x[2 * b + 1];
            const size_t k = base + z (cols[b]);
            const double ar = re[k], ai = im[k];
            tr += ar * xbr - ai * xbi;
            ti += ar * xbi + ai * xbr;
        }
        off += xar * tr + xai * ti; // Re conj (x_a) (A x)_a
    }
    return s + 2.0 * off;
}

void Estimator::regularised (double* m, const double* v, int n, const double* g0, const double* gp, double* g, double wAdd, bool cap)
{
    grow (d_, z (n));
    grow (okIdx_, z (n));
    int p = 0;
    double mean = 0.0;
    for (int k = 0; k < n; ++k)
    {
        const double dk = std::sqrt (std::max (m[z (k) * z (n) + z (k)], 0.0));
        d_[z (k)] = dk;
        if (dk > 0.0)
        {
            okIdx_[z (p++)] = k;
            mean += dk * dk;
        }
    }
    for (int k = 0; k < n; ++k)
        g[k] = gp[k]; // a column with no data keeps its prior (its own level, the Own layer)
    if (p == 0)
    {
        if (cap)
            for (int k = 0; k < n; ++k)
                g[k] = std::min (g[k], gainMax_);
        return;
    }
    mean /= p;
    grow (sub_, z (p) * z (p));
    grow (subVec_, z (p));
    grow (h0_, z (p));
    for (int r = 0; r < p; ++r)
    {
        const int kr = okIdx_[z (r)];
        const double dr = d_[z (kr)];
        const double w = settings_.muPrior * mean / std::max (dr * dr, 1e-300 * mean + 1e-300) + wAdd;
        const double* mr = m + z (kr) * z (n);
        double* sr = sub_.data () + z (r) * z (p);
        for (int c = 0; c < p; ++c)
        {
            const int kc = okIdx_[z (c)];
            sr[c] = mr[kc] / (dr * d_[z (kc)]);
        }
        sr[r] += settings_.mu + w;
        subVec_[z (r)] = v[kr] / dr + settings_.mu * g0[kr] * dr + w * gp[kr] * dr;
        h0_[z (r)] = std::max (g0[kr] * dr, 0.0);
    }
    Nnls::solve (sub_.data (), subVec_.data (), p, h0_.data (), ws_);
    for (int r = 0; r < p; ++r)
    {
        const int kr = okIdx_[z (r)];
        g[kr] = h0_[z (r)] / d_[z (kr)];
    }
    if (cap)
        for (int k = 0; k < n; ++k)
            g[k] = std::min (g[k], gainMax_);
}

void Estimator::explain (const double* m, int n, int j, const std::vector<int>& others, double& r2, int& members)
{
    r2 = 0.0;
    members = 0;
    auto dOf = [&] (int k) { return std::sqrt (std::max (m[z (k) * z (n) + z (k)], 0.0)); };
    const double dj = dOf (j);
    if (dj <= 0.0)
        return;
    grow (okIdx_, z (n));
    int p = 0;
    for (int k : others)
        if (dOf (k) > 0.0)
            okIdx_[z (p++)] = k;
    if (p == 0)
        return;
    grow (sub_, z (p) * z (p));
    grow (subVec_, z (p));
    grow (h0_, z (p));
    grow (d_, z (p));
    for (int r = 0; r < p; ++r)
        d_[z (r)] = dOf (okIdx_[z (r)]);
    for (int r = 0; r < p; ++r)
    {
        const int kr = okIdx_[z (r)];
        const double* mr = m + z (kr) * z (n);
        double* sr = sub_.data () + z (r) * z (p);
        for (int c = 0; c < p; ++c)
            sr[c] = mr[okIdx_[z (c)]] / (d_[z (r)] * d_[z (c)]);
        sr[r] += 1e-9;
        subVec_[z (r)] = mr[j] / d_[z (r)] / dj;
        h0_[z (r)] = 0.0;
    }
    Nnls::solve (sub_.data (), subVec_.data (), p, h0_.data (), ws_);
    double lin = 0.0, quadSum = 0.0, energy = 0.0;
    for (int r = 0; r < p; ++r)
    {
        const double hr = h0_[z (r)];
        lin += hr * subVec_[z (r)];
        double row = 0.0;
        for (int c = 0; c < p; ++c)
            row += sub_[z (r) * z (p) + z (c)] * h0_[z (c)];
        quadSum += hr * row;
        energy += hr * hr;
    }
    r2 = 2.0 * lin - quadSum;
    energy = std::max (energy, 1e-300);
    for (int r = 0; r < p; ++r)
        if (h0_[z (r)] * h0_[z (r)] / energy >= 0.05)
            ++members;
}

// The look for buses, the reference's _bus_sticky: a part is a bus when, on each side, the others not
// yet found explain it with non-negative weights per band to R squared at least busR2 (averaged
// over the bands by its energy), at least two of them carrying 5 % or more on the Gram pooled
// over the bands. The best explained is taken first; once a bus, always a bus.
void Estimator::lookForBus (int j)
{
    const size_t n = keys_.size ();
    busR2_[z (j)] = -1.0;
    if (found_[z (j)] || userBus_[z (j)] || userPart_[z (j)])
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
            e[b] = blocks_[z (c * kBands + b)][z (j) * n + z (j)];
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
            explain (blocks_[z (c * kBands + b)].data (), static_cast<int> (n), j, others_, r2, mem);
            rsum += e[b] * r2;
            left -= e[b];
            if (rsum + std::max (left, 0.0) * (1.0 + 1e-9) < settings_.busR2 * esum)
                return;
        }
        if (rsum < settings_.busR2 * esum)
            return;
        double pr2;
        int mem;
        explain (blocks_[z (2 * kBands + c)].data (), static_cast<int> (n), j, others_, pr2, mem);
        r2min = std::min (r2min, rsum / esum);
        memMin = std::min (memMin, mem);
    }
    if (r2min >= settings_.busR2 && memMin >= 2)
        busR2_[z (j)] = r2min;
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
        const double rx = busR2_[z (x)], ry = busR2_[z (y)];
        return rx != ry ? rx > ry : x > y;
    });
    for (int j : busCandidates_)
    {
        lookForBus (j); // again, with the buses found meanwhile no longer explaining
        if (busR2_[z (j)] >= 0.0)
            found_[z (j)] = 1;
    }
}

// The solve's start: who is in it, the mono parts, the shared path from the last gains, and the
// Gram with the path divided out, pooled over the bands, for the gains' pooled solve.
void Estimator::prepareSolve ()
{
    const size_t n = keys_.size (), d = 2 * n, nb = z (nbCount_), pk = packedSize ();
    for (size_t i = 0; i < n; ++i)
        keep_[i] = (found_[i] || userBus_[i]) ? 0 : 1;
    // mono: on the Gram summed over every narrow band
    for (size_t i = 0; i < n; ++i)
    {
        double aL = 0.0, aR = 0.0, aC = 0.0;
        const size_t l = at (2 * i, 2 * i), c = at (2 * i, 2 * i + 1), r = at (2 * i + 1, 2 * i + 1);
        for (size_t q = 0; q < nb; ++q)
        {
            aL += are_[q * pk + l];
            aC += are_[q * pk + c];
            aR += are_[q * pk + r];
        }
        mono_[i] = (aC > 0.0 && aC * aC >= (1.0 - 1e-6) * aL * aR) ? 1 : 0;
    }

    levelAcc_.assign (n, 0.0);
    chanceAcc_.assign (n, 0.0);
    shapeAcc_.assign (n, 0.0);
    usedAcc_.assign (n, 0.0);

    // the path per side and narrow band: the mix against the parts through the last gains, over
    // their power through them (where that power is not next to nothing, else as it was)
    grow (cd_, 2 * nb * 3);
    for (size_t c = 0; c < 2; ++c)
    {
        double maxDen = 0.0;
        for (size_t q = 0; q < nb; ++q)
        {
            const std::vector<double>& gq = g_[c * kBands + z (nbBand_[q])];
            const double* v = v_.data () + (c * nb + q) * d * 2;
            const float* re = are_.data () + q * pk;
            double nr = 0.0, ni = 0.0, den = 0.0;
            for (size_t a = 0; a < d; ++a)
            {
                const double ga = gq[a];
                if (ga == 0.0)
                    continue;
                nr += ga * v[2 * a];
                ni += ga * v[2 * a + 1];
                const size_t base = rowAt (a) - 2 * (a / 2);
                den += ga * ga * re[base + a];
                double row = 0.0;
                for (size_t b = a + 1; b < d; ++b)
                    if (gq[b] != 0.0)
                        row += gq[b] * re[base + b];
                den += 2.0 * ga * row;
            }
            double* t = cd_.data () + (c * nb + q) * 3;
            t[0] = nr;
            t[1] = ni;
            t[2] = den;
            maxDen = std::max (maxDen, den);
        }
        for (size_t q = 0; q < nb; ++q)
        {
            const double* t = cd_.data () + (c * nb + q) * 3;
            if (t[2] > 1e-12 * std::max (maxDen, 1e-300))
            {
                tp_[(c * nb + q) * 2] = t[0] / t[2];
                tp_[(c * nb + q) * 2 + 1] = t[1] / t[2];
            }
        }
    }
    for (size_t q = 0; q < nb; ++q)
    {
        const double* t0 = tp_.data () + q * 2;
        const double* t1 = tp_.data () + (nb + q) * 2;
        a2_[q] = 0.5 * (t0[0] * t0[0] + t0[1] * t0[1] + t1[0] * t1[0] + t1[1] * t1[1]);
    }
    // the band vectors against the mix with the path divided out
    for (size_t c = 0; c < 2; ++c)
        for (int b = 0; b < kBands; ++b)
            vr_[c * kBands + z (b)].assign (d, 0.0);
    for (size_t c = 0; c < 2; ++c)
        for (size_t q = 0; q < nb; ++q)
        {
            const double* t = tp_.data () + (c * nb + q) * 2;
            const double sc = a2_[q] / std::max (t[0] * t[0] + t[1] * t[1], 1e-300);
            const double* v = v_.data () + (c * nb + q) * d * 2;
            std::vector<double>& vr = vr_[c * kBands + z (nbBand_[q])];
            for (size_t m = 0; m < d; ++m)
                vr[m] += (t[0] * v[2 * m] + t[1] * v[2 * m + 1]) * sc;
        }
    // pooled over the bands
    grow (pooled_, d * d);
    std::fill (pooled_.begin (), pooled_.begin () + static_cast<std::ptrdiff_t> (d * d), 0.0);
    for (size_t q = 0; q < nb; ++q)
    {
        const double w = a2_[q];
        const float* re = are_.data () + q * pk;
        for (size_t r = 0; r < d; ++r)
        {
            const size_t from = 2 * (r / 2);
            const float* pr = re + rowAt (r);
            double* mr = pooled_.data () + r * d + from;
            for (size_t c = 0; c < d - from; ++c)
                mr[c] += w * pr[c];
        }
    }
    for (size_t r = 2; r < d; ++r) // the blocks not kept: the matrix is symmetric
        for (size_t c = 0; c < (r & ~size_t {1}); ++c)
            pooled_[r * d + c] = pooled_[c * d + r];
    for (size_t c = 0; c < 2; ++c)
    {
        grow (pooledVec_[c], d);
        std::fill (pooledVec_[c].begin (), pooledVec_[c].begin () + static_cast<std::ptrdiff_t> (d), 0.0);
        for (int b = 0; b < kBands; ++b)
            for (size_t k = 0; k < d; ++k)
                pooledVec_[c][k] += vr_[c * kBands + z (b)][k];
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
    grow (work_, z (m) * z (m));
    grow (workVec_, z (m));
    grow (workG0_, z (m));
    grow (workGp_, z (m));
    grow (workG_, z (m));
    for (int r = 0; r < m; ++r)
    {
        const int x = cols_[z (r)];
        const size_t part = z (x / 2);
        for (int s = 0; s < m; ++s)
            work_[z (r) * z (m) + z (s)] = pooled_[z (x) * d + z (cols_[z (s)])];
        workVec_[z (r)] = pooledVec_[c][z (x)];
        if (mono_[part])
        {
            workG0_[z (r)] = gw[2 * part] + gw[2 * part + 1]; // its left column carries both
            workGp_[z (r)] = 1.0;
        }
        else
        {
            workG0_[z (r)] = gw[z (x)];
            workGp_[z (r)] = (x % 2 == c) ? 1.0 : 0.0;
        }
    }
    regularised (work_.data (), workVec_.data (), m, workG0_.data (), workGp_.data (), workG_.data ());
    std::fill (gw.begin (), gw.end (), 0.0);
    for (int r = 0; r < m; ++r)
        gw[z (cols_[z (r)])] = workG_[z (r)];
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
            own = gw[2 * i + z (c)];
            other = gw[2 * i + 1 - z (c)];
        }
        const double top = std::max (own, other);
        al_[c][i] = top > 0.0 ? own / top : 1.0;
        be_[c][i] = top > 0.0 ? other / top : 0.0;
        if (keep_[i])
            idx_.push_back (static_cast<int> (i));
    }
}

// Side c, band b: one column per part, its mix of its two channels, and its gain; on the band's
// Gram with the path divided out, started from the last gains seen through the new mix.
void Estimator::solveBand (int c, int b)
{
    const size_t d = dim ();
    const int m = static_cast<int> (idx_.size ());
    const size_t sb = z (c * kBands + b);
    grow (bandM_, d * d);
    bandGram (b, a2_.data (), bandM_.data ());
    const double* gram = bandM_.data ();
    const std::vector<double>& vec = vr_[sb];
    std::vector<double>& g = g_[sb];
    grow (work_, z (m) * z (m));
    grow (workVec_, z (m));
    grow (workG0_, z (m));
    grow (workGp_, z (m));
    grow (workG_, z (m));
    // each part's two rows into this side: its own channel (the left for a mono part), the other
    auto rowOwn = [&] (size_t i) { return mono_[i] ? 2 * i : 2 * i + z (c); };
    auto rowOther = [&] (size_t i) { return 2 * i + 1 - z (c); };
    for (int p = 0; p < m; ++p)
    {
        const size_t i = z (idx_[z (p)]);
        const size_t ri0 = rowOwn (i), ri1 = rowOther (i);
        const double ai = al_[c][i], bi = mono_[i] ? 0.0 : be_[c][i];
        for (int q = p; q < m; ++q)
        {
            const size_t k = z (idx_[z (q)]);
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
            work_[z (p) * z (m) + z (q)] = x;
            work_[z (q) * z (m) + z (p)] = x;
        }
        workVec_[z (p)] = ai * vec[ri0] + (bi != 0.0 ? bi * vec[ri1] : 0.0);
        workG0_[z (p)] = (ai * g[ri0] + (bi != 0.0 ? bi * g[ri1] : 0.0)) / std::max (ai * ai + bi * bi, 1e-300);
        workGp_[z (p)] = 1.0;
    }
    regularised (work_.data (), workVec_.data (), m, workG0_.data (), workGp_.data (), workG_.data ());
    chanceBand (c, b, work_.data (), m);
    std::fill (g.begin (), g.end (), 0.0);
    for (int p = 0; p < m; ++p)
    {
        const size_t i = z (idx_[z (p)]);
        const double gi = workG_[z (p)];
        g[rowOwn (i)] = al_[c][i] * gi;
        if (!mono_[i])
            g[rowOther (i)] = be_[c][i] * gi;
    }
}

// The path's shape from its new gains, and the filters' solve made ready: who is in it, the sums
// of the powers emptied.
void Estimator::startFilters ()
{
    const size_t n = keys_.size (), d = 2 * n, nb = z (nbCount_);
    for (size_t c = 0; c < 2; ++c)
        for (size_t q = 0; q < nb; ++q)
        {
            const double* t = tp_.data () + (c * nb + q) * 2;
            const std::vector<double>& gq = g_[c * kBands + z (nbBand_[q])];
            double* hp = hp_.data () + (c * nb + q) * d * 2;
            for (size_t m = 0; m < d; ++m)
            {
                hp[2 * m] = t[0] * gq[m];
                hp[2 * m + 1] = t[1] * gq[m];
            }
        }
    hNext_.assign (2 * nb * d * 2, 0.0);
    shapeNext_.assign (2 * nb * d * 2, 0.0);
    freeNext_.assign (2 * nb * d * 2, 0.0);
    gamAcc_.assign (2 * n * kBands * 3, 0.0);
    gamPlain_.assign (2 * n * kBands * 3, 0.0);
    levAcc_.assign (2 * n * kBands, 0.0);
    x2Acc_.assign (n * kBands * 3, 0.0);
    wAcc_.assign (n * kBands, 0.0);
    confNow_ = confWanted_ || solves_ % std::max (1, settings_.confidenceEvery) == 0;
    confWanted_ = false;
    if (confNow_)
    {
        confW_.assign (n, 0.0);
        confAcc_.assign (n, 0.0);
        splitAcc_.assign (n, 0.0);
        pairAcc_.assign (n * n, 0.0);
        unkOf_.assign (d, -1);
    }
    for (int b = 0; b < kBands; ++b)
        plainCount_[b] = 0;
    for (int k = 0; k < 2 * kBands; ++k)
        rfAcc_[k] = yyAcc_[k] = 0.0;
    cols_.clear ();
    for (size_t i = 0; i < n; ++i)
        if (keep_[i])
        {
            cols_.push_back (static_cast<int> (2 * i));
            cols_.push_back (static_cast<int> (2 * i + 1));
        }
}

// Narrow band q's filters: least squares on columns scaled to unit power, both sides on one
// complex Cholesky; each side's answer then taken only as far as the data back it; what they
// leave of the mix; each part's filters into the powers of its band.
void Estimator::solveNarrow (int q)
{
    const size_t n = keys_.size (), d = 2 * n, nb = z (nbCount_), qq = z (q);
    const int m = static_cast<int> (cols_.size ());
    const int b = nbBand_[qq];
    const size_t mm = z (m);
    grow (hs_, 2 * mm * 2);
    grow (hps_, 2 * mm * 2);
    unknowns_ = 0;
    for (size_t a = 0; a < mm && confNow_; ++a)
        unkOf_[z (cols_[a])] = -1;
    for (size_t c = 0; c < 2; ++c)
    {
        const double* hp = hp_.data () + (c * nb + qq) * d * 2;
        for (size_t a = 0; a < mm; ++a)
        {
            const size_t k = z (cols_[a]);
            hps_[(c * mm + a) * 2] = hs_[(c * mm + a) * 2] = hp[2 * k];
            hps_[(c * mm + a) * 2 + 1] = hs_[(c * mm + a) * 2 + 1] = hp[2 * k + 1];
        }
    }
    if (m > 0)
    {
        grow (cd_, mm);
        grow (cw_, mm);
        grow (okIdx_, mm);
        grow (pairOf_, mm);
        for (size_t a = 0; a < mm; ++a)
        {
            double re, im;
            entry (q, z (cols_[a]), z (cols_[a]), re, im);
            cd_[a] = std::sqrt (std::max (re, 0.0));
        }
        // the unknowns: each column with power, but a mono part's two as one. Its two columns are
        // one signal, so the pair's answer is the one column's (the pulls halved, toward the sum of
        // the two targets), split between them by the pulls alone: the same answer, exactly, on a
        // smaller problem. The pull toward the prior counts every column, as before.
        int p = 0, all = 0;
        double mean = 0.0;
        unknowns_ = 0;
        for (size_t a = 0; a < mm; ++a)
        {
            if (!(cd_[a] > 0.0))
                continue;
            ++all;
            mean += cd_[a] * cd_[a];
            const size_t k = z (cols_[a]), part = k / 2;
            const bool pairR = (k % 2 == 1) && mono_[part] && a > 0 && z (cols_[a - 1]) == k - 1 && cd_[a - 1] > 0.0;
            if (pairR)
                continue;
            const bool pairL = (k % 2 == 0) && mono_[part] && a + 1 < mm && z (cols_[a + 1]) == k + 1 && cd_[a + 1] > 0.0;
            okIdx_[z (p)] = static_cast<int> (a);
            pairOf_[z (p)] = pairL ? static_cast<int> (a + 1) : -1;
            ++p;
        }
        unknowns_ = p;
        if (p > 0)
        {
            mean /= all;
            const size_t pp = z (p);
            grow (lre_, pp * pp);
            grow (lim_, pp * pp);
            grow (like_, pp);
            grow (likeOf_, pp);
            std::fill (like_.begin (), like_.begin () + static_cast<std::ptrdiff_t> (pp), 0.0);
            std::fill (likeOf_.begin (), likeOf_.begin () + static_cast<std::ptrdiff_t> (pp), -1);
            for (size_t r = 0; r < pp; ++r)
            {
                const size_t ar = z (okIdx_[r]);
                const double dr = cd_[ar];
                const size_t partR = z (cols_[ar]) / 2;
                cw_[r] = settings_.muPrior * mean / std::max (dr * dr, 1e-300 * mean + 1e-300);
                for (size_t s = 0; s <= r; ++s)
                {
                    const size_t as = z (okIdx_[s]);
                    double re, im;
                    entry (q, z (cols_[ar]), z (cols_[as]), re, im);
                    const double sc = 1.0 / (dr * cd_[as]);
                    lre_[r * pp + s] = re * sc;
                    lim_[r * pp + s] = im * sc;
                    // how alike the two columns are (their coherence squared), between parts
                    if (confNow_ && s < r && z (cols_[as]) / 2 != partR)
                    {
                        const double c2 = lre_[r * pp + s] * lre_[r * pp + s] + lim_[r * pp + s] * lim_[r * pp + s];
                        if (c2 > like_[r])
                        {
                            like_[r] = c2;
                            likeOf_[r] = static_cast<int> (s);
                        }
                        if (c2 > like_[s])
                        {
                            like_[s] = c2;
                            likeOf_[s] = static_cast<int> (r);
                        }
                    }
                }
                lre_[r * pp + r] += (pairOf_[r] >= 0 ? 0.5 : 1.0) * (settings_.mu + cw_[r]);
                lim_[r * pp + r] = 0.0;
            }
            // the pull's share of each unknown's answer, (pull) times the diagonal of the inverse:
            // on its own column, and with the column most like it (2x2, both pulled)
            grow (pullAlone_, pp);
            grow (pullWith_, pp);
            for (size_t r = 0; r < pp && confNow_; ++r)
            {
                const double lr = (pairOf_[r] >= 0 ? 0.5 : 1.0) * (settings_.mu + cw_[r]);
                pullAlone_[r] = lr / (1.0 + lr);
                pullWith_[r] = pullAlone_[r];
                if (likeOf_[r] >= 0)
                {
                    const size_t k = z (likeOf_[r]);
                    const double lk = (pairOf_[k] >= 0 ? 0.5 : 1.0) * (settings_.mu + cw_[k]);
                    const double det = (1.0 + lr) * (1.0 + lk) - std::min (like_[r], 1.0);
                    pullWith_[r] = std::clamp (lr * (1.0 + lk) / std::max (det, 1e-300), pullAlone_[r], 1.0);
                }
                const size_t ar = z (okIdx_[r]);
                unkOf_[z (cols_[ar])] = static_cast<int> (r);
                if (pairOf_[r] >= 0)
                    unkOf_[z (cols_[z (pairOf_[r])])] = static_cast<int> (r);
            }
            if (choleskyComplex (lre_.data (), lim_.data (), p, cdot_))
            {
                grow (xs_, 2 * pp);
                for (size_t c = 0; c < 2; ++c)
                {
                    const double* v = v_.data () + (c * nb + qq) * d * 2;
                    const double* h0 = h_.data () + (c * nb + qq) * d * 2;
                    double* hs = hs_.data () + c * mm * 2;
                    const double* hps = hps_.data () + c * mm * 2;
                    // a column's pull, scaled: mu times its last answer plus w times its prior
                    auto pull = [&] (size_t a, double dr, double w, int e) {
                        const size_t k = z (cols_[a]);
                        return (settings_.mu * h0[2 * k + z (e)] + w * hps[2 * a + z (e)]) * dr;
                    };
                    for (size_t r = 0; r < pp; ++r)
                    {
                        const size_t a = z (okIdx_[r]);
                        const size_t k = z (cols_[a]);
                        const double dr = cd_[a], w = cw_[r];
                        if (pairOf_[r] < 0)
                        {
                            xs_[r] = v[2 * k] / dr + pull (a, dr, w, 0);
                            xs_[pp + r] = v[2 * k + 1] / dr + pull (a, dr, w, 1);
                        }
                        else
                        {
                            const size_t a2 = z (pairOf_[r]), k2 = z (cols_[a2]);
                            xs_[r] = 0.5 * (v[2 * k] + v[2 * k2]) / dr + 0.5 * (pull (a, dr, w, 0) + pull (a2, dr, w, 0));
                            xs_[pp + r] = 0.5 * (v[2 * k + 1] + v[2 * k2 + 1]) / dr + 0.5 * (pull (a, dr, w, 1) + pull (a2, dr, w, 1));
                        }
                    }
                    cholSolveComplex (lre_.data (), lim_.data (), p, xs_.data (), xs_.data () + pp);
                    for (size_t r = 0; r < pp; ++r)
                    {
                        const size_t a = z (okIdx_[r]);
                        const double dr = cd_[a];
                        if (pairOf_[r] < 0)
                        {
                            hs[2 * a] = xs_[r] / dr;
                            hs[2 * a + 1] = xs_[pp + r] / dr;
                            continue;
                        }
                        // the sum split: each its own target plus half of what the sum leaves of the two
                        const size_t a2 = z (pairOf_[r]);
                        const double cc = settings_.mu + cw_[r];
                        for (int e = 0; e < 2; ++e)
                        {
                            const double t1 = pull (a, dr, cw_[r], e) / cc, t2 = pull (a2, dr, cw_[r], e) / cc;
                            const double sum = xs_[z (e) * pp + r], rest = 0.5 * (sum - t1 - t2);
                            hs[2 * a + z (e)] = (t1 + rest) / dr;
                            hs[2 * a2 + z (e)] = (t2 + rest) / dr;
                        }
                    }
                    for (size_t a = 0; a < mm; ++a)
                    {
                        const double mag = std::hypot (hs[2 * a], hs[2 * a + 1]);
                        if (!std::isfinite (mag))
                        {
                            // nothing here should make one; if it does, the last answer stands
                            const size_t k = z (cols_[a]);
                            hs[2 * a] = h0[2 * k];
                            hs[2 * a + 1] = h0[2 * k + 1];
                        }
                        else if (mag > gainMax_)
                        {
                            hs[2 * a] *= gainMax_ / mag;
                            hs[2 * a + 1] *= gainMax_ / mag;
                        }
                    }
                }
            }
        }
    }
    // each side: the answer as far as sound not seen backs it, what it leaves of the mix. Its quadratic
    // part on the unknowns of the solve (a mono part's two columns are one signal, so their sum
    // carries both; a column without power adds nothing)
    grow (qCols_, mm);
    grow (qx_, 2 * mm);
    for (int r = 0; r < unknowns_; ++r)
        qCols_[z (r)] = cols_[z (okIdx_[z (r)])];
    for (size_t c = 0; c < 2; ++c)
    {
        const double yy = yy_[c * nb + qq];
        double* hs = hs_.data () + c * mm * 2;
        const double* hps = hps_.data () + c * mm * 2;
        const double* v = v_.data () + (c * nb + qq) * d * 2;
        auto res = [&] (const double* x) {
            double lin = 0.0;
            for (size_t a = 0; a < mm; ++a)
            {
                const size_t k = z (cols_[a]);
                lin += x[2 * a] * v[2 * k] + x[2 * a + 1] * v[2 * k + 1];
            }
            for (int r = 0; r < unknowns_; ++r)
            {
                const size_t a = z (okIdx_[z (r)]);
                qx_[2 * z (r)] = x[2 * a];
                qx_[2 * z (r) + 1] = x[2 * a + 1];
                if (pairOf_[z (r)] >= 0)
                {
                    const size_t a2 = z (pairOf_[z (r)]);
                    qx_[2 * z (r)] += x[2 * a2];
                    qx_[2 * z (r) + 1] += x[2 * a2 + 1];
                }
            }
            return yy - 2.0 * lin + quad (q, qx_.data (), qCols_.data (), z (unknowns_));
        };
        if (m > 0 && yy > 0.0)
        {
            const double alpha = freeShare (b);
            double* shape = shapeNext_.data () + (c * nb + qq) * d * 2;
            double* free = freeNext_.data () + (c * nb + qq) * d * 2;
            for (size_t a = 0; a < mm; ++a)
            {
                const size_t k = z (cols_[a]);
                for (size_t e = 0; e < 2; ++e)
                {
                    shape[2 * k + e] = hps[2 * a + e];
                    free[2 * k + e] = hs[2 * a + e];
                    hs[2 * a + e] = hps[2 * a + e] + alpha * (hs[2 * a + e] - hps[2 * a + e]);
                }
            }
        }
        const double left = m > 0 ? std::max (res (hs), 0.0) : yy;
        double* hq = hNext_.data () + (c * nb + qq) * d * 2;
        for (size_t a = 0; a < mm; ++a)
        {
            const size_t k = z (cols_[a]);
            hq[2 * k] = hs[2 * a];
            hq[2 * k + 1] = hs[2 * a + 1];
        }
        rfAcc_[c * kBands + z (b)] += left;
        yyAcc_[c * kBands + z (b)] += yy;
    }
    // each part's filters into its band's powers, weighted by its own power here
    const double* h0 = hNext_.data () + qq * d * 2;
    const double* h1 = hNext_.data () + (nb + qq) * d * 2;
    const size_t pk = packedSize ();
    for (size_t i = 0; i < n; ++i)
    {
        const double all = are_[qq * pk + at (2 * i, 2 * i)], arr = are_[qq * pk + at (2 * i + 1, 2 * i + 1)];
        const double alr = are_[qq * pk + at (2 * i, 2 * i + 1)], ali = aim_[qq * pk + at (2 * i, 2 * i + 1)];
        const double own = all + arr;
        for (size_t c = 0; c < 2; ++c)
        {
            const double* h = (c ? h1 : h0) + 4 * i;
            const double g00 = h[0] * h[0] + h[1] * h[1], g11 = h[2] * h[2] + h[3] * h[3], g01 = h[0] * h[2] + h[1] * h[3];
            const size_t k = ((c * n + i) * kBands + z (b)) * 3;
            gamAcc_[k] += own * g00;
            gamAcc_[k + 1] += own * g11;
            gamAcc_[k + 2] += own * g01;
            gamPlain_[k] += g00;
            gamPlain_[k + 1] += g11;
            gamPlain_[k + 2] += g01;
            // the part's own sound as this side hears it: h^H A h over the part's own block
            const double cross = g01 * alr - (h[0] * h[3] - h[1] * h[2]) * ali;
            const double heardHere = g00 * all + g11 * arr + 2.0 * cross;
            const double* s = shapeNext_.data () + (c * nb + qq) * d * 2 + 4 * i; // and through the path's shape
            usedAcc_[i] += kBandLoud[b] * heardHere;
            shapeAcc_[i] += kBandLoud[b] * ((s[0] * s[0] + s[1] * s[1]) * all + (s[2] * s[2] + s[3] * s[3]) * arr +
                                            2.0 * ((s[0] * s[2] + s[1] * s[3]) * alr - (s[0] * s[3] - s[1] * s[2]) * ali));
            levAcc_[(c * n + i) * kBands + z (b)] += heardHere;
            // its confidence here: per unknown of its own, the data's share of the answer, its
            // columns weighted by their power; of what it lacks, the share owed to the part most like it
            const int uL = confNow_ ? unkOf_[2 * i] : -1, uR = confNow_ ? unkOf_[2 * i + 1] : -1;
            if (heardHere > 0.0 && (uL >= 0 || uR >= 0))
            {
                double pw = 0.0, with = 0.0, alone = 0.0;
                int like = -1;
                double likeBy = -1.0;
                for (int side2 = 0; side2 < 2; ++side2)
                {
                    const int u = side2 == 0 ? uL : uR;
                    if (u < 0 || (side2 == 1 && uR == uL))
                        continue; // none, or a mono part's one unknown for both
                    const double cw = cd_[z (okIdx_[z (u)])] * cd_[z (okIdx_[z (u)])];
                    pw += cw;
                    with += cw * pullWith_[z (u)];
                    alone += cw * pullAlone_[z (u)];
                    const double by = cw * (pullWith_[z (u)] - pullAlone_[z (u)]);
                    if (likeOf_[z (u)] >= 0 && by > likeBy)
                    {
                        likeBy = by;
                        like = static_cast<int> (z (cols_[z (okIdx_[z (likeOf_[z (u)])])]) / 2);
                    }
                }
                if (pw > 0.0)
                {
                    with /= pw;
                    alone /= pw;
                    confW_[i] += heardHere;
                    confAcc_[i] += heardHere * (1.0 - with);
                    const double doubt = heardHere * (with - alone);
                    splitAcc_[i] += doubt;
                    if (like >= 0)
                        pairAcc_[i * n + z (like)] += doubt;
                }
            }
        }
        const double* a = h0 + 4 * i;
        const double* e = h1 + 4 * i;
        const double x00 = a[0] * e[0] + a[1] * e[1], x11 = a[2] * e[2] + a[3] * e[3];
        const double x01 = (a[0] * e[2] + a[1] * e[3]) + (a[2] * e[0] + a[3] * e[1]);
        const size_t k = (i * kBands + z (b)) * 3;
        x2Acc_[k] += own * x00;
        x2Acc_[k + 1] += own * x11;
        x2Acc_[k + 2] += own * x01;
        wAcc_[i * kBands + z (b)] += own;
    }
    ++plainCount_[b];
}

// The solve's end: the powers per band, the filters in use, how much is explained, the fast gain.
void Estimator::finishSolve ()
{
    const size_t n = keys_.size ();
    for (size_t c = 0; c < 2; ++c)
        for (size_t i = 0; i < n; ++i)
            for (size_t b = 0; b < kBands; ++b)
            {
                const double w = wAcc_[i * kBands + b];
                const size_t k = (c * n + i) * kBands + b;
                if (w > 0.0)
                    for (size_t e = 0; e < 3; ++e)
                        gam_[3 * k + e] = gamAcc_[3 * k + e] / w;
                else if (plainCount_[b] > 0) // a band where the part has had no sound: its filters' plain mean
                    for (size_t e = 0; e < 3; ++e)
                        gam_[3 * k + e] = gamPlain_[3 * k + e] / plainCount_[b];
                // the level: the power its own sound comes out with, per unit of that sound (how
                // the filters split a mono part between its two channels does not move it); where
                // it has had no sound, the filters' plain mean
                if (w > 0.0)
                    lev_[k] = std::max (levAcc_[k] / w, 1e-8);
                else if (plainCount_[b] > 0)
                    lev_[k] = std::max (0.5 * (gamPlain_[3 * k] + gamPlain_[3 * k + 1]) / plainCount_[b], 1e-8);
            }
    for (size_t i = 0; i < n; ++i)
        for (size_t b = 0; b < kBands; ++b)
        {
            const double w = std::max (wAcc_[i * kBands + b], 1e-300);
            for (size_t e = 0; e < 3; ++e)
                x2_[(i * kBands + b) * 3 + e] = x2Acc_[(i * kBands + b) * 3 + e] / w;
        }
    for (size_t i = 0; i < n && confNow_; ++i)
    {
        conf_[i] = split_[i] = 0.0;
        partner_[i] = -1;
        if (!(confW_[i] > 0.0))
            continue;
        conf_[i] = std::clamp (confAcc_[i] / confW_[i], 0.0, 1.0);
        split_[i] = std::clamp (splitAcc_[i] / confW_[i], 0.0, 1.0);
        double most = 0.0;
        for (size_t k = 0; k < n; ++k)
            if (pairAcc_[i * n + k] > most)
            {
                most = pairAcc_[i * n + k];
                partner_[i] = static_cast<int> (k);
            }
    }
    h_.swap (hNext_);
    shape_.swap (shapeNext_);
    free_.swap (freeNext_);
    for (size_t i = 0; i < n; ++i)
    {
        Checked& k = checked_[i];
        k.solved = levelAcc_[i] > 0.0 && shapeAcc_[i] > 0.0 && usedAcc_[i] > 0.0;
        k.chance = k.solved ? 10.0 * std::log10 (1.0 + chanceAcc_[i] / levelAcc_[i]) : 0.0;
        k.apart = k.solved ? std::fabs (10.0 * std::log10 (usedAcc_[i] / shapeAcc_[i])) : 0.0;
    }
    refreshPatterns ();
    double rf = 0.0, yy = 0.0;
    for (int k = 0; k < 2 * kBands; ++k)
    {
        fit_[k] = yyAcc_[k] > 0.0 ? std::clamp (1.0 - rfAcc_[k] / yyAcc_[k], 0.0, 1.0) : 0.0;
        mixPow_[k] = yyAcc_[k];
        rf += rfAcc_[k];
        yy += yyAcc_[k];
    }
    unexplained_ = yy > 0.0 ? std::clamp (rf / yy, 0.0, 1.0) : 0.0;
}

// The fast gain per side and band: each part's level from the short sums, pulled toward its slow
// level, then kept there unless moving it alone explains clearly more than chance. Its start takes
// the parts the whole solve keeps; each side and band then puts its band's frames waiting into
// the short sums and reads them as they stand (frames go on coming between the pieces, and each
// piece is a problem of its own).
bool Estimator::fastStep ()
{
    if (!fastOn_ || !configured ())
    {
        fastPhase_ = 0;
        return false;
    }
    if (fastPhase_ == 0)
    {
        const size_t n = keys_.size ();
        fastKeep_.assign (keep_.begin (), keep_.end ());
        fastIdx_.clear ();
        for (size_t i = 0; i < n; ++i)
            if (fastKeep_[i])
                fastIdx_.push_back (static_cast<int> (i));
        const size_t kk = fastIdx_.size ();
        grow (fastWork_, kk * kk);
        grow (fastVec_, kk);
        grow (fastG0_, kk);
        grow (fastGp_, kk);
        grow (fastG_, kk);
        fastPhase_ = 1;
        return false;
    }
    flushFastBand ((fastPhase_ - 1) % kBands);
    clearSickFast ();
    fastSide (fastPhase_ - 1);
    if (++fastPhase_ <= 2 * kBands)
        return false;
    fastPhase_ = 0;
    ++fastSolves_;
    return true;
}

void Estimator::fastSide (int side)
{
    const size_t n = keys_.size (), sb = z (side), c = sb / kBands, b = sb % kBands, pf = n * (n + 1) / 2;
    const float* g = gz_.data () + sb * pf;
    const double* vz = vz_.data () + sb * n;
    for (size_t i = 0; i < n; ++i)
        if (!fastKeep_[i])
            sf_[(c * n + i) * kBands + b] = std::sqrt (lev_[(c * n + i) * kBands + b]);
    const int k = static_cast<int> (fastIdx_.size ());
    if (k == 0)
        return;
    const size_t kk = z (k);
    double* work = fastWork_.data ();
    double* vec = fastVec_.data ();
    double* g0 = fastG0_.data ();
    double* gp = fastGp_.data ();
    double* gk = fastG_.data ();
    for (size_t r = 0; r < kk; ++r)
    {
        const size_t ir = z (fastIdx_[r]);
        for (size_t s = r; s < kk; ++s)
        {
            const double x = g[fastAt (ir, z (fastIdx_[s]))];
            work[r * kk + s] = work[s * kk + r] = x;
        }
        vec[r] = vz[ir];
        g0[r] = sf_[(c * n + ir) * kBands + b];
        gp[r] = std::sqrt (lev_[(c * n + ir) * kBands + b]);
    }
    regularised (work, vec, k, g0, gp, gk, settings_.fastPull, false);
    if (settings_.fastEvidence > 0.0)
    {
        double rfF = yyf_[sb];
        for (size_t r = 0; r < kk; ++r)
        {
            double row = 0.0;
            for (size_t s = 0; s < kk; ++s)
                row += work[r * kk + s] * gk[s];
            rfF += -2.0 * gk[r] * vec[r] + gk[r] * row;
        }
        const double chance = settings_.fastEvidence * std::max (rfF, 0.0) / std::max (cntf_[b], 1.0);
        for (size_t r = 0; r < kk; ++r)
        {
            double gr = vec[r];
            for (size_t s = 0; s < kk; ++s)
                gr -= work[r * kk + s] * gp[s];
            const double imp = gr * gr / std::max (work[r * kk + r], 1e-300);
            const double al = imp > chance ? 1.0 - chance / std::max (imp, 1e-300) : 0.0;
            gk[r] = gp[r] + al * (gk[r] - gp[r]);
        }
    }
    for (size_t r = 0; r < kk; ++r)
        sf_[(c * n + z (fastIdx_[r])) * kBands + b] = std::isfinite (gk[r]) ? gk[r] : gp[r];
}

// A narrow band whose sums hold a value that is not a number, or have run past what they can
// carry, starts again from nothing (and its filters stay as they were until it has data again).
// The analysis leaves such frames out where they come in (core/link/record_check.h): this is the
// estimator's own guard, for any caller. An entry of the Gram is at most the larger of its two
// diagonal entries (Cauchy-Schwarz), so the diagonal, the mix's power and the vector against it
// tell; a look over them costs a small part of a solve.
void Estimator::clearSick ()
{
    const size_t n = keys_.size (), d = 2 * n, nb = z (nbCount_), pk = packedSize ();
    for (size_t q = 0; q < nb; ++q)
    {
        bool sick = !std::isfinite (cnt_[q]);
        for (size_t c = 0; c < 2 && !sick; ++c)
        {
            sick = !std::isfinite (yy_[c * nb + q]);
            const double* v = v_.data () + (c * nb + q) * d * 2;
            for (size_t k = 0; k < 2 * d && !sick; ++k)
                sick = !std::isfinite (v[k]);
        }
        const float* re = are_.data () + q * pk;
        for (size_t r = 0; r < d && !sick; ++r)
            sick = !std::isfinite (re[at (r, r)]);
        if (!sick)
            continue;
        std::fill (are_.begin () + static_cast<std::ptrdiff_t> (q * pk), are_.begin () + static_cast<std::ptrdiff_t> ((q + 1) * pk), 0.0f);
        std::fill (aim_.begin () + static_cast<std::ptrdiff_t> (q * pk), aim_.begin () + static_cast<std::ptrdiff_t> ((q + 1) * pk), 0.0f);
        for (size_t c = 0; c < 2; ++c)
        {
            yy_[c * nb + q] = 0.0;
            double* v = v_.data () + (c * nb + q) * d * 2;
            std::fill (v, v + 2 * d, 0.0);
        }
        cnt_[q] = 0.0;
        ++cleared_;
    }
}

// The same for the fast gain's sums, per side and band (the band's weight shared by both sides).
void Estimator::clearSickFast ()
{
    const size_t n = keys_.size (), pf = n * (n + 1) / 2;
    for (size_t sb = 0; sb < 2 * kBands; ++sb)
    {
        float* g = gz_.data () + sb * pf;
        double* vz = vz_.data () + sb * n;
        bool sick = !std::isfinite (yyf_[sb]) || !std::isfinite (cntf_[sb % kBands]);
        for (size_t i = 0; i < n && !sick; ++i)
            sick = !std::isfinite (vz[i]) || !std::isfinite (g[fastAt (i, i)]);
        if (!sick)
            continue;
        std::fill (g, g + pf, 0.0f);
        std::fill (vz, vz + n, 0.0);
        yyf_[sb] = 0.0;
        cntf_[sb % kBands] = 0.0;
        ++cleared_;
    }
}

bool Estimator::solveStep ()
{
    const size_t n = keys_.size ();
    if (phase_ == 0)
    {
        if (!configured () || frames_ == 0)
            return false;
        phase_ = 1;
        phaseItem_ = 0;
    }
    if (phase_ == 1)
    {
        // the sums as they stand: the frames waiting, a group a call (frames go on coming between
        // the calls, and each group's are put in when its turn comes as well)
        if (phaseItem_ < groups_)
        {
            while (phaseItem_ < groups_ && !flushGroup (phaseItem_++))
            {
            }
            return false;
        }
        clearSick ();
        phaseItem_ = 0;
        const int64_t t = static_cast<int64_t> (frames_) - 1;
        if (settings_.detectBuses && n > 2 && t >= nextBus_ && !looking_ && !lookDone_)
        {
            const double over = static_cast<double> (n) / std::max (1, settings_.busScaleParts);
            nextBus_ = over > 1.0 ? t + std::max<int64_t> (1, std::llround (settings_.busEverySeconds * over * over * fps_)) : t + busEvery_;
            // the channel blocks of every band, and pooled, as they stand now (the real Gram)
            const size_t pk = packedSize ();
            for (int c = 0; c < 2; ++c)
            {
                for (int b = 0; b < kBands; ++b)
                    blocks_[z (c * kBands + b)].assign (n * n, 0.0);
                for (int q = 0; q < nbCount_; ++q)
                {
                    std::vector<double>& blk = blocks_[z (c * kBands + nbBand_[z (q)])];
                    const float* re = are_.data () + z (q) * pk;
                    for (size_t r = 0; r < n; ++r)
                        for (size_t s = r; s < n; ++s)
                            blk[r * n + s] += re[at (2 * r + z (c), 2 * s + z (c))];
                }
                std::vector<double>& pool = blocks_[z (2 * kBands + c)];
                pool.assign (n * n, 0.0);
                for (int b = 0; b < kBands; ++b)
                {
                    std::vector<double>& blk = blocks_[z (c * kBands + b)];
                    for (size_t r = 0; r < n; ++r)
                        for (size_t s = r; s < n; ++s)
                        {
                            blk[s * n + r] = blk[r * n + s];
                            pool[r * n + s] += blk[r * n + s];
                        }
                }
                for (size_t r = 0; r < n; ++r)
                    for (size_t s = 0; s < r; ++s)
                        pool[r * n + s] = pool[s * n + r];
            }
            busR2_.assign (n, -1.0);
            looking_ = true;
            lookItem_ = 0;
        }
        phase_ = 2;
        return false;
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
            if (phaseItem_ == kBands)
            {
                startFilters ();
                phase_ = 6;
                phaseItem_ = 0;
            }
            return false;
        case 6:
            solveNarrow (phaseItem_++);
            if (phaseItem_ >= nbCount_)
                phase_ = 7;
            return false;
        case 7:
            finishSolve ();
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
    // then the fast gain on the levels just found, as the reference has it at every solve
    fastPhase_ = 0;
    while (fastOn_ && !fastStep ())
    {
    }
}

void Estimator::power (int i, int side, int band, double out[3]) const noexcept
{
    const size_t n = keys_.size ();
    const size_t k = (z (side) * n + z (i)) * kBands + z (band);
    const double f = fastOn_ ? sf_[k] * sf_[k] / lev_[k] : 1.0;
    out[0] = f * gam_[3 * k];
    out[1] = f * gam_[3 * k + 1];
    out[2] = f * gam_[3 * k + 2];
}

void Estimator::heardBand (int i, int b, const double sums[3], double out[3]) const noexcept
{
    const size_t n = keys_.size ();
    const size_t k0 = z (i) * kBands + z (b), k1 = (n + z (i)) * kBands + z (b);
    const double f0 = fastOn_ ? sf_[k0] * sf_[k0] / lev_[k0] : 1.0;
    const double f1 = fastOn_ ? sf_[k1] * sf_[k1] / lev_[k1] : 1.0;
    const double pl = sums[0], pr = sums[1], cr = sums[2];
    const double* g0 = gam_.data () + 3 * k0;
    const double* g1 = gam_.data () + 3 * k1;
    const double* x = x2_.data () + 3 * k0;
    out[0] = f0 * (g0[0] * pl + g0[1] * pr + 2.0 * g0[2] * cr);
    out[1] = f1 * (g1[0] * pl + g1[1] * pr + 2.0 * g1[2] * cr);
    out[2] = std::sqrt (f0 * f1) * (x[0] * pl + x[1] * pr + x[2] * cr);
}

void Estimator::heard (int i, const double (*bandSums)[3], double out[3]) const noexcept
{
    out[0] = out[1] = out[2] = 0.0;
    const size_t n = keys_.size ();
    for (int b = 0; b < kBands; ++b)
    {
        const size_t k0 = z (i) * kBands + z (b), k1 = (n + z (i)) * kBands + z (b);
        const double f0 = fastOn_ ? sf_[k0] * sf_[k0] / lev_[k0] : 1.0;
        const double f1 = fastOn_ ? sf_[k1] * sf_[k1] / lev_[k1] : 1.0;
        const double pl = bandSums[b][0], pr = bandSums[b][1], cr = bandSums[b][2];
        const double* g0 = gam_.data () + 3 * k0;
        const double* g1 = gam_.data () + 3 * k1;
        const double* x = x2_.data () + 3 * k0;
        out[0] += f0 * (g0[0] * pl + g0[1] * pr + 2.0 * g0[2] * cr);
        out[1] += f1 * (g1[0] * pl + g1[1] * pr + 2.0 * g1[2] * cr);
        out[2] += std::sqrt (f0 * f1) * (x[0] * pl + x[1] * pr + x[2] * cr);
    }
}

} // namespace MixDome
