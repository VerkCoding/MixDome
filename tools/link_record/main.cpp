// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// link_record (--find <program.exe> | --pid <process ID> | --name <link name>) <seconds> <out.bin>
//
// Follows every slot in use for that long and copies each hop and frame record, once, into
// out.bin. It never makes a link and writes nothing
// into one. Records a ring lapped between two looks are counted as lost.
//
// out.bin, little endian:
//   4 int64: magic 0x4345524B4E4C ("LNKREC"), version 1, DAW process ID, bins held per frame (576)
//   then records, each starting with 4 int32: type (1 hop, 2 frame), slot, kind (SlotKind: 1 stage, 2 node, 3 bus first, 4 bus last),
//   generation;  then
//     hop:   int64 number, int64 position, int64 running, double sample rate, double sum LL,
//            double sum RR, double sum LR, float peak L, float peak R, uint32 frames, uint32 flags
//     frame: int64 number, int64 position, int64 running, double sample rate, uint32 size,
//            uint32 first bin, uint32 bin step, uint32 bins sent, uint32 flags, uint32 0,
//            8 x 9 doubles (the bands), bins sent x 4 floats
// Exit code: 0 when at least one record was written, 2 when there is no link, 1 otherwise.

#include "core/link/link.h"
#include "core/link/slot_io.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace MixDome;

namespace {

struct Follow
{
    uint64_t generation = 0;
    uint64_t hops = 0;   // next hop number to read
    uint64_t frames = 0; // next frame number to read
    bool known = false;
};

template <typename T>
void put (std::FILE* f, const T& v)
{
    std::fwrite (&v, sizeof (T), 1, f);
}

} // namespace

int main (int argc, char** argv)
{
    std::string name;
    std::vector<std::string> rest;
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if (a == "--name" && i + 1 < argc)
            name = argv[++i];
        else if (a == "--pid" && i + 1 < argc)
            name = Link::nameFor (static_cast<uint32_t> (std::strtoul (argv[++i], nullptr, 10)));
        else if (a == "--find" && i + 1 < argc)
        {
            for (uint32_t pid : Os::processesNamed (argv[++i]))
                if (Link::open (Link::nameFor (pid), false))
                {
                    name = Link::nameFor (pid);
                    break;
                }
        }
        else
            rest.push_back (a);
    }
    if (rest.size () != 2)
    {
        std::fprintf (stderr, "usage: link_record (--find <program.exe> | --pid <process ID> | --name <link name>) <seconds> <out.bin>\n");
        return 1;
    }
    std::string error;
    const std::shared_ptr<Link> link = name.empty () ? nullptr : Link::open (name, false, &error);
    if (!link)
    {
        std::fprintf (stderr, "no link: %s\n", error.c_str ());
        return 2;
    }
    const double seconds = std::atof (rest[0].c_str ());
    std::FILE* f = std::fopen (rest[1].c_str (), "wb");
    if (!f)
    {
        std::fprintf (stderr, "cannot write %s\n", rest[1].c_str ());
        return 1;
    }
    const int64_t header[4] = {0x4345524B4E4CLL, 1, link->header ().dawPid, kMaxSentBins};
    std::fwrite (header, sizeof (header), 1, f);

    std::vector<Follow> follow (kSlotCount);
    auto frame = std::make_unique<FrameRecord> ();
    HopRecord hop;
    uint64_t hopsWritten = 0, framesWritten = 0, lost = 0;
    const auto end = std::chrono::steady_clock::now () + std::chrono::duration<double> (seconds);
    while (std::chrono::steady_clock::now () < end)
    {
        for (uint32_t i = 0; i < kSlotCount; ++i)
        {
            const Slot& s = link->slot (i);
            const uint32_t kind = s.kind.load (std::memory_order_acquire);
            if (s.owner.load (std::memory_order_acquire) == 0 || kind == kSlotNone)
            {
                follow[i].known = false;
                continue;
            }
            Follow& w = follow[i];
            const uint64_t generation = s.generation.load (std::memory_order_acquire);
            if (!w.known || w.generation != generation)
            {
                // a slot met for the first time: from what its rings still hold
                const uint64_t hc = s.hopCount.load (), fc = s.frameCount.load ();
                w.known = true;
                w.generation = generation;
                w.hops = hc > kHopCells ? hc - kHopCells + 1 : 0;
                w.frames = fc > kFrameCells ? fc - kFrameCells + 1 : 0;
            }
            const int32_t head[4] = {0, static_cast<int32_t> (i), static_cast<int32_t> (kind), static_cast<int32_t> (generation)};
            for (;;)
            {
                const ReadResult r = readHop (s, w.hops, hop);
                if (r == ReadResult::lapped)
                {
                    ++lost;
                    ++w.hops;
                    continue;
                }
                if (r != ReadResult::ok)
                    break;
                int32_t h[4] = {1, head[1], head[2], head[3]};
                std::fwrite (h, sizeof (h), 1, f);
                put (f, static_cast<int64_t> (w.hops));
                put (f, hop.position);
                put (f, hop.running);
                put (f, hop.sampleRate);
                put (f, hop.sumLL);
                put (f, hop.sumRR);
                put (f, hop.sumLR);
                put (f, hop.peakL);
                put (f, hop.peakR);
                put (f, hop.frames);
                put (f, hop.flags);
                ++w.hops;
                ++hopsWritten;
            }
            for (;;)
            {
                const ReadResult r = readFrame (s, w.frames, *frame);
                if (r == ReadResult::lapped)
                {
                    ++lost;
                    ++w.frames;
                    continue;
                }
                if (r != ReadResult::ok)
                    break;
                int32_t h[4] = {2, head[1], head[2], head[3]};
                std::fwrite (h, sizeof (h), 1, f);
                put (f, static_cast<int64_t> (w.frames));
                put (f, frame->position);
                put (f, frame->running);
                put (f, frame->sampleRate);
                put (f, frame->size);
                put (f, frame->firstBin);
                put (f, frame->binStep);
                put (f, frame->binCount);
                put (f, frame->flags);
                put (f, static_cast<uint32_t> (0));
                std::fwrite (frame->bands, sizeof (BandStats), kBands, f);
                std::fwrite (frame->bins, 4 * sizeof (float), frame->binCount, f);
                ++w.frames;
                ++framesWritten;
            }
        }
        std::this_thread::sleep_for (std::chrono::milliseconds (60));
    }
    std::fclose (f);
    std::printf ("%s: %.1f s, %llu hops and %llu frames written, %llu lost\n", name.c_str (), seconds, static_cast<unsigned long long> (hopsWritten),
                 static_cast<unsigned long long> (framesWritten), static_cast<unsigned long long> (lost));
    return hopsWritten + framesWritten > 0 ? 0 : 1;
}
