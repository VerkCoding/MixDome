// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "fft.h"

#include <cmath>

namespace MixDome {

namespace {
constexpr double kTwoPi = 6.283185307179586476925286766559;

#if defined(_MSC_VER)
#define MIXDOME_RESTRICT __restrict
#else
#define MIXDOME_RESTRICT __restrict__
#endif
} // namespace

bool Fft::prepare (int n)
{
    n_ = 0;
    swaps_.clear ();
    twiddles_.clear ();
    if (n < 8 || n > 65536 || (n & (n - 1)) != 0)
        return false;

    int bits = 0;
    while ((1 << bits) < n)
        ++bits;
    for (uint32_t i = 0; i < static_cast<uint32_t> (n); ++i)
    {
        uint32_t j = 0;
        for (int b = 0; b < bits; ++b)
            if (i & (1u << b))
                j |= 1u << (bits - 1 - b);
        if (i < j)
        {
            swaps_.push_back (i);
            swaps_.push_back (j);
        }
    }

    twiddles_.reserve (static_cast<size_t> (n));
    for (int len = 8; len <= n; len <<= 1)
    {
        const int half = len / 2;
        for (int j = 0; j < half; ++j)
            twiddles_.push_back (std::cos (kTwoPi * j / len));
        for (int j = 0; j < half; ++j)
            twiddles_.push_back (-std::sin (kTwoPi * j / len));
    }
    n_ = n;
    return true;
}

void Fft::forward (double* re, double* im) const noexcept
{
    const int n = n_;
    if (n == 0)
        return;

    const uint32_t* sw = swaps_.data ();
    const size_t pairs = swaps_.size ();
    for (size_t p = 0; p < pairs; p += 2)
    {
        const uint32_t i = sw[p], j = sw[p + 1];
        const double tr = re[i], ti = im[i];
        re[i] = re[j];
        im[i] = im[j];
        re[j] = tr;
        im[j] = ti;
    }

    // Stages of length 2 and 4 in one pass: their twiddles are 1 and -i.
    for (int i = 0; i < n; i += 4)
    {
        const double ar = re[i] + re[i + 1], ai = im[i] + im[i + 1];
        const double br = re[i] - re[i + 1], bi = im[i] - im[i + 1];
        const double cr = re[i + 2] + re[i + 3], ci = im[i + 2] + im[i + 3];
        const double dr = re[i + 2] - re[i + 3], di = im[i + 2] - im[i + 3];
        // (dr + i di) * (-i) = di - i dr
        re[i] = ar + cr;
        im[i] = ai + ci;
        re[i + 2] = ar - cr;
        im[i + 2] = ai - ci;
        re[i + 1] = br + di;
        im[i + 1] = bi - dr;
        re[i + 3] = br - di;
        im[i + 3] = bi + dr;
    }

    const double* tw = twiddles_.data ();
    for (int len = 8; len <= n; len <<= 1)
    {
        const int half = len / 2;
        const double* MIXDOME_RESTRICT c = tw;
        const double* MIXDOME_RESTRICT s = tw + half;
        tw += len;
        for (int i = 0; i < n; i += len)
        {
            double* MIXDOME_RESTRICT r0 = re + i;
            double* MIXDOME_RESTRICT r1 = re + i + half;
            double* MIXDOME_RESTRICT i0 = im + i;
            double* MIXDOME_RESTRICT i1 = im + i + half;
            for (int j = 0; j < half; ++j)
            {
                const double xr = r1[j] * c[j] - i1[j] * s[j];
                const double xi = r1[j] * s[j] + i1[j] * c[j];
                const double ur = r0[j], ui = i0[j];
                r0[j] = ur + xr;
                i0[j] = ui + xi;
                r1[j] = ur - xr;
                i1[j] = ui - xi;
            }
        }
    }
}

} // namespace MixDome
