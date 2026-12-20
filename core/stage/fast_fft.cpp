// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "fast_fft.h"

#include "gram.h"

#include <cmath>
#include <type_traits>

namespace MixDome {

template <typename Real>
bool FastFftOf<Real>::prepare (int n, bool plain)
{
    twiddles_.clear ();
    re_.clear ();
    im_.clear ();
    wide_.clear ();
    if (!plain_.prepare (n))
        return false;
    if (plain || n < 32 || !Gram::haveAvx2 ())
    {
        if (!std::is_same_v<Real, double>)
            wide_.resize (2 * static_cast<size_t> (n));
        return true;
    }
    constexpr double kTwoPi = 6.283185307179586476925286766559;
    // a pass of length l has m = l / 4 steps; its six rows of twiddles, m each
    for (int l = n; l >= 4; l /= 4)
        for (int times = 1; times <= 3; ++times)
            for (const bool sine : {false, true})
                for (int p = 0; p < l / 4; ++p)
                    twiddles_.push_back (static_cast<Real> (sine ? -std::sin (kTwoPi * p * times / l) : std::cos (kTwoPi * p * times / l)));
    re_.resize (static_cast<size_t> (n));
    im_.resize (static_cast<size_t> (n));
    return true;
}

template <typename Real>
void FastFftOf<Real>::forward (Real* re, Real* im) noexcept
{
    if (fast ())
        fastFftAvx2 (re, im, re_.data (), im_.data (), plain_.size (), twiddles_.data ());
    else if constexpr (std::is_same_v<Real, double>)
        plain_.forward (re, im);
    else
    {
        const size_t n = static_cast<size_t> (plain_.size ());
        for (size_t i = 0; i < n; ++i)
        {
            wide_[i] = re[i];
            wide_[n + i] = im[i];
        }
        plain_.forward (wide_.data (), wide_.data () + n);
        for (size_t i = 0; i < n; ++i)
        {
            re[i] = static_cast<Real> (wide_[i]);
            im[i] = static_cast<Real> (wide_[n + i]);
        }
    }
}

template class FastFftOf<double>;
template class FastFftOf<float>;

} // namespace MixDome
