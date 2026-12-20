// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The FFT of the work by the sound (DESIGN.md section 5.10): what core/measure/fft gives, to the
// rounding of its own precision, several times faster where the processor has AVX2 and FMA. The
// measuring keeps its own, whose every bit is compared with a reference.
//
// In double precision where many products are added up (who is in which bus), in single precision
// where a sound is filtered or weighed: its rounding lies 130 dB under the sound, far under the
// -120 dB at which a bus that does nothing is still told from one that does.
//
// Radix 4 (one pass of radix 2 at the end where the length asks for it), from one array into the
// other and back, so that nothing has to be put in order afterwards. prepare () allocates;
// forward () allocates nothing. One of these is not for two threads at once: it has its own room.

#pragma once

#include "core/measure/fft.h"

#include <vector>

namespace MixDome {

template <typename Real>
class FastFftOf
{
public:
    // n: a power of two from 8 to 65536. False (and nothing prepared) otherwise. plain: without AVX2.
    bool prepare (int n, bool plain = false);
    int size () const noexcept { return plain_.size (); }
    bool fast () const noexcept { return !twiddles_.empty (); }

    // X[k] = sum over n of x[n] exp(-2 pi i k n / N), not normalised
    void forward (Real* re, Real* im) noexcept;

private:
    Fft plain_;
    std::vector<Real> twiddles_; // pass by pass, for each of its m steps: cos, sin of one, two and three times the angle
    std::vector<Real> re_, im_;  // the other array
    std::vector<double> wide_;   // without AVX2, in single precision: the plain one's
};

using FastFft = FastFftOf<double>;
using FastFftF = FastFftOf<float>;

// n of at least 32; only where Gram::haveAvx2 ()
void fastFftAvx2 (double* re, double* im, double* re2, double* im2, int n, const double* twiddles) noexcept;
void fastFftAvx2 (float* re, float* im, float* re2, float* im2, int n, const float* twiddles) noexcept;

} // namespace MixDome
