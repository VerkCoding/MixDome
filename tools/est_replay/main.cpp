// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// est_replay [--no-bus] [--tau s] [--gains gains.bin] <sample rate> <block size> <out.bin> <mix.f32> <part.f32>...
//
// Each file: interleaved stereo, 32-bit float, no header, all of one length. They go through
// one measurer each in lockstep blocks of the given size, as a playing host would send them;
// each frame of the mix goes into the estimator with the parts' frames of the same moment (a
// part with no frame, being silent, as none; a moment with no mix frame, as a silent mix), and
// the estimator solves when due. Frame t is the one starting at sample t x frame size.
//
// out.bin, little endian:
//   8 int64: magic 0x5052545345 ("ESTRP"), version 1, frames, parts, frame size, first bin,
//            bins sent per frame, solves
//   per frame, per part, 3 doubles: the part as heard, side L, side R, cross (its own frame's
//            band sums through the gains standing after that frame; zeros with no frame)
//   per part, 3 doubles: mono, found a bus, in the solve (1 or 0), at the end
//   2 doubles: seconds spent adding frames, seconds solving
// gains.bin (--gains, for checks): per solve, the frame it followed, then the gains, side by
//   band by part by channel (2 x 8 x parts x 2 doubles)

#include "core/measure/measurer.h"
#include "core/stage/estimator.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

using namespace MixDome;

namespace {

// keeps the frames a block produced, in order (one at most with blocks shorter than a frame)
struct Frames final : RecordSink
{
    std::vector<std::unique_ptr<FrameRecord>> store;
    size_t count = 0;
    void onHop (const HopRecord&) noexcept override {}
    void onFrame (const FrameRecord& frame) noexcept override
    {
        if (count == store.size ())
            store.push_back (std::make_unique<FrameRecord> ());
        *store[count++] = frame;
    }
};

struct Source
{
    std::FILE* file = nullptr;
    Measurer measurer;
    Frames frames;
    std::vector<float> inter, left, right;
};

template <typename T>
bool put (std::FILE* f, const T* data, size_t count)
{
    return std::fwrite (data, sizeof (T), count, f) == count;
}

double seconds (std::chrono::steady_clock::duration d)
{
    return std::chrono::duration<double> (d).count ();
}

} // namespace

int main (int argc, char** argv)
{
    EstimatorSettings settings;
    const char* gainsPath = nullptr;
    int a = 1;
    for (; a < argc && std::strncmp (argv[a], "--", 2) == 0; ++a)
    {
        if (std::strcmp (argv[a], "--no-bus") == 0)
            settings.detectBuses = false;
        else if (std::strcmp (argv[a], "--tau") == 0 && a + 1 < argc)
            settings.tau = std::atof (argv[++a]);
        else if (std::strcmp (argv[a], "--gains") == 0 && a + 1 < argc)
            gainsPath = argv[++a];
        else
        {
            std::fprintf (stderr, "unknown option %s\n", argv[a]);
            return 2;
        }
    }
    if (argc - a < 5)
    {
        std::fprintf (stderr, "usage: est_replay [--no-bus] [--tau s] [--gains gains.bin] <sample rate> <block size> <out.bin> <mix.f32> <part.f32>...\n");
        return 2;
    }
    const double sampleRate = std::atof (argv[a]);
    const int blockSize = std::atoi (argv[a + 1]);
    const char* outPath = argv[a + 2];
    const int sources = argc - a - 3; // the mix, then the parts
    const int parts = sources - 1;
    if (blockSize < 1)
    {
        std::fprintf (stderr, "block size must be at least 1\n");
        return 2;
    }

    std::vector<Source> src (static_cast<size_t> (sources));
    int64_t samples = -1;
    for (int s = 0; s < sources; ++s)
    {
        Source& x = src[static_cast<size_t> (s)];
        const char* path = argv[a + 3 + s];
        x.file = std::fopen (path, "rb");
        if (!x.file)
        {
            std::fprintf (stderr, "cannot open %s\n", path);
            return 1;
        }
#if defined(_MSC_VER)
        _fseeki64 (x.file, 0, SEEK_END);
        const int64_t n = static_cast<int64_t> (_ftelli64 (x.file)) / 8;
        _fseeki64 (x.file, 0, SEEK_SET);
#else
        std::fseek (x.file, 0, SEEK_END);
        const int64_t n = static_cast<int64_t> (std::ftell (x.file)) / 8;
        std::fseek (x.file, 0, SEEK_SET);
#endif
        if (samples >= 0 && n != samples)
        {
            std::fprintf (stderr, "%s: %lld samples, the mix has %lld\n", path, static_cast<long long> (n), static_cast<long long> (samples));
            return 1;
        }
        samples = n;
        if (!x.measurer.prepare (sampleRate))
        {
            std::fprintf (stderr, "cannot prepare for sample rate %g\n", sampleRate);
            return 1;
        }
        x.inter.resize (static_cast<size_t> (2 * blockSize));
        x.left.resize (static_cast<size_t> (blockSize));
        x.right.resize (static_cast<size_t> (blockSize));
    }
    const Measurer& m0 = src[0].measurer;
    const int frameSize = m0.frameSize ();
    const int64_t totalFrames = samples / frameSize;

    Estimator est;
    est.configure (sampleRate, static_cast<uint32_t> (frameSize), static_cast<uint32_t> (m0.firstBin ()), 2u,
                   static_cast<uint32_t> (m0.sentBins ()), settings);
    for (int i = 0; i < parts; ++i)
        est.add (static_cast<uint32_t> (i));

    std::vector<double> heard (static_cast<size_t> (totalFrames) * static_cast<size_t> (parts) * 3, 0.0);
    std::vector<float> silentMix (static_cast<size_t> (m0.sentBins ()) * 4, 0.0f);
    std::vector<const float*> spectra (static_cast<size_t> (parts));
    std::vector<const FrameRecord*> own (static_cast<size_t> (parts));
    std::chrono::steady_clock::duration addTime {}, solveTime {};
    int64_t next = 0; // the next frame the estimator has not seen
    std::FILE* gains = gainsPath ? std::fopen (gainsPath, "wb") : nullptr;

    // frame t from the frames the last block produced (any of them may be missing)
    auto feed = [&] (int64_t t) {
        const float* mix = silentMix.data ();
        for (int i = 0; i < parts; ++i)
        {
            spectra[static_cast<size_t> (i)] = nullptr;
            own[static_cast<size_t> (i)] = nullptr;
        }
        for (int s = 0; s < sources; ++s)
        {
            Frames& f = src[static_cast<size_t> (s)].frames;
            for (size_t k = 0; k < f.count; ++k)
                if (f.store[k]->position == t * frameSize)
                {
                    if (s == 0)
                        mix = &f.store[k]->bins[0][0];
                    else
                    {
                        spectra[static_cast<size_t> (s - 1)] = &f.store[k]->bins[0][0];
                        own[static_cast<size_t> (s - 1)] = f.store[k].get ();
                    }
                }
        }
        const auto t0 = std::chrono::steady_clock::now ();
        est.addFrame (spectra.data (), mix, static_cast<int> (t & 1)); // the half of frame t on the grid (records.h)
        const auto t1 = std::chrono::steady_clock::now ();
        addTime += t1 - t0;
        if (est.solveDue ())
        {
            est.solveAll ();
            solveTime += std::chrono::steady_clock::now () - t1;
            if (gains)
            {
                // the frame, then each side, band, part and channel's gain
                const double at = static_cast<double> (t);
                put (gains, &at, 1);
                for (int c = 0; c < 2; ++c)
                    for (int b = 0; b < kBands; ++b)
                        for (int i = 0; i < parts; ++i)
                            for (int ch = 0; ch < 2; ++ch)
                            {
                                const double g = est.gain (i, c, b, ch);
                                put (gains, &g, 1);
                            }
            }
        }
        for (int i = 0; i < parts; ++i)
        {
            const FrameRecord* fr = own[static_cast<size_t> (i)];
            if (!fr)
                continue;
            double sums[kBands][3];
            for (int b = 0; b < kBands; ++b)
            {
                sums[b][0] = fr->bands[b].pL;
                sums[b][1] = fr->bands[b].pR;
                sums[b][2] = fr->bands[b].c;
            }
            double* out = heard.data () + (static_cast<size_t> (t) * static_cast<size_t> (parts) + static_cast<size_t> (i)) * 3;
            est.heard (i, sums, out);
        }
    };

    for (int64_t pos = 0; pos < samples; pos += blockSize)
    {
        const int n = static_cast<int> (blockSize < samples - pos ? blockSize : samples - pos);
        Measurer::Block block;
        block.position = pos;
        block.playing = true;
        for (Source& x : src)
        {
            if (std::fread (x.inter.data (), sizeof (float), static_cast<size_t> (2 * n), x.file) != static_cast<size_t> (2 * n))
            {
                std::fprintf (stderr, "short read at sample %lld\n", static_cast<long long> (pos));
                return 1;
            }
            for (int i = 0; i < n; ++i)
            {
                x.left[static_cast<size_t> (i)] = x.inter[static_cast<size_t> (2 * i)];
                x.right[static_cast<size_t> (i)] = x.inter[static_cast<size_t> (2 * i + 1)];
            }
            x.frames.count = 0;
            x.measurer.process (x.left.data (), x.right.data (), n, block, x.frames);
        }
        // every frame that ended in this block, from any source, in order; the moments between
        // with no frame at all (everything silent) as silent frames
        int64_t last = -1;
        for (Source& x : src)
            for (size_t k = 0; k < x.frames.count; ++k)
                last = std::max<int64_t> (last, x.frames.store[k]->position / frameSize);
        if (last < 0)
        {
            // nothing ended here; frames that ended silent everywhere are fed when the next one ends
            const int64_t done = (pos + n) / frameSize; // frames complete by now
            while (next < done)
                feed (next++);
            continue;
        }
        while (next <= last)
            feed (next++);
    }
    while (next < totalFrames)
        feed (next++);

    std::FILE* f = std::fopen (outPath, "wb");
    if (!f)
    {
        std::fprintf (stderr, "cannot write %s\n", outPath);
        return 1;
    }
    bool ok = true;
    const int64_t header[8] = {0x5052545345LL, 1, totalFrames, parts, frameSize, m0.firstBin (), m0.sentBins (), est.solves ()};
    ok = ok && put (f, header, 8) && put (f, heard.data (), heard.size ());
    for (int i = 0; i < parts; ++i)
    {
        const double flags[3] = {est.mono (i) ? 1.0 : 0.0, est.foundBus (i) ? 1.0 : 0.0, est.inSolve (i) ? 1.0 : 0.0};
        ok = ok && put (f, flags, 3);
    }
    const double times[2] = {seconds (addTime), seconds (solveTime)};
    ok = ok && put (f, times, 2);
    ok = (std::fclose (f) == 0) && ok;
    for (Source& x : src)
        std::fclose (x.file);
    if (gains)
        std::fclose (gains);
    if (!ok)
    {
        std::fprintf (stderr, "write failed: %s\n", outPath);
        return 1;
    }
    std::printf ("%lld frames of %d, %d parts, %d solves; adding frames %.3f s, solving %.3f s (%.1f us and %.1f us per frame)\n",
                 static_cast<long long> (totalFrames), frameSize, parts, est.solves (), times[0], times[1],
                 1e6 * times[0] / static_cast<double> (totalFrames > 0 ? totalFrames : 1),
                 1e6 * times[1] / static_cast<double> (totalFrames > 0 ? totalFrames : 1));
    return 0;
}
