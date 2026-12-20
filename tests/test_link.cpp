// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The link in one process: claiming and giving back, the sequence lock, a ring that laps its
// reader, the config channel, identities, watching without a clock, the scene. What needs many
// threads or two processes is tests/link_stress.

#include "doctest/doctest.h"

#include "core/link/labels.h"
#include "core/link/link.h"
#include "core/link/os.h"
#include "core/link/record_check.h"
#include "core/link/scene_time.h"
#include "core/link/slot_io.h"
#include "test_support.h"

#include <chrono>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace MixDome;

namespace {

// A link of its own for each test, so that tests do not meet (nor meet a DAW's link).
std::shared_ptr<Link> testLink (const char* what)
{
    static int count = 0;
    const std::string name = "Local\\MixDome-test-" + std::to_string (Os::currentProcessId ()) + "-" + what + "-" + std::to_string (++count);
    std::string error;
    std::shared_ptr<Link> link = Link::open (name, true, &error);
    REQUIRE_MESSAGE ((link != nullptr), error);
    return link;
}

struct Instance
{
    uint64_t token = Link::newToken ();
    uint8_t id[16];
    Instance () { Link::newId (id); }
};

} // namespace

TEST_CASE ("link: the layout")
{
    CHECK (sizeof (Slot) == 256 + 512 + kHopCells * 72 + kFrameCells * (8 + sizeof (FrameRecord)));
    CHECK (kSlotBytes % kLinkPage == 0);
    CHECK (kSlotBytes >= sizeof (Slot));
    CHECK (kLinkBytes == kLinkPage + static_cast<size_t> (kSlotCount) * kSlotBytes + kSceneBytes + kViewerBytes);
    CHECK (kSceneBytes >= sizeof (Scene));
    CHECK (kViewerBytes >= sizeof (Viewer));
    CHECK (kViewerAt % kLinkPage == 0);
    CHECK (Link::nameFor (1234) == "Local\\MixDome-11-1234");

    const std::shared_ptr<Link> link = testLink ("layout");
    CHECK (link->header ().magic.load () == kLinkMagic);
    CHECK (link->header ().slotBytes == kSlotBytes);
    CHECK (link->header ().slotCount == kSlotCount);
    CHECK (link->header ().frameRecordBytes == sizeof (FrameRecord));
    CHECK (link->header ().dawPid == Os::currentProcessId ()); // the test program is no helper process
    // a slot begins on its own page
    CHECK ((reinterpret_cast<uintptr_t> (&link->slot (3)) - reinterpret_cast<uintptr_t> (&link->slot (0))) == 3 * static_cast<uintptr_t> (kSlotBytes));
}

TEST_CASE ("link: two attachments are the same memory")
{
    const std::string name = "Local\\MixDome-test-" + std::to_string (Os::currentProcessId ()) + "-twice";
    std::string error;
    const std::shared_ptr<Link> a = Link::open (name, true, &error);
    REQUIRE_MESSAGE ((a != nullptr), error);
    const std::shared_ptr<Link> b = Link::open (name, false, &error);
    REQUIRE_MESSAGE ((b != nullptr), error);
    CHECK (&a->slot (1) != &b->slot (1)); // two views
    Instance n;
    REQUIRE (a->claimNode (n.token, n.id) == 1);
    CHECK (b->slot (1).owner.load () == n.token);
    CHECK (b->slot (1).kind.load () == kSlotNode);
    CHECK (b->slot (1).pid.load () == Os::currentProcessId ());

    CHECK ((Link::open ("Local\\MixDome-test-no-such-link", false, &error) == nullptr));
    CHECK_FALSE (error.empty ());
}

TEST_CASE ("link: claiming and giving back")
{
    const std::shared_ptr<Link> link = testLink ("claim");
    Instance stage, second, a, b, c;

    CHECK (link->claimStage (stage.token, stage.id) == 0);
    CHECK (link->claimStage (second.token, second.id) == -1); // a living Stage holds it
    CHECK (link->slot (0).kind.load () == kSlotStage);

    CHECK (link->claimNode (a.token, a.id) == 1);
    CHECK (link->claimNode (b.token, b.id) == 2);
    link->release (1, b.token); // not b's: nothing happens
    CHECK (link->slot (1).owner.load () == a.token);
    link->release (1, a.token);
    CHECK (link->slot (1).owner.load () == 0);
    CHECK (link->slot (1).kind.load () == kSlotNone);
    CHECK (link->claimNode (c.token, c.id) == 1); // the lowest free slot
    CHECK (link->slot (1).generation.load () == 2);

    link->release (0, stage.token);
    CHECK (link->claimStage (second.token, second.id) == 0);
}

TEST_CASE ("link: a slot whose owner's process is gone is taken over, a living owner's never")
{
    const std::shared_ptr<Link> link = testLink ("takeover");
    std::vector<Instance> all (kNodeSlots);
    for (uint32_t i = 0; i < kNodeSlots; ++i)
        REQUIRE (link->claimNode (all[i].token, all[i].id) == static_cast<int> (i + 1));
    Instance late;
    CHECK (link->claimNode (late.token, late.id) == -1); // every slot has a living owner

    // slot 7's owner now looks like a process that no longer exists
    Slot& s = link->slot (7);
    s.pid.store (0xFFFFFFF0u);
    s.processStart.store (1);
    SlotWriter w;
    w.bind (&s);
    HopRecord h {};
    w.onHop (h);
    CHECK (link->claimNode (late.token, late.id) == 7);
    CHECK (s.owner.load () == late.token);
    CHECK (s.pid.load () == Os::currentProcessId ());
    CHECK (s.hopCount.load () == 0); // the new owner starts a new stream
    CHECK (s.generation.load () == 2);

    // the same for the Stage's slot
    Instance stage, next;
    REQUIRE (link->claimStage (stage.token, stage.id) == 0);
    link->slot (0).pid.store (0xFFFFFFF0u);
    link->slot (0).processStart.store (1);
    CHECK (link->claimStage (next.token, next.id) == 0);
}

TEST_CASE ("link: a Node takes a dead owner's slot before the lowest free one")
{
    const std::shared_ptr<Link> link = testLink ("deadfirst");
    Instance a, b, c, d, late;
    REQUIRE (link->claimNode (a.token, a.id) == 1);
    REQUIRE (link->claimNode (b.token, b.id) == 2);
    REQUIRE (link->claimNode (c.token, c.id) == 3);
    link->release (1, a.token); // slot 1 free
    // slot 3's owner now looks like a helper process that died
    link->slot (3).pid.store (0xFFFFFFF0u);
    link->slot (3).processStart.store (1);
    CHECK (link->claimNode (d.token, d.id) == 3);
    CHECK (link->slot (3).owner.load () == d.token);
    CHECK (link->slot (3).pid.load () == Os::currentProcessId ());
    CHECK (link->slot (3).generation.load () == 2);
    CHECK (link->claimNode (late.token, late.id) == 1); // then the lowest free
    CHECK (link->slot (2).owner.load () == b.token);    // a living owner's never
}

TEST_CASE ("link: records through a slot")
{
    const std::shared_ptr<Link> link = testLink ("records");
    Instance n;
    const int index = link->claimNode (n.token, n.id);
    REQUIRE (index == 1);
    Slot& slot = link->slot (1);
    SlotWriter writer;
    writer.bind (&slot);

    HopRecord hop {};
    HopRecord got {};
    CHECK (readHop (slot, 0, got) == ReadResult::notWritten);
    for (int i = 0; i < 200; ++i)
    {
        hop.position = i * 960;
        hop.sumLL = i;
        writer.onHop (hop);
    }
    CHECK (slot.hopCount.load () == 200);
    CHECK (readHop (slot, 199, got) == ReadResult::ok);
    CHECK (got.position == 199 * 960);
    CHECK (readHop (slot, 200 - kHopCells, got) == ReadResult::ok); // the oldest still held
    CHECK (got.sumLL == 200 - kHopCells);
    CHECK (readHop (slot, 200 - kHopCells - 1, got) == ReadResult::lapped);
    CHECK (readHop (slot, 0, got) == ReadResult::lapped);
    CHECK (readHop (slot, 200, got) == ReadResult::notWritten);

    auto frame = std::make_unique<FrameRecord> ();
    auto gotFrame = std::make_unique<FrameRecord> ();
    for (int i = 0; i < 30; ++i)
    {
        frame->position = i * 2048;
        frame->bins[575][3] = static_cast<float> (i);
        writer.onFrame (*frame);
    }
    CHECK (readFrame (slot, 29, *gotFrame) == ReadResult::ok);
    CHECK (gotFrame->position == 29 * 2048);
    CHECK (gotFrame->bins[575][3] == 29.0f);
    CHECK (readFrame (slot, 30 - kFrameCells - 1, *gotFrame) == ReadResult::lapped);

    // a record caught while it is being written is refused
    slot.hops[200 % kHopCells].seq.store (2 * 200 + 1);
    slot.hopCount.store (201);
    CHECK (readHop (slot, 200, got) == ReadResult::busy);

    // heartbeat
    const uint64_t before = slot.heartbeat.load ();
    writer.beat ();
    writer.beat ();
    CHECK (slot.heartbeat.load () == before + 2);
}

TEST_CASE ("link: writing a slot allocates nothing")
{
    const std::shared_ptr<Link> link = testLink ("alloc");
    Instance n;
    REQUIRE (link->claimNode (n.token, n.id) == 1);
    SlotWriter writer;
    writer.bind (&link->slot (1));
    auto frame = std::make_unique<FrameRecord> ();
    HopRecord hop {};
    ConfigBlock config {};
    const long long before = gAllocations.load ();
    for (int i = 0; i < 100; ++i)
    {
        writer.beat ();
        writer.onHop (hop);
        writer.onFrame (*frame);
        writer.takeConfig (config);
    }
    CHECK (gAllocations.load () == before);
}

TEST_CASE ("link: the config channel")
{
    const std::shared_ptr<Link> link = testLink ("config");
    Instance n;
    REQUIRE (link->claimNode (n.token, n.id) == 1);
    Slot& slot = link->slot (1);
    SlotWriter writer;
    writer.bind (&slot);

    ConfigBlock got {};
    got.frameOffset = 99;
    CHECK (writer.takeConfig (got)); // the empty config written by the claim
    CHECK (got.frameOffset == 0);
    CHECK_FALSE (writer.takeConfig (got)); // nothing new

    ConfigBlock set {};
    set.frameOffset = -37;
    writeConfig (slot, set);
    CHECK (writer.takeConfig (got));
    CHECK (got.frameOffset == -37);
    CHECK_FALSE (writer.takeConfig (got));

    slot.configSeq.store (slot.configSeq.load () + 1); // the Stage is in the middle of writing
    CHECK_FALSE (writer.takeConfig (got));
}

TEST_CASE ("link: identities")
{
    const std::shared_ptr<Link> link = testLink ("id");
    Instance a, b;
    CHECK (std::memcmp (a.id, b.id, 16) != 0);
    CHECK (a.token != b.token);
    REQUIRE (link->claimNode (a.token, a.id) == 1);
    REQUIRE (link->claimNode (b.token, b.id) == 2);
    uint8_t read[16];
    REQUIRE (readId (link->slot (1), read));
    CHECK (std::memcmp (read, a.id, 16) == 0);

    CHECK_FALSE (link->idHeldByAnother (1, a.id));
    CHECK (link->idHeldByAnother (2, a.id)); // b loaded a's saved state: a copied track
    link->setId (2, a.id);
    CHECK (link->idHeldByAnother (1, a.id));
    link->release (2, b.token);
    CHECK_FALSE (link->idHeldByAnother (1, a.id)); // a slot given back holds nothing
}

TEST_CASE ("link: made active, an instance takes its slot over from one of this process that is not")
{
    // Fender Studio Pro keeps a song's plug-ins twice: set A loaded and active, set B loaded
    // while A is active, then A made inactive and B active; and back again when it closes.
    const std::shared_ptr<Link> link = testLink ("active");

    // the Stage's slot
    Instance a, b;
    REQUIRE (link->claimStage (a.token, a.id) == 0);
    link->setActive (0, a.token, true);
    HostLabels main {};
    main.flags = kHostName;
    putName (main.name, "Main");
    writeHostLabels (*link, 0, main);
    CHECK (link->claimStage (b.token, b.id) == -1);
    CHECK (link->takeOverStage (b.token, b.id) == -1); // a is active
    link->setActive (0, a.token, false);
    CHECK (link->takeOverStage (b.token, b.id) == 0);
    CHECK (link->owns (0, b.token));
    CHECK_FALSE (link->owns (0, a.token));
    CHECK (link->slot (0).generation.load () == 2); // a fresh claim
    CHECK (link->slot (0).kind.load () == kSlotStage);
    HostLabels got {};
    REQUIRE (readHostLabels (*link, 0, got));
    CHECK (std::string (got.name) == "Main"); // the same track's
    link->setActive (0, a.token, true);       // not a's any more: nothing
    link->setActive (0, b.token, true);
    CHECK (link->takeOverStage (a.token, a.id) == -1); // b is active
    link->setActive (0, b.token, false);
    CHECK (link->takeOverStage (a.token, a.id) == 0); // and back
    link->release (0, b.token);                      // b ends: not b's, nothing happens
    CHECK (link->owns (0, a.token));

    // a Node's slot, found by the identity it carries; what the user set goes with it
    Instance n1, n2;
    REQUIRE (link->claimNode (n1.token, n1.id) == 1);
    link->setActive (1, n1.token, true);
    PartSettings mine {};
    mine.flags = kSetName;
    putName (mine.name, "Kick in");
    REQUIRE (writeSettings (*link, 1, mine));
    REQUIRE (link->claimNode (n2.token, n2.id) == 2); // n2 loads n1's saved state while n1 is active
    CHECK (link->takeOverNode (n2.token, n1.id) == -1); // n1 active: n2 is a copy, as a duplicated track
    link->setActive (1, n1.token, false);
    CHECK (link->takeOverNode (n2.token, n1.id) == 1);
    link->release (2, n2.token);
    uint8_t read[16];
    REQUIRE (readId (link->slot (1), read));
    CHECK (std::memcmp (read, n1.id, 16) == 0);
    PartSettings carried {};
    REQUIRE (readSettings (*link, 1, carried));
    CHECK (std::string (carried.name) == "Kick in");
    CHECK (link->slotWithId (n1.id) == 1);
    CHECK (link->slotWithId (n2.id) == -1);
    CHECK (link->takeOverNode (n2.token, n2.id) == -1); // no slot carries that identity
    CHECK (link->takeOverNode (n2.token, n1.id) == -1); // its own already

    // an owner not yet made active counts as not active
    Instance n3, n4;
    REQUIRE (link->claimNode (n3.token, n3.id) == 2);
    CHECK (link->takeOverNode (n4.token, n3.id) == 2);

    // another process's slot never
    Instance n5, n6;
    const int at = link->claimNode (n5.token, n5.id);
    REQUIRE (at == 3);
    link->slot (3).pid.store (0xFFFFFFF0u);
    CHECK (link->takeOverNode (n6.token, n5.id) == -1);
}

TEST_CASE ("link: Bus First and Bus Last have slots among the Nodes', each of its own kind")
{
    const std::shared_ptr<Link> link = testLink ("buses");
    Instance node, first, last, other;
    REQUIRE (link->claimNode (node.token, node.id) == 1);
    REQUIRE (link->claimNode (first.token, first.id, kSlotFirst) == 2);
    REQUIRE (link->claimNode (last.token, last.id, kSlotLast) == 3);
    CHECK (link->slot (1).kind.load () == kSlotNode);
    CHECK (link->slot (2).kind.load () == kSlotFirst);
    CHECK (link->slot (3).kind.load () == kSlotLast);
    CHECK (kindOnStage (kSlotStage));
    CHECK (kindOnStage (kSlotNode));
    CHECK_FALSE (kindOnStage (kSlotNone));
    CHECK_FALSE (kindOnStage (kSlotFirst));
    CHECK_FALSE (kindOnStage (kSlotLast));
    CHECK_FALSE (kindOnStage (99));
    // taken over by its own kind only
    CHECK (link->takeOverNode (other.token, first.id) == -1);
    CHECK (link->takeOverNode (other.token, first.id, kSlotLast) == -1);
    CHECK (link->takeOverNode (other.token, first.id, kSlotFirst) == 2);
    CHECK (link->slot (2).kind.load () == kSlotFirst);
    // and given back, the slot is anybody's
    link->release (3, last.token);
    CHECK (link->claimNode (last.token, last.id) == 3);
    CHECK (link->slot (3).kind.load () == kSlotNode);
}

TEST_CASE ("link: watching without a clock")
{
    Watch w;
    w.look (10, 512);
    CHECK (w.quiet == 0);
    CHECK_FALSE (w.quietFor (2.0, 48000.0));
    for (int i = 0; i < 187; ++i)
        w.look (10, 512); // 95 744 samples: just under 2 s at 48 kHz
    CHECK_FALSE (w.quietFor (2.0, 48000.0));
    w.look (10, 512);
    CHECK (w.quietFor (2.0, 48000.0));
    w.look (11, 512); // it moved
    CHECK_FALSE (w.quietFor (2.0, 48000.0));
    w.forget ();
    w.look (11, 512);
    CHECK (w.quiet == 0);
}

TEST_CASE ("link: the scene, written and read behind its sequence number")
{
    const std::shared_ptr<Link> link = testLink ("scene");
    auto local = std::make_unique<Scene> ();
    local->number = 7;
    local->stepMicros = 120.5;
    local->stepMicrosMean = 110.0;
    local->parts = 3;
    local->tapSlot = 5;
    local->detector = 2;
    local->evidence = 0.25f;
    local->added = 0.125f;
    for (int b = 0; b < kBands; ++b)
    {
        local->addedBand[b] = 0.01f * static_cast<float> (b);
        local->movement[b] = 0.5f * static_cast<float> (b);
    }
    for (uint32_t i = 0; i < 3; ++i)
    {
        local->part[i] = ScenePart {};
        local->part[i].slot = i;
        local->part[i].z = -3.0f * static_cast<float> (i);
    }
    const uint32_t t0 = sceneMicros ();
    writeScene (link->scene (), *local, t0);
    CHECK (link->scene ().seq.load () == 2);

    auto out = std::make_unique<Scene> ();
    REQUIRE (readScene (link->scene (), *out));
    CHECK (out->number == 7);
    CHECK (out->stepMicros == 120.5);
    CHECK (out->parts == 3);
    CHECK (out->writtenMicros == t0);
    CHECK (out->part[2].slot == 2);
    CHECK (out->part[2].z == -6.0f);
    CHECK (out->tapSlot == 5u);
    CHECK (out->detector == 2u);
    CHECK (out->evidence == 0.25f);
    CHECK (out->added == 0.125f);
    CHECK (out->addedBand[kBands - 1] == 0.01f * static_cast<float> (kBands - 1));
    CHECK (out->movement[kBands - 1] == 0.5f * static_cast<float> (kBands - 1));

    // being written (the sequence number odd): never read
    link->scene ().seq.store (3);
    CHECK_FALSE (readScene (link->scene (), *out, 10));
    link->scene ().seq.store (4);
    CHECK (readScene (link->scene (), *out));

    // the time of writing: a difference of two readings, also across the 32 bits' wrap
    const uint32_t t1 = sceneMicros ();
    CHECK (t1 - t0 < 1000000u); // under a second has passed
    CHECK (static_cast<uint32_t> (5u - 0xFFFFFFFBu) == 10u);
}

TEST_CASE ("link: names, cut at a character's edge")
{
    char out[kNameBytes];
    putName (out, std::string ("Kick"));
    CHECK (std::string (out) == "Kick");

    const std::string latin (200, 'x');
    putName (out, latin);
    CHECK (std::strlen (out) == kNameBytes - 1);

    // "Dan bau " in Vietnamese, with its marks, is 13 bytes in UTF-8 (three of its letters two or
    // three bytes each): repeated past 95 bytes
    std::string viet;
    while (viet.size () < 120)
        viet += "\xC4\x90\xC3\xA0n b\xE1\xBA\xA7u ";
    for (size_t cut = 90; cut <= 120; ++cut)
    {
        putName (out, viet.data (), cut);
        const size_t n = std::strlen (out);
        CHECK (n <= kNameBytes - 1);
        CHECK (std::memcmp (out, viet.data (), n) == 0);
        if (n < cut)
            CHECK ((static_cast<unsigned char> (viet[n]) & 0xC0) != 0x80); // ended before a whole character
    }

    const char16_t dan[] = {0x0110, 0x00E0, u'n', u' ', u'b', 0x1EA7, u'u', 0};
    CHECK (utf8Of (dan) == "\xC4\x90\xC3\xA0n b\xE1\xBA\xA7u");
    const char16_t guitar[] = {0xD83C, 0xDFB8, 0}; // U+1F3B8, a pair of surrogates
    CHECK (utf8Of (guitar) == "\xF0\x9F\x8E\xB8");
    const char16_t lone[] = {u'a', 0xD800, u'b', 0};
    CHECK (utf8Of (lone) == "a\xEF\xBF\xBD" "b");
}

TEST_CASE ("link: what the host says and what the user set")
{
    const std::shared_ptr<Link> link = testLink ("labels");
    Instance n;
    const int i = link->claimNode (n.token, n.id);
    REQUIRE (i >= 1);
    const uint32_t slot = static_cast<uint32_t> (i);
    const uint64_t seq0 = link->header ().labelsSeq.load ();

    HostLabels h {};
    h.flags = kHostName | kHostColour | kHostIndex;
    h.colour = 0xFFDC2828u;
    h.index = 3;
    putName (h.name, std::string ("Bass \xC4\x90\xC3\xA0n b\xE1\xBA\xA7u"));
    writeHostLabels (*link, slot, h);
    HostLabels hr;
    REQUIRE (readHostLabels (*link, slot, hr));
    CHECK (std::memcmp (&h, &hr, sizeof (h)) == 0);

    PartSettings p {};
    p.flags = kSetName | kSetRole;
    p.role = kRoleBus;
    putName (p.name, std::string ("Drum bus"));
    REQUIRE (writeSettings (*link, slot, p));
    PartSettings pr;
    REQUIRE (readSettings (*link, slot, pr));
    CHECK (std::memcmp (&p, &pr, sizeof (p)) == 0);
    CHECK (link->header ().labelsSeq.load () == seq0 + 2);

    // a writer that never finished (its process gone halfway): the next one gives up, writes nothing
    link->slot (slot).settingsSeq.fetch_add (1);
    PartSettings other {};
    other.flags = kSetHidden;
    CHECK_FALSE (writeSettings (*link, slot, other, 50));
    CHECK_FALSE (readSettings (*link, slot, pr, 10));
    link->slot (slot).settingsSeq.fetch_add (1);

    // given back and taken again: nothing of the last owner's labels is left
    link->release (i, n.token);
    Instance m;
    REQUIRE (link->claimNode (m.token, m.id) == i);
    REQUIRE (readHostLabels (*link, slot, hr));
    REQUIRE (readSettings (*link, slot, pr));
    CHECK (hr.flags == 0);
    CHECK (hr.name[0] == 0);
    CHECK (pr.flags == 0);
    CHECK (pr.name[0] == 0);
}

TEST_CASE ("link: the measurer writes through a slot what it writes anywhere")
{
    const std::shared_ptr<Link> link = testLink ("measure");
    Instance n;
    REQUIRE (link->claimNode (n.token, n.id) == 1);
    Slot& slot = link->slot (1);
    SlotWriter writer;
    writer.bind (&slot);

    const std::vector<float> l = Test::noise (21, 0.4, 20000), r = Test::noise (22, 0.3, 20000);
    Measurer m;
    REQUIRE (m.prepare (48000.0));
    Test::KeepAll kept;
    Test::feed (m, kept, l, r, 512);
    REQUIRE (m.prepare (48000.0));
    Test::feed (m, writer, l, r, 512);

    REQUIRE (slot.hopCount.load () == kept.hops.size ());
    REQUIRE (slot.frameCount.load () == kept.frames.size ());
    HopRecord hop {};
    for (uint64_t i = 0; i < kept.hops.size (); ++i)
    {
        REQUIRE (readHop (slot, i, hop) == ReadResult::ok);
        CHECK (std::memcmp (&hop, &kept.hops[i], sizeof (HopRecord)) == 0);
    }
    auto frame = std::make_unique<FrameRecord> ();
    for (uint64_t i = 0; i < kept.frames.size (); ++i)
    {
        REQUIRE (readFrame (slot, i, *frame) == ReadResult::ok);
        CHECK (std::memcmp (frame.get (), &kept.frames[i], sizeof (FrameRecord)) == 0);
    }
}

TEST_CASE ("os: a sleep to a moment ends after it, and at once for a moment gone")
{
    using Clock = std::chrono::steady_clock;
    Os::Sleeper sleeper;
#if defined(_WIN32)
    CHECK (sleeper.precise ()); // the high-resolution waitable timer: Windows 10 1803 and later
#endif
    const auto t0 = Clock::now ();
    sleeper.until (t0 - std::chrono::milliseconds (5));
    CHECK (Clock::now () - t0 < std::chrono::milliseconds (50));
    for (int i = 0; i < 5; ++i)
    {
        const auto moment = Clock::now () + std::chrono::milliseconds (7);
        sleeper.until (moment);
        CHECK (Clock::now () >= moment);
    }
}

TEST_CASE ("os: a thread lowers its own priority")
{
    bool lowered = false;
    std::thread t ([&] { lowered = Os::lowerThisThread (); });
    t.join ();
#if defined(_WIN32)
    CHECK (lowered);
#endif
}

TEST_CASE ("link: a record is used only within what the measuring makes, every value a number")
{
    Measurer m;
    REQUIRE (m.prepare (48000.0));
    Test::KeepAll keep;
    Test::feed (m, keep, Test::noise (5, 0.3, 48000), Test::noise (6, 0.3, 48000), 512);
    REQUIRE (keep.hops.size () > 10);
    REQUIRE (keep.frames.size () > 4);
    for (const HopRecord& h : keep.hops)
        CHECK (usable (h));
    for (const FrameRecord& f : keep.frames)
        CHECK (usable (f));

    const float nan = std::numeric_limits<float>::quiet_NaN (), inf = std::numeric_limits<float>::infinity ();
    auto frameWith = [&] (auto change) {
        auto f = std::make_unique<FrameRecord> (keep.frames[3]);
        change (*f);
        return usable (*f);
    };
    REQUIRE (keep.frames[3].binCount < static_cast<uint32_t> (kMaxSentBins));
    CHECK_FALSE (frameWith ([&] (FrameRecord& f) { f.bins[3][1] = nan; }));
    CHECK_FALSE (frameWith ([&] (FrameRecord& f) { f.bins[f.binCount - 1][3] = -inf; }));
    CHECK_FALSE (frameWith ([&] (FrameRecord& f) { f.bins[0][0] = 2.0e12f; }));
    CHECK (frameWith ([&] (FrameRecord& f) { f.bins[f.binCount][0] = nan; })); // past the bins sent: not read
    CHECK_FALSE (frameWith ([&] (FrameRecord& f) { f.bands[2].kC = static_cast<double> (nan); }));
    CHECK_FALSE (frameWith ([&] (FrameRecord& f) { f.bands[7].pL = 1.0e40; }));
    CHECK_FALSE (frameWith ([&] (FrameRecord& f) { f.binCount = 0; }));
    CHECK_FALSE (frameWith ([&] (FrameRecord& f) { f.binCount = kMaxSentBins + 1; }));
    CHECK_FALSE (frameWith ([&] (FrameRecord& f) { f.size = 3000; }));
    CHECK_FALSE (frameWith ([&] (FrameRecord& f) { f.size = 1024; }));
    CHECK_FALSE (frameWith ([&] (FrameRecord& f) { f.binStep = 1; }));
    CHECK_FALSE (frameWith ([&] (FrameRecord& f) { f.firstBin = f.size / 2 - 2 * f.binCount + 4; })); // its last bin past the middle
    CHECK_FALSE (frameWith ([&] (FrameRecord& f) { f.firstBin = (f.flags & kFlagOtherHalf) ? 1u : 0u; }));
    CHECK_FALSE (frameWith ([&] (FrameRecord& f) { f.sampleRate = static_cast<double> (nan); }));
    CHECK_FALSE (frameWith ([&] (FrameRecord& f) { f.sampleRate = 0.0; }));
    CHECK_FALSE (frameWith ([&] (FrameRecord& f) { f.running = -1; }));
    CHECK_FALSE (frameWith ([&] (FrameRecord& f) { f.position = INT64_MAX; }));

    auto hopWith = [&] (auto change) {
        HopRecord h = keep.hops[5];
        change (h);
        return usable (h);
    };
    CHECK_FALSE (hopWith ([&] (HopRecord& h) { h.sumLL = static_cast<double> (nan); }));
    CHECK_FALSE (hopWith ([&] (HopRecord& h) { h.sumLR = static_cast<double> (inf); }));
    CHECK_FALSE (hopWith ([&] (HopRecord& h) { h.sumRR = -1.0; }));
    CHECK_FALSE (hopWith ([&] (HopRecord& h) { h.frames = 0; }));
    CHECK_FALSE (hopWith ([&] (HopRecord& h) { h.peakL = nan; }));
    CHECK_FALSE (hopWith ([&] (HopRecord& h) { h.sampleRate = 0.0; }));

    // the check of the values themselves, four and eight at a time and one by one
    std::vector<float> v (37, 0.5f);
    for (size_t i = 0; i < v.size (); ++i)
    {
        CAPTURE (i);
        CHECK (numbersWithin (v.data (), v.size (), 1.0f));
        v[i] = nan;
        CHECK_FALSE (numbersWithin (v.data (), v.size (), 1.0f));
        v[i] = 1.5f;
        CHECK_FALSE (numbersWithin (v.data (), v.size (), 1.0f));
        v[i] = -1.0f;
        CHECK (numbersWithin (v.data (), v.size (), 1.0f));
        v[i] = 0.5f;
    }
}
