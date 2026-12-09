// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// What a record read from the link must hold before anything is made of it. The link is shared
// with other processes (another build of the same layout, a process that ended halfway through a
// write) and carries what the audio before each Node was (a plug-in gone wrong can put out values
// that are not numbers), so a record is taken as data from outside: its counts and sizes within
// what the layout and the measuring make, and every value a number within what audio can give.
// A record that is not is left out, as one never sent: a single value that is not a number would
// stay in every sum the analysis keeps with forgetting, and a count past the record's arrays would
// read past them.

#pragma once

#include "core/measure/records.h"

#include <cstddef>

namespace MixDome {

// Far above any mix (a sample of 10^6, 120 dB over full scale, in the longest frame), far under
// what the sums that hold them can carry: a spectrum's real or imaginary part, and a sum of powers
// (a band's, a hop's).
inline constexpr float kRecordBinMost = 1.0e12f;
inline constexpr double kRecordSumMost = 1.0e32;
// a frame's size: the measuring's (core/measure/measurer.cpp), a power of two in this range
inline constexpr uint32_t kRecordSizeLeast = 2048;
inline constexpr uint32_t kRecordSizeMost = 1u << 20;
// a sample rate, a hop's length in samples, a position on the timeline
inline constexpr double kRecordRateLeast = 1000.0;
inline constexpr double kRecordRateMost = 1.0e7;
inline constexpr uint32_t kRecordHopMost = 1u << 24;
inline constexpr int64_t kRecordPositionMost = int64_t (1) << 60;
// a Node's frame offset, in samples (the lag the Stage sets is a few samples; a minute's is far past it)
inline constexpr int64_t kRecordOffsetMost = int64_t (1) << 24;

bool usable (const HopRecord& hop) noexcept;
bool usable (const FrameRecord& frame) noexcept;

// every one of n values a number with |v| <= most
bool numbersWithin (const float* v, size_t n, float most) noexcept;

} // namespace MixDome
