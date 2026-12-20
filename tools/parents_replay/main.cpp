// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// parents_replay <folder> [--delays] [--shares | --live [--opened <s>]] [--rate <Hz>]: which bus each sound goes into, and
// through what faders, from files, as the Stage would find it (core/stage/parents.h), and how
// much of the mix each part is (core/stage/shares.h).
//
// The folder holds list.txt, one line a sound, and the sounds as raw 32-bit floats, left and
// right by turns, all starting at the same moment:
//   node <name> <file> [<bus>]     a part's sound, or a bus's end (then the bus it ends)
//   first <name> <file>            what a bus hears at its start
//   stage <bus> <file>             what the Stage hears, after the bus of that name
//
// Written to the folder: parents.json (each sound's parent at the end; the counts; each window's
// parents and what was left unexplained; times) and, for each bus with children, faders_<bus>.f32
// (window by window, child by child, four gains) with the children named in parents.json.
//
// --delays: each sound's delay is read first, by the sound, and undone.
// --shares: each part's share of what the Stage hears, with the buses found at the end: shares.json
// (the parts; each segment's first frame and doubts; what each bus leaves unexplained) and
// shares.f32 (segment by segment, part by part, frame by frame, band by band, both sides' power).
// --live: the same into live.json and live.f32, by the whole tree (core/stage/sound_tree): the sounds
// handed over in blocks as they would come, nothing known beforehand.
// --opened: the same into light.json and light.f32, with nobody looking until then: up to that second
// only the last two of every ten are handed over (core/stage/sound_watch.h), and no answer is written.

#include "core/stage/parents.h"
#include "core/stage/shares.h"
#include "core/stage/sound_tree.h"
#include "core/stage/sound_watch.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using namespace MixDome;

namespace {

struct Sound
{
    std::string name, ends;
    std::vector<float> x;
    int late = 0; // taken this many samples earlier in the file
    SoundSpectrum spectrum;
};

bool read (const std::string& path, std::vector<float>& x)
{
    std::ifstream f (path, std::ios::binary | std::ios::ate);
    if (!f)
        return false;
    x.resize (static_cast<size_t> (f.tellg ()) / (2 * sizeof (float)) * 2);
    f.seekg (0);
    f.read (reinterpret_cast<char*> (x.data ()), static_cast<std::streamsize> (x.size () * sizeof (float)));
    return static_cast<bool> (f);
}

// a window of a sound from frame `from`, its ends silent
void window (const Sound& s, int64_t from, int n, std::vector<float>& out)
{
    out.assign (static_cast<size_t> (n) * 2, 0.0f);
    const int64_t have = static_cast<int64_t> (s.x.size () / 2);
    from += s.late;
    for (int64_t i = std::max<int64_t> (0, -from); i < n && from + i < have; ++i)
    {
        out[static_cast<size_t> (2 * i)] = s.x[static_cast<size_t> (2 * (from + i))];
        out[static_cast<size_t> (2 * i + 1)] = s.x[static_cast<size_t> (2 * (from + i) + 1)];
    }
}

double since (std::chrono::steady_clock::time_point t)
{
    return std::chrono::duration<double> (std::chrono::steady_clock::now () - t).count ();
}

// one segment of shares, for the parts in this order
void tell (std::ofstream& told, std::ofstream& power, const Shares& made, const std::vector<int>& parts, int frame, bool first)
{
    told << (first ? "\n" : ",\n") << "{\"frame\": " << made.position / frame << ", \"doubt\": [";
    for (size_t i = 0; i < parts.size (); ++i)
    {
        const auto its = std::find_if (made.parts.begin (), made.parts.end (), [&] (const Share& s) { return s.number == parts[i]; });
        std::vector<float> sum (static_cast<size_t> (made.frames * made.bands), 0.0f);
        for (size_t j = 0; its != made.parts.end () && j < sum.size (); ++j)
            sum[j] = static_cast<float> (its->power[j].sum ());
        power.write (reinterpret_cast<const char*> (sum.data ()), static_cast<std::streamsize> (sum.size () * sizeof (float)));
        told << (i ? ", " : "") << (its == made.parts.end () ? 99.0f : its->doubt);
    }
}

void tellParts (std::ofstream& told, const std::vector<std::unique_ptr<Sound>>& nodes, const std::vector<int>& parts)
{
    told << "{\"parts\": [";
    for (size_t i = 0; i < parts.size (); ++i)
        told << (i ? ", " : "") << '"' << nodes[static_cast<size_t> (parts[i])]->name << '"';
    told << "],\n\"segments\": [";
}

} // namespace

int main (int argc, char** argv)
{
    std::string folder;
    bool delays = false, shares = false, live = false;
    double rate = 48000.0, opened = 0.0;
    for (int i = 1; i < argc; ++i)
        if (!std::strcmp (argv[i], "--delays"))
            delays = true;
        else if (!std::strcmp (argv[i], "--shares"))
            shares = true;
        else if (!std::strcmp (argv[i], "--live"))
            live = true;
        else if (!std::strcmp (argv[i], "--opened") && i + 1 < argc)
            opened = std::atof (argv[++i]);
        else if (!std::strcmp (argv[i], "--rate") && i + 1 < argc)
            rate = std::atof (argv[++i]);
        else
            folder = argv[i];
    std::vector<std::unique_ptr<Sound>> nodes, buses, stage;
    std::ifstream list (folder + "/list.txt");
    for (std::string line; std::getline (list, line);)
    {
        std::istringstream in (line);
        std::string what, file;
        auto s = std::make_unique<Sound> ();
        if (!(in >> what >> s->name >> file))
            continue;
        in >> s->ends;
        if (!read (folder + "/" + file, s->x))
        {
            std::fprintf (stderr, "cannot read %s\n", file.c_str ());
            return 1;
        }
        (what == "first" ? buses : what == "stage" ? stage : nodes).push_back (std::move (s));
    }
    SoundRuler ruler;
    if (nodes.empty () || buses.empty () || !ruler.prepare (rate))
    {
        std::fprintf (stderr, "parents_replay <folder with list.txt> [--delays] [--shares | --live [--opened <s>]] [--rate <Hz>]\n");
        return 1;
    }
    const int n = static_cast<int> (nodes.size ()), m = static_cast<int> (buses.size ()), width = ruler.samples ();
    int64_t frames = static_cast<int64_t> (buses[0]->x.size () / 2);
    for (const auto& b : buses)
        frames = std::min (frames, static_cast<int64_t> (b->x.size () / 2));
    std::vector<int> own (static_cast<size_t> (m), -1), number (static_cast<size_t> (n));
    for (int k = 0; k < n; ++k)
    {
        number[static_cast<size_t> (k)] = k;
        for (int b = 0; b < m; ++b)
            if (nodes[static_cast<size_t> (k)]->ends == buses[static_cast<size_t> (b)]->name)
                own[static_cast<size_t> (b)] = k;
    }
    std::ofstream out (folder + "/parents.json");
    out << "{\n";
    std::vector<float> x;

    if (delays)
    {
        DelaySearch search;
        search.prepare (ruler, n, m);
        std::vector<std::vector<float>> held (static_cast<size_t> (n + m));
        std::vector<const float*> at (static_cast<size_t> (n + m));
        const auto t = std::chrono::steady_clock::now ();
        for (int64_t from = 0; from + width <= frames; from += width / 2)
        {
            for (int k = 0; k < n + m; ++k)
            {
                window (k < n ? *nodes[static_cast<size_t> (k)] : *buses[static_cast<size_t> (k - n)], from, width, held[static_cast<size_t> (k)]);
                at[static_cast<size_t> (k)] = held[static_cast<size_t> (k)].data ();
            }
            search.add (at.data (), at.data () + n);
        }
        out << "\"delays\": {";
        for (int k = 0; k < n; ++k)
        {
            DelaySearch::Delay best;
            int in = -1;
            for (int b = 0; b < m; ++b)
                if (own[static_cast<size_t> (b)] != k)
                {
                    const DelaySearch::Delay d = search.of (k, b);
                    if (d.clear > best.clear)
                    {
                        best = d;
                        in = b;
                    }
                }
            nodes[static_cast<size_t> (k)]->late = -best.samples;
            out << (k ? ", " : "") << '"' << nodes[static_cast<size_t> (k)]->name << "\": [" << best.samples << ", " << best.clear << ", \""
                << (in < 0 ? "" : buses[static_cast<size_t> (in)]->name) << "\"]";
        }
        out << "},\n\"delaySeconds\": " << since (t) << ",\n";
    }

    // who is where: a window of 4 frames every 24
    ParentSearch search;
    ParentBook book;
    std::vector<const SoundSpectrum*> spectra;
    for (const auto& s : nodes)
        spectra.push_back (&s->spectrum);
    std::vector<ParentSearch::Bus> asked;
    for (int b = 0; b < m; ++b)
        asked.push_back ({&buses[static_cast<size_t> (b)]->spectrum, own[static_cast<size_t> (b)]});
    const std::unique_ptr<SideFit[][2]> fits (new SideFit[static_cast<size_t> (m)][2]);
    double spectrumSeconds = 0.0, searchSeconds = 0.0, longest = 0.0;
    int windows = 0;
    out << "\"windows\": [";
    for (int64_t from = 0; from + width < frames; from += 6 * static_cast<int64_t> (width), ++windows)
    {
        auto t = std::chrono::steady_clock::now ();
        for (auto* group : {&nodes, &buses})
            for (const auto& s : *group)
            {
                window (*s, from, width, x);
                ruler.spectrum (x.data (), s->spectrum);
            }
        spectrumSeconds += since (t);
        t = std::chrono::steady_clock::now ();
        std::vector<int> holder (static_cast<size_t> (n), -1);
        for (int k = 0; k < n; ++k)
            if (const int b = book.parentOf (k); b >= 0)
                holder[static_cast<size_t> (k)] = own[static_cast<size_t> (b)];
        search.look (ruler, spectra.data (), n, holder.data (), asked.data (), m, fits.get ());
        for (int b = 0; b < m; ++b)
            book.add (b, fits[static_cast<size_t> (b)], number.data ());
        longest = std::max (longest, since (t));
        searchSeconds += since (t);
        out << (windows ? ",\n" : "\n") << "{\"left\": [";
        for (int b = 0; b < m; ++b)
            for (int c = 0; c < 2; ++c)
            {
                const SideFit& f = fits[static_cast<size_t> (b)][c];
                out << (b + c ? ", " : "") << (f.heard ? f.left : -1.0);
            }
        out << "], \"parents\": [";
        for (int k = 0; k < n; ++k)
            out << (k ? ", " : "") << book.parentOf (k);
        out << "]}";
    }
    out << "],\n\"counts\": [";
    bool comma = false;
    for (int k = 0; k < n; ++k)
        for (int b = 0; b < m; ++b)
            if (const int q = book.seen (k, b))
            {
                out << (comma ? ", " : "") << "[\"" << nodes[static_cast<size_t> (k)]->name << "\", \"" << buses[static_cast<size_t> (b)]->name << "\", " << q << "]";
                comma = true;
            }
    out << "],\n\"spectrumMs\": " << 1000.0 * spectrumSeconds / windows << ", \"searchMs\": " << 1000.0 * searchSeconds / windows
        << ", \"longestMs\": " << 1000.0 * longest;

    // the faders, window by window
    out << ",\n\"kids\": {";
    FaderReader reader;
    double faderSeconds = 0.0;
    for (int b = 0; b < m; ++b)
    {
        std::vector<int> kids;
        std::vector<const SoundSpectrum*> of;
        for (int k = 0; k < n; ++k)
            if (book.parentOf (k) == b)
            {
                kids.push_back (k);
                of.push_back (&nodes[static_cast<size_t> (k)]->spectrum);
            }
        out << (b ? ", " : "") << '"' << buses[static_cast<size_t> (b)]->name << "\": [";
        for (size_t i = 0; i < kids.size (); ++i)
            out << (i ? ", " : "") << '"' << nodes[static_cast<size_t> (kids[i])]->name << '"';
        out << "]";
        if (kids.empty ())
            continue;
        std::ofstream gains (folder + "/faders_" + buses[static_cast<size_t> (b)]->name + ".f32", std::ios::binary);
        std::vector<FaderPan> found (kids.size ());
        for (int64_t from = 0; from + width <= frames; from += width)
        {
            for (int k : kids)
            {
                window (*nodes[static_cast<size_t> (k)], from, width, x);
                ruler.spectrum (x.data (), nodes[static_cast<size_t> (k)]->spectrum);
            }
            window (*buses[static_cast<size_t> (b)], from, width, x);
            ruler.spectrum (x.data (), buses[static_cast<size_t> (b)]->spectrum);
            const auto t = std::chrono::steady_clock::now ();
            reader.read (ruler, buses[static_cast<size_t> (b)]->spectrum, of.data (), static_cast<int> (of.size ()), found.data ());
            faderSeconds += since (t);
            gains.write (reinterpret_cast<const char*> (found.data ()), static_cast<std::streamsize> (found.size () * sizeof (FaderPan)));
        }
    }
    out << "},\n\"faderMs\": " << 1000.0 * faderSeconds / (static_cast<double> (frames) / width) << ", \"windowSeconds\": " << width / rate << "\n}\n";
    out.close ();
    std::printf ("%s: %d sounds, %d buses, %d windows; spectra %.2f ms, search %.2f ms (longest %.2f), faders %.2f ms a window of %.3f s\n", folder.c_str (), n, m, windows,
                 1000.0 * spectrumSeconds / windows, 1000.0 * searchSeconds / windows, 1000.0 * longest, 1000.0 * faderSeconds / (static_cast<double> (frames) / width), width / rate);

    std::vector<int> parts; // those that end no bus
    for (int k = 0; k < n; ++k)
        if (nodes[static_cast<size_t> (k)]->ends.empty ())
            parts.push_back (k);
    if (live && !stage.empty ())
    {
        const std::string as = folder + (opened > 0.0 ? "/light" : "/live");
        std::ofstream told (as + ".json"), power (as + ".f32", std::ios::binary);
        tellParts (told, nodes, parts);
        SoundTree tree;
        tree.prepare (rate);
        std::vector<SoundTree::Member> members;
        std::vector<const Sound*> of;
        int top = -1;
        for (int k = 0; k < n; ++k)
            members.push_back ({k, nodes[static_cast<size_t> (k)]->ends.empty () ? SoundTree::Kind::kPart : SoundTree::Kind::kBusLast, -1});
        for (int b = 0; b < m; ++b)
        {
            members.push_back ({n + b, SoundTree::Kind::kBusFirst, own[static_cast<size_t> (b)]});
            if (own[static_cast<size_t> (b)] >= 0)
                members[static_cast<size_t> (own[static_cast<size_t> (b)])].pair = n + b;
            if (buses[static_cast<size_t> (b)]->name == stage[0]->name)
                top = n + b;
        }
        members.push_back ({n + m, SoundTree::Kind::kMix, top});
        tree.setMembers (members);
        for (auto* group : {&nodes, &buses, &stage})
            for (const auto& s : *group)
                of.push_back (s.get ());
        constexpr int kBlock = 512;
        std::vector<SoundBlock> blocks (1);
        uint64_t seen = 0, quiet = 0, lost = 0;
        double spent = 0.0, most = 0.0, light = 0.0;
        constexpr double kEvery = SoundWatch::kLight, kTaken = 2.0; // and what a reader finds of the sound kept
        for (int64_t from = 0; from + kBlock <= frames; from += kBlock)
        {
            // counted in whole frames, so that the segments lie on the same frames as those of --live
            const double at = static_cast<double> (from / ruler.frame () * ruler.frame ()) / rate, next = std::min (opened, std::ceil ((at + 1e-9) / kEvery) * kEvery);
            if (at < next - kTaken)
            {
                lost += kBlock;
                continue;
            }
            const auto t = std::chrono::steady_clock::now ();
            blocks[0] = {};
            blocks[0].start = static_cast<uint64_t> (from);
            blocks[0].position = from;
            blocks[0].nanos = static_cast<int64_t> (static_cast<double> (from) / rate * 1e9);
            blocks[0].frames = kBlock;
            blocks[0].flags = kSoundPlaying;
            for (size_t i = 0; i < of.size (); ++i)
                tree.add (members[i].number, lost, blocks, std::vector<float> (of[i]->x.begin () + 2 * from, of[i]->x.begin () + 2 * (from + kBlock)));
            lost = 0;
            // the two seconds before it is opened are there when it is: their answer is the first
            const bool looked = at >= opened - kTaken;
            while (tree.work (blocks[0].nanos))
                if (tree.counts ().shares != seen && !looked)
                    quiet = seen = tree.counts ().shares;
                else if (tree.counts ().shares != seen)
                {
                    tell (told, power, tree.shares (), parts, ruler.frame (), seen == quiet);
                    told << "], \"parents\": [";
                    for (size_t i = 0; i < parts.size (); ++i)
                        told << (i ? ", " : "") << tree.into (parts[i]).bus - (tree.into (parts[i]).bus >= 0 ? n : 0);
                    told << "], \"late\": [";
                    for (int k = 0; k < n; ++k)
                        told << (k ? ", " : "") << tree.into (k).late;
                    told << "], \"buses\": [";
                    for (int b = 0; b < m; ++b)
                    {
                        const ShareMaker::Chain c = tree.chain (n + b);
                        told << (b ? ", " : "") << "[" << c.leftAtStart << ", " << c.leftAtEnd << ", " << c.many << ", " << c.delay << ", " << c.moving << ", " << c.warp << ", " << c.followsMoves << "]";
                    }
                    told << "]}";
                    seen = tree.counts ().shares;
                }
            most = std::max (most, since (t));
            (looked ? spent : light) += since (t);
        }
        if (opened > 0.0)
            std::printf ("nobody looks for %.0f s: %.2f %% of a core\n", opened, 100.0 * light / std::max (opened - kTaken, 1e-9));
        told << "],\n\"cpuPercent\": " << 100.0 * spent / (static_cast<double> (frames) / rate) << "}\n";
        uint64_t learnt = 0;
        for (int b = 0; b < m; ++b)
            learnt += tree.chain (n + b).learnt;
        std::printf ("live: %d segments, %.1f %% of a core, the longest step %.0f ms, %d delays; what a bus does learnt in %.0f %% of them, all sounds tried in %.0f %% of %d searches\n", static_cast<int> (seen), 100.0 * spent / (static_cast<double> (frames) / rate),
                     1000.0 * most, static_cast<int> (tree.counts ().delays), 100.0 * static_cast<double> (learnt) / (static_cast<double> (std::max<uint64_t> (seen, 1)) * m),
                     100.0 * static_cast<double> (tree.counts ().all) / (static_cast<double> (std::max<uint64_t> (tree.counts ().searches, 1)) * m), static_cast<int> (tree.counts ().searches));
    }
    if (!shares || stage.empty ())
        return out ? 0 : 1;
    std::ofstream told (folder + "/shares.json"), power (folder + "/shares.f32", std::ios::binary);
    ShareMaker maker;
    maker.prepare (ruler);
    tellParts (told, nodes, parts);
    std::vector<std::vector<float>> held (static_cast<size_t> (n + m + 1));
    std::vector<ShareMaker::Sound> sounds;
    std::vector<ShareMaker::Bus> firsts;
    double makeSeconds = 0.0;
    longest = 0.0;
    int segments = 0;
    for (int64_t from = 0; from + width <= frames; from += width)
    {
        sounds.clear ();
        firsts.clear ();
        for (int k = 0; k < n; ++k)
        {
            Sound& s = *nodes[static_cast<size_t> (k)];
            window (s, from, width, held[static_cast<size_t> (k)]);
            ruler.spectrum (held[static_cast<size_t> (k)].data (), s.spectrum);
            sounds.push_back ({k, held[static_cast<size_t> (k)].data (), book.parentOf (k) < 0 ? -1 : n + book.parentOf (k), true, {}, false});
        }
        for (int b = 0; b < m; ++b)
        {
            std::vector<float>& heard = held[static_cast<size_t> (n + b)];
            window (*buses[static_cast<size_t> (b)], from, width, heard);
            ruler.spectrum (heard.data (), buses[static_cast<size_t> (b)]->spectrum);
            firsts.push_back ({n + b, heard.data (), own[static_cast<size_t> (b)], buses[static_cast<size_t> (b)]->name == stage[0]->name});
            std::vector<const SoundSpectrum*> of;
            std::vector<int> kids;
            for (int k = 0; k < n; ++k)
                if (book.parentOf (k) == b)
                {
                    kids.push_back (k);
                    of.push_back (&nodes[static_cast<size_t> (k)]->spectrum);
                }
            std::vector<FaderPan> found (kids.size ());
            reader.read (ruler, buses[static_cast<size_t> (b)]->spectrum, of.data (), static_cast<int> (of.size ()), found.data ());
            for (size_t i = 0; i < kids.size (); ++i)
                sounds[static_cast<size_t> (kids[i])].fader = found[i];
        }
        window (*stage[0], from, width, held.back ());
        const auto t = std::chrono::steady_clock::now ();
        maker.add ({from, 0, &sounds, &firsts, held.back ().data (), false});
        Shares made;
        while (maker.work (made))
        {
            tell (told, power, made, parts, ruler.frame (), segments++ == 0);
            told << "], \"buses\": [";
            for (int b = 0; b < m; ++b)
            {
                const ShareMaker::Chain c = maker.chain (n + b);
                told << (b ? ", " : "") << "[" << c.leftAtStart << ", " << c.leftAtEnd << ", " << c.many << ", " << c.delay << ", " << c.moving << ", " << c.warp << ", " << c.followsMoves << "]";
            }
            told << "]}";
        }
        longest = std::max (longest, since (t));
        makeSeconds += since (t);
    }
    told << "],\n\"cpuPercent\": " << 100.0 * makeSeconds / (static_cast<double> (frames) / rate) << "}\n";
    std::printf ("shares: %d segments, %.1f %% of a core, the longest window %.0f ms\n", segments, 100.0 * makeSeconds / (static_cast<double> (frames) / rate), 1000.0 * longest);
    return out ? 0 : 1;
}
