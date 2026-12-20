// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// link_dump (--find <program.exe> | --pid <DAW's process ID> | --name <link name>)
//           [--json] [--watch <seconds>] [--config <slot> <frame offset>] [--set <slot> <settings>]
//           [--response fast|normal|slow] [--listening quiet|normal|loud] [--focus <slot>|none]
//           [--hold-settings <slot>] [--out <file>] [--scene] [--viewer]
//           [--sound <seconds> [--sound-to <folder>]] [--parents <seconds>]
//           [--beside <seconds> [--share <of a core>] [--light <seconds>]]
//
// Opens a DAW session's link from outside (it never makes one) and prints every slot in use:
// whose it is, how many records it has written, its newest hop and frame. With --watch it
// looks twice, that many seconds apart, and prints how far each slot's heartbeat and records
// moved between the two looks. With --config it writes a config block into a slot first, as
// the Stage will (a test of the channel). With --out the report goes to that file.
// With --scene it prints, as JSON, the scene the Stage's analysis wrote and nothing else (a
// part's sharesWith, the tap's slot and the masking's slot -1 for none);
// with --viewer, what the Stage's window did and the page's newest report. Every slot
// carries what the host says of its track and what the user set; --set writes what the
// user set into a slot as the Stage's window would: <settings> is key=value pairs joined by
// commas, the keys name, colour (RRGGBB), role (part, bus, return, after) and hidden (0 or 1), a value
// "-" giving that one back to the host; the name percent-encoded (%XX, UTF-8 bytes). --response
// writes the response setting into the header as the Stage's window does when the user picks one;
// the scene says which one each step used. --listening writes the listening level likewise (the
// scene's Hearing values follow it within a quarter of a second). --focus writes the part whose
// masking the scene carries, as the Stage's window does for the part the user points at or
// selects (none: no part). --hold-settings takes a slot's lock on what
// the user set and exits without giving it back, as a writer whose process ended halfway would:
// the next writer gives up after a bounded wait, and the slot is cleared when claimed
// again. --sound takes, for that many seconds, the sound every slot keeps (core/link/sound.h) as a
// thread of the Stage would, and prints for each what came: blocks, frames, silent ones, frames lost, and how
// often the host's position or the copying broke off. With --sound-to it also writes, into a
// folder that is there, <slot>.f32 (left and right by turns, as float) and <slot>.blocks (the
// SoundBlocks as they are in memory). --parents finds, from the same sound, which bus each part goes
// into and through what fader and pan (core/stage/sound_tree.h), for that many seconds, and prints
// for each bus what its children leave unexplained and for each part its bus, when it was found and
// its gains there (the middle of all read; what its two sides bring to each of the bus's, added),
// and how much of what the Stage hears it is (core/stage/shares.h): in how many of the seconds it
// can be heard (above -40 dB of the mix), in how many of those that is sure, and its level then.
// --beside does the same work as a Stage would, on a thread of its own that keeps to a share of a
// core (core/stage/sound_watch.h), and prints how many answers came, how old they were, how much of
// the mix was sure in them, how many parts were left out for want of time, and what it took. With
// --light nobody looks for that many seconds first, and it prints what that took, how long the first
// answer took to come after, and how much of the mix was sure in the first ones.
//
// Exit code: 0 when a link was read, 2 when there is none, 1 on a wrong call.

#include "core/link/labels.h"
#include "core/link/link.h"
#include "core/link/os.h"
#include "core/link/slot_io.h"
#include "core/link/sound.h"
#include "core/stage/bus_pairs.h"
#include "core/stage/sound_tree.h"
#include "core/stage/sound_watch.h"

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace MixDome;

namespace {

struct Seen
{
    uint32_t index = 0, kind = 0, pid = 0;
    bool processAlive = false, haveHop = false, haveFrame = false, haveId = false;
    uint64_t generation = 0, heartbeat = 0, hops = 0, frames = 0;
    uint8_t id[16] = {};
    HopRecord hop {};
    int64_t framePosition = 0, frameRunning = 0;
    uint32_t frameFlags = 0, frameBins = 0, frameSize = 0;
    double pL = 0, pR = 0, kL = 0, kR = 0;
    int64_t frameOffset = 0;
    bool haveHost = false, haveSettings = false;
    HostLabels host {};
    PartSettings settings {};
};

std::vector<Seen> look (const Link& link)
{
    std::vector<Seen> out;
    auto frame = std::make_unique<FrameRecord> ();
    for (uint32_t i = 0; i < kSlotCount; ++i)
    {
        const Slot& s = link.slot (i);
        if (s.owner.load (std::memory_order_acquire) == 0 || s.kind.load (std::memory_order_acquire) == kSlotNone)
            continue;
        Seen v;
        v.index = i;
        v.kind = s.kind.load ();
        v.pid = s.pid.load ();
        v.processAlive = Os::processAlive (v.pid, s.processStart.load ());
        v.generation = s.generation.load ();
        v.heartbeat = s.heartbeat.load ();
        v.haveId = readId (s, v.id);
        v.frameOffset = s.config.frameOffset;
        v.haveHost = readHostLabels (link, i, v.host);
        v.haveSettings = readSettings (link, i, v.settings);
        for (int tries = 0; tries < 20 && !v.haveHop; ++tries)
        {
            v.hops = s.hopCount.load ();
            if (v.hops == 0)
                break;
            v.haveHop = readHop (s, v.hops - 1, v.hop) == ReadResult::ok;
        }
        for (int tries = 0; tries < 20 && !v.haveFrame; ++tries)
        {
            v.frames = s.frameCount.load ();
            if (v.frames == 0)
                break;
            if (readFrame (s, v.frames - 1, *frame) == ReadResult::ok)
            {
                v.haveFrame = true;
                v.framePosition = frame->position;
                v.frameRunning = frame->running;
                v.frameFlags = frame->flags;
                v.frameBins = frame->binCount;
                v.frameSize = frame->size;
                for (const BandStats& b : frame->bands)
                {
                    v.pL += b.pL;
                    v.pR += b.pR;
                    v.kL += b.kL;
                    v.kR += b.kR;
                }
            }
        }
        out.push_back (v);
    }
    return out;
}

std::string hex (const uint8_t id[16])
{
    char text[33];
    for (int i = 0; i < 16; ++i)
        std::snprintf (text + 2 * i, 3, "%02x", id[i]);
    return text;
}

// a name for JSON: quotes, backslashes and control characters escaped (UTF-8 passes as it is)
std::string jsonText (const char* name)
{
    std::string out;
    for (const char* c = name; *c && c < name + kNameBytes; ++c)
    {
        const unsigned char u = static_cast<unsigned char> (*c);
        if (u == '"' || u == '\\')
            out += '\\', out += static_cast<char> (u);
        else if (u < 0x20)
        {
            char e[8];
            std::snprintf (e, sizeof (e), "\\u%04x", u);
            out += e;
        }
        else
            out += static_cast<char> (u);
    }
    return out;
}

// %XX to bytes (names given on the command line)
std::string unpercent (const std::string& s)
{
    std::string out;
    for (size_t i = 0; i < s.size (); ++i)
        if (s[i] == '%' && i + 2 < s.size ())
        {
            out += static_cast<char> (std::strtol (s.substr (i + 1, 2).c_str (), nullptr, 16));
            i += 2;
        }
        else
            out += s[i];
    return out;
}

// --set's key=value pairs over the slot's settings; false on a wrong pair
bool applySettings (PartSettings& p, const std::string& spec)
{
    size_t from = 0;
    while (from < spec.size ())
    {
        size_t to = spec.find (',', from);
        if (to == std::string::npos)
            to = spec.size ();
        const std::string pair = spec.substr (from, to - from);
        from = to + 1;
        const size_t eq = pair.find ('=');
        if (eq == std::string::npos)
            return false;
        const std::string key = pair.substr (0, eq), value = pair.substr (eq + 1);
        const bool clear = value == "-";
        uint32_t flag = 0;
        if (key == "name")
        {
            flag = kSetName;
            putName (p.name, clear ? std::string () : unpercent (value));
        }
        else if (key == "colour")
        {
            flag = kSetColour;
            p.colour = clear ? 0u : static_cast<uint32_t> (std::strtoul (value.c_str (), nullptr, 16)) & 0xFFFFFFu;
        }
        else if (key == "role")
        {
            flag = kSetRole;
            p.role = value == "bus" ? kRoleBus : value == "return" ? kRoleReturn : value == "after" ? kRoleAfter : kRolePart;
        }
        else if (key == "hidden")
        {
            flag = kSetHidden;
            p.hidden = value == "1" ? 1u : 0u;
        }
        else
            return false;
        p.flags = clear ? (p.flags & ~flag) : (p.flags | flag);
    }
    return true;
}

const Seen* find (const std::vector<Seen>& all, uint32_t index, uint64_t generation)
{
    for (const Seen& v : all)
        if (v.index == index && v.generation == generation)
            return &v;
    return nullptr;
}

double middle (std::vector<double>& v)
{
    if (v.empty ())
        return 0.0;
    std::nth_element (v.begin (), v.begin () + static_cast<std::ptrdiff_t> (v.size () / 2), v.end ());
    return v[v.size () / 2];
}

// --parents: the tree by the sound, worked out here as a thread of the Stage would
int findParents (const Link& link, double seconds)
{
    struct One
    {
        SoundTree::Member member {};
        uint32_t index = 0;
        std::string name;
        SoundReader reader;
        std::vector<double> left, gain[2];
        double found = -1.0;
        std::vector<int> buses; // every bus it was ever put in
        int heard = 0, sure = 0; // seconds
        double power = 0.0, whole = 0.0; // where it is sure
    };
    std::vector<std::unique_ptr<One>> all;
    double rate = 0.0;
    for (uint32_t i = 0; i < kSlotCount; ++i)
    {
        const Slot& s = link.slot (i);
        const uint32_t kind = s.kind.load (std::memory_order_acquire);
        if (s.owner.load (std::memory_order_acquire) == 0 || kind == kSlotNone)
            continue;
        PartSettings set {};
        if (kind == kSlotNode && readSettings (link, i, set) && (set.flags & kSetRole) && set.role == kRoleAfter)
            continue; // the whole mix again, after the master
        auto one = std::make_unique<One> ();
        if (!one->reader.open (s.sound.load (std::memory_order_acquire)) || (rate > 0.0 && one->reader.sampleRate () != rate))
            continue;
        rate = one->reader.sampleRate ();
        HostLabels host {};
        readHostLabels (link, i, host);
        one->name = host.name;
        one->index = host.index;
        one->member.number = static_cast<int> (i);
        one->member.kind = kind == kSlotStage ? SoundTree::Kind::kMix : kind == kSlotFirst ? SoundTree::Kind::kBusFirst
                         : kind == kSlotLast ? SoundTree::Kind::kBusLast : SoundTree::Kind::kPart;
        one->member.pair = -1;
        all.push_back (std::move (one));
    }
    // a bus's two ends carry the same channel's name and place
    std::vector<SoundTree::Member> members;
    for (const auto& a : all)
    {
        const SoundTree::Kind kind = a->member.kind;
        if (kind != SoundTree::Kind::kPart)
            for (const auto& b : all)
                if (a->index == b->index && a->name == b->name && (kind == SoundTree::Kind::kBusFirst) == (b->member.kind == SoundTree::Kind::kBusLast) &&
                    (kind == SoundTree::Kind::kBusFirst || b->member.kind == SoundTree::Kind::kBusFirst))
                    a->member.pair = b->member.number;
        members.push_back (a->member);
    }
    SoundTree tree;
    if (!tree.prepare (rate))
    {
        std::fprintf (stderr, "no sound is kept\n");
        return 2;
    }
    tree.setMembers (members);
    std::vector<SoundBlock> blocks;
    std::vector<float> sound;
    uint64_t lost = 0;
    double spent = 0.0, longest = 0.0, loud = 0.0, loudSure = 0.0;
    std::vector<double> sums; // the parts together against the mix, where every part is sure
    uint64_t told = 0;
    const auto begin = std::chrono::steady_clock::now ();
    const auto since = [] (std::chrono::steady_clock::time_point t) { return std::chrono::duration<double> (std::chrono::steady_clock::now () - t).count (); };
    while (since (begin) < seconds)
    {
        std::this_thread::sleep_for (std::chrono::milliseconds (50));
        const auto t = std::chrono::steady_clock::now ();
        for (const auto& one : all)
        {
            const uint64_t missed = one->reader.take (blocks, sound);
            lost += missed;
            tree.add (one->member.number, missed, blocks, sound);
        }
        for (;;)
        {
            const auto w = std::chrono::steady_clock::now ();
            if (!tree.work (soundNanos ()))
                break;
            longest = std::max (longest, since (w));
            if (tree.counts ().shares != told)
            {
                told = tree.counts ().shares;
                const auto total = [] (const std::vector<BandPower>& p) {
                    double sum = 0.0;
                    for (const BandPower& b : p)
                        sum += b.sum ();
                    return sum;
                };
                const double whole = total (tree.shares ().whole);
                double sum = 0.0;
                bool allSure = whole > 1e-6;
                for (const auto& one : all)
                    for (const Share& share : tree.shares ().parts)
                    {
                        const double its = total (share.power);
                        if (share.number != one->member.number || its < 1e-6 || its < 1e-4 * whole)
                            continue;
                        ++one->heard;
                        loud += its / whole;
                        sum += its;
                        allSure = allSure && share.sure ();
                        if (share.sure ())
                        {
                            ++one->sure;
                            loudSure += its / whole;
                            one->power += its;
                            one->whole += whole;
                        }
                    }
                if (allSure)
                    sums.push_back (sum / whole);
            }
            for (const auto& one : all)
            {
                const SoundTree::Bus bus = tree.bus (one->member.number);
                if (bus.heard)
                    one->left.push_back (bus.left);
                const SoundTree::Into into = tree.into (one->member.number);
                if (into.bus >= 0 && std::find (one->buses.begin (), one->buses.end (), into.bus) == one->buses.end ())
                {
                    one->buses.push_back (into.bus);
                    one->found = since (begin);
                }
                for (int c = 0; c < 2 && into.read; ++c)
                    if (const float g = into.fader.gain[c][0] + into.fader.gain[c][1]; g > 0.0f)
                        one->gain[c].push_back (g);
            }
        }
        spent += since (t);
    }
    const SoundTree::Counts& n = tree.counts ();
    const auto nameOf = [&] (int number) {
        for (const auto& one : all)
            if (one->member.number == number)
                return jsonText (one->name.c_str ());
        return std::string ();
    };
    const auto decibels = [] (double power) { return 10.0 * std::log10 (power + 1e-30); };
    std::printf ("{\"sampleRate\": %.0f, \"seconds\": %.1f, \"windows\": %" PRIu64 ", \"searches\": %" PRIu64 ", \"gaps\": %" PRIu64 ", \"delays\": %" PRIu64
                 ", \"lost\": %" PRIu64 ", \"cpuPercent\": %.3f, \"longestMs\": %.2f, \"shares\": %" PRIu64 ", \"breaks\": %" PRIu64
                 ", \"loudSurePercent\": %.1f, \"allSure\": %zu, \"sumDb\": %.2f,\n \"buses\": [",
                 rate, seconds, n.windows, n.searches, n.gaps, n.delays, lost, 100.0 * spent / seconds, 1000.0 * longest, n.shares, n.breaks, loud > 0.0 ? 100.0 * loudSure / loud : 0.0,
                 sums.size (), sums.empty () ? 0.0 : decibels (middle (sums)));
    const char* comma = "";
    for (const auto& one : all)
        if (one->member.kind == SoundTree::Kind::kBusFirst || (one->member.kind == SoundTree::Kind::kMix && one->member.pair < 0))
        {
            std::vector<double> v = one->left;
            const size_t good = static_cast<size_t> (std::count_if (v.begin (), v.end (), [] (double x) { return x < ParentBook::kAddsUp; }));
            std::printf ("%s\n  {\"slot\": %d, \"name\": \"%s\", \"end\": %d, \"children\": %d, \"heard\": %zu, \"addsUp\": %zu, \"leftDb\": %.1f, \"leftAtEndDb\": %.1f, \"byBands\": %d, \"holds\": %d}", comma, one->member.number,
                         jsonText (one->name.c_str ()).c_str (), one->member.pair, tree.bus (one->member.number).children, v.size (), good, v.empty () ? 0.0 : decibels (middle (v)), decibels (tree.chain (one->member.number).leftAtEnd), tree.chain (one->member.number).many ? 1 : 0, tree.chain (one->member.number).delay);
            comma = ",";
        }
    std::printf ("\n ],\n \"parts\": [");
    comma = "";
    for (const auto& one : all)
        if (one->member.kind == SoundTree::Kind::kPart || one->member.kind == SoundTree::Kind::kBusLast)
        {
            const SoundTree::Into into = tree.into (one->member.number);
            std::printf ("%s\n  {\"slot\": %d, \"name\": \"%s\", \"kind\": \"%s\", \"bus\": %d, \"busName\": \"%s\", \"everIn\": %zu, \"foundAfter\": %.1f, \"late\": %d, \"read\": %zu, \"leftSide\": %.3f, \"rightSide\": %.3f, \"heard\": %d, \"sure\": %d, \"levelDb\": %.1f}",
                         comma, one->member.number, jsonText (one->name.c_str ()).c_str (), one->member.kind == SoundTree::Kind::kPart ? "part" : "last", into.bus, nameOf (into.bus).c_str (),
                         one->buses.size (), one->found, into.late, one->gain[0].size (), 2.0 * decibels (middle (one->gain[0])), 2.0 * decibels (middle (one->gain[1])), one->heard, one->sure, one->whole > 0.0 ? decibels (one->power / one->whole) : -99.0);
            comma = ",";
        }
    std::printf ("\n ]}\n");
    return 0;
}

// --beside: the same on a thread of its own, as a Stage would have it
int watchBeside (Link& link, double seconds, double share, double light)
{
    // a bus's two ends carry the same channel's name and place
    std::vector<BusEnd> firsts, lasts;
    BusEnd stage;
    for (uint32_t i = 0; i < kSlotCount; ++i)
    {
        const uint32_t kind = link.slot (i).kind.load (std::memory_order_acquire);
        if (kind != kSlotStage && kind != kSlotFirst && kind != kSlotLast)
            continue;
        BusEnd end;
        end.slot = static_cast<int> (i);
        readHostLabels (link, i, end.host);
        if (kind == kSlotStage)
            stage = end;
        else
            (kind == kSlotFirst ? firsts : lasts).push_back (end);
    }
    SoundWatch watch (link, share);
    watch.setPairs (pairBuses (firsts, lasts, &stage).lastOfFirst);
    using Clock = std::chrono::steady_clock;
    const double lightBefore = Os::processSeconds ();
    if (light > 0.0)
    {
        watch.setWatched (false);
        watch.start ();
        std::this_thread::sleep_for (std::chrono::duration<double> (light));
        std::printf ("{\"light\": %.1f, \"cpuPercent\": %.2f, \"answers\": %d}\n", light, 100.0 * (Os::processSeconds () - lightBefore) / light, watch.newest () ? 1 : 0);
        watch.setWatched (true);
    }
    const auto opened = Clock::now ();
    const double before = Os::processSeconds ();
    if (light <= 0.0)
        watch.start ();
    uint64_t seen = 0, out = 0, parts = 0, overdue = 0;
    double loud = 0.0, loudSure = 0.0, load = 0.0;
    std::vector<double> age;
    const auto until = std::chrono::steady_clock::now () + std::chrono::duration<double> (seconds);
    while (std::chrono::steady_clock::now () < until)
    {
        std::this_thread::sleep_for (std::chrono::milliseconds (20));
        const auto found = watch.newest ();
        if (!found || found->serial == seen)
            continue;
        seen = found->serial;
        age.push_back (static_cast<double> (soundNanos () - found->to) * 1e-9);
        overdue += watch.heard () - found->to > SoundWatch::kTooOld;
        const auto total = [] (const std::vector<BandPower>& p) {
            double sum = 0.0;
            for (const BandPower& b : p)
                sum += b.sum ();
            return sum;
        };
        const double whole = total (found->shares.whole);
        out += found->shares.leftOut.size ();
        parts += found->shares.parts.size () + found->shares.leftOut.size ();
        load = std::max (load, found->load);
        if (whole > 1e-6)
            for (const Share& one : found->shares.parts)
            {
                const double its = total (one.power) / whole;
                loud += its;
                loudSure += watch.sure (*found, one) ? its : 0.0;
            }
        if (age.size () <= 5)
            std::printf ("{\"answer\": %d, \"after\": %.2f, \"loudSurePercentSoFar\": %.1f}\n", static_cast<int> (age.size ()), std::chrono::duration<double> (Clock::now () - opened).count (), loud > 0.0 ? 100.0 * loudSure / loud : 0.0);
    }
    const double spent = Os::processSeconds () - before;
    const auto t = std::chrono::steady_clock::now ();
    watch.stop ();
    const double stopping = std::chrono::duration<double> (std::chrono::steady_clock::now () - t).count ();
    std::sort (age.begin (), age.end ());
    std::printf ("{\"seconds\": %.1f, \"answers\": %" PRIu64 ", \"overdue\": %" PRIu64 ", \"ageMiddle\": %.2f, \"ageMost\": %.2f, \"parts\": %" PRIu64 ", \"leftOut\": %" PRIu64 ", \"rests\": %" PRIu64
                 ", \"loudSurePercent\": %.1f, \"cpuPercent\": %.2f, \"loadMostPercent\": %.2f, \"stopMs\": %.1f}\n",
                 seconds, seen, overdue, age.empty () ? 0.0 : age[age.size () / 2], age.empty () ? 0.0 : age.back (), parts, out, watch.rests (), loud > 0.0 ? 100.0 * loudSure / loud : 0.0, 100.0 * spent / seconds, 100.0 * load, 1000.0 * stopping);
    return 0;
}

// --sound: every slot's sound, taken every 50 ms for a while
int takeSound (const Link& link, double seconds, const std::string& folder)
{
    struct One
    {
        uint32_t slot = 0;
        SoundReader reader;
        std::FILE *sound = nullptr, *blocks = nullptr;
        uint64_t took = 0, frames = 0, silent = 0, lost = 0, jumps = 0, fresh = 0, longest = 0;
        int64_t expected = 0;
        bool begun = false;
    };
    std::vector<std::unique_ptr<One>> all;
    for (uint32_t i = 0; i < kSlotCount; ++i)
    {
        const Slot& s = link.slot (i);
        if (s.owner.load (std::memory_order_acquire) == 0 || s.kind.load (std::memory_order_acquire) == kSlotNone)
            continue;
        auto one = std::make_unique<One> ();
        one->slot = i;
        if (!one->reader.open (s.sound.load (std::memory_order_acquire)))
            continue;
        if (!folder.empty ())
        {
            const std::string path = folder + "/" + std::to_string (i);
            one->sound = std::fopen ((path + ".f32").c_str (), "wb");
            one->blocks = std::fopen ((path + ".blocks").c_str (), "wb");
            if (!one->sound || !one->blocks)
            {
                std::fprintf (stderr, "cannot write into %s\n", folder.c_str ());
                return 1;
            }
        }
        all.push_back (std::move (one));
    }
    std::vector<SoundBlock> blocks;
    std::vector<float> sound;
    const auto end = std::chrono::steady_clock::now () + std::chrono::duration<double> (seconds);
    while (std::chrono::steady_clock::now () < end)
    {
        std::this_thread::sleep_for (std::chrono::milliseconds (50));
        for (const auto& one : all)
        {
            const uint64_t lost = one->reader.take (blocks, sound);
            one->lost += lost;
            for (const SoundBlock& b : blocks)
            {
                if (b.flags & kSoundFresh)
                    ++one->fresh;
                else if (one->begun && (b.flags & kSoundPlaying) && b.position != one->expected)
                    ++one->jumps;
                one->expected = b.position + static_cast<int64_t> (b.frames);
                one->begun = true;
                one->longest = std::max<uint64_t> (one->longest, b.frames);
                one->silent += (b.flags & kSoundSilent) ? b.frames : 0;
            }
            one->took += blocks.size ();
            one->frames += sound.size () / 2;
            if (one->sound)
            {
                std::fwrite (sound.data (), sizeof (float), sound.size (), one->sound);
                std::fwrite (blocks.data (), sizeof (SoundBlock), blocks.size (), one->blocks);
            }
        }
    }
    std::printf ("[");
    for (size_t i = 0; i < all.size (); ++i)
    {
        One& o = *all[i];
        HostLabels host {};
        readHostLabels (link, o.slot, host);
        std::printf ("%s\n {\"slot\": %u, \"name\": \"%s\", \"sampleRate\": %.0f, \"held\": %.2f, \"blocks\": %" PRIu64 ", \"longest\": %" PRIu64
                     ", \"frames\": %" PRIu64 ", \"silent\": %" PRIu64 ", \"lost\": %" PRIu64 ", \"jumps\": %" PRIu64 ", \"fresh\": %" PRIu64 "}",
                     i ? "," : "", o.slot, jsonText (host.name).c_str (), o.reader.sampleRate (), o.reader.ringFrames () / o.reader.sampleRate (), o.took,
                     o.longest, o.frames, o.silent, o.lost, o.jumps, o.fresh);
        if (o.sound)
            std::fclose (o.sound);
        if (o.blocks)
            std::fclose (o.blocks);
    }
    std::printf ("\n]\n");
    return 0;
}

int usage ()
{
    std::fprintf (stderr, "usage: link_dump (--find <program.exe> | --pid <process ID> | --name <link name>) [--json] [--watch <seconds>] "
                          "[--config <slot> <frame offset>] [--set <slot> <settings>] [--response fast|normal|slow] "
                          "[--listening quiet|normal|loud] [--focus <slot>|none] [--hold-settings <slot>] [--out <file>] [--scene] [--viewer] "
                          "[--sound <seconds> [--sound-to <folder>]] [--parents <seconds>] [--beside <seconds> [--share <of a core>] [--light <seconds>]]\n");
    return 1;
}

} // namespace

int main (int argc, char** argv)
{
    std::string name;
    bool json = false, sceneWanted = false, viewerWanted = false;
    double watch = 0.0;
    int configSlot = -1, setSlot = -1, holdSlot = -1;
    int64_t configOffset = 0;
    std::string setSpec;
    int response = -1, listening = -1;
    long long focus = -1; // the slot plus one, 0 for none
    double soundSeconds = 0.0;
    double parentsSeconds = 0.0, besideSeconds = 0.0, besideShare = WorkBudget::kShare, lightSeconds = 0.0;
    std::string soundFolder;
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if (a == "--json")
            json = true;
        else if (a == "--scene")
            sceneWanted = true;
        else if (a == "--viewer")
            viewerWanted = true;
        else if (a == "--sound" && i + 1 < argc)
            soundSeconds = std::atof (argv[++i]);
        else if (a == "--sound-to" && i + 1 < argc)
            soundFolder = argv[++i];
        else if (a == "--parents" && i + 1 < argc)
            parentsSeconds = std::atof (argv[++i]);
        else if (a == "--beside" && i + 1 < argc)
            besideSeconds = std::atof (argv[++i]);
        else if (a == "--share" && i + 1 < argc)
            besideShare = std::atof (argv[++i]);
        else if (a == "--light" && i + 1 < argc)
            lightSeconds = std::atof (argv[++i]);
        else if (a == "--watch" && i + 1 < argc)
            watch = std::atof (argv[++i]);
        else if (a == "--name" && i + 1 < argc)
            name = argv[++i];
        else if (a == "--pid" && i + 1 < argc)
            name = Link::nameFor (static_cast<uint32_t> (std::strtoul (argv[++i], nullptr, 10)));
        else if (a == "--find" && i + 1 < argc)
        {
            // the first process of that name that has a link
            for (uint32_t pid : Os::processesNamed (argv[++i]))
                if (Link::open (Link::nameFor (pid), false))
                {
                    name = Link::nameFor (pid);
                    break;
                }
            if (name.empty ())
            {
                std::fprintf (stderr, "no running %s has a MixDome link\n", argv[i]);
                return 2;
            }
        }
        else if (a == "--out" && i + 1 < argc)
        {
            if (!std::freopen (argv[++i], "w", stdout))
                return 1;
        }
        else if (a == "--config" && i + 2 < argc)
        {
            configSlot = std::atoi (argv[++i]);
            configOffset = std::strtoll (argv[++i], nullptr, 10);
        }
        else if (a == "--set" && i + 2 < argc)
        {
            setSlot = std::atoi (argv[++i]);
            setSpec = argv[++i];
        }
        else if (a == "--hold-settings" && i + 1 < argc)
            holdSlot = std::atoi (argv[++i]);
        else if (a == "--response" && i + 1 < argc)
        {
            const std::string r = argv[++i];
            response = r == "fast" ? static_cast<int> (kResponseFast) : r == "slow" ? static_cast<int> (kResponseSlow)
                     : r == "normal" ? static_cast<int> (kResponseNormal) : -2;
            if (response == -2)
                return usage ();
        }
        else if (a == "--focus" && i + 1 < argc)
        {
            const std::string r = argv[++i];
            focus = r == "none" ? 0 : std::atoll (r.c_str ()) + 1;
            if (focus < 0 || focus > static_cast<long long> (kSlotCount))
                return usage ();
        }
        else if (a == "--listening" && i + 1 < argc)
        {
            const std::string r = argv[++i];
            listening = r == "quiet" ? static_cast<int> (kListeningQuiet) : r == "loud" ? static_cast<int> (kListeningLoud)
                      : r == "normal" ? static_cast<int> (kListeningNormal) : -2;
            if (listening == -2)
                return usage ();
        }
        else
            return usage ();
    }
    if (name.empty ())
        return usage ();

    std::string error;
    const std::shared_ptr<Link> link = Link::open (name, false, &error);
    if (!link)
    {
        std::fprintf (stderr, "%s: %s\n", name.c_str (), error.c_str ());
        return 2;
    }

    if (soundSeconds > 0.0)
        return takeSound (*link, soundSeconds, soundFolder);
    if (parentsSeconds > 0.0)
        return findParents (*link, parentsSeconds);
    if (besideSeconds > 0.0)
        return watchBeside (*link, besideSeconds, besideShare, lightSeconds);

    if (configSlot >= 0)
    {
        if (configSlot >= static_cast<int> (kSlotCount) || link->slot (static_cast<uint32_t> (configSlot)).owner.load () == 0)
        {
            std::fprintf (stderr, "slot %d is not in use\n", configSlot);
            return 1;
        }
        ConfigBlock config {};
        config.frameOffset = configOffset;
        writeConfig (link->slot (static_cast<uint32_t> (configSlot)), config);
    }

    if (setSlot >= 0)
    {
        // what the user set, as the Stage's window writes it
        if (setSlot >= static_cast<int> (kSlotCount) || link->slot (static_cast<uint32_t> (setSlot)).owner.load () == 0)
        {
            std::fprintf (stderr, "slot %d is not in use\n", setSlot);
            return 1;
        }
        PartSettings p {};
        if (!readSettings (*link, static_cast<uint32_t> (setSlot), p) || !applySettings (p, setSpec))
        {
            std::fprintf (stderr, "slot %d: settings not read, or a wrong pair in '%s'\n", setSlot, setSpec.c_str ());
            return 1;
        }
        if (!(p.flags & kSetName))
            std::memset (p.name, 0, kNameBytes);
        const auto t0 = std::chrono::steady_clock::now ();
        if (!writeSettings (*link, static_cast<uint32_t> (setSlot), p))
        {
            std::fprintf (stderr, "slot %d: another writer never finished (given up after %.0f ms)\n", setSlot,
                          std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now () - t0).count ());
            return 1;
        }
    }

    if (holdSlot >= 0)
    {
        // the lock taken (even to odd) and kept: this process ends without giving it back
        if (holdSlot >= static_cast<int> (kSlotCount) || link->slot (static_cast<uint32_t> (holdSlot)).owner.load () == 0)
        {
            std::fprintf (stderr, "slot %d is not in use\n", holdSlot);
            return 1;
        }
        std::atomic<uint64_t>& seq = link->slot (static_cast<uint32_t> (holdSlot)).settingsSeq;
        uint64_t v = seq.load ();
        if ((v & 1) || !seq.compare_exchange_strong (v, v + 1))
        {
            std::fprintf (stderr, "slot %d: its settings are being written\n", holdSlot);
            return 1;
        }
        std::fprintf (stderr, "slot %d: the lock on its settings taken and kept (sequence %" PRIu64 ")\n", holdSlot, v + 1);
    }

    if (response >= 0)
        link->headerMut ().response.store (static_cast<uint32_t> (response)); // as the Stage's window does
    if (listening >= 0)
        link->headerMut ().listening.store (static_cast<uint32_t> (listening));
    if (focus >= 0)
        link->headerMut ().focus.store (static_cast<uint32_t> (focus));

    if (viewerWanted)
    {
        // what the Stage's window did, as JSON, with the page's newest report
        const Viewer& v = link->viewer ();
        std::string report;
        for (int tries = 0; tries < 200; ++tries)
        {
            const uint64_t s1 = v.reportSeq.load (std::memory_order_acquire);
            if (s1 & 1)
                continue;
            report.assign (v.report, v.reportBytes <= kViewerReportBytes ? v.reportBytes : 0);
            std::atomic_thread_fence (std::memory_order_acquire);
            if (v.reportSeq.load (std::memory_order_relaxed) == s1)
                break;
            report.clear ();
        }
        std::printf ("{\"opened\": %" PRIu64 ", \"closed\": %" PRIu64 ", \"failed\": %" PRIu64 ", \"ticks\": %" PRIu64 ", \"seen\": %" PRIu64
                     ", \"pushed\": %" PRIu64 ", \"drawn\": %" PRIu64 ", \"unanswered\": %" PRIu64 ", \"lastDrawn\": %" PRIu64 ", \"pushMicros\": %" PRIu64
                     ", \"reports\": %" PRIu64 ", \"partsChecked\": %" PRIu64 ", \"partsMismatched\": %" PRIu64 ", \"keysAsked\": %" PRIu64 ", \"keysTaken\": %" PRIu64 ", \"labelsPushes\": %" PRIu64
                     ", \"labelsSeqPushed\": %" PRIu64 ", \"labelsSeq\": %" PRIu64 ", \"latencyMs\": [",
                     v.opened.load (), v.closed.load (), v.failed.load (), v.ticks.load (), v.seen.load (), v.pushed.load (), v.drawn.load (),
                     v.unanswered.load (), v.lastDrawn.load (), v.pushMicros.load (), v.reports.load (), v.partsChecked.load (), v.partsMismatched.load (),
                     v.keysAsked.load (), v.keysTaken.load (), v.labelsPushes.load (), v.labelsSeqPushed.load (), link->header ().labelsSeq.load ());
        for (uint32_t i = 0; i < kViewerLatencyBins; ++i)
            std::printf ("%s%u", i ? "," : "", v.latency[i].load ());
        std::printf ("],\n \"fromWriteMs\": [");
        for (uint32_t i = 0; i < kViewerLatencyBins; ++i)
            std::printf ("%s%u", i ? "," : "", v.fromWrite[i].load ());
        std::printf ("],\n \"report\": %s}\n", report.empty () ? "null" : report.c_str ());
        return 0;
    }

    if (sceneWanted)
    {
        // the scene the Stage's analysis wrote, as JSON; read again if it was being written
        auto scene = std::make_unique<Scene> ();
        if (!readScene (link->scene (), *scene))
        {
            std::fprintf (stderr, "the scene could not be read whole\n");
            return 1;
        }
        std::printf ("{\"number\": %" PRIu64 ", \"stepMicros\": %.1f, \"stepMicrosMean\": %.1f, \"solves\": %" PRIu64
                     ", \"response\": %u, \"unexplained\": %.6g, \"shift\": %.6g, \"headerResponse\": %u, \"headerListening\": %u, "
                     "\"headerFocus\": %u",
                     scene->number, scene->stepMicros, scene->stepMicrosMean, scene->solves, scene->response,
                     static_cast<double> (scene->unexplained), static_cast<double> (scene->shift), link->header ().response.load (),
                     link->header ().listening.load (), link->header ().focus.load ());
        std::printf (", \"tapSlot\": %d, \"detector\": %u, \"evidence\": %.6g, \"added\": %.6g, \"addedBand\": [",
                     scene->tapSlot == kSceneNoSlot ? -1 : static_cast<int> (scene->tapSlot), scene->detector, static_cast<double> (scene->evidence),
                     static_cast<double> (scene->added));
        for (int b = 0; b < kBands; ++b)
            std::printf ("%s%.6g", b ? ", " : "", static_cast<double> (scene->addedBand[b]));
        std::printf ("], \"movement\": [");
        for (int b = 0; b < kBands; ++b)
            std::printf ("%s%.6g", b ? ", " : "", static_cast<double> (scene->movement[b]));
        std::printf ("]");
        const SceneMasking& m = scene->masking;
        std::printf (",\n \"masking\": {\"slot\": %d, \"flags\": %u, \"heardOutDb\": %.6g, \"marginDb\": [",
                     m.slot == kSceneNoSlot ? -1 : static_cast<int> (m.slot), m.flags, static_cast<double> (m.heardOutDb));
        for (int o = 0; o < kSceneOctaves; ++o)
            std::printf ("%s%.6g", o ? ", " : "", static_cast<double> (m.marginDb[o]));
        std::printf ("], \"covers\": [");
        for (int c = 0, n = 0; c < kSceneCovers; ++c)
            if (m.coverSlot[c] != kSceneNoSlot)
                std::printf ("%s[%u, %.6g, %u]", n++ ? ", " : "", m.coverSlot[c], static_cast<double> (m.coverShare[c]), (m.coverWith >> c) & 1u);
        const auto slotOr = [] (uint32_t slot) { return slot == kSceneNoSlot ? -1 : static_cast<int> (slot); };
        std::printf ("]},\n \"way\": %u, \"late\": %.4g, \"buses\": [", scene->way, static_cast<double> (scene->late));
        for (uint32_t i = 0; i < scene->buses; ++i)
        {
            const SceneBus& b = scene->bus[i];
            std::printf ("%s\n {\"first\": %d, \"last\": %d, \"into\": %d, \"flags\": %u, \"leftAtStart\": %.4g, \"leftAtEnd\": %.4g, \"children\": %u}", i ? "," : "",
                         slotOr (b.first), slotOr (b.last), slotOr (b.into), b.flags, static_cast<double> (b.leftAtStart), static_cast<double> (b.leftAtEnd), b.children);
        }
        std::printf ("],\n \"parts\": [");
        for (uint32_t i = 0; i < scene->parts; ++i)
        {
            const ScenePart& p = scene->part[i];
            std::printf ("%s\n {\"slot\": %u, \"flags\": %u, \"hopEnd\": %" PRId64 ", \"frameEnd\": %" PRId64 ", \"offset\": %" PRId64
                         ", \"sumLL\": %.17g, \"sumRR\": %.17g, \"sumLR\": %.17g, \"pL\": %.17g, \"pR\": %.17g, \"mL\": %.17g, \"mR\": %.17g, "
                         "\"kL\": %.17g, \"kR\": %.17g, \"hops\": %u, \"frames\": %u, \"x\": %.9g, \"y\": %.9g, \"z\": %.9g, \"width\": %.9g, "
                         "\"lag\": %.9g, \"lagPeak\": %.9g, \"ex\": %.9g, \"ey\": %.9g, \"ez\": %.9g, \"ew\": %.9g, \"fit\": %.9g, "
                         "\"hpL\": %.17g, \"hpR\": %.17g, \"hpC\": %.17g, \"hkL\": %.17g, \"hkR\": %.17g, "
                         "\"hy\": %.9g, \"hyLow\": %.9g, \"hyHigh\": %.9g, \"sone\": %.9g",
                         i ? "," : "", p.slot, p.flags, p.hopEnd, p.frameEnd, p.offset, p.sumLL, p.sumRR, p.sumLR, p.pL, p.pR, p.mL, p.mR, p.kL, p.kR,
                         p.hops, p.frames, static_cast<double> (p.x), static_cast<double> (p.y), static_cast<double> (p.z),
                         static_cast<double> (p.width), static_cast<double> (p.lag), static_cast<double> (p.lagPeak), static_cast<double> (p.ex),
                         static_cast<double> (p.ey), static_cast<double> (p.ez), static_cast<double> (p.ew), static_cast<double> (p.fit), p.hpL, p.hpR,
                         p.hpC, p.hkL, p.hkR, static_cast<double> (p.hy), static_cast<double> (p.hyLow), static_cast<double> (p.hyHigh),
                         static_cast<double> (p.sone));
            std::printf (", \"octave\": [");
            for (int o = 0; o < kSceneOctaves; ++o)
                std::printf ("%s%.9g", o ? ", " : "", static_cast<double> (p.octave[o]));
            std::printf ("], \"confidence\": %.6g, \"sharesWith\": %d, \"why\": %u, \"sureBands\": %u, \"bus\": %d, \"whyBus\": %d, \"doubt\": %.4g}", static_cast<double> (p.confidence),
                         slotOr (p.sharesWith), p.why, p.sureBands, slotOr (p.bus), slotOr (p.whyBus), static_cast<double> (p.doubt));
        }
        std::printf ("\n]}\n");
        return 0;
    }

    const std::vector<Seen> first = look (*link);
    std::vector<Seen> second;
    if (watch > 0.0)
    {
        std::this_thread::sleep_for (std::chrono::duration<double> (watch));
        second = look (*link);
    }
    const std::vector<Seen>& now = watch > 0.0 ? second : first;

    if (json)
        std::printf ("{\"name\": \"%s\", \"dawPid\": %u, \"layout\": %u, \"slotBytes\": %u, \"slotCount\": %u, \"labelsSeq\": %" PRIu64
                     ", \"watch\": %g, \"slots\": [",
                     name.c_str () + (name.rfind ("Local\\", 0) == 0 ? 6 : 0), link->header ().dawPid, link->header ().layout,
                     link->header ().slotBytes, link->header ().slotCount, link->header ().labelsSeq.load (), watch);
    else
        std::printf ("%s: DAW process %u, layout %u, %u slots of %u bytes; %zu in use\n", name.c_str (), link->header ().dawPid,
                     link->header ().layout, link->header ().slotCount, link->header ().slotBytes, now.size ());

    bool firstRow = true;
    for (const Seen& v : now)
    {
        const Seen* before = watch > 0.0 ? find (first, v.index, v.generation) : nullptr;
        const uint64_t dBeat = before ? v.heartbeat - before->heartbeat : 0;
        const uint64_t dHops = before ? v.hops - before->hops : 0;
        const uint64_t dFrames = before ? v.frames - before->frames : 0;
        const char* kind = v.kind == kSlotStage ? "stage" : v.kind == kSlotFirst ? "first" : v.kind == kSlotLast ? "last" : "node";
        if (json)
        {
            std::printf ("%s\n {\"slot\": %u, \"kind\": \"%s\", \"pid\": %u, \"processAlive\": %s, \"id\": \"%s\", \"generation\": %" PRIu64
                         ", \"heartbeat\": %" PRIu64 ", \"hops\": %" PRIu64 ", \"frames\": %" PRIu64 ", \"frameOffset\": %" PRId64,
                         firstRow ? "" : ",", v.index, kind, v.pid, v.processAlive ? "true" : "false", v.haveId ? hex (v.id).c_str () : "", v.generation,
                         v.heartbeat, v.hops, v.frames, v.frameOffset);
            if (watch > 0.0)
                std::printf (", \"watched\": %s, \"heartbeatMoved\": %" PRIu64 ", \"hopsMoved\": %" PRIu64 ", \"framesMoved\": %" PRIu64,
                             before ? "true" : "false", dBeat, dHops, dFrames);
            if (v.haveHop)
                std::printf (", \"hop\": {\"position\": %" PRId64 ", \"running\": %" PRId64 ", \"sampleRate\": %.17g, \"frames\": %u, \"flags\": %u, "
                             "\"sumLL\": %.17g, \"sumRR\": %.17g, \"sumLR\": %.17g, \"peakL\": %.9g, \"peakR\": %.9g}",
                             v.hop.position, v.hop.running, v.hop.sampleRate, v.hop.frames, v.hop.flags, v.hop.sumLL, v.hop.sumRR, v.hop.sumLR,
                             static_cast<double> (v.hop.peakL), static_cast<double> (v.hop.peakR));
            if (v.haveFrame)
                std::printf (", \"frame\": {\"position\": %" PRId64 ", \"running\": %" PRId64 ", \"size\": %u, \"flags\": %u, \"bins\": %u, "
                             "\"pL\": %.17g, \"pR\": %.17g, \"kL\": %.17g, \"kR\": %.17g}",
                             v.framePosition, v.frameRunning, v.frameSize, v.frameFlags, v.frameBins, v.pL, v.pR, v.kL, v.kR);
            if (v.haveHost)
                std::printf (", \"host\": {\"flags\": %u, \"colour\": %u, \"index\": %d, \"name\": \"%s\"}", v.host.flags, v.host.colour,
                             v.host.index, jsonText (v.host.name).c_str ());
            if (v.haveSettings)
                std::printf (", \"settings\": {\"flags\": %u, \"colour\": %u, \"role\": %u, \"hidden\": %u, \"name\": \"%s\"}",
                             v.settings.flags, v.settings.colour, v.settings.role, v.settings.hidden, jsonText (v.settings.name).c_str ());
            std::printf ("}");
            firstRow = false;
        }
        else
        {
            std::printf ("slot %3u %-5s pid %u%s id %s heartbeat %" PRIu64 ", %" PRIu64 " hops, %" PRIu64 " frames", v.index, kind, v.pid,
                         v.processAlive ? "" : " (GONE)", v.haveId ? hex (v.id).substr (0, 8).c_str () : "?", v.heartbeat, v.hops, v.frames);
            if (watch > 0.0)
                std::printf (" | in %.1f s: heartbeat +%" PRIu64 ", hops +%" PRIu64 ", frames +%" PRIu64, watch, dBeat, dHops, dFrames);
            if (v.haveHop)
                std::printf (" | hop at %" PRId64 " (%u samples, flags %u, peak %.4f %.4f)", v.hop.position, v.hop.frames, v.hop.flags,
                             static_cast<double> (v.hop.peakL), static_cast<double> (v.hop.peakR));
            if (v.haveFrame)
                std::printf (" | frame at %" PRId64 " (%u bins)", v.framePosition, v.frameBins);
            if (v.haveHost && (v.host.flags & kHostName))
                std::printf (" | track '%s'", v.host.name);
            if (v.haveSettings && v.settings.flags)
                std::printf (" | set %u '%s'", v.settings.flags, v.settings.name);
            std::printf ("\n");
        }
    }
    if (json)
        std::printf ("\n]}\n");
    return 0;
}
