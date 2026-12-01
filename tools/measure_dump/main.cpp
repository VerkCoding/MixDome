// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// measure_dump <in.f32> <sample rate> <block size> <out.bin> [first position]
//
// in.f32: interleaved stereo, 32-bit float, no header. The samples go through the measurer
// in blocks of the given size, as a playing host would send them.
// out.bin, little endian:
//   8 int64: magic 0x504D55444D ("MDUMP"), version 2, hops, frames, frame size, first bin,
//            bins sent per frame, hop size
//   per hop, 9 doubles: position, running, frames, flags, sum LL, sum RR, sum LR, peak L, peak R
//   per frame, 4 + 72 doubles: position, running, flags, bins sent; then for each of the
//            8 bands: pL, pR, c, mL, mR, mC, kL, kR, kC
//   per frame, bins sent x 4 floats: Re L, Im L, Re R, Im R

#include "core/measure/measurer.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace MixDome;

namespace {

struct KeepAll final : RecordSink
{
    std::vector<HopRecord> hops;
    std::vector<FrameRecord> frames;
    void onHop (const HopRecord& hop) noexcept override { hops.push_back (hop); }
    void onFrame (const FrameRecord& frame) noexcept override { frames.push_back (frame); }
};

template <typename T>
bool put (std::FILE* f, const T* data, size_t count)
{
    return std::fwrite (data, sizeof (T), count, f) == count;
}

} // namespace

int main (int argc, char** argv)
{
    if (argc < 5)
    {
        std::fprintf (stderr, "usage: measure_dump <in.f32> <sample rate> <block size> <out.bin> [first position]\n");
        return 2;
    }
    const double sampleRate = std::atof (argv[2]);
    const int blockSize = std::atoi (argv[3]);
    const int64_t first = argc > 5 ? std::atoll (argv[5]) : 0;
    if (blockSize < 1)
    {
        std::fprintf (stderr, "block size must be at least 1\n");
        return 2;
    }

    std::FILE* in = std::fopen (argv[1], "rb");
    if (!in)
    {
        std::fprintf (stderr, "cannot open %s\n", argv[1]);
        return 1;
    }
    std::vector<float> inter;
    {
        std::vector<float> chunk (1 << 16);
        size_t got;
        while ((got = std::fread (chunk.data (), sizeof (float), chunk.size (), in)) > 0)
            inter.insert (inter.end (), chunk.begin (), chunk.begin () + static_cast<std::ptrdiff_t> (got));
        std::fclose (in);
    }
    const int samples = static_cast<int> (inter.size () / 2);
    std::vector<float> left (static_cast<size_t> (samples)), right (static_cast<size_t> (samples));
    for (int i = 0; i < samples; ++i)
    {
        left[static_cast<size_t> (i)] = inter[static_cast<size_t> (2 * i)];
        right[static_cast<size_t> (i)] = inter[static_cast<size_t> (2 * i + 1)];
    }

    Measurer m;
    if (!m.prepare (sampleRate))
    {
        std::fprintf (stderr, "cannot prepare for sample rate %s\n", argv[2]);
        return 1;
    }
    KeepAll out;
    for (int i = 0; i < samples; i += blockSize)
    {
        Measurer::Block b;
        b.position = first + i;
        b.playing = true;
        m.process (left.data () + i, right.data () + i, blockSize < samples - i ? blockSize : samples - i, b, out);
    }

    std::FILE* f = std::fopen (argv[4], "wb");
    if (!f)
    {
        std::fprintf (stderr, "cannot write %s\n", argv[4]);
        return 1;
    }
    bool ok = true;
    const int64_t header[8] = {0x504D55444DLL, 2, static_cast<int64_t> (out.hops.size ()), static_cast<int64_t> (out.frames.size ()),
                               m.frameSize (), m.firstBin (), m.sentBins (), m.hopSize ()};
    ok = ok && put (f, header, 8);
    for (const HopRecord& h : out.hops)
    {
        const double row[9] = {static_cast<double> (h.position), static_cast<double> (h.running), static_cast<double> (h.frames),
                               static_cast<double> (h.flags), h.sumLL, h.sumRR, h.sumLR, h.peakL, h.peakR};
        ok = ok && put (f, row, 9);
    }
    for (const FrameRecord& fr : out.frames)
    {
        const double row[4] = {static_cast<double> (fr.position), static_cast<double> (fr.running), static_cast<double> (fr.flags),
                               static_cast<double> (fr.binCount)};
        ok = ok && put (f, row, 4) && put (f, &fr.bands[0].pL, static_cast<size_t> (kBands) * 9);
    }
    for (const FrameRecord& fr : out.frames)
        ok = ok && put (f, &fr.bins[0][0], static_cast<size_t> (m.sentBins ()) * 4);
    ok = (std::fclose (f) == 0) && ok;
    if (!ok)
    {
        std::fprintf (stderr, "write failed: %s\n", argv[4]);
        return 1;
    }
    std::printf ("%d samples at %g Hz, block %d: %zu hops, %zu frames of %d, %d bins sent from bin %d\n", samples, sampleRate,
                 blockSize, out.hops.size (), out.frames.size (), m.frameSize (), m.sentBins (), m.firstBin ());
    return 0;
}
