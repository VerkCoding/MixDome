// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "tap.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>

namespace MixDome {

namespace {

using Cx = std::complex<double>;

// A 2x2 complex matrix, row by row
struct M2
{
    Cx m[2][2];
};

M2 load (const double* p) noexcept
{
    M2 r;
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j)
            r.m[i][j] = Cx (p[4 * i + 2 * j], p[4 * i + 2 * j + 1]);
    return r;
}

void store (const M2& a, double* p) noexcept
{
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j)
        {
            p[4 * i + 2 * j] = a.m[i][j].real ();
            p[4 * i + 2 * j + 1] = a.m[i][j].imag ();
        }
}

M2 mul (const M2& a, const M2& b) noexcept
{
    M2 r;
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j)
            r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j];
    return r;
}

// the inverse of a + d I (d real)
M2 inverseWith (const M2& a, double d) noexcept
{
    const Cx p = a.m[0][0] + d, q = a.m[0][1], r = a.m[1][0], s = a.m[1][1] + d;
    const Cx det = p * s - q * r;
    M2 out;
    out.m[0][0] = s / det;
    out.m[0][1] = -q / det;
    out.m[1][0] = -r / det;
    out.m[1][1] = p / det;
    return out;
}

int band8Of (double f) noexcept
{
    if (f < kBandEdgesHz[0] || f >= kBandEdgesHz[kBands])
        return -1;
    int b = kBands - 1;
    while (b > 0 && f < kBandEdgesHz[b])
        --b;
    return b;
}

} // namespace

void Tap::configure (double sampleRate, uint32_t frameSize, uint32_t firstBin, uint32_t binStep, uint32_t binCount,
                     const TapSettings& settings)
{
    settings_ = settings;
    binCount_ = 0;
    const double fps = sampleRate / frameSize;
    rho_ = std::exp (-1.0 / (settings_.slowSeconds * fps));
    lam_ = std::exp (-1.0 / (settings_.addedSeconds * fps));
    moveCap_ = std::max (1, static_cast<int> (std::lround (settings_.moveSeconds * fps)));
    moves_.assign (static_cast<size_t> (moveCap_) * kBands, -1.0f);
    auto hz = [&] (double bin) { return bin * sampleRate / frameSize; };

    // every bin from firstBin below 20 kHz (the estimator's): its band
    uint32_t hi = firstBin;
    while (hz (hi) < kBandEdgesHz[kBands])
        ++hi;
    std::vector<int> of (hi, -1);
    int b = 0, count = 0;
    for (uint32_t k = firstBin; k < hi; ++k)
    {
        of[k] = b;
        ++count;
        // the third-octave edge above this bin (20 Hz x 2^(i/3)), and the next bin's frequency
        double top = std::numeric_limits<double>::infinity ();
        for (int i = 0; i <= 30; ++i)
        {
            const double e = 20.0 * std::exp2 (i / 3.0);
            if (e > hz (k))
            {
                top = e;
                break;
            }
        }
        const double next = k + 1 < hi ? hz (k + 1) : std::numeric_limits<double>::infinity ();
        if (next >= top && count >= settings_.minBins && k + 1 < hi)
        {
            ++b;
            count = 0;
        }
    }
    if (count > 0 && count < settings_.minBins && b > 0)
        for (uint32_t k = firstBin; k < hi; ++k)
            if (of[k] == b)
                of[k] = b - 1;
    bands_ = count > 0 && count < settings_.minBins && b > 0 ? b : b + 1;

    for (int h = 0; h < 2; ++h)
    {
        bandOf_[h].assign (binCount, -1);
        band8_[h].assign (binCount, -1);
        for (uint32_t j = 0; j < binCount; ++j)
        {
            const uint32_t k = firstBin + static_cast<uint32_t> (h) + j * binStep;
            if (k < hi)
            {
                bandOf_[h][j] = of[k];
                band8_[h][j] = band8Of (hz (k));
            }
        }
    }
    const size_t nb = static_cast<size_t> (bands_);
    t_.assign (8 * nb, 0.0);
    as_.assign (8 * nb, 0.0);
    cs_.assign (8 * nb, 0.0);
    a_.assign (8 * nb, 0.0);
    c_.assign (8 * nb, 0.0);
    n_.assign (nb, 0);
    binCount_ = binCount;
    reset ();
}

void Tap::reset () noexcept
{
    for (size_t b = 0; b < static_cast<size_t> (bands_); ++b)
    {
        double* t = t_.data () + 8 * b;
        std::fill (t, t + 8, 0.0);
        t[0] = t[6] = 1.0; // nothing heard yet: the mix as it is
    }
    std::fill (as_.begin (), as_.end (), 0.0);
    std::fill (cs_.begin (), cs_.end (), 0.0);
    std::fill (std::begin (e8_), std::end (e8_), 0.0);
    std::fill (std::begin (y8_), std::end (y8_), 0.0);
    std::fill (moves_.begin (), moves_.end (), -1.0f);
    moveAt_ = moveHeld_ = 0;
    std::fill (std::begin (lastKnown_), std::end (lastKnown_), false);
    frames_ = 0;
}

void Tap::frame (const float* mix, const float* tap, int half) noexcept
{
    if (!configured () || !mix || !tap)
        return;
    half = half ? 1 : 0;
    const int* of = bandOf_[half].data ();
    const int* of8 = band8_[half].data ();
    std::fill (a_.begin (), a_.end (), 0.0);
    std::fill (c_.begin (), c_.end (), 0.0);
    std::fill (n_.begin (), n_.end (), 0);
    for (uint32_t j = 0; j < binCount_; ++j)
    {
        const int b = of[j];
        if (b < 0)
            continue;
        const float* x = mix + 4 * j;
        const float* y = tap + 4 * j;
        const Cx xb[2] = {Cx (x[0], x[1]), Cx (x[2], x[3])};
        const Cx xa[2] = {Cx (y[0], y[1]), Cx (y[2], y[3])};
        double* a = a_.data () + 8 * static_cast<size_t> (b);
        double* c = c_.data () + 8 * static_cast<size_t> (b);
        for (int i = 0; i < 2; ++i)
            for (int k = 0; k < 2; ++k)
            {
                const Cx p = xb[i] * std::conj (xb[k]), q = xa[i] * std::conj (xb[k]);
                a[4 * i + 2 * k] += p.real ();
                a[4 * i + 2 * k + 1] += p.imag ();
                c[4 * i + 2 * k] += q.real ();
                c[4 * i + 2 * k + 1] += q.imag ();
            }
        ++n_[static_cast<size_t> (b)];
    }
    for (size_t b = 0; b < static_cast<size_t> (bands_); ++b)
    {
        const M2 A = load (a_.data () + 8 * b), C = load (c_.data () + 8 * b);
        const double tr = A.m[0][0].real () + A.m[1][1].real ();
        if (!(tr > 0.0))
            continue; // nothing sounded there: the last transfer stays
        const Cx g0 = (C.m[0][0] + C.m[1][1]) / tr;
        double* as = as_.data () + 8 * b;
        double* cs = cs_.data () + 8 * b;
        if (std::abs (g0) > 0.0)
            for (int i = 0; i < 2; ++i)
                for (int k = 0; k < 2; ++k)
                {
                    const Cx q = C.m[i][k] / g0;
                    as[4 * i + 2 * k] = rho_ * as[4 * i + 2 * k] + A.m[i][k].real ();
                    as[4 * i + 2 * k + 1] = rho_ * as[4 * i + 2 * k + 1] + A.m[i][k].imag ();
                    cs[4 * i + 2 * k] = rho_ * cs[4 * i + 2 * k] + q.real ();
                    cs[4 * i + 2 * k + 1] = rho_ * cs[4 * i + 2 * k + 1] + q.imag ();
                }
        const M2 As = load (as), Cs = load (cs);
        const double ts = 0.5 * (As.m[0][0].real () + As.m[1][1].real ());
        M2 K {};
        if (ts > 0.0)
            K = mul (Cs, inverseWith (As, settings_.slowRidge * ts));
        else
            K.m[0][0] = K.m[1][1] = 1.0;
        const double lam = settings_.ridge * tr / 2.0;
        M2 num = C;
        for (int i = 0; i < 2; ++i)
            for (int k = 0; k < 2; ++k)
                num.m[i][k] += lam * g0 * K.m[i][k];
        const M2 T = mul (num, inverseWith (A, lam));
        if (std::isfinite (T.m[0][0].real ()) && std::isfinite (T.m[0][0].imag ()) && std::isfinite (T.m[0][1].real ()) &&
            std::isfinite (T.m[0][1].imag ()) && std::isfinite (T.m[1][0].real ()) && std::isfinite (T.m[1][0].imag ()) &&
            std::isfinite (T.m[1][1].real ()) && std::isfinite (T.m[1][1].imag ()))
            store (T, t_.data () + 8 * b);
    }
    // what the transfer leaves, set right for its unknowns (two a side) where its band has four sent
    // bins or more; bands with fewer are left out
    double e[kBands] {}, y[kBands] {}, pb[kBands] {}, pa[kBands] {};
    for (uint32_t j = 0; j < binCount_; ++j)
    {
        const int b = of[j], b8 = of8[j];
        if (b < 0 || b8 < 0)
            continue;
        {
            const float* x = mix + 4 * j;
            const float* w = tap + 4 * j;
            pb[b8] += static_cast<double> (x[0]) * x[0] + static_cast<double> (x[1]) * x[1] + static_cast<double> (x[2]) * x[2] +
                      static_cast<double> (x[3]) * x[3];
            pa[b8] += static_cast<double> (w[0]) * w[0] + static_cast<double> (w[1]) * w[1] + static_cast<double> (w[2]) * w[2] +
                      static_cast<double> (w[3]) * w[3];
        }
        const int n = n_[static_cast<size_t> (b)];
        if (n < 4)
            continue;
        const float* x = mix + 4 * j;
        const float* w = tap + 4 * j;
        const M2 T = load (t_.data () + 8 * static_cast<size_t> (b));
        const Cx xb[2] = {Cx (x[0], x[1]), Cx (x[2], x[3])};
        const Cx xa[2] = {Cx (w[0], w[1]), Cx (w[2], w[3])};
        double r = 0.0;
        for (int i = 0; i < 2; ++i)
            r += std::norm (xa[i] - T.m[i][0] * xb[0] - T.m[i][1] * xb[1]);
        e[b8] += r * n / (n - 2);
        y[b8] += std::norm (xa[0]) + std::norm (xa[1]);
    }
    float* mv = moves_.data () + static_cast<size_t> (moveAt_) * kBands;
    for (int k = 0; k < kBands; ++k)
    {
        e8_[k] = lam_ * e8_[k] + e[k];
        y8_[k] = lam_ * y8_[k] + y[k];
        // the processing's gain in the band this frame, and its change from the last
        const bool known = pb[k] > 0.0 && pa[k] > 0.0;
        const double g = known ? 10.0 * std::log10 (pa[k] / pb[k]) : 0.0;
        mv[k] = known && lastKnown_[k] ? static_cast<float> (std::fabs (g - lastGain_[k])) : -1.0f;
        lastGain_[k] = g;
        lastKnown_[k] = known;
    }
    moveAt_ = (moveAt_ + 1) % moveCap_;
    moveHeld_ = std::min (moveHeld_ + 1, moveCap_);
    ++frames_;
}

double Tap::movement (int band) const noexcept
{
    if (band < 0 || band >= kBands)
        return 0.0;
    double sum = 0.0;
    int n = 0;
    for (int i = 0; i < moveHeld_; ++i)
    {
        const float d = moves_[static_cast<size_t> (i) * kBands + static_cast<size_t> (band)];
        if (d >= 0.0f)
        {
            sum += d;
            ++n;
        }
    }
    return n > 0 ? sum / n : 0.0;
}

double Tap::added (int band) const noexcept
{
    if (band < 0 || band >= kBands || !(y8_[band] > 0.0))
        return 0.0;
    return std::clamp (e8_[band] / y8_[band], 0.0, 1.0);
}

double Tap::added () const noexcept
{
    double e = 0.0, y = 0.0;
    for (int k = 0; k < kBands; ++k)
    {
        e += e8_[k];
        y += y8_[k];
    }
    return y > 0.0 ? std::clamp (e / y, 0.0, 1.0) : 0.0;
}

} // namespace MixDome
