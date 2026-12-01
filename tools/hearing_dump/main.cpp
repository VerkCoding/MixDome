// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The Hearing model on spectra from a text file, one JSON line out per spectrum:
//   hearing_dump <file>
// The file holds spectra one after another: a line "spectrum <count>", then <count> lines
// "<hz> <dB SPL at the listener>". A line "masker" before a spectrum makes it the rest of the mix
// for the next spectrum, which is then heard within it (partial loudness).
// Out, per spectrum: the excitation (dB) and specific loudness on the grid, the loudness, the
// centre and the quarter points.

#include "core/hearing/hearing.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace H = MixDome::Hearing;

namespace {

bool readSpectrum (std::FILE* f, int count, std::vector<double>& hz, std::vector<double>& power)
{
    hz.clear ();
    power.clear ();
    for (int i = 0; i < count; ++i)
    {
        double a = 0.0, b = 0.0;
        if (std::fscanf (f, "%lf %lf", &a, &b) != 2)
            return false;
        hz.push_back (a);
        power.push_back (std::pow (10.0, b / 10.0));
    }
    return true;
}

} // namespace

int main (int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf (stderr, "hearing_dump <file>\n");
        return 2;
    }
    std::FILE* f = std::fopen (argv[1], "r");
    if (f == nullptr)
    {
        std::fprintf (stderr, "cannot open %s\n", argv[1]);
        return 1;
    }
    char word[32];
    bool maskNext = false;
    std::vector<double> mHz, mPower;
    while (std::fscanf (f, "%31s", word) == 1)
    {
        if (std::strcmp (word, "masker") == 0)
        {
            maskNext = true;
            continue;
        }
        int count = 0;
        if (std::strcmp (word, "spectrum") != 0 || std::fscanf (f, "%d", &count) != 1 || count <= 0)
            return 1;
        std::vector<double> hz, power;
        if (!readSpectrum (f, count, hz, power))
            return 1;
        if (maskNext)
        {
            mHz = hz;
            mPower = power;
            maskNext = false;
            continue;
        }
        // the signal alone, and the signal with the masker (if any) on one set of components
        std::vector<double> allHz = hz, allSig = power, allTot = power;
        for (size_t i = 0; i < mHz.size (); ++i)
        {
            allHz.push_back (mHz[i]);
            allSig.push_back (0.0);
            allTot.push_back (mPower[i]);
        }
        // the components in order of frequency
        std::vector<size_t> order (allHz.size ());
        for (size_t i = 0; i < order.size (); ++i)
            order[i] = i;
        std::sort (order.begin (), order.end (), [&] (size_t a, size_t b) { return allHz[a] < allHz[b]; });
        std::vector<double> sHz, sSig, sTot;
        for (size_t i : order)
        {
            sHz.push_back (allHz[i]);
            sSig.push_back (allSig[i]);
            sTot.push_back (allTot[i]); // the signal's own power, or the masker's
        }
        H::Ear ear;
        ear.setComponents (sHz.data (), static_cast<int> (sHz.size ()));
        std::vector<float> scratch (static_cast<size_t> (ear.scratchFloats ()));
        std::array<double, H::kGrid> eSig {}, eTot {}, alone {}, heard {};
        ear.excitation (sSig.data (), scratch.data (), eSig.data ());
        H::specificLoudness (eSig.data (), alone.data ());
        if (!mHz.empty ())
        {
            ear.excitation (sTot.data (), scratch.data (), eTot.data ());
            H::partialSpecificLoudness (eSig.data (), eTot.data (), heard.data ());
        }
        else
            heard = alone;
        const H::Heard h = H::summarise (heard.data (), alone.data ());
        std::printf ("{\"e\":[");
        for (int i = 0; i < H::kGrid; ++i)
            std::printf ("%s%.6g", i ? "," : "", 10.0 * std::log10 (eSig[static_cast<size_t> (i)]));
        std::printf ("],\"n\":[");
        for (int i = 0; i < H::kGrid; ++i)
            std::printf ("%s%.6g", i ? "," : "", heard[static_cast<size_t> (i)]);
        std::printf ("],\"sone\":%.6g,\"alone\":%.6g,\"centreHz\":%.6g,\"lowHz\":%.6g,\"highHz\":%.6g}\n", h.sone, h.alone,
                     h.centreHz, h.lowHz, h.highHz);
        mHz.clear ();
        mPower.clear ();
    }
    std::fclose (f);
    return 0;
}
