// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The newest records of one measurer, kept in fixed memory: 64 hops (about 1.3 s) and
// 12 frames (about 0.5 s), as DESIGN.md section 5.3 sizes a slot. One writer, read from the
// same thread only. A test helper: the plug-in writes into the link's slots
// (core/link), whose rings other threads and processes can read.

#pragma once

#include "core/measure/measurer.h"

#include <array>
#include <cstdint>

namespace MixDome {

class RecordRing final : public RecordSink
{
public:
    static constexpr uint64_t kHops = 64;
    static constexpr uint64_t kFrames = 12;

    void clear () noexcept { hopCount_ = frameCount_ = 0; }

    void onHop (const HopRecord& hop) noexcept override { hops_[hopCount_++ % kHops] = hop; }
    void onFrame (const FrameRecord& frame) noexcept override { frames_[frameCount_++ % kFrames] = frame; }

    // Records written since clear(); record i is still held while i + capacity >= count.
    uint64_t hopCount () const noexcept { return hopCount_; }
    uint64_t frameCount () const noexcept { return frameCount_; }
    const HopRecord& hop (uint64_t i) const noexcept { return hops_[i % kHops]; }
    const FrameRecord& frame (uint64_t i) const noexcept { return frames_[i % kFrames]; }

private:
    std::array<HopRecord, kHops> hops_ {};
    std::array<FrameRecord, kFrames> frames_ {};
    uint64_t hopCount_ = 0;
    uint64_t frameCount_ = 0;
};

} // namespace MixDome
