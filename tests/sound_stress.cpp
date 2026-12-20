// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// sound_stress <seconds> [writers = 4] [times real time = 0: as fast as it goes]
//              [role = both | writer | reader] [link name]
//
// Writers keeping their sound (core/link/sound.h) and a reader taking it, all at the same moment,
// in this process or, with the roles and one link's name, in two. Every frame's value follows from
// its number alone, so a frame that was written over while it was read would show: there must be
// none, however late the reader is (it sleeps longer than a ring now and then), and what it took
// and what it says it lost must make up the whole.
//
// Exit code: 0 when no frame was wrong and none went missing unsaid, 1 otherwise.

#include "core/link/link.h"
#include "core/link/sound.h"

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

using Clock = std::chrono::steady_clock;

std::atomic<bool> gStop {false};

float leftAt (uint64_t f) { return static_cast<float> (f & 0xFFFFFF); }
float rightAt (uint64_t f) { return -static_cast<float> ((f * 3) & 0xFFFFFF); }
int64_t positionAt (uint64_t f) { return static_cast<int64_t> (f) * 5 + 11; }

void write (Slot& slot, uint32_t number, double speed)
{
    SoundWriter w;
    if (!w.make (48000.0))
        return;
    slot.sound.store (w.key (), std::memory_order_release);
    const int sizes[] = {512, 64, 1024, 31, 480, 2048, 1, 128};
    std::vector<float> l (2048), r (2048);
    uint64_t at = 0;
    const auto began = Clock::now ();
    for (uint64_t k = number; !gStop.load (std::memory_order_relaxed); ++k)
    {
        const int n = sizes[k % 8];
        for (int i = 0; i < n; ++i)
        {
            l[static_cast<size_t> (i)] = leftAt (at + static_cast<uint64_t> (i));
            r[static_cast<size_t> (i)] = rightAt (at + static_cast<uint64_t> (i));
        }
        // now and then silence, which is only counted: what it would be must not be read
        w.add (l.data (), r.data (), n, positionAt (at), kSoundPlaying | (k % 5 == 3 ? static_cast<uint32_t> (kSoundSilent) : 0u));
        at += static_cast<uint64_t> (n);
        if (speed > 0.0)
            std::this_thread::sleep_until (began + std::chrono::duration_cast<Clock::duration> (std::chrono::duration<double> (static_cast<double> (at) / 48000.0 / speed)));
    }
}

struct Counts
{
    uint64_t taken = 0, lost = 0, takes = 0, empty = 0, wrong = 0, holes = 0;
};

void read (Link& link, const std::vector<uint32_t>& slots, Counts& c)
{
    struct One
    {
        SoundReader reader;
        uint64_t next = 0;
        bool begun = false;
    };
    std::vector<One> all (slots.size ());
    std::vector<SoundBlock> blocks;
    std::vector<float> sound;
    uint64_t round = 0;
    while (!gStop.load (std::memory_order_relaxed))
    {
        for (size_t i = 0; i < slots.size (); ++i)
        {
            One& o = all[i];
            const uint64_t key = link.slot (slots[i]).sound.load (std::memory_order_acquire);
            if (key != o.reader.key ())
            {
                o.reader.open (key);
                o.begun = false;
            }
            const uint64_t lost = o.reader.take (blocks, sound);
            ++c.takes;
            if (blocks.empty ())
            {
                ++c.empty;
                continue;
            }
            if (o.begun && blocks.front ().start != o.next + lost)
                ++c.holes;
            size_t at = 0;
            for (const SoundBlock& b : blocks)
            {
                if (b.position != positionAt (b.start))
                    ++c.wrong;
                const bool silent = (b.flags & kSoundSilent) != 0;
                for (uint32_t k = 0; k < b.frames; ++k, ++at)
                    if (sound[2 * at] != (silent ? 0.0f : leftAt (b.start + k)) || sound[2 * at + 1] != (silent ? 0.0f : rightAt (b.start + k)))
                        ++c.wrong;
            }
            if (2 * at != sound.size ())
                ++c.holes;
            o.next = blocks.back ().start + blocks.back ().frames;
            o.begun = true;
            c.taken += at;
            c.lost += lost;
        }
        if (++round % 64 == 0)
            std::this_thread::sleep_for (std::chrono::milliseconds (40));
    }
}

} // namespace

int main (int argc, char** argv)
{
    const double seconds = argc > 1 ? std::atof (argv[1]) : 3.0;
    const uint32_t writers = argc > 2 ? static_cast<uint32_t> (std::atoi (argv[2])) : 4;
    const double speed = argc > 3 ? std::atof (argv[3]) : 0.0;
    const std::string role = argc > 4 ? argv[4] : "both";
    const std::string name = argc > 5 ? argv[5] : "Local\\MixDome-soundstress-" + std::to_string (Os::currentProcessId ());
    if (writers < 1 || writers > kNodeSlots)
        return 1;
    std::string error;
    const std::shared_ptr<Link> link = Link::open (name, true, &error);
    if (!link)
    {
        std::fprintf (stderr, "no link: %s\n", error.c_str ());
        return 1;
    }
    std::vector<uint32_t> slots;
    std::vector<uint64_t> tokens;
    std::vector<std::thread> threads;
    for (uint32_t i = 0; i < writers; ++i)
        slots.push_back (i + 1);
    if (role != "reader")
        for (uint32_t i = 0; i < writers; ++i)
        {
            uint8_t id[16];
            Link::newId (id);
            tokens.push_back (Link::newToken ());
            const int at = link->claimNode (tokens.back (), id);
            if (at != static_cast<int> (i) + 1)
            {
                std::fprintf (stderr, "slot %u not free\n", i + 1);
                return 1;
            }
            threads.emplace_back ([&link, at, i, speed] { write (link->slot (static_cast<uint32_t> (at)), i, speed); });
        }
    Counts c;
    if (role != "writer")
        threads.emplace_back ([&] { read (*link, slots, c); });
    std::this_thread::sleep_for (std::chrono::duration<double> (seconds));
    gStop.store (true);
    for (std::thread& t : threads)
        t.join ();
    for (uint32_t i = 0; i < tokens.size (); ++i)
        link->release (static_cast<int> (i) + 1, tokens[i]);
    if (role == "writer")
        return 0;
    std::printf ("%u writers, %.0f s: %llu takes (%llu empty), %.1f million frames taken, %.1f million lost, %llu wrong, %llu holes unsaid\n", writers, seconds,
                 static_cast<unsigned long long> (c.takes), static_cast<unsigned long long> (c.empty), static_cast<double> (c.taken) / 1e6,
                 static_cast<double> (c.lost) / 1e6, static_cast<unsigned long long> (c.wrong), static_cast<unsigned long long> (c.holes));
    return c.wrong == 0 && c.holes == 0 && c.taken > 0 ? 0 : 1;
}
