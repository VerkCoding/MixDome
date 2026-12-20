// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The loops the work by the sound spends its time in (DESIGN.md section 5.10), besides its FFT:
// plain, and with AVX2 and FMA where the processor has them. The two give the same to the
// rounding of their precision.

#pragma once

namespace MixDome {
namespace SoundMath {

// x[k] = p[k] x[k] + q[k] conj (x[-k]), k counted round n (a multiple of 16); qre null: the first part alone
void mirrorTimes (float* re, float* im, int n, const float* pre, const float* pim, const float* qre, const float* qim, bool plain = false) noexcept;

// A sound through a fader, taken from another: y = g x, rest -= y, side by side; n values of each
// side, complex ones, real and imaginary parts by turns. g: left from left, left from right,
// right from left, right from right. power: what x has, left, right and in common, is added to it.
void fadeAndTake (const double* left, const double* right, int n, const double (&g)[4], double* restLeft, double* restRight, double (&power)[3], bool plain = false) noexcept;

// n pairs, left and right by turns, through a fader that moves evenly, g + i d at pair i: each side apart
void fade (const float* pairs, int n, const float (&g)[4], const float (&d)[4], float* left, float* right, bool plain = false) noexcept;

// n pairs, left and right by turns, each side apart and times w
void spread (const float* pairs, const float* w, int n, float* left, float* right, bool plain = false) noexcept;

// Two sounds that went through one FFT of n values as re and im, taken apart at bins k to k + count - 1
// (k at least 1, the last at most n / 2): each one's spectrum, real and imaginary parts by turns.
void apart (const float* re, const float* im, int n, int k, int count, double* left, double* right, bool plain = false) noexcept;
// and only their powers over those bins, added up: left, right and in common
void apartPowers (const float* re, const float* im, int n, int k, int count, double (&power)[3], bool plain = false) noexcept;

// the sum over n values of a a + b b, and of (a - g c)^2 + (b - g d)^2 (g null: 1)
double energy (const float* a, const float* b, int n, bool plain = false) noexcept;
double energyLess (const float* a, const float* b, const float* g, const float* c, const float* d, int n, bool plain = false) noexcept;

// the squares of n values added up, and the products of two with each other
void powers (const double* left, const double* right, int n, double (&power)[3], bool plain = false) noexcept;

void mirrorTimesAvx2 (float* re, float* im, int n, const float* pre, const float* pim, const float* qre, const float* qim) noexcept;
void spreadAvx2 (const float* pairs, const float* w, int n, float* left, float* right) noexcept;
void apartAvx2 (const float* re, const float* im, int n, int k, int count, double* left, double* right) noexcept;
void apartPowersAvx2 (const float* re, const float* im, int n, int k, int count, double (&power)[3]) noexcept;
double energyAvx2 (const float* a, const float* b, int n) noexcept;
double energyLessAvx2 (const float* a, const float* b, const float* g, const float* c, const float* d, int n) noexcept;
void fadeAvx2 (const float* pairs, int n, const float (&g)[4], const float (&d)[4], float* left, float* right) noexcept;
void fadeAndTakeAvx2 (const double* left, const double* right, int n, const double (&g)[4], double* restLeft, double* restRight, double (&power)[3]) noexcept;
void powersAvx2 (const double* left, const double* right, int n, double (&power)[3]) noexcept;

} // namespace SoundMath
} // namespace MixDome
