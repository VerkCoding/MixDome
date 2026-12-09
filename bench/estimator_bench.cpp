// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// estimator_bench [parts = 64] [stereo parts = 64] [seconds of audio = 30] [sample rate = 48000] [fast gain = 1]
//                 [shift = 1] [frames a batch = 8] [detector = 1] [tap = 0]
//
// The Estimated layer's solve (core/stage/estimator) at its cost, as a share of one core: frames
// of every part and of the mix as the link carries them (made spectra: noise with a slope, each
// part its own, the mix their sum through fixed gains; the two halves of the bins in turn), fed
// one by one; when a solve is due the fast gain's solve, then a whole solve, with a look for buses
// beside the solves when one is due (every 5 s; past 64 parts, every 5 s times (parts / 64)
// squared). The time of adding frames, of the fast gain's solves, of the whole solves and of the
// looks for buses, against the audio's length; the longest solve (with the parts of a look done
// beside it) and the longest piece of any (fastStep, solveStep or lookStep, as the analysis thread
// spreads them); the memory the estimator holds. The spectra are made outside the timing. The fast
// gain is on at the normal response (1), off at the slow one (0). The detector of processing after
// the Nodes is fed every frame (1) or not (0); with the tap (1), a frame of the Node after the
// master's processing comes with every frame (the mix through a fixed 2x2), its transfer measured
// and each part carried through it, all in the time of adding frames.

#include "core/measure/records.h"
#include "core/stage/estimator.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace MixDome;

namespace {

double now ()
{
    return std::chrono::duration<double> (std::chrono::steady_clock::now ().time_since_epoch ()).count ();
}

struct Rng
{
    uint64_t s;
    double next ()
    {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return static_cast<double> (s >> 11) / 9007199254740992.0 * 2.0 - 1.0;
    }
};

} // namespace

int main (int argc, char** argv)
{
    const int parts = argc > 1 ? std::atoi (argv[1]) : 64;
    const int stereo = std::min (parts, argc > 2 ? std::atoi (argv[2]) : 64);
    const double audio = argc > 3 ? std::atof (argv[3]) : 30.0;
    const double rate = argc > 4 ? std::atof (argv[4]) : 48000.0;
    const bool fast = argc > 5 ? std::atoi (argv[5]) != 0 : true;
    EstimatorSettings settings;
    settings.shift = argc > 6 ? std::atoi (argv[6]) != 0 : true;
    settings.batchFrames = argc > 7 ? std::max (1, std::atoi (argv[7])) : settings.batchFrames;
    settings.detect = argc > 8 ? std::atoi (argv[8]) != 0 : true;
    const bool withTap = argc > 9 && std::atoi (argv[9]) != 0;

    // the measurer's frame at this rate: 2048 samples at 44.1 and 48 kHz, every second bin from
    // the first at or above 20 Hz, below 20 kHz
    const uint32_t size = rate <= 48000.0 ? 2048u : rate <= 96000.0 ? 4096u : 8192u;
    const uint32_t first = static_cast<uint32_t> (std::ceil (20.0 * size / rate));
    uint32_t bins = 0;
    while (static_cast<double> (first + 2 * bins) * rate / size < 20000.0)
        ++bins;
    const int frames = static_cast<int> (audio * rate / size);

    Estimator est;
    est.configure (rate, size, first, 2, bins, settings);
    for (int i = 0; i < parts; ++i)
        est.add (static_cast<uint32_t> (i));
    est.setFast (fast);
    est.setTap (withTap);

    Rng rng {0x9E3779B97F4A7C15ull};
    std::vector<double> gl (static_cast<size_t> (parts)), gr (static_cast<size_t> (parts));
    for (int i = 0; i < parts; ++i)
    {
        gl[static_cast<size_t> (i)] = 0.3 + 0.35 * (rng.next () + 1.0);
        gr[static_cast<size_t> (i)] = 0.3 + 0.35 * (rng.next () + 1.0);
    }
    std::vector<std::vector<float>> spec (static_cast<size_t> (parts), std::vector<float> (static_cast<size_t> (bins) * 4));
    std::vector<float> mix (static_cast<size_t> (bins) * 4), tap (static_cast<size_t> (bins) * 4);
    std::vector<const float*> ptr (static_cast<size_t> (parts));
    for (int i = 0; i < parts; ++i)
        ptr[static_cast<size_t> (i)] = spec[static_cast<size_t> (i)].data ();

    double tAdd = 0.0, tSolve = 0.0, tFast = 0.0, worstSolve = 0.0, worstFast = 0.0, worstStep = 0.0;
    double byPhase[9] = {};
    for (int t = 0; t < frames; ++t)
    {
        std::fill (mix.begin (), mix.end (), 0.0f);
        for (int i = 0; i < parts; ++i)
        {
            float* s = spec[static_cast<size_t> (i)].data ();
            for (uint32_t k = 0; k < bins; ++k)
            {
                const double slope = 1.0 / std::sqrt (1.0 + k);
                s[4 * k] = static_cast<float> (slope * rng.next ());
                s[4 * k + 1] = static_cast<float> (slope * rng.next ());
                if (i < stereo)
                {
                    s[4 * k + 2] = static_cast<float> (slope * rng.next ());
                    s[4 * k + 3] = static_cast<float> (slope * rng.next ());
                }
                else
                {
                    s[4 * k + 2] = s[4 * k];
                    s[4 * k + 3] = s[4 * k + 1];
                }
                const double a = gl[static_cast<size_t> (i)], b = gr[static_cast<size_t> (i)];
                mix[4 * k] += static_cast<float> (a * s[4 * k]);
                mix[4 * k + 1] += static_cast<float> (a * s[4 * k + 1]);
                mix[4 * k + 2] += static_cast<float> (b * s[4 * k + 2]);
                mix[4 * k + 3] += static_cast<float> (b * s[4 * k + 3]);
            }
        }
        // the master's processing: left 0.8 L + 0.1 R, right 0.05 L + 0.7 R
        for (uint32_t k = 0; k < bins; ++k)
            for (int c = 0; c < 2; ++c)
            {
                tap[4 * k + c] = 0.8f * mix[4 * k + c] + 0.1f * mix[4 * k + 2 + c];
                tap[4 * k + 2 + c] = 0.05f * mix[4 * k + c] + 0.7f * mix[4 * k + 2 + c];
            }
        const double t0 = now ();
        est.addFrame (ptr.data (), mix.data (), t & 1, withTap ? tap.data () : nullptr);
        const double t1 = now ();
        tAdd += t1 - t0;
        if (est.solveDue ())
        {
            // the fast gain's solve, a piece at a time, as the analysis thread takes it first
            double fastOne = 0.0;
            while (est.fast ())
            {
                const double s0 = now ();
                const bool done = est.fastStep ();
                const double s1 = now ();
                fastOne += s1 - s0;
                worstStep = std::max (worstStep, s1 - s0);
                if (done)
                    break;
            }
            tFast += fastOne;
            worstFast = std::max (worstFast, fastOne);
            // then a whole solve, and a look for buses under way beside it, a part of the look after each
            // piece of the solve, as the analysis thread does them (a look is begun when due: every
            // 5 s, past 64 parts less often)
            double whole = 0.0;
            for (bool lookTurn = false;; lookTurn = !lookTurn)
            {
                const bool look = est.looking () && lookTurn;
                const int phase = look ? 8 : est.solvePhase ();
                const double s0 = now ();
                bool done = false;
                if (look)
                    est.lookStep ();
                else
                    done = est.solveStep ();
                const double s1 = now ();
                whole += s1 - s0;
                byPhase[phase] += s1 - s0;
                worstStep = std::max (worstStep, s1 - s0);
                if (done)
                    break;
            }
            tSolve += whole;
            worstSolve = std::max (worstSolve, whole);
        }
    }
    const double fps = rate / size;
    const double per = static_cast<double> (frames) / fps;
    std::printf ("%d parts (%d stereo), %.0f s at %.0f Hz: %d frames of %u, %u bins, %d narrow bands, %d solves; the fast gain %s;"
                 " the products by %s; the detector %s; the tap %s\n",
                 parts, stereo, per, rate, frames, size, bins, est.narrowBands (), est.solves (), fast ? "on" : "off", est.kernelName (),
                 settings.detect ? "on" : "off", withTap ? "on" : "off");
    std::printf ("  adding frames  %8.1f us a frame   %6.3f %% of one core\n", 1e6 * tAdd / frames, 100.0 * tAdd / per);
    std::printf ("  the fast gain  %8.1f us a solve   %6.3f %% of one core (the longest %.2f ms)\n",
                 1e6 * tFast / std::max (1, est.fastSolves ()), 100.0 * tFast / per, 1e3 * worstFast);
    std::printf ("  solving        %8.1f us a solve   %6.3f %% of one core (the longest solve %.2f ms, with a look for buses;"
                 " the longest piece of any %.2f ms)\n",
                 1e6 * tSolve / std::max (1, est.solves ()), 100.0 * tSolve / per, 1e3 * worstSolve, 1e3 * worstStep);
    const char* names[9] = {"starting",          "the last frames in, by group", "the path; side L's channels",
                            "side L, its bands", "side R's channels",            "side R, its bands",
                            "the filters, by narrow band", "the powers",         "looking for buses"};
    for (int k = 0; k < 9; ++k)
        std::printf ("    %-30s %6.3f %% of one core\n", names[k], 100.0 * byPhase[k] / per);
    std::printf ("  in all                              %6.3f %% of one core\n", 100.0 * (tAdd + tFast + tSolve) / per);
    std::printf ("  memory                              %6.1f MB\n", static_cast<double> (est.memoryBytes ()) / (1024.0 * 1024.0));
    return 0;
}
