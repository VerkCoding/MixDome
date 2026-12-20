// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "sound_math.h"

#include "gram.h"

namespace MixDome {
namespace SoundMath {

namespace {

bool haveAvx2 () noexcept
{
    static const bool have = Gram::haveAvx2 ();
    return have;
}

} // namespace

void mirrorTimes (float* re, float* im, int n, const float* pre, const float* pim, const float* qre, const float* qim, bool plain) noexcept
{
    if (!plain && haveAvx2 ())
        return mirrorTimesAvx2 (re, im, n, pre, pim, qre, qim);
    for (int k = 0; k <= n / 2; ++k)
    {
        const int m = (n - k) % n;
        const float a = re[k], b = im[k], c = re[m], d = im[m];
        re[k] = a * pre[k] - b * pim[k];
        im[k] = a * pim[k] + b * pre[k];
        if (m != k)
        {
            re[m] = c * pre[m] - d * pim[m];
            im[m] = c * pim[m] + d * pre[m];
        }
        if (!qre)
            continue;
        re[k] += c * qre[k] + d * qim[k];
        im[k] += c * qim[k] - d * qre[k];
        if (m != k)
        {
            re[m] += a * qre[m] + b * qim[m];
            im[m] += a * qim[m] - b * qre[m];
        }
    }
}

void spread (const float* pairs, const float* w, int n, float* left, float* right, bool plain) noexcept
{
    if (!plain && haveAvx2 ())
        return spreadAvx2 (pairs, w, n, left, right);
    for (int i = 0; i < n; ++i)
    {
        left[i] = w[i] * pairs[2 * i];
        right[i] = w[i] * pairs[2 * i + 1];
    }
}

void apart (const float* re, const float* im, int n, int k, int count, double* left, double* right, bool plain) noexcept
{
    if (!plain && haveAvx2 ())
        return apartAvx2 (re, im, n, k, count, left, right);
    for (int i = 0; i < count; ++i)
    {
        const double kr = re[k + i], ki = im[k + i], mr = re[n - k - i], mi = im[n - k - i];
        left[2 * i] = 0.5 * (kr + mr);
        left[2 * i + 1] = 0.5 * (ki - mi);
        right[2 * i] = 0.5 * (ki + mi);
        right[2 * i + 1] = 0.5 * (mr - kr);
    }
}

void apartPowers (const float* re, const float* im, int n, int k, int count, double (&power)[3], bool plain) noexcept
{
    if (!plain && haveAvx2 ())
        return apartPowersAvx2 (re, im, n, k, count, power);
    for (int i = 0; i < count; ++i)
    {
        const double kr = re[k + i], ki = im[k + i], mr = re[n - k - i], mi = im[n - k - i];
        const double lr = 0.5 * (kr + mr), li = 0.5 * (ki - mi), rr = 0.5 * (ki + mi), ri = 0.5 * (mr - kr);
        power[0] += lr * lr + li * li;
        power[1] += rr * rr + ri * ri;
        power[2] += lr * rr + li * ri;
    }
}

double energy (const float* a, const float* b, int n, bool plain) noexcept
{
    if (!plain && haveAvx2 ())
        return energyAvx2 (a, b, n);
    double sum = 0.0;
    for (int i = 0; i < n; ++i)
        sum += static_cast<double> (a[i]) * a[i] + static_cast<double> (b[i]) * b[i];
    return sum;
}

double energyLess (const float* a, const float* b, const float* g, const float* c, const float* d, int n, bool plain) noexcept
{
    if (!plain && haveAvx2 ())
        return energyLessAvx2 (a, b, g, c, d, n);
    double sum = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double by = g ? g[i] : 1.0, x = a[i] - by * c[i], y = b[i] - by * d[i];
        sum += x * x + y * y;
    }
    return sum;
}

void fade (const float* pairs, int n, const float (&g)[4], const float (&d)[4], float* left, float* right, bool plain) noexcept
{
    if (!plain && haveAvx2 ())
        return fadeAvx2 (pairs, n, g, d, left, right);
    for (int i = 0; i < n; ++i)
    {
        const float l = pairs[2 * i], r = pairs[2 * i + 1], t = static_cast<float> (i);
        left[i] = (g[0] + t * d[0]) * l + (g[1] + t * d[1]) * r;
        right[i] = (g[2] + t * d[2]) * l + (g[3] + t * d[3]) * r;
    }
}

void fadeAndTake (const double* left, const double* right, int n, const double (&g)[4], double* restLeft, double* restRight, double (&power)[3], bool plain) noexcept
{
    if (!plain && haveAvx2 ())
        return fadeAndTakeAvx2 (left, right, n, g, restLeft, restRight, power);
    for (int i = 0; i < n; ++i)
    {
        const double l = g[0] * left[i] + g[1] * right[i], r = g[2] * left[i] + g[3] * right[i];
        restLeft[i] -= l;
        restRight[i] -= r;
        power[0] += left[i] * left[i];
        power[1] += right[i] * right[i];
        power[2] += left[i] * right[i];
    }
}

void powers (const double* left, const double* right, int n, double (&power)[3], bool plain) noexcept
{
    if (!plain && haveAvx2 ())
        return powersAvx2 (left, right, n, power);
    for (int i = 0; i < n; ++i)
    {
        power[0] += left[i] * left[i];
        power[1] += right[i] * right[i];
        power[2] += left[i] * right[i];
    }
}

} // namespace SoundMath
} // namespace MixDome
