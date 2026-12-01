// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// labels_stress <seconds> [role = both | writerA | writerB | reader] [link name]
//
// Two writers of one slot's settings (what the user set), as the Stage's window and a
// Node loading its saved state may be, and a reader, all as fast as they can. Each write can be
// checked from itself alone (every field follows from a counter in the name); a read that the
// sequence number let through and that does not check is a torn read: there must be none. With
// the roles, two or three programs do the same on one named link.

#include "core/link/labels.h"
#include "core/link/link.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>

using namespace MixDome;

namespace {

constexpr uint32_t kSlot = 1;
std::atomic<bool> gStop {false};

PartSettings make (char who, uint64_t k)
{
    PartSettings p {};
    p.flags = static_cast<uint32_t> (k & 15u);
    p.colour = static_cast<uint32_t> ((k * 2654435761ull) & 0xFFFFFFu);
    p.role = static_cast<uint32_t> (k % 3);
    p.hidden = static_cast<uint32_t> (k & 1u);
    std::string name = std::string (1, who) + ":" + std::to_string (k) + ":";
    name.resize (kNameBytes - 1, who);
    putName (p.name, name);
    return p;
}

bool check (const PartSettings& p)
{
    if (p.name[0] == 0)
        return true; // never written yet
    const char who = p.name[0];
    if ((who != 'A' && who != 'B') || p.name[1] != ':')
        return false;
    const uint64_t k = std::strtoull (p.name + 2, nullptr, 10);
    const PartSettings want = make (who, k);
    return std::memcmp (&want, &p, sizeof (PartSettings)) == 0;
}

void writer (Link& link, char who, uint64_t& writes, uint64_t& refused)
{
    for (uint64_t k = 1; !gStop.load (std::memory_order_relaxed); ++k)
    {
        if (writeSettings (link, kSlot, make (who, k)))
            ++writes;
        else
            ++refused;
    }
}

void reader (const Link& link, uint64_t& reads, uint64_t& torn, uint64_t& missed)
{
    PartSettings p;
    while (!gStop.load (std::memory_order_relaxed))
    {
        if (!readSettings (link, kSlot, p, 100))
        {
            ++missed;
            continue;
        }
        ++reads;
        if (!check (p))
            ++torn;
    }
}

} // namespace

int main (int argc, char** argv)
{
    const double seconds = argc > 1 ? std::atof (argv[1]) : 3.0;
    const std::string role = argc > 2 ? argv[2] : "both";
    const std::string name = argc > 3 ? argv[3] : "Local\\MixDome-labels-stress-" + std::to_string (Os::currentProcessId ());
    std::string error;
    const std::shared_ptr<Link> link = Link::open (name, true, &error);
    if (!link)
    {
        std::fprintf (stderr, "no link: %s\n", error.c_str ());
        return 2;
    }
    uint64_t writesA = 0, writesB = 0, refusedA = 0, refusedB = 0, reads = 0, torn = 0, missed = 0;
    std::thread a, b, r;
    if (role == "both" || role == "writerA")
        a = std::thread (writer, std::ref (*link), 'A', std::ref (writesA), std::ref (refusedA));
    if (role == "both" || role == "writerB")
        b = std::thread (writer, std::ref (*link), 'B', std::ref (writesB), std::ref (refusedB));
    if (role == "both" || role == "reader")
        r = std::thread (reader, std::cref (*link), std::ref (reads), std::ref (torn), std::ref (missed));
    std::this_thread::sleep_for (std::chrono::duration<double> (seconds));
    gStop.store (true);
    for (std::thread* t : {&a, &b, &r})
        if (t->joinable ())
            t->join ();
    std::printf ("%s %.0f s: writes A %llu, B %llu (refused %llu, %llu); reads %llu, torn %llu, missed %llu\n", role.c_str (), seconds,
                 static_cast<unsigned long long> (writesA), static_cast<unsigned long long> (writesB), static_cast<unsigned long long> (refusedA),
                 static_cast<unsigned long long> (refusedB), static_cast<unsigned long long> (reads), static_cast<unsigned long long> (torn),
                 static_cast<unsigned long long> (missed));
    return torn == 0 && (role != "both" || (writesA > 0 && writesB > 0 && reads > 0)) ? 0 : 1;
}
