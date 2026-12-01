// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// MixDome's own FFT: complex, radix 2, in place, double precision, on separate
// real and imaginary arrays. Forward transform with numpy's sign and scale:
//   X[k] = sum over n of x[n] exp(-2 pi i k n / N), not normalised.
// prepare() allocates the tables; forward() allocates nothing.

#pragma once

#include <cstdint>
#include <vector>

namespace MixDome {

class Fft
{
public:
    // n: a power of two from 8 to 65536. False (and nothing prepared) otherwise.
    bool prepare (int n);
    int size () const noexcept { return n_; }

    void forward (double* re, double* im) const noexcept;

private:
    int n_ = 0;
    std::vector<uint32_t> swaps_;   // pairs (i, j), i < j, to exchange: bit reversal
    std::vector<double> twiddles_;  // per stage of length len >= 8: len/2 cosines, then len/2 minus sines
};

} // namespace MixDome
