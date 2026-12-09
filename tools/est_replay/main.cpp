// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// est_replay [--no-bus] [--tau s] [--fast 0|1] [--no-shift] [--gains gains.bin] [--confidence] [--tap tap.f32 after.bin] [--detect detect.bin] <sample rate> <block size> <out.bin> <mix.f32> <part.f32>...
//
// Each file: interleaved stereo, 32-bit float, no header, all of one length. They go through
// one measurer each in lockstep blocks of the given size, as a playing host would send them;
// each frame of the mix goes into the estimator with the parts' frames of the same moment (a
// part with no frame, being silent, as none; a moment with no mix frame, as a silent mix), and
// the estimator solves when due. Frame t is the one starting at sample t x frame size.
// --fast: the fast gain on (1, the default: the normal response) or off (0: the slow response).
// --confidence: after the summary, a line per part: its confidence at the end, its split's doubt
// and the part it shares its sound with (-1: none).
// --tap: a Node after the master's processing (the same length), its frames fed with the mix's;
// after.bin, per frame: per part and band, the part through the transfer summed over the frame's
// sent bins (side L, side R, cross; 3 doubles, zeros with no frame), then per band the processing's
// movement (dB) and the share the transfer leaves (2 doubles).
// --detect: detect.bin, per frame: the detector's evidence, the share unexplained, on (1 or 0),
// its cause (0 quiet, 1 processing, 2 no Node), the part a ride is on (-1: none), armed (1 or 0) and
// a part entering (1 or 0); 7 doubles.
//
// out.bin, little endian:
//   8 int64: magic 0x5052545345 ("ESTRP"), version 2, frames, parts, frame size, first bin,
//            bins sent per frame, solves
//   per frame, per part, 3 doubles: the part as heard, side L, side R, cross (its own frame's
//            band sums through the estimate standing when the frame came, before a solve it
//            makes due; zeros with no frame)
//   per frame, 2 doubles: the mix's shift found in it (samples), the share no Node explains
//            (at the last solve)
//   per part, 3 doubles: mono, found a bus, in the solve (1 or 0), at the end
//   2 doubles: seconds spent adding frames, seconds solving
// gains.bin (--gains, for checks): per solve, the frame it followed, then each part's way into
//   the mix as powers, side by band by part by {left, right, cross} (2 x 8 x parts x 3 doubles)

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

// a frequency's band (records.h), -1 outside them
int bandOfHz (double f) noexcept
{
    if (f < kBandEdgesHz[0] || f >= kBandEdgesHz[kBands])
        return -1;
    int b = kBands - 1;
    while (b > 0 && f < kBandEdgesHz[b])
        --b;
    return b;
}

} // namespace

int main (int argc, char** argv)
{
    EstimatorSettings settings;
    const char* gainsPath = nullptr;
    const char* tapPath = nullptr;
    const char* afterPath = nullptr;
    const char* detectPath = nullptr;
    bool confidence = false;
    int a = 1;
    for (; a < argc && std::strncmp (argv[a], "--", 2) == 0; ++a)
    {
        if (std::strcmp (argv[a], "--no-bus") == 0)
            settings.detectBuses = false;
        else if (std::strcmp (argv[a], "--tau") == 0 && a + 1 < argc)
            settings.tau = std::atof (argv[++a]);
        else if (std::strcmp (argv[a], "--fast") == 0 && a + 1 < argc)
            settings.fast = std::atoi (argv[++a]) != 0;
        else if (std::strcmp (argv[a], "--no-shift") == 0)
            settings.shift = false;
        else if (std::strcmp (argv[a], "--gains") == 0 && a + 1 < argc)
            gainsPath = argv[++a];
        else if (std::strcmp (argv[a], "--confidence") == 0)
            confidence = true;
        else if (std::strcmp (argv[a], "--tap") == 0 && a + 2 < argc)
        {
            tapPath = argv[++a];
            afterPath = argv[++a];
        }
        else if (std::strcmp (argv[a], "--detect") == 0 && a + 1 < argc)
            detectPath = argv[++a];
        else
        {
            std::fprintf (stderr, "unknown option %s\n", argv[a]);
            return 2;
        }
    }
    if (argc - a < 5)
    {
        std::fprintf (stderr, "usage: est_replay [--no-bus] [--tau s] [--fast 0|1] [--no-shift] [--gains gains.bin] [--confidence] [--tap tap.f32 after.bin] [--detect detect.bin] <sample rate> <block size> <out.bin> <mix.f32> <part.f32>...\n");
        return 2;
    }
    const double sampleRate = std::atof (argv[a]);
    const int blockSize = std::atoi (argv[a + 1]);
    const char* outPath = argv[a + 2];
    const int given = argc - a - 3;               // the mix, then the parts
    const int parts = given - 1;
    const int sources = given + (tapPath ? 1 : 0); // and the tap last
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
        const char* path = s < given ? argv[a + 3 + s] : tapPath;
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
    est.setTap (tapPath != nullptr);
    const int sent = m0.sentBins ();
    std::vector<double> afterOut (tapPath ? static_cast<size_t> (totalFrames) * (static_cast<size_t> (parts) * kBands * 3 + kBands * 2) : 0, 0.0);
    std::vector<double> detectOut (detectPath ? static_cast<size_t> (totalFrames) * 7 : 0, 0.0);

    std::vector<double> heard (static_cast<size_t> (totalFrames) * static_cast<size_t> (parts) * 3, 0.0);
    std::vector<double> perFrame (static_cast<size_t> (totalFrames) * 2, 0.0);
    std::vector<float> silentMix (static_cast<size_t> (m0.sentBins ()) * 4, 0.0f);
    std::vector<const float*> spectra (static_cast<size_t> (parts));
    std::vector<const FrameRecord*> own (static_cast<size_t> (parts));
    std::chrono::steady_clock::duration addTime {}, solveTime {};
    int64_t next = 0; // the next frame the estimator has not seen
    std::FILE* gains = gainsPath ? std::fopen (gainsPath, "wb") : nullptr;

    // frame t from the frames the last block produced (any of them may be missing)
    auto feed = [&] (int64_t t) {
        const float* mix = silentMix.data ();
        const float* tap = silentMix.data ();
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
                    else if (s >= given)
                        tap = &f.store[k]->bins[0][0];
                    else
                    {
                        spectra[static_cast<size_t> (s - 1)] = &f.store[k]->bins[0][0];
                        own[static_cast<size_t> (s - 1)] = f.store[k].get ();
                    }
                }
        }
        const auto t0 = std::chrono::steady_clock::now ();
        est.addFrame (spectra.data (), mix, static_cast<int> (t & 1), tapPath ? tap : nullptr); // the half of frame t on the grid (records.h)
        const auto t1 = std::chrono::steady_clock::now ();
        addTime += t1 - t0;
        if (tapPath)
        {
            double* o = afterOut.data () + static_cast<size_t> (t) * (static_cast<size_t> (parts) * kBands * 3 + kBands * 2);
            const int half = static_cast<int> (t & 1);
            const uint32_t first = static_cast<uint32_t> (m0.firstBin ()) + static_cast<uint32_t> (half);
            for (int i = 0; i < parts; ++i)
            {
                const float* af = est.after (i);
                if (!af)
                    continue;
                for (int j = 0; j < sent; ++j)
                {
                    const int b = bandOfHz ((first + 2.0 * j) * sampleRate / frameSize);
                    if (b < 0)
                        continue;
                    double* ob = o + (static_cast<size_t> (i) * kBands + static_cast<size_t> (b)) * 3;
                    for (int k = 0; k < 3; ++k)
                        ob[k] += af[3 * j + k];
                }
            }
            double* ot = o + static_cast<size_t> (parts) * kBands * 3;
            for (int b = 0; b < kBands; ++b)
            {
                ot[2 * b] = est.tap ().movement (b);
                ot[2 * b + 1] = est.tap ().added (b);
            }
        }
        if (detectPath)
        {
            const Detector& d = est.detector ();
            double* o = detectOut.data () + static_cast<size_t> (t) * 7;
            o[0] = d.evidence ();
            o[1] = d.unexplained ();
            o[2] = d.on () ? 1.0 : 0.0;
            o[3] = static_cast<double> (d.cause ());
            o[4] = static_cast<double> (d.ridePart ());
            o[5] = d.armed () ? 1.0 : 0.0;
            o[6] = d.entering () ? 1.0 : 0.0;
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
        perFrame[static_cast<size_t> (t) * 2] = est.shift ();
        perFrame[static_cast<size_t> (t) * 2 + 1] = est.unexplained ();
        if (est.solveDue ())
        {
            const auto t2 = std::chrono::steady_clock::now ();
            est.solveAll ();
            solveTime += std::chrono::steady_clock::now () - t2;
            if (gains)
            {
                // the frame, then each side, band and part's way into the mix
                const double at = static_cast<double> (t);
                put (gains, &at, 1);
                for (int c = 0; c < 2; ++c)
                    for (int b = 0; b < kBands; ++b)
                        for (int i = 0; i < parts; ++i)
                        {
                            double pw[3];
                            est.power (i, c, b, pw);
                            put (gains, pw, 3);
                        }
            }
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
    const int64_t header[8] = {0x5052545345LL, 2, totalFrames, parts, frameSize, m0.firstBin (), m0.sentBins (), est.solves ()};
    ok = ok && put (f, header, 8) && put (f, heard.data (), heard.size ()) && put (f, perFrame.data (), perFrame.size ());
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
    auto dump = [&] (const char* path, const std::vector<double>& v) {
        if (!path)
            return;
        std::FILE* g = std::fopen (path, "wb");
        ok = g && put (g, v.data (), v.size ()) && ok;
        ok = g && std::fclose (g) == 0 && ok;
    };
    dump (afterPath, afterOut);
    dump (detectPath, detectOut);
    if (!ok)
    {
        std::fprintf (stderr, "write failed: %s\n", outPath);
        return 1;
    }
    std::printf ("%lld frames of %d, %d parts, %d solves; adding frames %.3f s, solving %.3f s (%.1f us and %.1f us per frame)\n",
                 static_cast<long long> (totalFrames), frameSize, parts, est.solves (), times[0], times[1],
                 1e6 * times[0] / static_cast<double> (totalFrames > 0 ? totalFrames : 1),
                 1e6 * times[1] / static_cast<double> (totalFrames > 0 ? totalFrames : 1));
    if (confidence)
        for (int i = 0; i < est.parts (); ++i)
            std::printf ("part %u: confidence %.4f, split's doubt %.4f, shares its sound with %d\n", est.key (i), est.confidence (i), est.splitDoubt (i),
                         est.sharesWith (i) < 0 ? -1 : static_cast<int> (est.key (est.sharesWith (i))));
    return 0;
}
