// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "detector.h"

#include <algorithm>
#include <cmath>

namespace MixDome {

void Detector::configure (double frameRate, const DetectorSettings& settings)
{
    settings_ = settings;
    lam_ = std::exp (-1.0 / (settings_.memorySeconds * frameRate));
    onN_ = std::max (1, static_cast<int> (std::lround (settings_.onSeconds * frameRate)));
    withinN_ = std::max (onN_, static_cast<int> (std::lround (settings_.withinSeconds * frameRate)));
    offN_ = std::max (1, static_cast<int> (std::lround (settings_.offSeconds * frameRate)));
    startN_ = std::max (0, static_cast<int> (std::lround (settings_.startSeconds * frameRate)));
    entryN_ = std::max (0, static_cast<int> (std::lround (settings_.entrySeconds * frameRate)));
    above_.assign (static_cast<size_t> (withinN_), 0);
    reset ();
}

void Detector::reset () noexcept
{
    std::fill (std::begin (s_), std::end (s_), 0.0);
    std::fill (p_.begin (), p_.end (), 0.0);
    std::fill (heard_.begin (), heard_.end (), 0);
    level_ = 0.0;
    entering_ = false;
    std::fill (above_.begin (), above_.end (), uint8_t {0});
    aboveAt_ = aboveCount_ = aboveHeld_ = 0;
    below_ = 0;
    frames_ = 0;
    on_ = false;
    cause_ = kDetectorQuiet;
    value_ = unexplained_ = 0.0;
    ride_ = -1;
}

void Detector::addPart ()
{
    p_.push_back (0.0);
    heard_.push_back (0);
}

void Detector::removePart (int i)
{
    if (i >= 0 && static_cast<size_t> (i) < p_.size ())
    {
        p_.erase (p_.begin () + i);
        heard_.erase (heard_.begin () + i);
    }
    ride_ = -1;
}

void Detector::frame (const double (*band)[4], const double* part, const double* own) noexcept
{
    ++frames_;
    // each band's frame at most all unexplained
    double add[4] = {0.0, 0.0, 0.0, 0.0};
    for (int b = 0; b < kBands; ++b)
    {
        const double k = band[b][0] > band[b][2] ? band[b][2] / band[b][0] : 1.0;
        add[0] += k * band[b][0];
        add[1] += k * band[b][1];
        add[2] += band[b][2];
        add[3] += k * band[b][3];
    }
    // first entries: a part's sound above a share of the mix's (slowly), its first frames
    level_ = level_ > 0.0 ? 0.99 * level_ + 0.01 * add[2] : add[2];
    entering_ = false;
    for (size_t i = 0; i < heard_.size (); ++i)
        if (own && own[i] > settings_.sound * std::max (level_, 1e-300))
        {
            heard_[i] = std::min (heard_[i] + 1, entryN_);
            entering_ = entering_ || heard_[i] < entryN_;
        }
    const bool counted = frames_ > static_cast<uint64_t> (startN_) && !entering_;
    if (counted)
    {
        for (int k = 0; k < 4; ++k)
            s_[k] = lam_ * s_[k] + add[k];
        for (size_t i = 0; i < p_.size (); ++i)
            p_[i] = lam_ * p_[i] + (part ? part[i] : 0.0);
    }
    int best = -1, second = -1;
    for (size_t i = 0; i < p_.size (); ++i)
    {
        const int ii = static_cast<int> (i);
        if (best < 0 || p_[i] > p_[static_cast<size_t> (best)])
        {
            second = best;
            best = ii;
        }
        else if (second < 0 || p_[i] > p_[static_cast<size_t> (second)])
            second = ii;
    }
    const double e0 = s_[0], e1 = s_[1], y2 = s_[2], chance = s_[3];
    const double shared = std::max (0.0, e0 - e1 - chance);
    value_ = y2 > 0.0 ? shared / y2 : 0.0;
    unexplained_ = y2 > 0.0 ? e0 / y2 : 0.0;
    // a ride: one part's own gain explains as much as the gain shared by all, and no second part's
    // explains half as much (several moving together: a bus's gain)
    ride_ = best >= 0 && shared > 0.0 && p_[static_cast<size_t> (best)] >= settings_.ride * shared ? best : -1;
    if (ride_ >= 0 && second >= 0 && p_[static_cast<size_t> (second)] >= settings_.group * shared)
        ride_ = -1;
    const bool hot = counted && value_ >= settings_.threshold && ride_ < 0;

    // the last withinN_ frames
    if (aboveHeld_ == withinN_)
        aboveCount_ -= above_[static_cast<size_t> (aboveAt_)];
    else
        ++aboveHeld_;
    above_[static_cast<size_t> (aboveAt_)] = hot ? 1 : 0;
    aboveCount_ += hot ? 1 : 0;
    aboveAt_ = (aboveAt_ + 1) % withinN_;
    if (!on_ && aboveCount_ >= onN_)
        on_ = true;
    if (on_)
    {
        below_ = hot ? 0 : below_ + 1;
        if (below_ >= offN_)
        {
            on_ = false;
            std::fill (above_.begin (), above_.end (), uint8_t {0});
            aboveAt_ = aboveCount_ = aboveHeld_ = 0;
        }
    }
    if (!on_)
    {
        cause_ = kDetectorQuiet;
        return;
    }
    if (!hot)
        return; // named from the frames above the threshold only: while it holds after them, the name stays
    // what gains explain (the shared one, or the two parts' own that explain most) of what is
    // unexplained beyond chance
    const double q = (best >= 0 ? std::max (0.0, p_[static_cast<size_t> (best)]) : 0.0) +
                     (second >= 0 ? std::max (0.0, p_[static_cast<size_t> (second)]) : 0.0);
    const double r = std::max (shared, q) / std::max (e0 - chance, 1e-300);
    if (cause_ == kDetectorQuiet)
        cause_ = r >= settings_.cause ? kDetectorProcessing : kDetectorNoNode;
    else if (cause_ == kDetectorProcessing && r < settings_.cause - settings_.causeBand)
        cause_ = kDetectorNoNode;
    else if (cause_ == kDetectorNoNode && r >= settings_.cause + settings_.causeBand)
        cause_ = kDetectorProcessing;
}

} // namespace MixDome
