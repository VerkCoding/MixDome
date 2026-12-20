// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "link.h"

#include "labels.h"
#include "slot_io.h"

#include <chrono>
#include <cstring>
#include <mutex>
#include <random>
#include <thread>

namespace MixDome {

Link::~Link ()
{
    Os::closeShared (memory_);
}

std::string Link::nameFor (uint32_t dawPid)
{
    return "Local\\MixDome-" + std::to_string (kLinkLayout) + "-" + std::to_string (dawPid);
}

// Fills the header in, once, whoever comes first; everyone else waits for it and checks it.
bool Link::prepare (std::string* error)
{
    if (memory_.size < kLinkBytes)
    {
        if (error)
            *error = "the shared memory is smaller than this build's layout";
        return false;
    }
    LinkHeader& h = *static_cast<LinkHeader*> (memory_.data);
    uint64_t fresh = 0;
    if (h.magic.compare_exchange_strong (fresh, kLinkBeingMade))
    {
        h.layout = kLinkLayout;
        h.headerBytes = kLinkPage;
        h.slotBytes = kSlotBytes;
        h.slotCount = kSlotCount;
        h.hopCells = kHopCells;
        h.frameCells = kFrameCells;
        h.hopRecordBytes = sizeof (HopRecord);
        h.frameRecordBytes = sizeof (FrameRecord);
        h.dawPid = Os::dawProcessId ();
        h.reserved = 0;
        h.magic.store (kLinkMagic, std::memory_order_release);
    }
    for (int waited = 0; h.magic.load (std::memory_order_acquire) != kLinkMagic; ++waited)
    {
        if (waited > 2000)
        {
            if (error)
                *error = "the shared memory's header was never finished";
            return false;
        }
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    }
    if (h.layout != kLinkLayout || h.headerBytes != kLinkPage || h.slotBytes != kSlotBytes || h.slotCount != kSlotCount ||
        h.hopCells != kHopCells || h.frameCells != kFrameCells || h.hopRecordBytes != sizeof (HopRecord) ||
        h.frameRecordBytes != sizeof (FrameRecord))
    {
        if (error)
            *error = "the shared memory has another layout than this build";
        return false;
    }
    return true;
}

std::shared_ptr<Link> Link::open (const std::string& name, bool create, std::string* error)
{
    std::shared_ptr<Link> link (new Link);
    if (!Os::openShared (name, create ? kLinkBytes : 0, create, link->memory_, error))
        return nullptr;
    if (!link->prepare (error))
        return nullptr;
    return link;
}

std::shared_ptr<Link> Link::forThisDaw (std::string* error)
{
    static std::mutex guard;
    static std::weak_ptr<Link> shared;
    const std::lock_guard<std::mutex> lock (guard);
    if (std::shared_ptr<Link> have = shared.lock ())
        return have;
    std::shared_ptr<Link> link = open (nameFor (Os::dawProcessId ()), true, error);
    shared = link;
    return link;
}

int Link::take (uint32_t index, uint64_t token, const uint8_t id[16], SlotKind kind, bool onlyIfFree) noexcept
{
    Slot& s = slot (index);
    uint64_t owner = s.owner.load (std::memory_order_acquire);
    if (owner != 0)
    {
        if (onlyIfFree)
            return -1;
        // an owner in this very process is alive by definition
        const uint32_t pid = s.pid.load (std::memory_order_acquire);
        if (pid == Os::currentProcessId () || Os::processAlive (pid, s.processStart.load (std::memory_order_acquire)))
            return -1;
        // A claimer that has just won the owner word writes its process ID next: if it changed
        // while the process was looked at, the slot is being claimed (a race remains, narrowed
        // to a claimer held up between those two writes for longer than a look)
        if (s.pid.load (std::memory_order_acquire) != pid)
            return -1;
    }
    return adopt (index, owner, token, id, kind);
}

// The claim itself: the owner word from `from` (0 for a free slot) to the token, then the slot
// made new for its owner.
int Link::adopt (uint32_t index, uint64_t from, uint64_t token, const uint8_t id[16], SlotKind kind) noexcept
{
    Slot& s = slot (index);
    const uint32_t me = Os::currentProcessId ();
    const uint64_t began = Os::processStart (me);
    if (!s.owner.compare_exchange_strong (from, token))
        return -1;
    active_[index].store (0, std::memory_order_release); // a new owner starts inactive

    // Ours: say at once whose process it is, so that nobody takes it for a dead owner's.
    s.pid.store (me, std::memory_order_release);
    s.processStart.store (began, std::memory_order_release);
    // Readers pass over it until its kind is set again, last.
    s.kind.store (kSlotNone, std::memory_order_release);
    s.generation.fetch_add (1, std::memory_order_acq_rel);
    s.heartbeat.store (0, std::memory_order_relaxed);
    s.hopCount.store (0, std::memory_order_relaxed);
    s.frameCount.store (0, std::memory_order_relaxed);
    s.sound.store (0, std::memory_order_relaxed);
    // every page of the records is written now, so that the audio thread meets no fresh page
    for (HopCell& c : s.hops)
    {
        c.seq.store (0, std::memory_order_relaxed);
        std::memset (&c.record, 0, sizeof (HopRecord));
    }
    for (FrameCell& c : s.frames)
    {
        c.seq.store (0, std::memory_order_relaxed);
        std::memset (&c.record, 0, sizeof (FrameRecord));
    }
    writeConfig (s, ConfigBlock {});
    // no labels from the slot's last owner (and no writer of theirs left halfway: the sequence
    // numbers are made even again)
    const uint64_t hs = (s.hostSeq.load (std::memory_order_relaxed) + 2) & ~uint64_t (1);
    s.hostSeq.store (hs + 1, std::memory_order_relaxed);
    std::atomic_thread_fence (std::memory_order_release);
    std::memset (&s.host, 0, sizeof (HostLabels));
    s.hostSeq.store (hs + 2, std::memory_order_release);
    const uint64_t ss = (s.settingsSeq.load (std::memory_order_relaxed) + 2) & ~uint64_t (1);
    s.settingsSeq.store (ss + 1, std::memory_order_relaxed);
    std::atomic_thread_fence (std::memory_order_release);
    std::memset (&s.settings, 0, sizeof (PartSettings));
    s.settingsSeq.store (ss + 2, std::memory_order_release);
    headerMut ().labelsSeq.fetch_add (1, std::memory_order_acq_rel);
    setId (static_cast<int> (index), id);
    s.kind.store (kind, std::memory_order_release);
    return static_cast<int> (index);
}

int Link::claimStage (uint64_t token, const uint8_t id[16]) noexcept
{
    return take (0, token, id, kSlotStage, false);
}

int Link::claimNode (uint64_t token, const uint8_t id[16], SlotKind kind) noexcept
{
    // First a slot whose owner's process has gone (a helper process that died, DESIGN 5.1): the
    // next instances take the dead ones' places (without this, with REAPER's separate process killed, the
    // Nodes added again took new slots while the dead ones stayed). Owners in this process are
    // alive by definition; the other processes found alive are remembered for this claim, so
    // that the Nodes of one helper process cost one look between them.
    const uint32_t me = Os::currentProcessId ();
    struct Seen
    {
        uint32_t pid;
        uint64_t start;
    };
    Seen alive[8] = {};
    int known = 0;
    for (uint32_t i = 1; i < kSlotCount; ++i)
    {
        const Slot& s = slot (i);
        if (s.owner.load (std::memory_order_acquire) == 0)
            continue;
        const uint32_t pid = s.pid.load (std::memory_order_acquire);
        const uint64_t start = s.processStart.load (std::memory_order_acquire);
        if (pid == me)
            continue;
        bool seen = false;
        for (int k = 0; k < known && !seen; ++k)
            seen = alive[k].pid == pid && alive[k].start == start;
        if (seen)
            continue;
        if (Os::processAlive (pid, start))
        {
            if (known < 8)
                alive[known++] = Seen {pid, start};
            continue;
        }
        const int got = take (i, token, id, kind, false);
        if (got >= 0)
            return got;
    }
    // then the lowest free slot
    for (uint32_t i = 1; i < kSlotCount; ++i)
        if (slot (i).owner.load (std::memory_order_relaxed) == 0)
        {
            const int got = take (i, token, id, kind, true);
            if (got >= 0)
                return got;
        }
    return -1;
}

void Link::release (int index, uint64_t token) noexcept
{
    if (index < 0 || index >= static_cast<int> (kSlotCount) || token == 0)
        return;
    Slot& s = slot (static_cast<uint32_t> (index));
    if (s.owner.load (std::memory_order_acquire) != token)
        return;
    uint64_t wasActive = token;
    active_[index].compare_exchange_strong (wasActive, 0);
    s.kind.store (kSlotNone, std::memory_order_release);
    uint64_t mine = token;
    s.owner.compare_exchange_strong (mine, 0);
}

bool Link::owns (int index, uint64_t token) const noexcept
{
    return index >= 0 && index < static_cast<int> (kSlotCount) && token != 0 &&
           slot (static_cast<uint32_t> (index)).owner.load (std::memory_order_acquire) == token;
}

void Link::setActive (int index, uint64_t token, bool active) noexcept
{
    if (index < 0 || index >= static_cast<int> (kSlotCount) || token == 0)
        return;
    const std::lock_guard<std::mutex> lock (activity_);
    if (slot (static_cast<uint32_t> (index)).owner.load (std::memory_order_acquire) != token)
        return;
    active_[index].store (active ? token : 0, std::memory_order_release);
}

// Owned by an instance of this process that is not active (made inactive, or not yet active).
// Called with activity_ held.
bool Link::idleHere (uint32_t index) const noexcept
{
    const Slot& s = slot (index);
    const uint64_t owner = s.owner.load (std::memory_order_acquire);
    return owner != 0 && s.kind.load (std::memory_order_acquire) != kSlotNone &&
           s.pid.load (std::memory_order_acquire) == Os::currentProcessId () &&
           active_[index].load (std::memory_order_acquire) != owner;
}

// Called with activity_ held.
int Link::takeOverIdle (uint32_t index, uint64_t token, const uint8_t id[16], SlotKind kind) noexcept
{
    if (!idleHere (index))
        return -1;
    const uint64_t from = slot (index).owner.load (std::memory_order_acquire);
    if (from == token)
        return -1;
    // the same part's: what the host said of the track and what the user set go on
    HostLabels labels {};
    PartSettings settings {};
    const bool haveLabels = readHostLabels (*this, index, labels);
    const bool haveSettings = readSettings (*this, index, settings);
    const int got = adopt (index, from, token, id, kind);
    if (got < 0)
        return -1;
    if (haveLabels)
        writeHostLabels (*this, index, labels);
    if (haveSettings)
        writeSettings (*this, index, settings);
    return got;
}

int Link::takeOverStage (uint64_t token, const uint8_t id[16]) noexcept
{
    const std::lock_guard<std::mutex> lock (activity_);
    if (slot (0).kind.load (std::memory_order_acquire) != kSlotStage)
        return -1;
    return takeOverIdle (0, token, id, kSlotStage);
}

int Link::takeOverNode (uint64_t token, const uint8_t id[16], SlotKind kind) noexcept
{
    const std::lock_guard<std::mutex> lock (activity_);
    for (uint32_t i = 1; i < kSlotCount; ++i)
    {
        const Slot& s = slot (i);
        const uint64_t owner = s.owner.load (std::memory_order_acquire);
        if (owner == 0 || owner == token || s.kind.load (std::memory_order_acquire) != static_cast<uint32_t> (kind))
            continue;
        uint8_t other[16];
        if (readId (s, other) && std::memcmp (other, id, 16) == 0)
            return takeOverIdle (i, token, id, kind);
    }
    return -1;
}

int Link::slotWithId (const uint8_t id[16]) const noexcept
{
    for (uint32_t i = 0; i < kSlotCount; ++i)
    {
        const Slot& s = slot (i);
        if (s.owner.load (std::memory_order_acquire) == 0 || s.kind.load (std::memory_order_acquire) == kSlotNone)
            continue;
        uint8_t other[16];
        if (readId (s, other) && std::memcmp (other, id, 16) == 0)
            return static_cast<int> (i);
    }
    return -1;
}

void Link::setId (int index, const uint8_t id[16]) noexcept
{
    Slot& s = slot (static_cast<uint32_t> (index));
    const uint64_t seq = s.idSeq.load (std::memory_order_relaxed);
    s.idSeq.store (seq + 1, std::memory_order_relaxed);
    std::atomic_thread_fence (std::memory_order_release);
    std::memcpy (s.id, id, 16);
    s.idSeq.store (seq + 2, std::memory_order_release);
}

bool Link::idHeldByAnother (int index, const uint8_t id[16]) const noexcept
{
    for (uint32_t i = 0; i < kSlotCount; ++i)
    {
        if (static_cast<int> (i) == index)
            continue;
        const Slot& s = slot (i);
        if (s.owner.load (std::memory_order_acquire) == 0 || s.kind.load (std::memory_order_acquire) == kSlotNone)
            continue;
        uint8_t other[16];
        if (readId (s, other) && std::memcmp (other, id, 16) == 0)
            return true;
    }
    return false;
}

uint64_t Link::newToken ()
{
    std::random_device device;
    uint64_t token = 0;
    while (token == 0)
        token = (static_cast<uint64_t> (device ()) << 32) | device ();
    return token;
}

void Link::newId (uint8_t id[16])
{
    std::random_device device;
    for (int i = 0; i < 16; i += 4)
    {
        const uint32_t v = device ();
        std::memcpy (id + i, &v, 4);
    }
}

} // namespace MixDome
