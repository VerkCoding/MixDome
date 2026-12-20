// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// Which Bus Last ends the bus that a Bus First begins (DESIGN.md section 5.11). The two are on one
// channel, and a host that names its channels names both alike. On the master the Stage is the end.
// What finds no partner is told, so that the user can be.
//
// A wrong pair makes nothing wrong: a bus's end that does not follow from its start is left
// unexplained, and its parts are not sure.

#pragma once

#include "core/link/layout.h"

#include <map>
#include <vector>

namespace MixDome {

struct BusEnd
{
    int slot = 0;
    HostLabels host {};
};

struct BusPairs
{
    std::map<int, int> lastOfFirst; // by slot; the Stage's (0) for the master's Bus First
    std::vector<int> firstsAlone, lastsAlone;
};

// Both sorted by slot. stage: null where there is none.
BusPairs pairBuses (const std::vector<BusEnd>& firsts, const std::vector<BusEnd>& lasts, const BusEnd* stage);

} // namespace MixDome
