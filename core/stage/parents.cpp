// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "parents.h"

#include "core/measure/silence.h"
#include "core/stage/gram.h"
#include "core/stage/sound_math.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace MixDome {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kSilence = 1e-7;    // a window's energy under which a bus says nothing
constexpr double kQuiet = 1e-12;     // of the loudest row's energy: less is not there
constexpr double kShare = 1e-7;      // a sound standing for less of the bus than this is not asked about
constexpr double kFloor = 1e-13;     // less than this left is rounding
constexpr double kAsGood = 1e-9;     // two answers that both leave less than this are equally good
constexpr double kSearchRidge = 1e-11, kFaderRidge = 1e-10;
constexpr double kSlack = 0.02;      // far from where a sound begins to be needed (ParentBook::kNeeded)
constexpr size_t kFew = 24;          // rows solved all at once without more ado

double dot (const double* a, const double* b, int n) noexcept
{
    static const Gram::DdotKernel kernel = Gram::bestDdot ();
    return kernel (a, b, n);
}

} // namespace

//-------------------------------------------------------------------------------------------------
bool SoundRuler::prepare (double sampleRate)
{
    if (!(sampleRate >= 8000.0 && sampleRate <= 768000.0))
        return false;
    const int frame = sampleRate <= 50000.0 ? 2048 : sampleRate <= 100000.0 ? 4096 : 8192;
    if (!fft_.prepare (frame))
        return false;
    rate_ = sampleRate;
    frame_ = frame;
    const size_t n = static_cast<size_t> (frame);
    std::vector<double> hann (n);
    for (int i = 0; i < frame; ++i)
        hann[static_cast<size_t> (i)] = 0.5 - 0.5 * std::cos (2.0 * kPi * i / (frame - 1));
    window_.resize (n);
    for (size_t i = 0; i < n; ++i)
        window_[i] = static_cast<float> (hann[i]);
    re_.resize (n);
    im_.resize (n);
    // bands of a third of an octave, wider at the bottom where there are few bins
    std::vector<double> edge {20.0, 45.0, 70.0, 95.0, 120.0, 165.0, 210.0};
    for (int i = 0; i < 20; ++i)
    {
        const double hz = 250.0 * std::exp2 (i / 3.0);
        if (hz < 20000.0)
            edge.push_back (hz);
    }
    edge.push_back (20000.0);
    bin_.clear ();
    weight_.clear ();
    hz_.clear ();
    at_.assign (1, 0);
    for (size_t b = 0; b + 1 < edge.size (); ++b)
    {
        double weight = 0.0;
        int in = 0;
        for (int k = 1; k <= frame / 2; ++k)
        {
            const double hz = k * sampleRate / frame;
            if (hz < edge[b] || hz >= edge[b + 1])
                continue;
            bin_.push_back (k);
            const double f = hz * hz, low = f / (f + 60.0 * 60.0);
            weight += low * low * (1.0 + 1.5 * f / (f + 1800.0 * 1800.0));
            ++in;
        }
        const int end = static_cast<int> (bin_.size ()) * kFrames * 2;
        if (end != at_.back ())
        {
            at_.push_back (end);
            weight_.push_back (weight / in);
            hz_.push_back (std::sqrt (edge[b] * edge[b + 1]));
        }
        if (b + 2 < edge.size ())
            searched_ = static_cast<int> (weight_.size ());
    }
    return true;
}

bool SoundRuler::spectrum (const float* sound, SoundSpectrum& out)
{
    const size_t length = static_cast<size_t> (at_.back ());
    out.left.resize (length);
    out.right.resize (length);
    const int n = frame_;
    if (isSilent (sound, kFrames * n * 2))
    {
        out.left.assign (length, 0.0);
        out.right.assign (length, 0.0);
        out.energy = 0.0;
        return true;
    }
    for (int f = 0; f < kFrames; ++f)
    {
        const float* x = sound + static_cast<size_t> (f) * static_cast<size_t> (n) * 2;
        SoundMath::spread (x, window_.data (), n, re_.data (), im_.data ());
        fft_.forward (re_.data (), im_.data ());
        // where this frame's values of a band stand: the band's start, then frame after frame
        for (int b = 0; b < bands (); ++b)
        {
            const int from = at_[static_cast<size_t> (b)] / (2 * kFrames), to = at_[static_cast<size_t> (b) + 1] / (2 * kFrames);
            const size_t w = static_cast<size_t> (at_[static_cast<size_t> (b)] + 2 * f * (to - from));
            SoundMath::apart (re_.data (), im_.data (), n, bin_[static_cast<size_t> (from)], to - from, out.left.data () + w, out.right.data () + w);
        }
    }
    const int len = static_cast<int> (length);
    out.energy = dot (out.left.data (), out.left.data (), len) + dot (out.right.data (), out.right.data (), len);
    if (std::isfinite (out.energy))
        return true;
    out.left.assign (length, 0.0);
    out.right.assign (length, 0.0);
    out.energy = 0.0;
    return false;
}

void SoundRuler::powers (const float* left, const float* right, BandPower* out)
{
    const size_t n = static_cast<size_t> (frame_);
    for (size_t i = 0; i < n; ++i)
    {
        re_[i] = window_[i] * left[i];
        im_[i] = window_[i] * right[i];
    }
    fft_.forward (re_.data (), im_.data ());
    for (int b = 0; b < bands (); ++b)
    {
        double p[3] = {};
        const int from = at_[static_cast<size_t> (b)] / (2 * kFrames), to = at_[static_cast<size_t> (b) + 1] / (2 * kFrames);
        SoundMath::apartPowers (re_.data (), im_.data (), frame_, bin_[static_cast<size_t> (from)], to - from, p);
        const double w = weight_[static_cast<size_t> (b)];
        out[b] = {w * p[0], w * p[1], w * p[2]};
    }
}

//-------------------------------------------------------------------------------------------------
void SoundSums::add (const SoundRuler& ruler, const SoundSpectrum* const* sounds, int count, const SoundSpectrum* const* targets, int targetCount)
{
    const int rows = 2 * count, bands = ruler.searched ();
    const size_t r = static_cast<size_t> (rows), sides = 2 * static_cast<size_t> (targetCount);
    if (targets_.size () < static_cast<size_t> (targetCount))
        targets_.resize (static_cast<size_t> (targetCount));
    band_.resize (r * r);
    weight_.resize (sides);
    row_.resize (r);
    for (size_t k = 0; k < static_cast<size_t> (count); ++k)
    {
        row_[k] = sounds[k]->left.data ();
        row_[k + static_cast<size_t> (count)] = sounds[k]->right.data ();
    }
    for (int t = 0; t < targetCount; ++t)
        for (int c = 0; c < 2; ++c)
        {
            Target& to = targets_[static_cast<size_t> (t)];
            to.energy[c] = 0.0;
            to.gram[c].assign (r * r, 0.0);
            to.rhs[c].assign (r, 0.0);
        }
    for (int b = 0; b < bands; ++b)
    {
        const int at = ruler.bandStart (b), len = ruler.bandStart (b + 1) - at;
        bool any = false;
        for (size_t s = 0; s < sides; ++s)
        {
            const SoundSpectrum& y = *targets[s / 2];
            const double* v = (s % 2 ? y.right : y.left).data () + at;
            const double p = dot (v, v, len);
            weight_[s] = p > 0.0 ? 0.5 * len / p : 0.0; // one over the power of a bin
            if (p <= 0.0)
                continue;
            any = true;
            Target& to = targets_[s / 2];
            to.energy[s % 2] += weight_[s] * p;
            double* rhs = to.rhs[s % 2].data ();
            for (size_t i = 0; i < r; ++i)
                rhs[i] += weight_[s] * dot (row_[i] + at, v, len);
        }
        if (!any)
            continue;
        for (size_t i = 0; i < r; ++i)
            for (size_t j = 0; j <= i; ++j)
                band_[i * r + j] = dot (row_[i] + at, row_[j] + at, len);
        for (size_t s = 0; s < sides; ++s)
        {
            const double w = weight_[s];
            if (w <= 0.0)
                continue;
            double* gram = targets_[s / 2].gram[s % 2].data ();
            for (size_t i = 0; i < r; ++i)
                for (size_t j = 0; j <= i; ++j)
                    gram[i * r + j] += w * band_[i * r + j];
        }
    }
    for (int t = 0; t < targetCount; ++t)
        for (std::vector<double>& g : targets_[static_cast<size_t> (t)].gram)
            for (size_t i = 0; i < r; ++i)
                for (size_t j = 0; j < i; ++j)
                    g[j * r + i] = g[i * r + j];
}

//-------------------------------------------------------------------------------------------------
void SoundSolve::begin (const SoundSums::Target& t, int side, int count, const char* out, double ridge, double slack)
{
    slack_ = slack;
    const size_t rows = 2 * static_cast<size_t> (count);
    const std::vector<double>& gram = t.gram[side];
    count_ = count;
    energy_ = t.energy[side];
    ridge_ = ridge;
    gain_.assign (rows, 0.0);
    share_.assign (rows, 0.0);
    double loudest = 0.0;
    const auto left = [&] (size_t i) { return out && out[i % static_cast<size_t> (count)]; };
    for (size_t i = 0; i < rows; ++i)
        if (!left (i))
            loudest = std::max (loudest, gram[i * rows + i]);
    on_.clear ();
    for (size_t i = 0; i < rows; ++i)
        if (!left (i) && gram[i * rows + i] > kQuiet * loudest)
            on_.push_back (static_cast<int> (i));
    const size_t n = on_.size ();
    scale_.resize (n);
    rhs_.resize (n);
    gram_.resize (n * n);
    for (size_t a = 0; a < n; ++a)
    {
        const size_t i = static_cast<size_t> (on_[a]);
        scale_[a] = std::sqrt (gram[i * rows + i]);
        rhs_[a] = t.rhs[side][i] / scale_[a];
    }
    for (size_t a = 0; a < n; ++a)
        for (size_t b = 0; b < n; ++b)
            gram_[a * n + b] = gram[static_cast<size_t> (on_[a]) * rows + static_cast<size_t> (on_[b])] / (scale_[a] * scale_[b]);
}

double SoundSolve::solve (const std::vector<int>& rows, std::vector<double>& h)
{
    const size_t n = rows.size (), all = on_.size ();
    if (n <= kFew)
        return solveAll (rows, h);
    few_.clear ();
    fewAt_.clear ();
    fewH_.clear ();
    in_.assign (n, 0);
    const auto letIn = [&] (int i, double start) {
        in_[static_cast<size_t> (i)] = 1;
        fewAt_.push_back (i);
        few_.push_back (rows[static_cast<size_t> (i)]);
        fewH_.push_back (start);
    };
    for (size_t i = 0; i < n; ++i)
        if (h[i] > 0.0)
            letIn (static_cast<int> (i), h[i]);
    for (;;)
    {
        double left = 1.0;
        if (!few_.empty () && (left = solveAll (few_, fewH_)) < 0.0)
            return -1.0;
        // Nnls's own measure of a gradient that is more than its rounding
        const double roundoff = 10.0 * std::numeric_limits<double>::epsilon () * static_cast<double> (n + 1);
        more_.clear ();
        double could = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            if (in_[i])
                continue;
            const double* row = gram_.data () + static_cast<size_t> (rows[i]) * all;
            double g = rhs_[static_cast<size_t> (rows[i])], size = std::fabs (g);
            for (size_t k = 0; k < few_.size (); ++k)
            {
                const double t = row[few_[k]] * fewH_[k];
                g -= t;
                size += std::fabs (t);
            }
            if (g > roundoff * size)
            {
                more_.emplace_back (-g, static_cast<int> (i));
                could += g * g; // a row is scaled to 1: alone it would take its gradient's square
            }
        }
        if (could <= slack_ * left * energy_)
        {
            std::fill (h.begin (), h.end (), 0.0);
            for (size_t k = 0; k < few_.size (); ++k)
                h[static_cast<size_t> (fewAt_[k])] = fewH_[k];
            return left;
        }
        const size_t some = std::min (more_.size (), std::max<size_t> (kFew / 2, few_.size () / 2)); // the strongest first
        std::partial_sort (more_.begin (), more_.begin () + static_cast<std::ptrdiff_t> (some), more_.end ());
        for (size_t k = 0; k < some; ++k)
            letIn (more_[k].second, 0.0);
    }
}

double SoundSolve::solveAll (const std::vector<int>& rows, std::vector<double>& h)
{
    const size_t n = rows.size (), all = on_.size ();
    if (n == 0)
        return 1.0;
    m_.resize (n * n);
    b_.resize (n);
    for (size_t a = 0; a < n; ++a)
    {
        const double* from = gram_.data () + static_cast<size_t> (rows[a]) * all;
        for (size_t b = 0; b < n; ++b)
            m_[a * n + b] = from[rows[b]];
        m_[a * n + a] += ridge_;
        b_[a] = rhs_[static_cast<size_t> (rows[a])];
    }
    if (Nnls::solve (m_.data (), b_.data (), static_cast<int> (n), h.data (), ws_) < 0)
        return -1.0;
    // what is left, without the ridge: energy - 2 b'h + h'Mh
    double e = energy_;
    for (size_t a = 0; a < n; ++a)
        if (h[a] > 0.0)
            e += h[a] * (dot (m_.data () + a * n, h.data (), static_cast<int> (n)) - ridge_ * h[a] - 2.0 * b_[a]);
    return std::max (e, 0.0) / energy_;
}

double SoundSolve::all ()
{
    if (!(energy_ > 0.0))
        return -1.0;
    const size_t n = on_.size ();
    use_.resize (n);
    for (size_t a = 0; a < n; ++a)
        use_[a] = static_cast<int> (a);
    h_.assign (n, 0.0);
    const double left = solve (use_, h_);
    if (left < 0.0)
        return left;
    for (size_t a = 0; a < n; ++a)
    {
        gain_[static_cast<size_t> (on_[a])] = h_[a] / scale_[a];
        share_[static_cast<size_t> (on_[a])] = h_[a] * h_[a] / energy_;
    }
    return left;
}

double SoundSolve::without (const char* marked)
{
    use_.clear ();
    some_.clear ();
    for (size_t a = 0; a < on_.size (); ++a)
        if (!marked[on_[a] % count_])
        {
            use_.push_back (static_cast<int> (a));
            some_.push_back (h_[a]);
        }
    return solve (use_, some_);
}

//-------------------------------------------------------------------------------------------------
void ParentSearch::look (const SoundRuler& ruler, const SoundSpectrum* const* sounds, int count, const int* holder, const Bus* buses, int busCount, SideFit (*out)[2])
{
    target_.clear ();
    for (int b = 0; b < busCount; ++b)
    {
        target_.push_back (buses[b].first);
        for (int c = 0; c < 2; ++c)
        {
            out[b][c].heard = false;
            out[b][c].left = 1.0;
            out[b][c].sounds.clear ();
        }
    }
    if (count <= 0 || busCount <= 0)
        return;
    sums_.add (ruler, sounds, count, target_.data (), busCount);
    out_.resize (static_cast<size_t> (count));
    marked_.resize (static_cast<size_t> (count));
    // whether k is inside the bus that ends with `bus`, at any depth
    const auto inside = [&] (int k, int bus) {
        for (int step = 0; step < count && k >= 0; ++step)
            if ((k = holder[k]) == bus)
                return true;
        return false;
    };
    for (int b = 0; b < busCount; ++b)
    {
        if (buses[b].first->energy < kSilence)
            continue;
        for (int c = 0; c < 2; ++c)
        {
            SideFit& fit = out[b][c];
            // a bus does not go into itself, nor does one that holds it; the latter are only let in
            // where it does not add up without them (a sound with no Node may be heard in them)
            double left = -1.0;
            for (const bool holders : {false, true})
            {
                bool any = false;
                for (int k = 0; k < count; ++k)
                {
                    const bool holds = buses[b].own >= 0 && inside (buses[b].own, k);
                    any = any || holds;
                    out_[static_cast<size_t> (k)] = buses[b].own >= 0 && (k == buses[b].own || (holds && !holders));
                }
                if (holders && !any)
                    break;
                solve_.begin (sums_.target (b), c, count, out_.data (), kSearchRidge, kSlack);
                left = solve_.all ();
                if (left >= 0.0 && left < ParentBook::kAddsUp)
                    break;
            }
            if (left < 0.0)
                continue;
            fit.heard = true;
            fit.left = left;
            // a bus that does not add up says nothing of who is in it: the costly question is left out
            if (left >= ParentBook::kAddsUp)
                continue;
            for (int k = 0; k < count; ++k)
            {
                if (out_[static_cast<size_t> (k)])
                    continue;
                double share = solve_.share (k) + solve_.share (k + count);
                bool holds = false;
                for (int i = 0; i < count; ++i)
                {
                    const bool in = i != k && inside (i, k);
                    marked_[static_cast<size_t> (i)] = in;
                    holds = holds || in;
                    if (in)
                        share += solve_.share (i) + solve_.share (i + count);
                }
                if (share <= kShare)
                    continue;
                double worse = 0.0;
                if (holds)
                {
                    // the bus for all that is in it, when it is as good alone: is it needed then?
                    const double alone = solve_.without (marked_.data ());
                    if (alone >= 0.0 && alone <= std::max (ParentBook::kNeeded * left, kAsGood))
                    {
                        marked_[static_cast<size_t> (k)] = 1;
                        worse = std::max (solve_.without (marked_.data ()), 0.0) / std::max (alone, kFloor);
                    }
                    std::fill (marked_.begin (), marked_.end (), static_cast<char> (0));
                }
                marked_[static_cast<size_t> (k)] = 1;
                worse = std::max (worse, solve_.without (marked_.data ()) / std::max (left, kFloor));
                fit.sounds.push_back ({k, worse, solve_.gain (k) + solve_.gain (k + count)});
            }
        }
    }
}

//-------------------------------------------------------------------------------------------------
ParentBook::Page* ParentBook::page (int bus)
{
    for (Page& p : pages_)
        if (p.bus == bus)
            return &p;
    return nullptr;
}

void ParentBook::add (int bus, const SideFit (&fit)[2], const int* numbers)
{
    if (!fit[0].heard && !fit[1].heard)
        return; // silence says nothing
    Page* p = page (bus);
    if (!p)
    {
        pages_.push_back ({bus, {}, {}});
        p = &pages_.back ();
    }
    const auto count = [] (std::vector<std::pair<int, int>>& list, int sound, int by) {
        for (std::pair<int, int>& e : list)
            if (e.first == sound)
            {
                e.second += by;
                return;
            }
        list.emplace_back (sound, by);
    };
    Window now {turn_, true, {}};
    for (const SideFit& f : fit)
    {
        now.asked = now.asked && (!f.heard || f.left < kAddsUp);
        if (f.heard && f.left < kAddsUp)
            for (const SideFit::Sound& s : f.sounds)
                if (s.worse > kNeeded)
                    count (now.found, numbers[s.node], 1);
    }
    for (const std::pair<int, int>& e : now.found)
        count (p->seen, e.first, e.second);
    p->windows.push_back (std::move (now));
    if (p->windows.size () > static_cast<size_t> (kWindows))
    {
        for (const std::pair<int, int>& e : p->windows.front ().found)
            count (p->seen, e.first, -e.second);
        p->windows.pop_front ();
    }
    // a sound whose way was changed: where it was is no longer held against where it is
    for (Page& from : pages_)
        for (const Page& to : pages_)
            for (size_t i = 0; &from != &to && (&from == p || &to == p) && i < from.seen.size (); ++i)
                if (const int sound = from.seen[i].first; from.seen[i].second > 0 && movedOn (sound, from, to))
                {
                    drop (from, sound);
                    --i;
                }
}

bool ParentBook::Window::has (int sound) const
{
    return std::any_of (found.begin (), found.end (), [&] (const std::pair<int, int>& e) { return e.first == sound; });
}

// It was found in the one, and since then only in the other, search after search in which both were
// asked. One that goes into both, and is faint in the first and so found there now and then only,
// was found in the other before that as well: it has not moved.
bool ParentBook::movedOn (int sound, const Page& from, const Page& to) const
{
    const auto of = [] (const Page& p, uint64_t turn) -> const Window* {
        const auto at = std::lower_bound (p.windows.begin (), p.windows.end (), turn, [] (const Window& w, uint64_t t) { return w.turn < t; });
        return at != p.windows.end () && at->turn == turn ? &*at : nullptr;
    };
    uint64_t last = 0;
    for (const Window& w : from.windows)
        if (w.has (sound))
            last = w.turn;
    int before = 0, since = 0;
    for (const Window& w : to.windows)
    {
        if (!w.has (sound))
            continue;
        if (w.turn <= last)
            ++before;
        else if (const Window* other = of (from, w.turn); other && other->asked)
            ++since;
    }
    return before <= kBoth && since >= kMoved;
}

void ParentBook::drop (Page& p, int sound)
{
    const auto its = [&] (const std::pair<int, int>& e) { return e.first == sound; };
    p.seen.erase (std::remove_if (p.seen.begin (), p.seen.end (), its), p.seen.end ());
    for (Window& w : p.windows)
        w.found.erase (std::remove_if (w.found.begin (), w.found.end (), its), w.found.end ());
}

void ParentBook::forgetBus (int bus)
{
    pages_.erase (std::remove_if (pages_.begin (), pages_.end (), [&] (const Page& p) { return p.bus == bus; }), pages_.end ());
}

void ParentBook::forgetSound (int sound)
{
    for (Page& p : pages_)
        drop (p, sound);
}

void ParentBook::clear ()
{
    pages_.clear ();
}

void ParentBook::undoSince (int bus, uint64_t since)
{
    const Page* own = page (bus);
    if (!own)
        return;
    std::vector<int> sounds;
    for (const std::pair<int, int>& e : own->seen)
        if (e.second >= kTwice)
            sounds.push_back (e.first);
    const auto its = [&] (const std::pair<int, int>& e) { return std::find (sounds.begin (), sounds.end (), e.first) != sounds.end (); };
    for (Page& p : pages_)
    {
        if (p.bus == bus)
            continue;
        for (Window& w : p.windows)
        {
            if (w.turn < since)
                continue;
            for (const std::pair<int, int>& e : w.found)
                if (its (e))
                    for (std::pair<int, int>& s : p.seen)
                        if (s.first == e.first)
                            s.second -= e.second;
            w.found.erase (std::remove_if (w.found.begin (), w.found.end (), its), w.found.end ());
        }
        p.seen.erase (std::remove_if (p.seen.begin (), p.seen.end (), [] (const std::pair<int, int>& e) { return e.second <= 0; }), p.seen.end ());
    }
}

int ParentBook::elsewhere (int sound, int bus) const
{
    int other = -1, most = kTwice - 1;
    for (const Page& p : pages_)
        if (const int times = p.bus != bus ? seen (sound, p.bus) : 0; times > most)
        {
            most = times;
            other = p.bus;
        }
    return other;
}

int ParentBook::seen (int sound, int bus) const
{
    for (const Page& p : pages_)
        if (p.bus == bus)
            for (const std::pair<int, int>& e : p.seen)
                if (e.first == sound)
                    return e.second;
    return 0;
}

int ParentBook::parentOf (int sound) const
{
    int best = -1, most = kTwice - 1;
    bool alone = false;
    for (const Page& p : pages_)
        for (const std::pair<int, int>& e : p.seen)
            if (e.first == sound && e.second >= most)
            {
                alone = e.second > most;
                if (e.second > most)
                    best = p.bus;
                most = e.second;
            }
    return alone ? best : -1;
}

//-------------------------------------------------------------------------------------------------
double FaderReader::read (const SoundRuler& ruler, const SoundSpectrum& first, const SoundSpectrum* const* children, int count, FaderPan* out)
{
    for (int k = 0; k < count; ++k)
        out[k] = {};
    if (first.energy < kSilence)
        return 0.0;
    if (count <= 0)
        return 1.0;
    const SoundSpectrum* target = &first;
    sums_.add (ruler, children, count, &target, 1);
    double worst = 0.0;
    for (int c = 0; c < 2; ++c)
    {
        if (!(sums_.target (0).energy[c] > 0.0))
            continue; // this side is silent
        solve_.begin (sums_.target (0), c, count, nullptr, kFaderRidge);
        const double left = solve_.all ();
        if (left < 0.0)
            return 1.0;
        worst = std::max (worst, left);
        for (int k = 0; k < count; ++k)
            for (int d = 0; d < 2; ++d)
                out[k].gain[c][d] = static_cast<float> (solve_.gain (k + d * count));
    }
    return worst;
}

//-------------------------------------------------------------------------------------------------
bool DelaySearch::prepare (const SoundRuler& ruler, int soundCount, int busCount)
{
    window_ = ruler.samples ();
    size_ = 2 * window_; // room for the sound to slide without coming round
    reach_ = ruler.frame () / 2;
    if (soundCount < 0 || busCount < 0 || !fft_.prepare (size_))
        return false;
    sounds_ = soundCount;
    buses_ = busCount;
    const size_t bins = static_cast<size_t> (size_ / 2 + 1), k = static_cast<size_t> (soundCount), b = static_cast<size_t> (busCount);
    re_.resize (static_cast<size_t> (size_));
    im_.resize (static_cast<size_t> (size_));
    sre_.resize (k * bins);
    sim_.resize (k * bins);
    power_.assign (k * bins, 0.0);
    cross_.assign (b * k * bins * 2, 0.0f);
    there_.resize (k);
    fade_.resize (static_cast<size_t> (window_));
    for (int i = 0; i < window_; ++i)
        fade_[static_cast<size_t> (i)] = 0.5 - 0.5 * std::cos (2.0 * kPi * (i + 0.5) / window_);
    return true;
}

void DelaySearch::transform (const float* sound)
{
    for (size_t i = 0; i < static_cast<size_t> (window_); ++i)
        re_[i] = fade_[i] * (static_cast<double> (sound[2 * i]) + sound[2 * i + 1]);
    std::fill (re_.begin () + window_, re_.end (), 0.0);
    std::fill (im_.begin (), im_.end (), 0.0);
    fft_.forward (re_.data (), im_.data ());
}

void DelaySearch::add (const float* const* sounds, const float* const* buses)
{
    const size_t bins = static_cast<size_t> (size_ / 2 + 1);
    for (size_t k = 0; k < static_cast<size_t> (sounds_); ++k)
    {
        there_[k] = 0;
        if (!sounds[k])
            continue;
        transform (sounds[k]);
        double e = 0.0;
        for (size_t i = 0; i < bins; ++i)
        {
            sre_[k * bins + i] = re_[i];
            sim_[k * bins + i] = im_[i];
            e += re_[i] * re_[i] + im_[i] * im_[i];
        }
        if (!std::isfinite (e) || e <= 0.0)
            continue;
        there_[k] = 1;
        for (size_t i = 0; i < bins; ++i)
            power_[k * bins + i] += re_[i] * re_[i] + im_[i] * im_[i];
    }
    for (size_t b = 0; b < static_cast<size_t> (buses_); ++b)
    {
        if (!buses[b])
            continue;
        transform (buses[b]);
        double e = 0.0;
        for (size_t i = 0; i < bins; ++i)
            e += re_[i] * re_[i] + im_[i] * im_[i];
        if (!std::isfinite (e))
            continue;
        for (size_t k = 0; k < static_cast<size_t> (sounds_); ++k)
        {
            if (!there_[k])
                continue;
            float* to = cross_.data () + (b * static_cast<size_t> (sounds_) + k) * bins * 2;
            const double *sr = sre_.data () + k * bins, *si = sim_.data () + k * bins;
            for (size_t i = 0; i < bins; ++i)
            {
                to[2 * i] += static_cast<float> (re_[i] * sr[i] + im_[i] * si[i]);
                to[2 * i + 1] += static_cast<float> (im_[i] * sr[i] - re_[i] * si[i]);
            }
        }
    }
}

DelaySearch::Delay DelaySearch::of (int sound, int bus)
{
    Delay d;
    const size_t n = static_cast<size_t> (size_), bins = n / 2 + 1, k = static_cast<size_t> (sound);
    const double* power = power_.data () + k * bins;
    double mean = 0.0;
    for (size_t i = 0; i < bins; ++i)
        mean += power[i];
    mean /= static_cast<double> (bins);
    if (!(mean > 0.0))
        return d;
    const float* from = cross_.data () + (static_cast<size_t> (bus) * static_cast<size_t> (sounds_) + k) * bins * 2;
    // the bus's sound with the sound's own colour taken out, back in time: the forward transform
    // of the conjugate (its scale and sign do not matter here)
    for (size_t i = 0; i < bins; ++i)
    {
        const double w = 1.0 / (power[i] + 1e-3 * mean);
        re_[i] = from[2 * i] * w;
        im_[i] = -from[2 * i + 1] * w;
    }
    im_[0] = im_[n / 2] = 0.0;
    for (size_t i = 1; i < n / 2; ++i)
    {
        re_[n - i] = re_[i];
        im_[n - i] = -im_[i];
    }
    fft_.forward (re_.data (), im_.data ());
    double sum = 0.0, peak = 0.0;
    for (int l = -reach_; l <= reach_; ++l)
    {
        const double v = std::fabs (re_[static_cast<size_t> (l < 0 ? l + size_ : l)]);
        sum += v * v;
        if (v > peak)
        {
            peak = v;
            d.samples = l;
        }
    }
    if (sum > 0.0)
        d.clear = peak / std::sqrt (sum / (2 * reach_ + 1));
    return d;
}

} // namespace MixDome
