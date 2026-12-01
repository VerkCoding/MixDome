// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// What the ear makes of a spectrum (DESIGN.md section 2.1): the Hearing mode's height. A model
// of loudness after Moore and Glasberg, on a spectrum of components: the outer and middle ear
// (ANSI S3.4-2007, free field, frontal), an excitation pattern by rounded-exponential auditory
// filters whose lower side flattens with level, every 0.25 Cam from 1.75 to 39 Cams (about 47 Hz
// to 15 kHz), specific loudness by the parameters of Moore and others (2016), and partial
// loudness, the loudness of a sound within others, by Moore, Glasberg and Baer (1997), equations
// 17 to 20. From a part's specific loudness: where it is heard (the centre of its loudness on the
// ERB-number scale) and how far it spreads; from its excitation within the rest of a mix, how far
// it stands above or under the threshold the rest sets, and its loudness there.
//
// Units: a component's power is its sound pressure at the listener squared, relative to 20 uPa
// (1 = 0 dB SPL); excitation is relative to that of a 1 kHz tone at 0 dB SPL in a free field.
// Nothing here allocates except Ear::setComponents.

#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace MixDome::Hearing {

inline constexpr double kCamLow = 1.75;
inline constexpr double kCamStep = 0.25;
inline constexpr int kGrid = 150; // 1.75 to 39 Cams

// The octave bands of the details' strip: centred 31.5 Hz to 16 kHz, edges a half octave each side.
inline constexpr int kOctaves = 10;
inline constexpr double kOctaveHz[kOctaves] = {31.5, 63.0, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0};

// The ERB scale of ANSI S3.4-2007 (its constants, close to Glasberg and Moore's of 1990).
double erbHz (double hz) noexcept;
double camOf (double hz) noexcept;
double hzOf (double cam) noexcept;
inline double gridCam (int i) noexcept { return kCamLow + kCamStep * i; }
double gridHz (int i) noexcept;

// From a free field, frontal, to the cochlea: the outer ear's gain and the middle ear's
// (ANSI S3.4-2007), in dB, 0 at 1 kHz. Held at its end values below 20 Hz and above 20 kHz.
double earGainDb (double hz) noexcept;
// The excitation at the threshold of hearing (Moore and others 2016), dB.
double thresholdExcitationDb (double hz) noexcept;

// The components of a spectrum, at fixed frequencies, and the filters between them and the grid.
class Ear
{
public:
    // The components' frequencies, ascending, each above 0 Hz. Allocates.
    void setComponents (const double* hz, int count);
    int components () const noexcept { return static_cast<int> (hz_.size ()); }
    const double* componentHz () const noexcept { return hz_.data (); }

    // The excitation pattern on the grid from the components' powers at the listener (above).
    // scratch: scratchFloats () floats.
    void excitation (const double* power, float* scratch, double* e) const noexcept;
    int scratchFloats () const noexcept { return 2 * padded_; }

private:
    std::vector<double> hz_, gain_;          // per component: frequency and the ear's gain (linear)
    int padded_ = 0;                         // the components rounded up to four, and four more
    // per component: the first of the others in its level per ERB, how many (a row of four-float
    // groups), and where its weights begin
    std::vector<int> spreadFrom_, spreadCount_, spreadAt_;
    std::vector<float> spread_;
    // Per filter of the grid, a row of four-float groups: the components under its centre (from
    // the first), each as p_u |g| and the floor 0.1 |g| of its lower side's p |g|; and those at or
    // over it with weights that do not change with level (from upFirst_, out to g = 4).
    std::vector<float> lowT_, lowFloor_, upW_;
    std::array<int, kGrid> lowAt_ {}, lowCount_ {}, upAt_ {}, upFirst_ {}, upCount_ {};
};

// One ear's specific loudness, sone per Cam, on the grid: of a sound in quiet, and of a signal
// within a total (the signal and the rest). The two ears hear alike (speakers in front).
void specificLoudness (const double* e, double* n) noexcept;
void partialSpecificLoudness (const double* eSignal, const double* eTotal, double* n) noexcept;

// The loudness in sones of a sound alike at both ears, from one ear's specific loudness: the two
// ears summed with the binaural inhibition of Moore and Glasberg (2007) for equal ears.
double loudness (const double* n) noexcept;

struct Heard
{
    double centreHz = 0.0;  // the centre of its heard loudness on the ERB-number scale, in Hz
    double lowHz = 0.0;     // where a quarter of its heard loudness lies below
    double highHz = 0.0;    // and where three quarters do
    double sone = 0.0;      // its heard loudness
    double alone = 0.0;     // its loudness on its own
    std::array<float, kOctaves> octave {};      // heard loudness per octave band, sones
    std::array<float, kOctaves> octaveAlone {}; // and on its own
};

// heard: specific loudness as heard (partial, or in quiet when there is no rest); alone: in quiet.
// A sound with no loudness gives a Heard of zeros.
Heard summarise (const double* heard, const double* alone) noexcept;

// How far a signal stands above (+) or under (-) its threshold within a total (the signal and the
// rest), per octave band, in dB: at each filter its excitation against k E_rest + E_THRQ, the
// threshold of Moore, Glasberg and Baer's partial loudness (1997), the band taking the filter that
// stands highest among those where the signal is over its threshold in quiet; kNoMargin where it is
// under it at every filter (the 31.5 Hz band, under the grid, always).
inline constexpr float kNoMargin = -1000.0f;
void octaveMargins (const double* eSignal, const double* eTotal, float* marginDb) noexcept;

// A channel's mean square (full scale 1) as power at the listener: pink noise at -20 dBFS RMS in
// one channel (a full-scale sine being 0 dB) heard at referenceDb SPL from its speaker (83 dB in
// the K-20 calibration).
double powerAt (double meanSquare, double referenceDb) noexcept;

} // namespace MixDome::Hearing
