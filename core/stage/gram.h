// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The estimator's heaviest arithmetic: the dot products of every pair of rows, a row being one
// channel of one part's spectrum over a band's sent bins (real and imaginary parts side by side),
// the mix's channels with them; real (a band's power) and complex (the filters' Gram), and the
// complex Cholesky's inner product.
//
// Three ways, the same numbers to the rounding of single precision: plain C++, SSE2 (every
// x86-64 processor) and AVX2 with FMA (most made since 2013, chosen when the processor and
// the system both have it).

#pragma once

namespace MixDome {
namespace Gram {

// rows: a multiple of 4; stride: floats from one row to the next; len: the floats of each row
// used, a multiple of 8 (within the stride), the padding up to it zero.
// out[i * rows + j] = row i . row j for i <= j (some j < i are written too, to be ignored).
using Kernel = void (*) (const float* y, int rows, int stride, int len, float* out) noexcept;

void dotsPlain (const float* y, int rows, int stride, int len, float* out) noexcept;
void dotsSse2 (const float* y, int rows, int stride, int len, float* out) noexcept;  // plain where there is no SSE2
void dotsAvx2 (const float* y, int rows, int stride, int len, float* out) noexcept;  // only when haveAvx2 ()

bool haveSse2 () noexcept;
bool haveAvx2 () noexcept;  // AVX2 and FMA in the processor, the AVX state saved by the system

// the fastest this machine runs, and its name
Kernel best () noexcept;
const char* name (Kernel k) noexcept;

// The complex filters' Gram (DESIGN.md 3.2): rows of complex values, real and imaginary parts side
// by side; per pair of rows i <= j, re = Re sum conj(a_i) a_j and im = Im sum conj(a_i) a_j, the
// latter as a . (b turned), each pair (Re, Im) of b turned to (Im, -Re) as it is read. rows: a
// multiple of 2; stride: floats from one row to the next; len: the floats of each row used, a
// multiple of 8 (within the stride), the padding up to it zero. re[i * rows + j] and
// im[i * rows + j] for i <= j (some j < i are written too, to be ignored).
using HermKernel = void (*) (const float* y, int rows, int stride, int len, float* re, float* im) noexcept;

void hermPlain (const float* y, int rows, int stride, int len, float* re, float* im) noexcept;
void hermSse2 (const float* y, int rows, int stride, int len, float* re, float* im) noexcept;
void hermAvx2 (const float* y, int rows, int stride, int len, float* re, float* im) noexcept;

HermKernel bestHerm () noexcept;
const char* name (HermKernel k) noexcept;

// The complex Gram's sums forgotten and a batch's products put in, entry by entry over count
// entries: re[k] = ln re[k] + (float) (s dre[idx[k]]) and im[k] = ln im[k] + (float) (s dim[idx[k]]),
// the latter's sign flipped where neg[k] is 0x80000000 (0 elsewhere); s's product in double.
using FoldKernel = void (*) (float* re, float* im, int count, const float* dre, const float* dim, const int* idx, const int* neg,
                             float ln, double s) noexcept;

void foldPlain (float* re, float* im, int count, const float* dre, const float* dim, const int* idx, const int* neg, float ln,
                double s) noexcept;
void foldAvx2 (float* re, float* im, int count, const float* dre, const float* dim, const int* idx, const int* neg, float ln,
               double s) noexcept;

FoldKernel bestFold () noexcept;

// sum over n of a conj(b), a and b each as its real and imaginary parts (double): the complex
// Cholesky's inner loop
using CdotKernel = void (*) (const double* ar, const double* ai, const double* br, const double* bi, int n, double* re,
                             double* im) noexcept;

void cdotPlain (const double* ar, const double* ai, const double* br, const double* bi, int n, double* re, double* im) noexcept;
void cdotAvx2 (const double* ar, const double* ai, const double* br, const double* bi, int n, double* re, double* im) noexcept;

CdotKernel bestCdot () noexcept;

// sum over n of a b (double): the real Cholesky's inner loop (core/stage/nnls), several sums
// at once so that each product does not wait for the one before
using DdotKernel = double (*) (const double* a, const double* b, int n) noexcept;

double ddotPlain (const double* a, const double* b, int n) noexcept;
double ddotAvx2 (const double* a, const double* b, int n) noexcept;

DdotKernel bestDdot () noexcept;

// Two answers taken from what is left of a row: a -= p x and b -= q x, x, a and b complex values side
// by side, p and q complex numbers {Re, Im}; len: the floats used, a multiple of 8
using LessKernel = void (*) (float* a, float* b, const float* x, int len, const float* p, const float* q) noexcept;

void lessPlain (float* a, float* b, const float* x, int len, const float* p, const float* q) noexcept;
void lessAvx2 (float* a, float* b, const float* x, int len, const float* p, const float* q) noexcept;

LessKernel bestLess () noexcept;

// out = {a . a, b . b, a . b}; len a multiple of 8
using LeftKernel = void (*) (const float* a, const float* b, int len, double* out) noexcept;

void leftPlain (const float* a, const float* b, int len, double* out) noexcept;
void leftAvx2 (const float* a, const float* b, int len, double* out) noexcept;

LeftKernel bestLeft () noexcept;

} // namespace Gram
} // namespace MixDome
