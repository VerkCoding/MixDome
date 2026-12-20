// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// Writing and reading a slot. Everything here is plain memory and atomics: no lock, no
// allocation, no call into the operating system, so all of it may run on an audio thread.
//
// The sequence lock: a writer and a reader may touch a record at the same moment. The
// reader finds out from the sequence number and drops what it copied; it never uses it.

#pragma once

#include "core/measure/measurer.h"
#include "layout.h"

#include <atomic>
#include <cstdint>
#include <cstring>

namespace MixDome {

// The one writer of a slot's records: the instance that owns the slot.
class SlotWriter final : public RecordSink
{
public:
    void bind (Slot* slot) noexcept
    {
        slot_ = slot;
        hops_ = slot ? slot->hopCount.load (std::memory_order_relaxed) : 0;
        frames_ = slot ? slot->frameCount.load (std::memory_order_relaxed) : 0;
        configSeen_ = 0;
    }
    bool bound () const noexcept { return slot_ != nullptr; }

    // Once per processed block.
    void beat () noexcept
    {
        slot_->heartbeat.store (slot_->heartbeat.load (std::memory_order_relaxed) + 1, std::memory_order_release);
    }

    void onHop (const HopRecord& hop) noexcept override
    {
        HopCell& cell = slot_->hops[hops_ % kHopCells];
        cell.seq.store (2 * hops_ + 1, std::memory_order_relaxed);
        std::atomic_thread_fence (std::memory_order_release);
        std::memcpy (&cell.record, &hop, sizeof (HopRecord));
        cell.seq.store (2 * hops_ + 2, std::memory_order_release);
        slot_->hopCount.store (++hops_, std::memory_order_release);
    }

    void onFrame (const FrameRecord& frame) noexcept override
    {
        FrameCell& cell = slot_->frames[frames_ % kFrameCells];
        cell.seq.store (2 * frames_ + 1, std::memory_order_relaxed);
        std::atomic_thread_fence (std::memory_order_release);
        std::memcpy (&cell.record, &frame, sizeof (FrameRecord));
        cell.seq.store (2 * frames_ + 2, std::memory_order_release);
        slot_->frameCount.store (++frames_, std::memory_order_release);
    }

    // True, with the block in out, when the Stage has written a config since the last look.
    bool takeConfig (ConfigBlock& out) noexcept
    {
        const uint64_t s1 = slot_->configSeq.load (std::memory_order_acquire);
        if (s1 == configSeen_ || (s1 & 1) != 0)
            return false;
        std::memcpy (&out, &slot_->config, sizeof (ConfigBlock));
        std::atomic_thread_fence (std::memory_order_acquire);
        if (slot_->configSeq.load (std::memory_order_relaxed) != s1)
            return false; // being written: next block
        configSeen_ = s1;
        return true;
    }

private:
    Slot* slot_ = nullptr;
    uint64_t hops_ = 0;
    uint64_t frames_ = 0;
    uint64_t configSeen_ = 0;
};

enum class ReadResult
{
    ok,
    notWritten, // record n is not there yet
    lapped,     // record n was overwritten by a later one
    busy,       // it was being written while read: ask again
};

namespace Detail {

template <typename Cell, typename Record>
ReadResult readCell (const Cell& cell, uint64_t n, Record& out) noexcept
{
    const uint64_t want = 2 * n + 2;
    const uint64_t s1 = cell.seq.load (std::memory_order_acquire);
    if (s1 < want)
        return s1 == want - 1 ? ReadResult::busy : ReadResult::notWritten;
    if (s1 > want)
        return ReadResult::lapped;
    std::memcpy (&out, &cell.record, sizeof (Record));
    std::atomic_thread_fence (std::memory_order_acquire);
    const uint64_t s2 = cell.seq.load (std::memory_order_relaxed);
    return s2 == s1 ? ReadResult::ok : ReadResult::lapped;
}

} // namespace Detail

// Record number n (from 0) of the slot's present owner.
inline ReadResult readHop (const Slot& slot, uint64_t n, HopRecord& out) noexcept
{
    if (n >= slot.hopCount.load (std::memory_order_acquire))
        return ReadResult::notWritten;
    return Detail::readCell (slot.hops[n % kHopCells], n, out);
}

inline ReadResult readFrame (const Slot& slot, uint64_t n, FrameRecord& out) noexcept
{
    if (n >= slot.frameCount.load (std::memory_order_acquire))
        return ReadResult::notWritten;
    return Detail::readCell (slot.frames[n % kFrameCells], n, out);
}

// The Stage's side of the config channel (one writer: the Stage, or a test's tool).
inline void writeConfig (Slot& slot, const ConfigBlock& config) noexcept
{
    const uint64_t s = slot.configSeq.load (std::memory_order_relaxed);
    slot.configSeq.store (s + 1, std::memory_order_relaxed);
    std::atomic_thread_fence (std::memory_order_release);
    std::memcpy (&slot.config, &config, sizeof (ConfigBlock));
    slot.configSeq.store (s + 2, std::memory_order_release);
}

// The frame offset the slot's config holds (what its Node frames with once it has taken it), or 0
// when no read of it came out whole.
inline int64_t configOffset (const Slot& slot) noexcept
{
    for (int tries = 0; tries < 8; ++tries)
    {
        const uint64_t s1 = slot.configSeq.load (std::memory_order_acquire);
        if (s1 & 1)
            continue;
        int64_t offset;
        std::memcpy (&offset, &slot.config.frameOffset, sizeof (offset));
        std::atomic_thread_fence (std::memory_order_acquire);
        if (slot.configSeq.load (std::memory_order_relaxed) == s1)
            return offset;
    }
    return 0;
}

inline bool readId (const Slot& slot, uint8_t out[16]) noexcept
{
    for (int tries = 0; tries < 8; ++tries)
    {
        const uint64_t s1 = slot.idSeq.load (std::memory_order_acquire);
        if (s1 & 1)
            continue;
        std::memcpy (out, slot.id, 16);
        std::atomic_thread_fence (std::memory_order_acquire);
        if (slot.idSeq.load (std::memory_order_relaxed) == s1)
            return true;
    }
    return false;
}

// The scene into the link, behind its sequence number: the Stage's analysis is its one writer
// (and tools/stage_window_test, with made-up scenes). writtenMicros: when, by sceneMicros ().
inline void writeScene (Scene& shared, const Scene& local, uint32_t writtenMicros) noexcept
{
    const uint64_t seq = shared.seq.load (std::memory_order_relaxed);
    shared.seq.store (seq + 1, std::memory_order_relaxed);
    std::atomic_thread_fence (std::memory_order_release);
    shared.number = local.number;
    shared.stepMicros = local.stepMicros;
    shared.stepMicrosMean = local.stepMicrosMean;
    shared.parts = local.parts < kSlotCount ? local.parts : kSlotCount;
    shared.writtenMicros = writtenMicros;
    shared.solves = local.solves;
    shared.response = local.response;
    shared.unexplained = local.unexplained;
    shared.shift = local.shift;
    shared.tapSlot = local.tapSlot;
    shared.detector = local.detector;
    shared.evidence = local.evidence;
    shared.added = local.added;
    std::memcpy (shared.addedBand, local.addedBand, sizeof (shared.addedBand));
    std::memcpy (shared.movement, local.movement, sizeof (shared.movement));
    shared.masking = local.masking;
    shared.way = local.way;
    shared.late = local.late;
    shared.buses = local.buses < kSceneBuses ? local.buses : kSceneBuses;
    std::memcpy (shared.bus, local.bus, sizeof (SceneBus) * shared.buses);
    std::memcpy (shared.part, local.part, sizeof (ScenePart) * shared.parts);
    shared.seq.store (seq + 2, std::memory_order_release);
}

// The scene the Stage's analysis wrote, copied whole (only the parts in use), or false when
// every try met it being written.
inline bool readScene (const Scene& shared, Scene& out, int tries = 200) noexcept
{
    for (int i = 0; i < tries; ++i)
    {
        const uint64_t s1 = shared.seq.load (std::memory_order_acquire);
        if (s1 & 1)
            continue;
        out.number = shared.number;
        out.stepMicros = shared.stepMicros;
        out.stepMicrosMean = shared.stepMicrosMean;
        out.writtenMicros = shared.writtenMicros;
        out.solves = shared.solves;
        out.response = shared.response;
        out.unexplained = shared.unexplained;
        out.shift = shared.shift;
        out.tapSlot = shared.tapSlot;
        out.detector = shared.detector;
        out.evidence = shared.evidence;
        out.added = shared.added;
        std::memcpy (out.addedBand, shared.addedBand, sizeof (out.addedBand));
        std::memcpy (out.movement, shared.movement, sizeof (out.movement));
        out.masking = shared.masking;
        out.way = shared.way;
        out.late = shared.late;
        out.buses = shared.buses < kSceneBuses ? shared.buses : kSceneBuses;
        std::memcpy (out.bus, shared.bus, sizeof (SceneBus) * out.buses);
        out.parts = shared.parts < kSlotCount ? shared.parts : kSlotCount;
        std::memcpy (out.part, shared.part, sizeof (ScenePart) * out.parts);
        std::atomic_thread_fence (std::memory_order_acquire);
        if (shared.seq.load (std::memory_order_relaxed) == s1)
            return true;
    }
    return false;
}

// Is someone alive, without a clock: the watcher counts the samples it has itself processed
// since the other's heartbeat last moved.
struct Watch
{
    uint64_t last = 0;
    int64_t quiet = 0; // samples since the heartbeat moved
    bool seen = false;

    void look (uint64_t heartbeat, int32_t samples) noexcept
    {
        if (!seen || heartbeat != last)
        {
            seen = true;
            last = heartbeat;
            quiet = 0;
        }
        else
            quiet += samples;
    }
    void forget () noexcept { seen = false; quiet = 0; }
    bool quietFor (double seconds, double sampleRate) const noexcept { return static_cast<double> (quiet) >= seconds * sampleRate; }
};

} // namespace MixDome
