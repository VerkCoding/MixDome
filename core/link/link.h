// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The link: the memory of layout.h, found or made for a DAW session, and the taking and
// giving back of slots. Nothing here is for an audio thread: an instance attaches and claims
// when it is created (and, when it is made active, may take its slot over from an instance of
// its own process that is not), and on the audio thread only writes its slot
// (slot_io.h).

#pragma once

#include "layout.h"
#include "os.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

namespace MixDome {

class Link
{
public:
    ~Link ();
    Link (const Link&) = delete;
    Link& operator= (const Link&) = delete;

    // The name of the link of the DAW with that process ID.
    static std::string nameFor (uint32_t dawPid);

    // The link of the DAW this code runs in: one attachment for the whole process, shared by
    // every instance. Null, with a reason in error, when it cannot be had.
    static std::shared_ptr<Link> forThisDaw (std::string* error = nullptr);

    // A link by name: made if absent and create is true. For tests and tools.
    static std::shared_ptr<Link> open (const std::string& name, bool create, std::string* error = nullptr);

    const LinkHeader& header () const noexcept { return *static_cast<const LinkHeader*> (memory_.data); }
    LinkHeader& headerMut () noexcept { return *static_cast<LinkHeader*> (memory_.data); } // its counters (labels.h)
    Slot& slot (uint32_t index) noexcept
    {
        return *reinterpret_cast<Slot*> (static_cast<uint8_t*> (memory_.data) + kLinkPage + static_cast<size_t> (index) * kSlotBytes);
    }
    const Slot& slot (uint32_t index) const noexcept { return const_cast<Link*> (this)->slot (index); }
    Scene& scene () noexcept { return *reinterpret_cast<Scene*> (static_cast<uint8_t*> (memory_.data) + kSceneAt); }
    const Scene& scene () const noexcept { return const_cast<Link*> (this)->scene (); }
    Viewer& viewer () noexcept { return *reinterpret_cast<Viewer*> (static_cast<uint8_t*> (memory_.data) + kViewerAt); }
    const Viewer& viewer () const noexcept { return const_cast<Link*> (this)->viewer (); }

    // Takes the Stage's slot (index 0), or a Node's slot (or a Bus First's or Bus Last's: they live
    // among the Nodes'), for the instance with that token
    // (never 0) and identity. A slot is free when it has no owner, or when its owner's
    // process no longer runs; a Node takes a dead owner's slot first, then the lowest free one.
    // Returns the slot's index, or -1: the Stage's slot is taken by a living Stage,
    // or every Node slot is in use.
    int claimStage (uint64_t token, const uint8_t id[16]) noexcept;
    int claimNode (uint64_t token, const uint8_t id[16], SlotKind kind = kSlotNode) noexcept;

    // Gives a slot back, if that token still owns it.
    void release (int index, uint64_t token) noexcept;

    // The instance's identity, changed after the claim (its saved state was loaded).
    void setId (int index, const uint8_t id[16]) noexcept;

    // True when another live slot (not this one) carries that identity: a copied track.
    bool idHeldByAnother (int index, const uint8_t id[16]) const noexcept;

    // The live slot carrying that identity, or -1.
    int slotWithId (const uint8_t id[16]) const noexcept;

    // Whether the instance with that token owns the slot now.
    bool owns (int index, uint64_t token) const noexcept;

    // Which instances are active (VST3's setActive): kept for this process alone, never in the
    // shared memory, since only an instance of the same process may take a slot over.
    // A slot's owner says when it is made active or inactive; a new owner starts inactive.
    void setActive (int index, uint64_t token, bool active) noexcept;

    // For an instance being made active (Fender Studio Pro keeps a song's plug-ins
    // twice and makes the two sets active by turns): the Stage's slot, or the slot of that kind carrying
    // that identity, when its owner is an instance of this process that is not active, taken
    // over for the instance with that token as a fresh claim (a new generation, nothing of the
    // last owner's records), with that identity. What the host said of the track and what the
    // user set stay: the slot is the same part's. -1 when there is no such slot, or its owner is
    // active, or of another process.
    int takeOverStage (uint64_t token, const uint8_t id[16]) noexcept;
    int takeOverNode (uint64_t token, const uint8_t id[16], SlotKind kind = kSlotNode) noexcept;

    static uint64_t newToken ();
    static void newId (uint8_t id[16]);

private:
    Link () = default;
    bool prepare (std::string* error);
    int take (uint32_t index, uint64_t token, const uint8_t id[16], SlotKind kind, bool onlyIfFree) noexcept;
    int adopt (uint32_t index, uint64_t from, uint64_t token, const uint8_t id[16], SlotKind kind) noexcept;
    bool idleHere (uint32_t index) const noexcept;
    int takeOverIdle (uint32_t index, uint64_t token, const uint8_t id[16], SlotKind kind) noexcept;

    Os::SharedMemory memory_;
    // the token of each slot's owner while that owner is active, 0 otherwise (this process's)
    std::atomic<uint64_t> active_[kSlotCount] {};
    std::mutex activity_;
};

} // namespace MixDome
