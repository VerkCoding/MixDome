// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// Who is in which bus, through what fader and pan, by the sound (core/stage/parents), the sounds
// lined up on the host's timeline (core/stage/line_up), and both together on made sessions
// handed over in blocks as a host's instances would (core/stage/sound_tree).

#include "doctest/doctest.h"

#include "core/stage/line_up.h"
#include "core/stage/parents.h"
#include "core/stage/sound_tree.h"
#include "made_session.h"

#include <numeric>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <vector>

using namespace MixDome;
using namespace Test;

namespace {

void checkTree (const SoundTree& tree)
{
    const std::map<int, int> bus {{1, 10}, {2, 10}, {3, 10}, {11, 12}, {4, 12}, {13, 0}, {5, 0}};
    for (const auto& [number, its] : bus)
    {
        CAPTURE (number);
        CHECK (tree.into (number).bus == its);
        CHECK (tree.into (number).read);
    }
    for (int b : {10, 12, 0})
        CHECK (tree.bus (b).left < 1e-6);
    const FaderPan &f1 = tree.into (1).fader, &f2 = tree.into (2).fader, &f3 = tree.into (3).fader, &out = tree.into (13).fader;
    CHECK (db (f1.gain[0][0]) == doctest::Approx (db (0.5)).epsilon (0.002));
    CHECK (db (f2.gain[0][0]) == doctest::Approx (db (0.8)).epsilon (0.01));
    CHECK (db (f2.gain[1][1]) == doctest::Approx (db (0.3)).epsilon (0.002));
    CHECK (f2.gain[0][1] < 0.005f);
    CHECK (f3.gain[1][0] == doctest::Approx (0.2f).epsilon (0.02));
    CHECK (db (out.gain[1][1]) == doctest::Approx (db (0.9)).epsilon (0.02));
}

} // namespace

TEST_CASE ("parents: the ruler's bands, a sound's spectrum, and what is no number")
{
    SoundRuler ruler;
    CHECK_FALSE (ruler.prepare (0.0));
    CHECK_FALSE (ruler.prepare (std::numeric_limits<double>::quiet_NaN ()));
    const std::pair<double, int> rates[] {{44100.0, 2048}, {48000.0, 2048}, {96000.0, 4096}, {192000.0, 8192}};
    for (const auto& [rate, frame] : rates)
    {
        REQUIRE (ruler.prepare (rate));
        CHECK (ruler.frame () == frame);
        CHECK (ruler.bands () == 26);
    CHECK (ruler.searched () == 25);
    }
    REQUIRE (ruler.prepare (48000.0));
    Stereo x (static_cast<size_t> (ruler.samples ()) * 2, 0.0f);
    SoundSpectrum s;
    CHECK (ruler.spectrum (x.data (), s));
    CHECK (s.energy == 0.0);
    for (int i = 0; i < ruler.samples (); ++i)
        x[static_cast<size_t> (2 * i)] = static_cast<float> (0.5 * std::sin (2.0 * Test::kPi * 1000.0 * i / 48000.0)); // left only
    CHECK (ruler.spectrum (x.data (), s));
    double right = 0.0;
    for (double v : s.right)
        right += v * v;
    CHECK (s.energy > 1e5);
    CHECK (right < 1e-13 * s.energy);
    x[101] = std::numeric_limits<float>::infinity ();
    CHECK_FALSE (ruler.spectrum (x.data (), s));
    CHECK (s.energy == 0.0);
}

TEST_CASE ("parents: a bus's children and their gains in one window, a missing child, a late one")
{
    const Made& m = made ();
    SoundRuler ruler;
    REQUIRE (ruler.prepare (48000.0));
    const size_t at = 2 * 48000 * 3;
    SoundSpectrum node[7], first;
    const Stereo* sound[7] {&m.p[1], &m.p[2], &m.p[3], &m.p[4], &m.p[5], &m.innerOut, &m.outerOut};
    const SoundSpectrum* list[7];
    for (size_t k = 0; k < 7; ++k)
    {
        ruler.spectrum (sound[k]->data () + at, node[k]);
        list[k] = &node[k];
    }
    ruler.spectrum (m.inner.data () + at, first);
    ParentSearch search;
    const ParentSearch::Bus bus {&first, 5};
    const int nobody[7] {-1, -1, -1, -1, -1, -1, -1};
    SideFit fit[1][2];
    search.look (ruler, list, 7, nobody, &bus, 1, fit);
    for (const SideFit& f : fit[0])
    {
        CHECK (f.heard);
        CHECK (f.left < 1e-9);
        int in = 0;
        for (const SideFit::Sound& s : f.sounds)
            if (s.worse > ParentBook::kNeeded)
            {
                CHECK (s.node <= 2);
                ++in;
            }
        CHECK (in == 3);
    }
    FaderReader reader;
    FaderPan gain[3];
    CHECK (reader.read (ruler, first, list, 3, gain) < 1e-6);
    CHECK (gain[1].gain[0][0] == doctest::Approx (0.8f).epsilon (0.001));
    CHECK (gain[1].gain[1][1] == doctest::Approx (0.3f).epsilon (0.001));

    // without one of them it does not add up, and says nothing of the others
    const ParentSearch::Bus without {&first, 4};
    search.look (ruler, list + 1, 6, nobody, &without, 1, fit);
    for (const SideFit& f : fit[0])
    {
        CHECK (f.left > ParentBook::kAddsUp);
        CHECK (f.sounds.empty ());
    }
    CHECK (reader.read (ruler, first, list + 1, 2, gain) > ParentBook::kAddsUp);
    // nor with one of them a few samples late
    SoundSpectrum late;
    ruler.spectrum (m.p[1].data () + at - 2 * 5, late);
    const SoundSpectrum* off[3] {&late, list[1], list[2]};
    CHECK (reader.read (ruler, first, off, 3, gain) > ParentBook::kAddsUp);
    // silence
    SoundSpectrum none;
    const Stereo zero (static_cast<size_t> (ruler.samples ()) * 2, 0.0f);
    ruler.spectrum (zero.data (), none);
    CHECK (reader.read (ruler, none, list, 3, gain) == 0.0);
    CHECK (gain[0].gain[0][0] == 0.0f);
    const ParentSearch::Bus silent {&none, -1};
    search.look (ruler, list, 7, nobody, &silent, 1, fit);
    CHECK_FALSE (fit[0][0].heard);
    CHECK (reader.read (ruler, first, list, 0, nullptr) == 1.0);
}

TEST_CASE ("parents: solving with the few that take part gives what solving with all does")
{
    Noise noise (77);
    for (int round = 0; round < 12; ++round)
    {
        CAPTURE (round);
        // 70 sounds, alike to some degree, and a bus made of a few of them, of many, or of none
        const int count = 70, length = 400, taking = round % 4 == 3 ? 0 : round % 4 == 2 ? 60 : 5;
        const size_t rows = 2 * static_cast<size_t> (count);
        std::vector<std::vector<double>> x (rows, std::vector<double> (static_cast<size_t> (length)));
        std::vector<double> y (static_cast<size_t> (length), 0.0), common = y;
        for (double& v : common)
            v = noise.next ();
        for (std::vector<double>& row : x)
            for (size_t i = 0; i < row.size (); ++i)
                row[i] = 0.7 * common[i] + noise.next ();
        for (int k = 0; k < taking; ++k)
            for (size_t i = 0; i < y.size (); ++i)
                y[i] += (0.2 + 0.1 * (k % 7)) * x[static_cast<size_t> ((k * 13) % count + (k % 2) * count)][i];
        for (double& v : y)
            v += (round % 3 ? 1e-3 : 0.5) * noise.next () - (taking ? 0.0 : 0.5);
        SoundSums::Target t;
        const auto times = [&] (const std::vector<double>& a, const std::vector<double>& b) { return std::inner_product (a.begin (), a.end (), b.begin (), 0.0); };
        t.energy[0] = times (y, y);
        for (size_t i = 0; i < rows; ++i)
        {
            t.rhs[0].push_back (times (x[i], y));
            for (size_t j = 0; j < rows; ++j)
                t.gram[0].push_back (times (x[i], x[j]));
        }
        constexpr double kRidge = 1e-11;
        const auto all = [&] (int leftOut, std::vector<double>& gain) { // every row at once, scaled as SoundSolve does
            std::vector<double> m (rows * rows), b (rows), h (rows, 0.0);
            for (size_t i = 0; i < rows; ++i)
            {
                const double si = std::sqrt (t.gram[0][i * rows + i]);
                b[i] = static_cast<int> (i) % count == leftOut ? -1.0 : t.rhs[0][i] / si;
                for (size_t j = 0; j < rows; ++j)
                    m[i * rows + j] = t.gram[0][i * rows + j] / (si * std::sqrt (t.gram[0][j * rows + j])) + (i == j ? kRidge : 0.0);
                if (static_cast<int> (i) % count == leftOut)
                    for (size_t j = 0; j < rows; ++j)
                        m[i * rows + j] = i == j ? 1.0 : 0.0;
                else if (leftOut >= 0)
                    m[i * rows + static_cast<size_t> (leftOut)] = m[i * rows + static_cast<size_t> (leftOut + count)] = 0.0;
            }
            Nnls::Workspace ws;
            REQUIRE (Nnls::solve (m.data (), b.data (), static_cast<int> (rows), h.data (), ws) >= 0);
            double e = t.energy[0];
            gain.assign (rows, 0.0);
            for (size_t i = 0; i < rows; ++i)
                gain[i] = h[i] / std::sqrt (t.gram[0][i * rows + i]);
            for (size_t i = 0; i < rows; ++i)
                for (size_t j = 0; j < rows; ++j)
                    e += gain[i] * gain[j] * t.gram[0][i * rows + j];
            for (size_t i = 0; i < rows; ++i)
                e -= 2.0 * gain[i] * t.rhs[0][i];
            return e / t.energy[0];
        };
        SoundSolve few;
        few.begin (t, 0, count, nullptr, kRidge);
        std::vector<double> gain;
        const double left = few.all (), right = all (-1, gain);
        CHECK (left == doctest::Approx (right).epsilon (1e-9));
        double off = 0.0;
        for (size_t i = 0; i < rows; ++i)
            off = std::max (off, std::fabs (gain[i] - few.gain (static_cast<int> (i))));
        CHECK (off < 1e-8);
        for (const int k : {0, 13, 26, 5}) // three that take part, where any do, and one that does not or does little
        {
            std::vector<char> marked (static_cast<size_t> (count), 0);
            marked[static_cast<size_t> (k)] = 1;
            CHECK (few.without (marked.data ()) == doctest::Approx (all (k, gain)).epsilon (1e-9));
        }
        // with some slack: a little more is left, never less
        few.begin (t, 0, count, nullptr, kRidge, 0.02);
        const double loose = few.all ();
        CHECK (loose >= right * (1.0 - 1e-9) - 1e-13);
        CHECK (loose < right * 1.1);
    }
}

TEST_CASE ("parents: the book, a place held twice at least, a tie, the old windows forgotten")
{
    ParentBook book;
    const int numbers[2] {7, 8};
    const auto fit = [] (double left, int node, double worse) {
        SideFit f;
        f.heard = true;
        f.left = left;
        f.sounds.push_back ({node, worse, 1.0});
        return f;
    };
    const SideFit in[2] {fit (1e-6, 0, 100.0), fit (1e-6, 1, 2.0)}, not_[2] {fit (0.01, 0, 100.0), fit (0.01, 1, 100.0)}, both[2] {fit (1e-6, 0, 50.0), fit (1e-6, 0, 50.0)};
    const SideFit silent[2] {};
    book.add (20, in, numbers);
    CHECK (book.parentOf (7) == -1); // once
    book.add (20, not_, numbers);
    book.add (20, silent, numbers);
    CHECK (book.parentOf (7) == -1);
    book.add (20, in, numbers);
    CHECK (book.parentOf (7) == 20);
    CHECK (book.parentOf (8) == -1); // never needed
    CHECK (book.seen (7, 20) == 2);
    book.add (21, both, numbers);
    CHECK (book.parentOf (7) == -1); // in two alike
    book.add (21, both, numbers);
    CHECK (book.parentOf (7) == 21);
    book.forgetBus (21);
    CHECK (book.parentOf (7) == 20);
    book.add (21, both, numbers);
    book.forgetSound (7);
    CHECK (book.parentOf (7) == -1);
    CHECK (book.seen (7, 21) == 0);
    for (int k = 0; k < 3; ++k)
        book.add (20, both, numbers);
    CHECK (book.seen (7, 20) == 6);
    for (int k = 0; k < ParentBook::kWindows; ++k)
        book.add (20, not_, numbers); // it sounds, and is never found there again
    CHECK (book.seen (7, 20) == 0);
    CHECK (book.parentOf (7) == -1);
}

TEST_CASE ("parents: the book, what a bus's members were found in while it was not whole is taken back")
{
    ParentBook book;
    const int numbers[2] {7, 8};
    const auto fit = [] (int node) {
        SideFit f;
        f.heard = true;
        f.left = 1e-6;
        f.sounds.push_back ({node, 100.0, 1.0});
        return f;
    };
    const SideFit its[2] {fit (0), fit (0)}, last[2] {fit (1), fit (1)};
    const auto search = [&] (const SideFit (&bus)[2], const SideFit (&above)[2]) {
        book.turn ();
        book.add (20, bus, numbers);
        book.add (30, above, numbers);
    };
    // 7 in bus 20, whose Last (8) is in 30; at first 7 was found in 30 as well
    for (int k = 0; k < 3; ++k)
        search (its, its);
    for (int k = 0; k < 40; ++k)
        search (its, last);
    CHECK (book.seen (7, 30) == 6);
    // 20's Last missing: 7 is heard in 30 as its own
    const uint64_t since = book.now () + 1;
    for (int k = 0; k < 30; ++k)
        search (its, its);
    CHECK (book.elsewhere (7, 20) == 30);
    for (int k = 0; k < 10; ++k)
        search (its, last); // back: and never found to have moved, since 20 had it all along
    CHECK (book.elsewhere (7, 20) == 30);
    book.undoSince (20, since);
    CHECK (book.seen (7, 30) == 6); // what was found before stays
    CHECK (book.seen (8, 30) == 100);
    CHECK (book.seen (7, 20) == 166);
    book.undoSince (20, 0);
    CHECK (book.seen (7, 30) == 0);
    CHECK (book.elsewhere (7, 20) == -1);
    CHECK (book.parentOf (7) == 20);
}

TEST_CASE ("parents: the book, a sound whose way was changed, and one that goes two ways")
{
    ParentBook book;
    const int numbers[2] {7, 8};
    const auto fit = [] (double left, int node) {
        SideFit f;
        f.heard = true;
        f.left = left;
        f.sounds.push_back ({node, 100.0, 1.0});
        return f;
    };
    const SideFit its[2] {fit (1e-6, 0), fit (1e-6, 0)}, others[2] {fit (1e-6, 1), fit (1e-6, 1)}, lost[2] {fit (0.1, 1), fit (1e-6, 1)};
    // by time (which way it goes now) and bus
    const auto search = [&] (const SideFit (&a)[2], const SideFit (&b)[2]) {
        book.turn ();
        book.add (20, a, numbers);
        book.add (21, b, numbers);
    };
    for (int k = 0; k < 200; ++k)
        search (its, others);
    CHECK (book.parentOf (7) == 20);
    SUBCASE ("into another bus")
    {
        for (int k = 0; k < ParentBook::kMoved - 1; ++k)
            search (others, its);
        CHECK (book.elsewhere (7, 20) == 21);
        search (others, its);
        CHECK (book.parentOf (7) == 21);
        CHECK (book.elsewhere (7, 21) == -1);
        CHECK (book.seen (7, 20) == 0);
        // and back
        for (int k = 0; k < ParentBook::kMoved; ++k)
            search (its, others);
        CHECK (book.parentOf (7) == 20);
        CHECK (book.elsewhere (7, 20) == -1);
    }
    SUBCASE ("a bus that does not add up says nothing of who left it")
    {
        for (int k = 0; k < 20; ++k)
            search (lost, its);
        CHECK (book.elsewhere (7, 21) == 20);
    }
    SUBCASE ("nor does one that is silent")
    {
        for (int k = 0; k < 20; ++k)
        {
            book.turn ();
            book.add (21, its, numbers);
        }
        CHECK (book.elsewhere (7, 21) == 20);
    }
    // into both from the start, in the one so faint that it is found there now and then
    book.clear ();
    for (int k = 0; k < 300; ++k)
    {
        search (k % 20 == 0 ? its : others, its);
        if (k > 20)
            CHECK (book.elsewhere (7, 21) == 20);
    }
}

TEST_CASE ("line up: blocks of any length, a position named one off, a break, a loss, a render")
{
    const int n = 8192;
    const Stereo x = part (3, 48000 * 4);
    LineUp lined (48000.0);
    LineUp::Place at;
    std::vector<float> out (static_cast<size_t> (n) * 2);
    CHECK_FALSE (lined.next (0, n, n, at));
    CHECK (lined.get (3, at, n, out.data ()) == LineUp::Found::kNotYet);
    // project position p of the sound is x[p - 1000]
    uint64_t start = 0;
    const auto put = [&] (int who, int64_t position, int from, int frames, int block, uint32_t flags, uint64_t lost, int off) {
        std::vector<SoundBlock> blocks;
        int k = 0;
        for (int done = 0; done < frames; done += block, ++k)
        {
            const int m = std::min (block, frames - done);
            blocks.push_back ({start, position + done + (off && k % 5 == 0 ? off : 0), static_cast<int64_t> (1e9 + (from + done) / 48e-6), static_cast<uint32_t> (m), flags});
            start += static_cast<uint64_t> (m);
        }
        lined.add (who, lost, blocks, std::vector<float> (x.begin () + 2 * from, x.begin () + 2 * (from + frames)));
    };
    const auto same = [&] (const std::vector<float>& got, int from) { return std::memcmp (got.data (), x.data () + 2 * from, got.size () * sizeof (float)) == 0; };
    put (0, 1000, 0, 48000, 333, kSoundPlaying, 0, 1); // every fifth block (the first too) is named one sample on
    put (1, 1000, 0, 48000, 1024, kSoundPlaying, 0, -1);
    for (int k = 0; k < 48000 / n; ++k)
    {
        REQUIRE (lined.next (0, n, n, at));
        CHECK (at.position == 1000 + k * n);
        CHECK (lined.get (1, at, n, out.data ()) == LineUp::Found::kHere);
        CHECK (same (out, k * n));
        CHECK (lined.get (1, at, n, out.data (), 100) == LineUp::Found::kHere); // an instance known to be late
        CHECK (same (out, k * n + 100));
    }
    CHECK_FALSE (lined.next (0, n, n, at)); // not all of it there yet
    // it goes on, then jumps by 3 samples (a latency that changed), then by a loss
    put (0, 1000 + 48000, 48000, 6000, 500, kSoundPlaying, 0, 0);
    put (0, 1000 + 54003, 54003, 20000, 500, kSoundPlaying, 0, 0);
    std::vector<int64_t> places;
    while (lined.next (0, n, n, at))
    {
        places.push_back (at.position);
        CHECK (lined.get (0, at, n, out.data ()) == LineUp::Found::kHere);
        CHECK (same (out, static_cast<int> (at.position - 1000)));
    }
    CHECK (places == std::vector<int64_t> {1000 + 40960, 1000 + 54003, 1000 + 54003 + n});
    put (0, 1000 + 74003, 74003, 9000, 500, kSoundPlaying, 77, 0); // lost: never joined to what was before, positions or not
    REQUIRE (lined.next (0, n, n, at));
    CHECK (at.position == 1000 + 74003);
    // rendered, or played while stopped: not taken
    put (0, 1000 + 83003, 83003, 9000, 500, kSoundPlaying | kSoundOffline, 0, 0);
    put (0, 1000 + 92003, 92003, 9000, 500, 0, 0, 0);
    CHECK_FALSE (lined.next (0, n, n, at));
    put (0, 1000 + 101003, 101003, 9000, 500, kSoundPlaying, 0, 0);
    REQUIRE (lined.next (0, n, n, at));
    CHECK (at.position == 1000 + 101003);
    // a window the other instance broke off in: none, once it is past
    at.position = 1000 + 50000;
    at.nanos = static_cast<int64_t> (1e9 + 50000 / 48e-6);
    CHECK (lined.get (0, at, n, out.data ()) == LineUp::Found::kNotYet);
    put (0, 1000 + 110003, 110003, 60000, 500, kSoundPlaying, 0, 0);
    CHECK (lined.get (0, at, n, out.data ()) == LineUp::Found::kNone);
    lined.forget (0);
    CHECK_FALSE (lined.next (0, n, n, at));
    // a play rate of 1.5: the positions run faster than the sound
    std::vector<SoundBlock> fast;
    for (int k = 0; k < 100; ++k)
        fast.push_back ({static_cast<uint64_t> (k) * 480, k * 720, k * 10000000, 480, kSoundPlaying});
    lined.add (0, 0, fast, std::vector<float> (48000 * 2, 0.1f));
    CHECK_FALSE (lined.next (0, n, n, at));
}

TEST_CASE ("line up: a loop's passes are told apart by the clock")
{
    // a loop of 2 s; the instance runs 0.4 s ahead, and each pass it plays something else
    const int n = 8192, loop = 96000;
    LineUp lined (48000.0);
    std::vector<float> out (static_cast<size_t> (n) * 2);
    LineUp::Place at;
    uint64_t start = 0;
    for (int pass = 0; pass < 3; ++pass)
    {
        for (int who : {1, 0})
        {
            std::vector<SoundBlock> blocks;
            for (int done = 0; done < loop; done += 480)
                blocks.push_back ({start + static_cast<uint64_t> (done), 5000 + done, static_cast<int64_t> (((pass * loop + done) / 48000.0 - (who ? 0.4 : 0.0)) * 1e9) + 1000000000, 480, kSoundPlaying});
            lined.add (who, 0, blocks, std::vector<float> (static_cast<size_t> (loop) * 2, static_cast<float> (pass + 1)));
        }
        start += loop;
        // the windows of this pass, with its place heard before it too
        int seen = 0;
        while (lined.next (0, n, n, at))
        {
            REQUIRE (lined.get (1, at, n, out.data ()) == LineUp::Found::kHere);
            CHECK (out[0] == static_cast<float> (pass + 1));
            CHECK (out.back () == static_cast<float> (pass + 1));
            ++seen;
        }
        CHECK (seen == loop / n);
    }
}

TEST_CASE ("sound tree: a bus in a bus and the mix, every part in its place with its fader and pan")
{
    Session s;
    made ().into (s, 0.4);
    s.all[1].nameOff = 7;
    SoundTree tree;
    REQUIRE (tree.prepare (48000.0));
    CHECK_FALSE (tree.work (s.now ()));
    tree.setMembers (s.members ());
    s.run (tree, 8.0);
    checkTree (tree);
    CHECK (tree.counts ().windows >= 44);
    CHECK (tree.counts ().searches >= 7);
    CHECK (tree.counts ().delays == 0);
    CHECK (tree.into (99).bus == -1);

    // stopped: the last reading stands, nothing new
    s.flags = 0;
    s.run (tree, 0.5);
    const uint64_t windows = tree.counts ().windows;
    s.run (tree, 2.0);
    CHECK (tree.counts ().windows == windows);
    s.flags = kSoundPlaying;
    s.run (tree, 2.0);
    checkTree (tree);
    CHECK (tree.counts ().windows > windows + 8);

    // a part's instance not called any more: its bus cannot be read, the others can
    s.all[0].silentFrom = s.all[0].done;
    s.run (tree, 4.0);
    CHECK_FALSE (tree.into (1).read);
    CHECK_FALSE (tree.into (2).read);
    CHECK (tree.into (4).read);
    CHECK (tree.counts ().gaps > 0);
    // and taken away: then its bus does not add up
    std::vector<SoundTree::Member> fewer = s.members ();
    fewer.erase (fewer.begin ());
    tree.setMembers (fewer);
    s.run (tree, 2.0);
    CHECK (tree.into (1).bus == -1);
    CHECK (tree.bus (10).children == 2);
    CHECK (tree.bus (10).left > ParentBook::kAddsUp);
}

TEST_CASE ("sound tree: buses whose effects are off, and one that is all there is to hear")
{
    // each bus sends on just what it hears: where it goes, its parts would explain as much
    const Made& m = made ();
    for (const bool quiet : {false, true}) // true: for the first 8 s nothing outside the inner bus sounds
    {
        CAPTURE (quiet);
        Stereo four = m.p[4], five = m.p[5], outer (m.inner.size (), 0.0f), mix = outer;
        if (quiet)
            for (Stereo* x : {&four, &five})
                std::fill (x->begin (), x->begin () + 2 * 48000 * 8, 0.0f);
        mixInto (outer, m.inner, 0.7, 0.7);
        mixInto (outer, four, 1.2, 0.6);
        mixInto (mix, outer, 0.9, 0.9);
        mixInto (mix, five, 0.4, 0.4);
        Session s;
        for (int k = 1; k <= 3; ++k)
            s.add (k, SoundTree::Kind::kPart, -1, m.p[k]);
        s.add (4, SoundTree::Kind::kPart, -1, four);
        s.add (5, SoundTree::Kind::kPart, -1, five);
        s.add (10, SoundTree::Kind::kBusFirst, 11, m.inner);
        s.add (11, SoundTree::Kind::kBusLast, 10, m.inner);
        s.add (12, SoundTree::Kind::kBusFirst, 13, outer);
        s.add (13, SoundTree::Kind::kBusLast, 12, outer);
        s.add (0, SoundTree::Kind::kMix, -1, mix);
        SoundTree tree;
        REQUIRE (tree.prepare (48000.0));
        tree.setMembers (s.members ());
        const std::map<int, int> bus {{1, 10}, {2, 10}, {3, 10}, {11, 12}, {4, 12}, {13, 0}, {5, 0}};
        for (int second = 0; second < 18; ++second)
        {
            s.run (tree, 1.0);
            for (const auto& [number, its] : bus)
                CHECK ((tree.into (number).bus == -1 || tree.into (number).bus == its)); // never a wrong one on the way
        }
        checkTree (tree);
    }
}

TEST_CASE ("sound tree: in a loop and after jumps")
{
    Session s;
    made ().into (s, 0.3);
    s.timeline = [] (int64_t clock) { return clock < 96000 ? clock + 200000 : 48000 + (clock - 96000) % 100000; };
    SoundTree tree;
    REQUIRE (tree.prepare (48000.0));
    tree.setMembers (s.members ());
    s.run (tree, 10.0);
    checkTree (tree);
    CHECK (tree.counts ().gaps == 0);
}

TEST_CASE ("sound tree: an instance that is called no more is waited for once")
{
    Session s;
    made ().into (s);
    s.all[4].silentFrom = 48000 * 6; // part 5
    SoundTree tree;
    REQUIRE (tree.prepare (48000.0));
    tree.setMembers (s.members ());
    s.run (tree, 6.0);
    CHECK (tree.into (5).bus == 0);
    s.run (tree, 4.0);
    const double window = 4.0 * 2048.0 / 48000.0;
    const auto behind = [&] { return static_cast<double> (s.clock) / 48000.0 - static_cast<double> (tree.counts ().windows) * window; };
    CHECK (behind () < 0.5); // not the 1.5 s it was waited for
    CHECK (tree.bus (12).left < 1e-6);
    // and when it is called again, it is heard again
    s.all[4].silentFrom = -1;
    s.all[4].done = s.clock;
    s.all[4].ahead = -0.3; // and waited for, though it is later than the mix
    s.run (tree, 4.0);
    CHECK (tree.bus (0).heard);
    CHECK (tree.bus (0).left < 1e-6);
    CHECK (behind () < 0.5);
}

TEST_CASE ("sound tree: forty parts in five buses, more than are solved at once")
{
    constexpr int kParts = 40, kBuses = 5, kLength = 8 * 48000;
    Session s;
    std::vector<Stereo> first (kBuses, Stereo (static_cast<size_t> (kLength) * 2, 0.0f));
    for (int k = 0; k < kParts; ++k)
    {
        Stereo x = part (static_cast<uint64_t> (k + 60), kLength);
        const double g = 0.1 + 0.02 * k; // 20 dB from the quietest to the loudest
        mixInto (first[static_cast<size_t> (k % kBuses)], x, g, 0.9 * g);
        s.add (k + 1, SoundTree::Kind::kPart, -1, std::move (x));
    }
    Stereo mix (static_cast<size_t> (kLength) * 2, 0.0f);
    for (int b = 0; b < kBuses; ++b)
    {
        Stereo last = processed (first[static_cast<size_t> (b)]);
        mixInto (mix, last, 0.8, 0.8);
        s.add (100 + b, SoundTree::Kind::kBusFirst, 200 + b, std::move (first[static_cast<size_t> (b)]));
        s.add (200 + b, SoundTree::Kind::kBusLast, 100 + b, std::move (last));
    }
    s.add (0, SoundTree::Kind::kMix, -1, std::move (mix));
    SoundTree tree;
    REQUIRE (tree.prepare (48000.0));
    tree.setMembers (s.members ());
    s.run (tree, 7.0);
    for (int k = 0; k < kParts; ++k)
    {
        CAPTURE (k);
        const SoundTree::Into into = tree.into (k + 1);
        CHECK (into.bus == 100 + k % kBuses);
        REQUIRE (into.read);
        CHECK (std::fabs (db (into.fader.gain[0][0]) - db (0.1 + 0.02 * k)) < 0.05);
    }
    for (int b = 0; b < kBuses; ++b)
        CHECK (tree.into (200 + b).bus == 0);
}

TEST_CASE ("sound tree: a part moved to another bus is found there")
{
    const Made& m = made ();
    Session s;
    m.into (s);
    // from 6 s on, part 5 goes into the inner bus instead of the mix
    Stereo inner = m.inner, outer (m.outer.size (), 0.0f), mix = outer;
    for (size_t i = 2 * 48000 * 6; i < inner.size (); ++i)
        inner[i] += 0.4f * m.p[5][i];
    const Stereo innerOut = processed (inner);
    mixInto (outer, innerOut, 0.7, 0.7);
    mixInto (outer, m.p[4], 1.2, 0.6);
    const Stereo outerOut = processed (outer);
    mixInto (mix, outerOut, 0.9, 0.9);
    for (size_t i = 0; i < 2 * 48000 * 6; ++i)
        mix[i] += 0.4f * m.p[5][i];
    s.all[5].sound = inner;
    s.all[6].sound = innerOut;
    s.all[7].sound = outer;
    s.all[8].sound = outerOut;
    s.all[9].sound = mix;
    SoundTree tree;
    REQUIRE (tree.prepare (48000.0));
    tree.setMembers (s.members ());
    s.run (tree, 5.5);
    CHECK (tree.into (5).bus == 0);
    s.run (tree, 3.0);
    // not known yet, but seen: no gain is read for it where it was, and the bus it is in does not add up
    CHECK (tree.into (5).fader.gain[0][0] < 1e-3f);
    CHECK (tree.bus (10).left > ParentBook::kAddsUp);
    s.run (tree, 9.0);
    CHECK (tree.into (5).bus == 10);
    CHECK (tree.into (5).fader.gain[0][0] == doctest::Approx (0.4f).epsilon (0.002));
    CHECK (tree.bus (10).left < 1e-6);
}

TEST_CASE ("sound tree: tracks the host leaves out of line are put right by their sound")
{
    const Made& m = made ();
    Session s;
    m.into (s);
    s.all[1].sound = later (m.p[2], 37);
    s.all[3].sound = later (m.p[4], 300);
    SoundTree tree;
    REQUIRE (tree.prepare (48000.0));
    tree.setMembers (s.members ());
    s.run (tree, 6.0);
    CHECK (tree.into (2).bus == -1);
    CHECK (tree.into (5).bus == 0);
    s.run (tree, 17.0);
    CHECK (tree.into (2).late == 37);
    CHECK (tree.into (4).late == 300);
    CHECK (tree.into (1).late == 0);
    checkTree (tree);
    CHECK (tree.counts ().delays == 2);
}

TEST_CASE ("sound tree: a bus that goes nowhere known is not put late to make it fit")
{
    // the mix's own two ends as a bus, its end a little late and changed; the inner bus lacks a part's
    // Node, so that there is always a bus that does not add up
    const Made& m = made ();
    Session s;
    m.into (s);
    s.all.erase (s.all.begin ()); // part 1 has no Node
    s.all.pop_back ();
    s.add (14, SoundTree::Kind::kBusFirst, 15, m.mix);
    s.add (15, SoundTree::Kind::kBusLast, 14, later (processed (m.mix), 1));
    s.add (0, SoundTree::Kind::kMix, 14, later (processed (m.mix), 1));
    SoundTree tree;
    REQUIRE (tree.prepare (48000.0));
    tree.setMembers (s.members ());
    s.run (tree, 22.0);
    CHECK (tree.into (13).bus == 14);
    CHECK (tree.into (11).bus == 12);
    CHECK (tree.into (15).bus == -1);
    CHECK (tree.into (2).bus == -1);
    CHECK (tree.counts ().delays == 0);
    for (int number : {2, 3, 4, 5, 11, 13, 15})
        CHECK (tree.into (number).late == 0);
}

TEST_CASE ("sound tree: no mix, another rate, and an instance that takes another's number")
{
    Session s;
    made ().into (s);
    s.all.pop_back (); // no Stage: a bus keeps the time
    SoundTree tree;
    CHECK_FALSE (tree.prepare (-1.0));
    CHECK_FALSE (tree.work (0));
    REQUIRE (tree.prepare (48000.0));
    tree.setMembers (s.members ());
    s.run (tree, 4.0);
    CHECK (tree.into (1).bus == 10);
    CHECK (tree.into (13).bus == -1);
    tree.forget (1);
    CHECK (tree.into (1).bus == -1);
    s.all[0].count = 0;
    s.run (tree, 4.0);
    CHECK (tree.into (1).bus == 10);
    // kind changed: a new one
    std::vector<SoundTree::Member> other = s.members ();
    other[0].kind = SoundTree::Kind::kBusFirst;
    tree.setMembers (other);
    CHECK (tree.into (1).bus == -1);
    tree.setMembers ({});
    CHECK_FALSE (tree.work (s.now ()));
}

TEST_CASE ("parents: a silent window's spectrum is zeros, whatever was there before")
{
    SoundRuler ruler;
    REQUIRE (ruler.prepare (48000.0));
    const size_t n = static_cast<size_t> (ruler.samples ()) * 2;
    const std::vector<float> loud = Test::noise (3, 0.5, static_cast<int> (n)), none (n, 0.0f);
    SoundSpectrum s;
    REQUIRE (ruler.spectrum (loud.data (), s));
    REQUIRE (s.energy > 1.0);
    const size_t length = s.left.size ();
    REQUIRE (ruler.spectrum (none.data (), s)); // in the place of the one before
    CHECK (s.energy == 0.0);
    CHECK (s.left.size () == length);
    const auto zeros = [] (const auto& v) { return std::all_of (v.begin (), v.end (), [] (auto x) { return x == 0; }); };
    CHECK (zeros (s.left));
    CHECK (zeros (s.right));
    // one sample that is no silence, at the very end: it is worked out
    std::vector<float> little = none;
    little[n - 3001] = 0.01f;
    REQUIRE (ruler.spectrum (little.data (), s));
    CHECK (s.energy > 0.0);
}
