// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "bus_pairs.h"

#include <algorithm>
#include <cstring>

namespace MixDome {

namespace {

bool hasName (const HostLabels& h) noexcept { return (h.flags & kHostName) && h.name[0] != 0; }
bool hasIndex (const HostLabels& h) noexcept { return (h.flags & kHostIndex) != 0; }
bool named (const HostLabels& h) noexcept { return hasName (h) || hasIndex (h); }

// Something the host said of both is the same, and nothing it said of both differs.
bool sameChannel (const HostLabels& a, const HostLabels& b) noexcept
{
    const bool names = hasName (a) && hasName (b), places = hasIndex (a) && hasIndex (b);
    if (names && std::strncmp (a.name, b.name, kNameBytes) != 0)
        return false;
    if (places && a.index != b.index)
        return false;
    return names || places;
}

} // namespace

BusPairs pairBuses (const std::vector<BusEnd>& firsts, const std::vector<BusEnd>& lasts, const BusEnd* stage)
{
    BusPairs out;
    std::vector<bool> used (lasts.size (), false);
    bool master = false; // the Stage has its Bus First
    std::vector<const BusEnd*> left;
    for (const BusEnd& f : firsts)
    {
        size_t k = 0;
        while (k < lasts.size () && (used[k] || !sameChannel (f.host, lasts[k].host)))
            ++k;
        if (k < lasts.size ())
        {
            used[k] = true;
            out.lastOfFirst[f.slot] = lasts[k].slot;
        }
        else if (stage && !master && sameChannel (f.host, stage->host))
        {
            master = true;
            out.lastOfFirst[f.slot] = stage->slot;
        }
        else
            left.push_back (&f);
    }
    // A host that names no channel: with one of each left there is nothing to choose.
    std::vector<size_t> ends;
    for (size_t k = 0; k < lasts.size (); ++k)
        if (!used[k])
            ends.push_back (k);
    if (left.size () == 1 && ends.size () == 1 && (!named (left[0]->host) || !named (lasts[ends[0]].host)))
    {
        out.lastOfFirst[left[0]->slot] = lasts[ends[0]].slot;
        return out;
    }
    for (const BusEnd* f : left)
        out.firstsAlone.push_back (f->slot);
    for (size_t k : ends)
        out.lastsAlone.push_back (lasts[k].slot);
    return out;
}

} // namespace MixDome
