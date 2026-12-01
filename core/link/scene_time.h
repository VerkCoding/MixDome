// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// When a scene was written: the steady clock in microseconds, its low 32 bits.
// On Windows the steady clock is the performance counter, the same in every process, so the
// Stage's window may read it in another process than the analysis. The 32 bits wrap after 71
// minutes; the difference of two readings (unsigned) is right for anything shorter.
//
// Read on the Stage's analysis thread and the window's UI thread only, never on an audio
// thread: that is why it is not in slot_io.h.

#pragma once

#include <chrono>
#include <cstdint>

namespace MixDome {

inline uint32_t sceneMicros () noexcept
{
    using namespace std::chrono;
    return static_cast<uint32_t> (duration_cast<microseconds> (steady_clock::now ().time_since_epoch ()).count ());
}

} // namespace MixDome
