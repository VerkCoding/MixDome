// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The estimator's heaviest arithmetic: per frame and band, the dot products of every
// pair of rows, a row being one channel of one part's spectrum over the band's sent bins (real
// and imaginary parts side by side), the mix's two channels last. With 64 stereo parts that
// is 130 rows and some 3.6 million products a frame.
//
// Three ways, the same numbers to the rounding of single precision: plain C++, SSE2 (every
// x86-64 processor) and AVX2 with FMA (most made since 2013, chosen when the processor and
// the system both have it).

#pragma once

namespace MixDome {
namespace Gram {

// rows: a multiple of 4; stride: floats per row, a multiple of 8, the padding zero.
// out[i * rows + j] = row i . row j for i <= j (some j < i are written too, to be ignored).
using Kernel = void (*) (const float* y, int rows, int stride, float* out) noexcept;

void dotsPlain (const float* y, int rows, int stride, float* out) noexcept;
void dotsSse2 (const float* y, int rows, int stride, float* out) noexcept;  // plain where there is no SSE2
void dotsAvx2 (const float* y, int rows, int stride, float* out) noexcept;  // only when haveAvx2 ()

bool haveSse2 () noexcept;
bool haveAvx2 () noexcept;  // AVX2 and FMA in the processor, the AVX state saved by the system

// the fastest this machine runs, and its name
Kernel best () noexcept;
const char* name (Kernel k) noexcept;

} // namespace Gram
} // namespace MixDome
