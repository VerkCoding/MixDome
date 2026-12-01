// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// link_stress <seconds> [writers = every Node slot] [role = both | writer | reader] [link name]
//
// Writers and a reader hammering a link as fast as they can. Each writer
// owns a slot and writes hop and frame records whose content can be checked from the record
// alone; the reader takes the newest and the oldest records of every slot and checks them.
// A record that the sequence lock let through and whose content is wrong is a torn record:
// there must be none. With role writer and role reader, two programs do the same on one
// named link.

#include "core/link/link.h"
#include "core/link/slot_io.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace MixDome;

namespace {

std::atomic<bool> gStop {false};

void makeHop (HopRecord& h, uint32_t slot, uint64_t n)
{
    h.position = static_cast<int64_t> (n);
    h.running = static_cast<int64_t> (n) * 3 + slot;
    h.sampleRate = 48000.0;
    h.sumLL = static_cast<double> (n);
    h.sumRR = static_cast<double> (n) * 31.0 + slot;
    h.sumLR = h.sumLL + h.sumRR;
    h.peakL = static_cast<float> (n % 1000);
    h.peakR = static_cast<float> (slot);
    h.frames = static_cast<uint32_t> (n);
    h.flags = slot;
}

bool hopIsWhole (const HopRecord& h, uint32_t slot, uint64_t n)
{
    return h.position == static_cast<int64_t> (n) && h.running == static_cast<int64_t> (n) * 3 + slot && h.sumLL == static_cast<double> (n) &&
           h.sumRR == static_cast<double> (n) * 31.0 + slot && h.sumLR == h.sumLL + h.sumRR && h.peakL == static_cast<float> (n % 1000) &&
           h.peakR == static_cast<float> (slot) && h.frames == static_cast<uint32_t> (n) && h.flags == slot;
}

void makeFrame (FrameRecord& f, uint32_t slot, uint64_t n)
{
    f.position = static_cast<int64_t> (n);
    f.running = slot;
    f.sampleRate = 48000.0;
    f.size = 2048;
    f.firstBin = 1;
    f.binStep = 2;
    f.binCount = kMaxSentBins;
    f.flags = slot;
    f.reserved = 0;
    for (int b = 0; b < kBands; ++b)
        f.bands[b] = BandStats {static_cast<double> (n + b), 1, 2, 3, 4, 5, 6, 7, static_cast<double> (slot)};
    const float v = static_cast<float> ((n * 7 + slot) % 4096);
    for (int i = 0; i < kMaxSentBins; ++i)
        for (int j = 0; j < 4; ++j)
            f.bins[i][j] = v + static_cast<float> (j);
}

bool frameIsWhole (const FrameRecord& f, uint32_t slot, uint64_t n)
{
    if (f.position != static_cast<int64_t> (n) || f.running != slot || f.flags != slot || f.binCount != kMaxSentBins)
        return false;
    for (int b = 0; b < kBands; ++b)
        if (f.bands[b].pL != static_cast<double> (n + b) || f.bands[b].kC != static_cast<double> (slot))
            return false;
    const float v = static_cast<float> ((n * 7 + slot) % 4096);
    for (int i = 0; i < kMaxSentBins; ++i)
        for (int j = 0; j < 4; ++j)
            if (f.bins[i][j] != v + static_cast<float> (j))
                return false;
    return true;
}

struct Counts
{
    uint64_t ok = 0, busy = 0, lapped = 0, notWritten = 0, torn = 0;
    void add (ReadResult r)
    {
        if (r == ReadResult::busy)
            ++busy;
        else if (r == ReadResult::lapped)
            ++lapped;
        else if (r == ReadResult::notWritten)
            ++notWritten;
    }
};

void writer (Link* link, std::atomic<int>* claimed)
{
    const uint64_t token = Link::newToken ();
    uint8_t id[16];
    Link::newId (id);
    const int index = link->claimNode (token, id);
    if (index < 0)
        return;
    claimed->fetch_add (1);
    const uint32_t slot = static_cast<uint32_t> (index);
    SlotWriter w;
    w.bind (&link->slot (slot));
    auto frame = std::make_unique<FrameRecord> ();
    HopRecord hop;
    uint64_t hops = 0, frames = 0;
    for (uint64_t n = 0; !gStop.load (std::memory_order_relaxed); ++n)
    {
        w.beat ();
        makeHop (hop, slot, hops);
        w.onHop (hop);
        ++hops;
        if ((n & 3) == 0)
        {
            makeFrame (*frame, slot, frames);
            w.onFrame (*frame);
            ++frames;
        }
        if ((n & 63) == 0)
            std::this_thread::yield ();
    }
    link->release (index, token);
}

void reader (Link* link, Counts* hopCounts, Counts* frameCounts)
{
    auto frame = std::make_unique<FrameRecord> ();
    HopRecord hop;
    while (!gStop.load (std::memory_order_relaxed))
        for (uint32_t i = 1; i < kSlotCount; ++i)
        {
            const Slot& s = link->slot (i);
            if (s.kind.load (std::memory_order_acquire) != kSlotNode)
                continue;
            const uint64_t generation = s.generation.load (std::memory_order_acquire);
            const uint64_t hc = s.hopCount.load (std::memory_order_acquire), fc = s.frameCount.load (std::memory_order_acquire);
            // the newest, where a writer is about to write, and the oldest, where it is about to overwrite
            for (uint64_t n : {hc ? hc - 1 : 0, hc >= kHopCells ? hc - kHopCells + 1 : 0, hc})
            {
                const ReadResult r = readHop (s, n, hop);
                if (r == ReadResult::ok)
                {
                    if (hopIsWhole (hop, i, n) || s.generation.load () != generation)
                        ++hopCounts->ok;
                    else if (++hopCounts->torn <= 5)
                        std::printf ("TORN hop: slot %u record %llu holds position %lld\n", i, static_cast<unsigned long long> (n),
                                     static_cast<long long> (hop.position));
                }
                else
                    hopCounts->add (r);
            }
            for (uint64_t n : {fc ? fc - 1 : 0, fc >= kFrameCells ? fc - kFrameCells + 1 : 0, fc})
            {
                const ReadResult r = readFrame (s, n, *frame);
                if (r == ReadResult::ok)
                {
                    if (frameIsWhole (*frame, i, n) || s.generation.load () != generation)
                        ++frameCounts->ok;
                    else if (++frameCounts->torn <= 5)
                        std::printf ("TORN frame: slot %u record %llu holds position %lld\n", i, static_cast<unsigned long long> (n),
                                     static_cast<long long> (frame->position));
                }
                else
                    frameCounts->add (r);
            }
        }
}

} // namespace

int main (int argc, char** argv)
{
    const double seconds = argc > 1 ? std::atof (argv[1]) : 10.0;
    const int writers = argc > 2 ? std::atoi (argv[2]) : static_cast<int> (kNodeSlots);
    const std::string role = argc > 3 ? argv[3] : "both";
    const std::string name = argc > 4 ? argv[4] : "Local\\MixDome-stress-" + std::to_string (Os::currentProcessId ());

    std::string error;
    const std::shared_ptr<Link> link = Link::open (name, true, &error);
    if (!link)
    {
        std::printf ("cannot open the link: %s\n", error.c_str ());
        return 2;
    }

    std::vector<std::thread> threads;
    std::atomic<int> claimed {0};
    Counts hopCounts, frameCounts;
    if (role != "reader")
        for (int i = 0; i < writers; ++i)
            threads.emplace_back (writer, link.get (), &claimed);
    if (role != "writer")
        threads.emplace_back (reader, link.get (), &hopCounts, &frameCounts);

    std::this_thread::sleep_for (std::chrono::duration<double> (seconds));
    uint64_t hops = 0, frames = 0;
    for (uint32_t i = 1; i < kSlotCount; ++i)
    {
        hops += link->slot (i).hopCount.load ();
        frames += link->slot (i).frameCount.load ();
    }
    gStop.store (true);
    for (std::thread& t : threads)
        t.join ();

    std::printf ("link_stress %s: %.0f s", role.c_str (), seconds);
    if (role != "reader")
        std::printf (", %d of %d writers got a slot", claimed.load (), writers);
    std::printf (", %llu hops and %llu frames in the slots\n", static_cast<unsigned long long> (hops), static_cast<unsigned long long> (frames));
    if (role != "writer")
    {
        std::printf ("  hops read:   %llu whole, %llu busy, %llu lapped, %llu not written yet, %llu TORN\n",
                     static_cast<unsigned long long> (hopCounts.ok), static_cast<unsigned long long> (hopCounts.busy),
                     static_cast<unsigned long long> (hopCounts.lapped), static_cast<unsigned long long> (hopCounts.notWritten),
                     static_cast<unsigned long long> (hopCounts.torn));
        std::printf ("  frames read: %llu whole, %llu busy, %llu lapped, %llu not written yet, %llu TORN\n",
                     static_cast<unsigned long long> (frameCounts.ok), static_cast<unsigned long long> (frameCounts.busy),
                     static_cast<unsigned long long> (frameCounts.lapped), static_cast<unsigned long long> (frameCounts.notWritten),
                     static_cast<unsigned long long> (frameCounts.torn));
        if (hopCounts.torn || frameCounts.torn)
            return 1;
        if (hopCounts.ok == 0 || frameCounts.ok == 0)
        {
            std::printf ("  nothing was read whole: no test\n");
            return 1;
        }
    }
    if (role != "reader" && claimed.load () != writers)
        return 1;
    return 0;
}
