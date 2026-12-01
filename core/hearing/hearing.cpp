// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "core/hearing/hearing.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

#if defined(_M_X64) || defined(__x86_64__)
#include <emmintrin.h>
#define MIXDOME_HEARING_SSE2 1
#endif

namespace MixDome::Hearing {

namespace {

// ANSI S3.4-2007: free field (frontal) to the eardrum, and the middle ear, dB. The values as the
// loudness library of Dominic Ward gives them (GPL-3.0); their sum agrees within 0.05 dB from
// 63 Hz to 15 kHz with the free-field filter of the Python port of the Cambridge model (BSD-2-Clause).
constexpr double kEarHz[] = {20, 25, 31.5, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630, 750, 800,
                             1000, 1250, 1500, 1600, 2000, 2500, 3000, 3150, 4000, 5000, 6000, 6300, 8000, 9000,
                             10000, 11200, 12500, 14000, 15000, 16000, 18000, 20000};
constexpr double kFreeFieldDb[] = {0, 0, 0, 0, 0, 0, 0, 0, 0.1, 0.3, 0.5, 0.9, 1.4, 1.6, 1.7, 2.5, 2.7, 2.6, 2.6, 3.2,
                                   5.2, 6.6, 12, 16.8, 15.3, 15.2, 14.2, 10.7, 7.1, 6.4, 1.8, -0.9, -1.6, 1.9, 4.9,
                                   2, -2, 2.5, 2.5, 2.5};
constexpr double kMiddleEarDb[] = {-39.6, -32, -25.85, -21.4, -18.5, -15.9, -14.1, -12.4, -11, -9.6, -8.3, -7.4,
                                   -6.2, -4.8, -3.8, -3.3, -2.9, -2.6, -2.6, -4.5, -5.4, -6.1, -8.5, -10.4, -7.3, -7,
                                   -6.6, -7, -9.2, -10.2, -12.2, -10.8, -10.1, -12.7, -15, -18.2, -23.8, -32.3, -45.5,
                                   -50};
constexpr int kEarPoints = static_cast<int> (std::size (kEarHz));
static_assert (std::size (kFreeFieldDb) == std::size (kEarHz) && std::size (kMiddleEarDb) == std::size (kEarHz));

// Moore and others (2016): the excitation at the threshold of hearing, dB, 3.63 from 500 Hz up;
// between the points linear in frequency, below 50 Hz on along the first segment. From the
// Python port of the Cambridge model by Malcolm Slaney (BSD-2-Clause), as are A and alpha below.
constexpr double kThresholdHz[] = {50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500};
constexpr double kThresholdDb[] = {28.18, 23.90, 19.20, 15.68, 12.67, 10.09, 8.08, 6.30, 5.30, 4.50, 3.63};
constexpr double kThresholdHighDb = 3.63;

// A against the cochlear amplifier's gain at low levels, G, in dB relative to 500 Hz and up
constexpr double kTableG[] = {
    -24.54531, -23.78397, -22.78169, -21.76854, -20.74442, -19.78305, -18.90431, -18.01605,
    -17.11816, -16.21055, -15.32375, -14.59341, -13.91727, -13.29726, -12.73537, -12.23364,
    -11.75255, -11.23866, -10.75136, -10.29164, -9.86051, -9.45902, -9.08823, -8.72191, -8.35715,
    -8.01199, -7.68715, -7.38338, -7.10145, -6.84213, -6.60623, -6.39458, -6.14589, -5.89392,
    -5.65071, -5.41661, -5.19198, -4.97718, -4.77258, -4.57857, -4.39555, -4.20148, -4.00538,
    -3.81442, -3.62882, -3.27454, -3.10633, -2.94438, -2.78894, -2.64027, -2.50042, -2.37015,
    -2.2482, -2.13487, -2.03046, -1.93531, -1.84973, -1.77405, -1.70863, -1.65382, -1.60997,
    -1.57745, -1.51786, -1.44522, -1.37466, -1.30624, -1.24006, -1.17621, -1.11478, -1.05587,
    -0.99956, -0.94596, -0.89518, -0.84731, -0.80246, -0.75663, -0.69834, -0.64029, -0.58251,
    -0.52501, -0.46783, -0.41099, -0.35451, -0.29842, -0.24274, -0.1875, -0.13273, -0.07845,
    -0.0247, 0.0};
constexpr double kTableA[] = {
    8.852, 8.6315, 8.3584, 8.1012, 7.8585, 7.65258, 7.49124, 7.32853, 7.16458, 6.99954, 6.83957,
    6.70559, 6.58115, 6.46869, 6.36813, 6.2797, 6.19583, 6.10719, 6.02404, 5.9464, 5.87876, 5.8249,
    5.77551, 5.72719, 5.67939, 5.63443, 5.59236, 5.55322, 5.51708, 5.48399, 5.45402, 5.42723,
    5.39588, 5.36425, 5.33386, 5.30472, 5.27688, 5.25064, 5.228, 5.20667, 5.1866, 5.16539, 5.14401,
    5.12326, 5.10314, 5.0649, 5.04681, 5.02944, 5.0128, 4.99693, 4.98203, 4.96818, 4.95524,
    4.94324, 4.93219, 4.92215, 4.91312, 4.90515, 4.89827, 4.89251, 4.8879, 4.88449, 4.87824,
    4.87063, 4.86324, 4.85609, 4.84918, 4.84252, 4.83611, 4.82998, 4.82412, 4.81854, 4.81327,
    4.8083, 4.80365, 4.7989, 4.79286, 4.78685, 4.78088, 4.77494, 4.76904, 4.76318, 4.75736,
    4.75159, 4.74586, 4.74019, 4.73456, 4.72899, 4.72349, 4.72096};
static_assert (std::size (kTableG) == std::size (kTableA));
constexpr double kAlphaG[] = {-25.0, -20.0, -15.0, -10.0, -5.0, 0.0};
constexpr double kAlpha[] = {0.26692, 0.25016, 0.23679, 0.22228, 0.21055, 0.20000};

constexpr double kC = 0.0631;            // Moore and others (2016)
constexpr double kHighE = 1.0e10;        // excitation of 100 dB: above it N' grows as E^0.2
constexpr double kHighDivisor = 1.0707;  // which keeps N' continuous there: C (E / 1.0707)^0.2
constexpr double kLevelSlope = 0.35;     // the lower side's flattening with level, per dB over 51
constexpr double kLevelPivot = 51.0;
constexpr double kQuietSignal = 1.0e-10; // a signal's excitation under this counts as none

// A table's value at x, linear between its points, on along the end segments outside.
double along (const double* xs, const double* ys, int count, double x) noexcept
{
    int i = 1;
    while (i < count - 1 && x > xs[i])
        ++i;
    const double t = (x - xs[i - 1]) / (xs[i] - xs[i - 1]);
    return ys[i - 1] + t * (ys[i] - ys[i - 1]);
}

// Detection efficiency K in dB (Moore, Glasberg and Baer 1997): -3 dB from 1 kHz up; below, a
// fourth-order fit in log10 f to their figure, made by Dominic Ward (the loudness library,
// GPL-3.0), held at its 50 Hz value below 50 Hz.
double kDb (double hz) noexcept
{
    if (hz >= 1000.0)
        return -3.0;
    const double x = std::log10 (std::max (hz, 50.0));
    return (((4.4683421395470813 * x - 49.680265975480935) * x + 212.89091871289099) * x - 418.88552055717832) * x +
           317.07466358701885;
}

double rawErb (double hz) noexcept { return 24.673 * (0.004368 * hz + 1.0); }
double slopeAt (double hz) noexcept { return 4.0 * hz / rawErb (hz); } // a roex filter's p

// (1 + u) exp (-u), the rounded exponential's weight at u = p |g|
double exactPhi (double u) noexcept { return (1.0 + u) * std::exp (-u); }

// Single precision, for the excitation's lower sides (whose weights change with level) and for the
// specific loudness, four filters at a time: 2^y as 2^n 2^f, n the nearest whole number to y and
// f within half of one, 2^f by its series to the sixth power (within 2e-7 of it), 2^n in the
// exponent's bits, y held within [-126, 127]; log2 x for x > 0 from the exponent's bits and the
// mantissa m (taken into [sqrt 0.5, sqrt 2)) as 2 atanh ((m - 1) / (m + 1)) / ln 2 by its series
// to the seventh power (within 5e-8); x^y as 2^(y log2 x); the weight (1 + u) exp (-u) of a
// rounded exponential, u held at 87 (a weight of 3e-36, as good as none).
constexpr float kLog2e = 1.44269504f;
constexpr float kPhiMostU = 87.0f;
constexpr float kExp2Series[7] = {1.0f, 0.69314718f, 0.24022651f, 5.5504109e-2f, 9.6181291e-3f, 1.3333558e-3f, 1.5403530e-4f};
constexpr float kTwoOverLn2 = 2.88539008f;

#if MIXDOME_HEARING_SSE2
inline __m128 exp2Fast4 (__m128 y) noexcept
{
    y = _mm_min_ps (_mm_max_ps (y, _mm_set1_ps (-126.0f)), _mm_set1_ps (127.0f));
    const __m128i n = _mm_cvtps_epi32 (y); // to the nearest
    const __m128 f = _mm_sub_ps (y, _mm_cvtepi32_ps (n));
    __m128 s = _mm_set1_ps (kExp2Series[6]);
    for (int k = 5; k >= 0; --k)
        s = _mm_add_ps (_mm_mul_ps (s, f), _mm_set1_ps (kExp2Series[k]));
    return _mm_mul_ps (s, _mm_castsi128_ps (_mm_slli_epi32 (_mm_add_epi32 (n, _mm_set1_epi32 (127)), 23)));
}

inline __m128 log2Fast4 (__m128 x) noexcept
{
    const __m128i bits = _mm_castps_si128 (x);
    __m128i n = _mm_sub_epi32 (_mm_srli_epi32 (bits, 23), _mm_set1_epi32 (127));
    __m128 m = _mm_castsi128_ps (_mm_or_si128 (_mm_and_si128 (bits, _mm_set1_epi32 (0x007fffff)), _mm_set1_epi32 (0x3f800000)));
    const __m128 over = _mm_cmpgt_ps (m, _mm_set1_ps (1.41421356f));
    m = _mm_or_ps (_mm_and_ps (over, _mm_mul_ps (m, _mm_set1_ps (0.5f))), _mm_andnot_ps (over, m));
    n = _mm_sub_epi32 (n, _mm_castps_si128 (over)); // over is -1 where m was halved
    const __m128 one = _mm_set1_ps (1.0f);
    const __m128 r = _mm_div_ps (_mm_sub_ps (m, one), _mm_add_ps (m, one)), r2 = _mm_mul_ps (r, r);
    __m128 s = _mm_set1_ps (1.0f / 7.0f);
    s = _mm_add_ps (_mm_mul_ps (s, r2), _mm_set1_ps (1.0f / 5.0f));
    s = _mm_add_ps (_mm_mul_ps (s, r2), _mm_set1_ps (1.0f / 3.0f));
    s = _mm_add_ps (_mm_mul_ps (s, r2), one);
    return _mm_add_ps (_mm_cvtepi32_ps (n), _mm_mul_ps (_mm_mul_ps (s, r), _mm_set1_ps (kTwoOverLn2)));
}

inline __m128 powFast4 (__m128 x, __m128 y) noexcept { return exp2Fast4 (_mm_mul_ps (y, log2Fast4 (x))); }

inline __m128 phiFast4 (__m128 u) noexcept
{
    u = _mm_min_ps (_mm_max_ps (u, _mm_setzero_ps ()), _mm_set1_ps (kPhiMostU));
    return _mm_mul_ps (_mm_add_ps (_mm_set1_ps (1.0f), u), exp2Fast4 (_mm_mul_ps (u, _mm_set1_ps (-kLog2e))));
}

inline float sum4 (__m128 v) noexcept
{
    const __m128 h = _mm_add_ps (v, _mm_movehl_ps (v, v));
    return _mm_cvtss_f32 (_mm_add_ss (h, _mm_shuffle_ps (h, h, 1)));
}

// four doubles as floats, and back
inline __m128 load4 (const double* x) noexcept { return _mm_movelh_ps (_mm_cvtpd_ps (_mm_loadu_pd (x)), _mm_cvtpd_ps (_mm_loadu_pd (x + 2))); }
inline void store4 (double* out, __m128 v) noexcept
{
    _mm_storeu_pd (out, _mm_cvtps_pd (v));
    _mm_storeu_pd (out + 2, _mm_cvtps_pd (_mm_movehl_ps (v, v)));
}
#else
inline float phiFast (float u) noexcept
{
    u = std::min (std::max (u, 0.0f), kPhiMostU);
    const float y = -u * kLog2e;
    const float n = std::nearbyint (y);
    const float f = y - n;
    float s = kExp2Series[6];
    for (int k = 5; k >= 0; --k)
        s = s * f + kExp2Series[k];
    const int32_t bits = (static_cast<int32_t> (n) + 127) * (1 << 23);
    float scale;
    std::memcpy (&scale, &bits, sizeof (scale));
    return (1.0f + u) * s * scale;
}
#endif

inline int roundUp4 (int n) noexcept { return (n + 3) / 4 * 4; }

// a lower side's padding: u at its most, so no weight
constexpr float kNoLower = 1000.0f;

// What the specific loudness needs at each filter of the grid
struct GridParams
{
    std::array<double, kGrid> cam {}, hz {}, slope {}, thr {}, g {}, a {}, alpha {}, aAlpha {}, k {}, atThreshold {};
    std::array<double, kGrid> thrAlpha {}; // (G E_THRQ + A)^alpha
    std::array<int, kGrid> octave {};      // the octave band whose half-octave edges hold the centre
    // the same in single precision, for four filters at a time
    std::array<float, kGrid> fThr {}, fG {}, fA {}, fAlpha {}, fAAlpha {}, fK {}, fThrAlpha {}, fAtThreshold {};
    double slope1k = 0.0;
    double inhibition = 0.0;

    GridParams ()
    {
        slope1k = slopeAt (1000.0);
        // equal ears: each one's specific loudness divided by 2 / (1 + sech (1)^1.5978)
        inhibition = 2.0 / (1.0 + std::pow (1.0 / std::cosh (1.0), 1.5978));
        for (int i = 0; i < kGrid; ++i)
        {
            const size_t s = static_cast<size_t> (i);
            cam[s] = gridCam (i);
            hz[s] = hzOf (cam[s]);
            slope[s] = slopeAt (hz[s]);
            const double thrDb = thresholdExcitationDb (hz[s]);
            thr[s] = std::pow (10.0, thrDb / 10.0);
            const double gDb = kThresholdHighDb - thrDb;
            g[s] = std::pow (10.0, gDb / 10.0);
            a[s] = along (kTableG, kTableA, static_cast<int> (std::size (kTableG)), gDb);
            alpha[s] = along (kAlphaG, kAlpha, static_cast<int> (std::size (kAlphaG)), gDb);
            aAlpha[s] = std::pow (a[s], alpha[s]);
            k[s] = std::pow (10.0, kDb (hz[s]) / 10.0);
            thrAlpha[s] = std::pow (g[s] * thr[s] + a[s], alpha[s]);
            atThreshold[s] = thrAlpha[s] - aAlpha[s];
            octave[s] = std::clamp (static_cast<int> (std::floor (std::log2 (hz[s] / kOctaveHz[0]) + 0.5)), 0, kOctaves - 1);
            fThr[s] = static_cast<float> (thr[s]);
            fG[s] = static_cast<float> (g[s]);
            fA[s] = static_cast<float> (a[s]);
            fAlpha[s] = static_cast<float> (alpha[s]);
            fAAlpha[s] = static_cast<float> (aAlpha[s]);
            fK[s] = static_cast<float> (k[s]);
            fThrAlpha[s] = static_cast<float> (thrAlpha[s]);
            fAtThreshold[s] = static_cast<float> (atThreshold[s]);
        }
    }
};

const GridParams& grid ()
{
    static const GridParams p;
    return p;
}

} // namespace

double erbHz (double hz) noexcept { return rawErb (hz); }
double camOf (double hz) noexcept { return 21.366 * std::log10 (0.004368 * hz + 1.0); }
double hzOf (double cam) noexcept { return (std::pow (10.0, cam / 21.366) - 1.0) / 0.004368; }
double gridHz (int i) noexcept { return hzOf (gridCam (i)); }

double earGainDb (double hz) noexcept
{
    if (hz <= kEarHz[0])
        return kFreeFieldDb[0] + kMiddleEarDb[0];
    if (hz >= kEarHz[kEarPoints - 1])
        return kFreeFieldDb[kEarPoints - 1] + kMiddleEarDb[kEarPoints - 1];
    int i = 1;
    while (hz > kEarHz[i])
        ++i;
    const double t = std::log (hz / kEarHz[i - 1]) / std::log (kEarHz[i] / kEarHz[i - 1]);
    const double lo = kFreeFieldDb[i - 1] + kMiddleEarDb[i - 1], hi = kFreeFieldDb[i] + kMiddleEarDb[i];
    return lo + t * (hi - lo);
}

double thresholdExcitationDb (double hz) noexcept
{
    if (hz >= 500.0)
        return kThresholdHighDb;
    return along (kThresholdHz, kThresholdDb, static_cast<int> (std::size (kThresholdHz)), hz);
}

void Ear::setComponents (const double* hz, int count)
{
    const GridParams& p = grid ();
    hz_.assign (hz, hz + count);
    gain_.resize (hz_.size ());
    for (size_t j = 0; j < hz_.size (); ++j)
        gain_[j] = std::pow (10.0, earGainDb (hz_[j]) / 10.0);

    // the level per ERB at each component: the others through a roex filter centred on it,
    // whose slopes do not change with level (ANSI S3.4-2007)
    padded_ = roundUp4 (count) + 4;
    spreadFrom_.assign (hz_.size (), 0);
    spreadCount_.assign (hz_.size (), 0);
    spreadAt_.assign (hz_.size (), 0);
    spread_.clear ();
    for (int j = 0; j < count; ++j)
    {
        const double pj = slopeAt (hz_[static_cast<size_t> (j)]);
        int from = count, to = 0;
        for (int m = 0; m < count; ++m)
        {
            const double g = (hz_[static_cast<size_t> (m)] - hz_[static_cast<size_t> (j)]) / hz_[static_cast<size_t> (j)];
            if (g <= 4.0 && exactPhi (pj * std::abs (g)) > 1.0e-12)
            {
                from = std::min (from, m);
                to = std::max (to, m + 1);
            }
        }
        to = std::max (from, to);
        spreadFrom_[static_cast<size_t> (j)] = from;
        spreadCount_[static_cast<size_t> (j)] = roundUp4 (to - from);
        spreadAt_[static_cast<size_t> (j)] = static_cast<int> (spread_.size ());
        for (int m = from; m < from + roundUp4 (to - from); ++m)
        {
            const double g = (m < to ? hz_[static_cast<size_t> (m)] - hz_[static_cast<size_t> (j)] : 1.0e9) / hz_[static_cast<size_t> (j)];
            spread_.push_back (g <= 4.0 ? static_cast<float> (exactPhi (pj * std::abs (g))) : 0.0f);
        }
    }

    // the grid's filters: every component under a centre, its weight set by level when the
    // excitation is made; those at or over it with fixed weights, out to g = 4. Rows of four.
    lowT_.clear ();
    lowFloor_.clear ();
    upW_.clear ();
    for (int i = 0; i < kGrid; ++i)
    {
        const size_t s = static_cast<size_t> (i);
        const double fc = p.hz[s], pu = p.slope[s];
        lowAt_[s] = static_cast<int> (lowT_.size ());
        int below = 0;
        while (below < count && hz_[static_cast<size_t> (below)] < fc)
            ++below;
        lowCount_[s] = roundUp4 (below);
        for (int j = 0; j < lowCount_[s]; ++j)
        {
            const double g = j < below ? (fc - hz_[static_cast<size_t> (j)]) / fc : 0.0;
            lowT_.push_back (static_cast<float> (pu * g));
            lowFloor_.push_back (j < below ? static_cast<float> (0.1 * g) : kNoLower);
        }
        upAt_[s] = static_cast<int> (upW_.size ());
        upFirst_[s] = below;
        int over = 0;
        for (int j = below; j < count; ++j)
        {
            const double g = (hz_[static_cast<size_t> (j)] - fc) / fc;
            if (g > 4.0 || exactPhi (pu * g) <= 1.0e-12)
                break; // the weight only falls from here
            ++over;
        }
        upCount_[s] = roundUp4 (over);
        for (int j = 0; j < upCount_[s]; ++j)
        {
            const double g = j < over ? (hz_[static_cast<size_t> (below + j)] - fc) / fc : 0.0;
            upW_.push_back (j < over ? static_cast<float> (exactPhi (pu * g)) : 0.0f);
        }
    }
}

void Ear::excitation (const double* power, float* scratch, double* e) const noexcept
{
    const GridParams& p = grid ();
    const int n = components ();
    float* in = scratch;            // at the cochlea, zeros past the components
    float* level = scratch + padded_; // per component: the lower side's factor
    for (int j = 0; j < n; ++j)
        in[j] = static_cast<float> (std::max (power[j], 0.0) * gain_[static_cast<size_t> (j)]);
    for (int j = n; j < padded_; ++j)
        in[j] = level[j] = 0.0f;
    for (int j = 0; j < n; ++j)
    {
        const size_t s = static_cast<size_t> (j);
        const float* w = spread_.data () + spreadAt_[s];
        const float* x4 = in + spreadFrom_[s];
#if MIXDOME_HEARING_SSE2
        __m128 acc = _mm_setzero_ps ();
        for (int m = 0; m < spreadCount_[s]; m += 4)
            acc = _mm_add_ps (acc, _mm_mul_ps (_mm_loadu_ps (w + m), _mm_loadu_ps (x4 + m)));
        const float sum = sum4 (acc);
#else
        float sum = 0.0f;
        for (int m = 0; m < spreadCount_[s]; ++m)
            sum += w[m] * x4[m];
#endif
        const double x = sum > 0.0f ? 10.0 * std::log10 (static_cast<double> (sum)) : -100.0;
        // p_l = p_u (1 - 0.35 (X - 51) / p(1 kHz)), at least 0.1
        level[j] = static_cast<float> (1.0 - kLevelSlope * (x - kLevelPivot) / p.slope1k);
    }
    for (int i = 0; i < kGrid; ++i)
    {
        const size_t s = static_cast<size_t> (i);
        const float* t = lowT_.data () + lowAt_[s];
        const float* floor = lowFloor_.data () + lowAt_[s];
        const float* w = upW_.data () + upAt_[s];
        const float* over = in + upFirst_[s];
#if MIXDOME_HEARING_SSE2
        __m128 acc = _mm_setzero_ps ();
        for (int j = 0; j < lowCount_[s]; j += 4)
        {
            const __m128 u = _mm_max_ps (_mm_mul_ps (_mm_loadu_ps (t + j), _mm_loadu_ps (level + j)), _mm_loadu_ps (floor + j));
            acc = _mm_add_ps (acc, _mm_mul_ps (phiFast4 (u), _mm_loadu_ps (in + j)));
        }
        for (int j = 0; j < upCount_[s]; j += 4)
            acc = _mm_add_ps (acc, _mm_mul_ps (_mm_loadu_ps (w + j), _mm_loadu_ps (over + j)));
        const float sum = sum4 (acc);
#else
        float sum = 0.0f;
        for (int j = 0; j < lowCount_[s]; ++j)
            sum += phiFast (std::max (t[j] * level[j], floor[j])) * in[j];
        for (int j = 0; j < upCount_[s]; ++j)
            sum += w[j] * over[j];
#endif
        e[i] = std::max (static_cast<double> (sum), 1.0e-10);
    }
}

namespace {

// One filter's specific loudness in quiet, and within a total, in double precision: for excitations
// over 100 dB and where four filters at a time are not to be had.
double specificAt (const GridParams& p, size_t s, double x) noexcept
{
    if (x >= kHighE)
        return kC * std::pow (x / kHighDivisor, 0.2);
    double v = kC * (std::pow (p.g[s] * x + p.a[s], p.alpha[s]) - p.aAlpha[s]);
    if (x <= p.thr[s])
        v *= std::pow (2.0 * x / (x + p.thr[s]), 1.5);
    return std::max (v, 0.0);
}

double partialAt (const GridParams& p, size_t s, double es, double total) noexcept
{
    if (es <= kQuietSignal)
        return 0.0;
    const double c2 = kC / std::pow (kHighDivisor, 0.2);
    const double et = std::max (total, es);
    const double en = et - es;                     // the rest's excitation
    const double thrN = p.k[s] * en + p.thr[s];    // the signal's threshold within it
    const double g = p.g[s], a = p.a[s], al = p.alpha[s];
    const double quiet = p.atThreshold[s];         // (G E_THRQ + A)^alpha - A^alpha
    double v;
    if (et <= kHighE)
    {
        if (es >= thrN) // equation 17
            v = kC * (std::pow (et * g + a, al) - p.aAlpha[s]) - kC * (std::pow (g * (en + thrN) + a, al) - p.thrAlpha[s]) * std::pow (thrN / es, 0.3);
        else // equation 18
            v = kC * std::pow (2.0 * es / (es + thrN), 1.5) * quiet / (std::pow ((en + thrN) * g + a, al) - std::pow (en * g + a, al)) *
                (std::pow (et * g + a, al) - std::pow (en * g + a, al));
    }
    else
    {
        if (es >= thrN) // equation 19
            v = c2 * std::pow (et, 0.2) - c2 * (std::pow (en + thrN, 0.2) - p.thrAlpha[s] + p.aAlpha[s]) * std::pow (thrN / es, 0.3);
        else // equation 20
            v = kC * std::pow (2.0 * es / (es + thrN), 1.5) * quiet / (std::pow (en + thrN, 0.2) - std::pow (en, 0.2)) *
                (std::pow (et, 0.2) - std::pow (en, 0.2));
    }
    return std::max (v, 0.0);
}

} // namespace

void specificLoudness (const double* e, double* n) noexcept
{
    const GridParams& p = grid ();
    int i = 0;
#if MIXDOME_HEARING_SSE2
    const __m128 c = _mm_set1_ps (static_cast<float> (kC)), high = _mm_set1_ps (static_cast<float> (kHighE));
    for (; i + 4 <= kGrid; i += 4)
    {
        const size_t s = static_cast<size_t> (i);
        const __m128 x = load4 (e + i);
        if (_mm_movemask_ps (_mm_cmpge_ps (x, high)) != 0)
        {
            for (size_t q = s; q < s + 4; ++q)
                n[q] = specificAt (p, q, e[q]);
            continue;
        }
        const __m128 g = _mm_loadu_ps (p.fG.data () + s), a = _mm_loadu_ps (p.fA.data () + s), thr = _mm_loadu_ps (p.fThr.data () + s);
        __m128 v = _mm_mul_ps (c, _mm_sub_ps (powFast4 (_mm_add_ps (_mm_mul_ps (g, x), a), _mm_loadu_ps (p.fAlpha.data () + s)),
                                              _mm_loadu_ps (p.fAAlpha.data () + s)));
        // under the threshold: times (2 E / (E + E_THRQ))^1.5
        const __m128 under = _mm_cmple_ps (x, thr);
        const __m128 near = powFast4 (_mm_div_ps (_mm_add_ps (x, x), _mm_add_ps (x, thr)), _mm_set1_ps (1.5f));
        v = _mm_mul_ps (v, _mm_or_ps (_mm_and_ps (under, near), _mm_andnot_ps (under, _mm_set1_ps (1.0f))));
        store4 (n + i, _mm_max_ps (v, _mm_setzero_ps ()));
    }
#endif
    for (; i < kGrid; ++i)
        n[i] = specificAt (p, static_cast<size_t> (i), e[i]);
}

void partialSpecificLoudness (const double* eSignal, const double* eTotal, double* n) noexcept
{
    const GridParams& p = grid ();
    int i = 0;
#if MIXDOME_HEARING_SSE2
    const __m128 c = _mm_set1_ps (static_cast<float> (kC)), high = _mm_set1_ps (static_cast<float> (kHighE));
    const __m128 quietSignal = _mm_set1_ps (static_cast<float> (kQuietSignal)), zero = _mm_setzero_ps ();
    for (; i + 4 <= kGrid; i += 4)
    {
        const size_t s = static_cast<size_t> (i);
        const __m128 es = load4 (eSignal + i), et = _mm_max_ps (load4 (eTotal + i), es);
        if (_mm_movemask_ps (_mm_cmpgt_ps (et, high)) != 0)
        {
            for (size_t q = s; q < s + 4; ++q)
                n[q] = partialAt (p, q, eSignal[q], eTotal[q]);
            continue;
        }
        const __m128 heard = _mm_cmpgt_ps (es, quietSignal);
        const __m128 esSafe = _mm_max_ps (es, quietSignal);
        const __m128 g = _mm_loadu_ps (p.fG.data () + s), a = _mm_loadu_ps (p.fA.data () + s), al = _mm_loadu_ps (p.fAlpha.data () + s);
        const __m128 en = _mm_sub_ps (et, es);                                                                  // the rest's
        const __m128 thrN = _mm_add_ps (_mm_mul_ps (_mm_loadu_ps (p.fK.data () + s), en), _mm_loadu_ps (p.fThr.data () + s)); // the threshold within it
        const __m128 pTotal = powFast4 (_mm_add_ps (_mm_mul_ps (et, g), a), al);
        const __m128 pOver = powFast4 (_mm_add_ps (_mm_mul_ps (_mm_add_ps (en, thrN), g), a), al);
        const __m128 pRest = powFast4 (_mm_add_ps (_mm_mul_ps (en, g), a), al);
        // equation 17, the signal at or over its threshold
        const __m128 v17 = _mm_sub_ps (_mm_mul_ps (c, _mm_sub_ps (pTotal, _mm_loadu_ps (p.fAAlpha.data () + s))),
                                       _mm_mul_ps (_mm_mul_ps (c, _mm_sub_ps (pOver, _mm_loadu_ps (p.fThrAlpha.data () + s))),
                                                   powFast4 (_mm_div_ps (thrN, esSafe), _mm_set1_ps (0.3f))));
        // equation 18, under it
        const __m128 near = powFast4 (_mm_div_ps (_mm_add_ps (esSafe, esSafe), _mm_add_ps (esSafe, thrN)), _mm_set1_ps (1.5f));
        const __m128 v18 = _mm_mul_ps (_mm_div_ps (_mm_mul_ps (_mm_mul_ps (c, near), _mm_loadu_ps (p.fAtThreshold.data () + s)), _mm_sub_ps (pOver, pRest)),
                                       _mm_sub_ps (pTotal, pRest));
        const __m128 over = _mm_cmpge_ps (es, thrN);
        const __m128 v = _mm_max_ps (_mm_or_ps (_mm_and_ps (over, v17), _mm_andnot_ps (over, v18)), zero);
        store4 (n + i, _mm_and_ps (heard, v));
    }
#endif
    for (; i < kGrid; ++i)
        n[i] = partialAt (p, static_cast<size_t> (i), eSignal[i], eTotal[i]);
}

void octaveMargins (const double* eSignal, const double* eTotal, float* marginDb) noexcept
{
    const GridParams& p = grid ();
    for (int b = 0; b < kOctaves; ++b)
        marginDb[b] = kNoMargin;
    for (int i = 0; i < kGrid; ++i)
    {
        const size_t s = static_cast<size_t> (i);
        const double es = eSignal[i];
        if (!(es > p.thr[s]))
            continue;
        const double en = std::max (eTotal[i] - es, 0.0);
        const float m = static_cast<float> (10.0 * std::log10 (es / (p.k[s] * en + p.thr[s])));
        float& o = marginDb[p.octave[s]];
        o = std::max (o, m);
    }
}

double loudness (const double* n) noexcept
{
    double sum = 0.0;
    for (int i = 0; i < kGrid; ++i)
        sum += n[i];
    return sum * kCamStep * 2.0 / grid ().inhibition;
}

Heard summarise (const double* heard, const double* alone) noexcept
{
    const GridParams& p = grid ();
    Heard h;
    const double scale = kCamStep * 2.0 / p.inhibition;
    double sum = 0.0, moment = 0.0;
    for (int i = 0; i < kGrid; ++i)
    {
        const size_t s = static_cast<size_t> (i);
        sum += heard[i];
        moment += heard[i] * p.cam[s];
        const size_t b = static_cast<size_t> (p.octave[s]);
        h.octave[b] += static_cast<float> (heard[i] * scale);
        h.octaveAlone[b] += static_cast<float> (alone[i] * scale);
        h.alone += alone[i];
    }
    h.alone *= scale;
    if (!(sum > 0.0))
        return Heard {};
    h.sone = sum * scale;
    h.centreHz = hzOf (moment / sum);
    // the quarter points: each filter holds its share over a quarter Cam centred on it
    auto point = [&] (double share) {
        const double want = share * sum;
        double run = 0.0;
        for (int i = 0; i < kGrid; ++i)
        {
            if (run + heard[i] >= want && heard[i] > 0.0)
                return hzOf (p.cam[static_cast<size_t> (i)] - 0.5 * kCamStep + kCamStep * (want - run) / heard[i]);
            run += heard[i];
        }
        return hzOf (p.cam[kGrid - 1] + 0.5 * kCamStep);
    };
    h.lowHz = point (0.25);
    h.highHz = point (0.75);
    return h;
}

double powerAt (double meanSquare, double referenceDb) noexcept
{
    // -20 dBFS RMS is a mean square of 0.5 x 10^-2; it is heard at referenceDb
    return std::max (meanSquare, 0.0) / 0.5 * std::pow (10.0, (20.0 + referenceDb) / 10.0);
}

} // namespace MixDome::Hearing
