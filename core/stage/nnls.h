// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// Non-negative least squares for the Stage's estimate (DESIGN.md 3.2), in the form the
// estimator needs it: given a symmetric positive definite M (n x n) and b,
//
//     minimise  h' M h - 2 b' h   over h >= 0,
//
// which is least squares with M as the Gram matrix and b as its right-hand side. M positive
// definite makes the answer unique, so any correct method finds the same h as the
// Python reference (scipy's nnls on M's Cholesky factor). The method is Lawson and Hanson's
// active set on the normal equations (Bro and de Jong's "fast NNLS"), started from a given h
// (the last solve's: when little has changed, few steps). The Cholesky factor of M on the
// passive set is kept up to date as indices come and go (a row added, or a row taken out by
// rotations), so that each change costs O(p^2), not a new factor's O(p^3).
//
// No allocation once a Workspace has grown to the largest n; double precision throughout.

#pragma once

#include <vector>

namespace MixDome {
namespace Nnls {

struct Workspace
{
    std::vector<int> passive;    // indices in the passive set
    std::vector<char> inSet;
    std::vector<double> sub;     // the Cholesky factor of M on the passive set
    std::vector<double> s, w;
    // room for n unknowns: allocates when n is larger than before (std::bad_alloc if refused, the
    // workspace then as before, asked again next time)
    void reserve (int n);
};

// Cholesky of the n x n symmetric matrix a (row-major, leading dimension lda), in place: the
// lower triangle becomes L with a = L L'. False when a is not positive definite.
bool cholesky (double* a, int n, int lda) noexcept;

// Solves L L' x = x in place, L from cholesky ().
void cholSolve (const double* l, int n, int lda, double* x) noexcept;

// The problem above. m: n x n, row-major (leading dimension n); h: in, a start (negative
// entries are taken as 0); out, the solution. Returns the number of passive-set changes, or
// -1 if a restricted M was not positive definite (h then holds the last feasible point). Not
// noexcept: the workspace grows for a larger n than before.
int solve (const double* m, const double* b, int n, double* h, Workspace& ws);

} // namespace Nnls
} // namespace MixDome
