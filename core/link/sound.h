// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// An instance's sound: the last seconds of what passed through it, in a piece of shared memory
// of its own, with each block's place on the host's timeline and its moment (DESIGN.md section
// 5.7). The instance writes it on its audio thread and never waits; a background thread,
// perhaps in another process, reads it when it can, and finds out when it came too late.
//
// The memory is made for the sample rate (about 2.7 s at 44.1 and 48 kHz), not at a size
// fixed for every slot, and the slot only holds its key (Slot::sound). A change of anything in
// SoundHeader or SoundBlock is a new kSoundLayout, and so a new name for the memory.

#pragma once

#include "layout.h"
#include "os.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace MixDome {

inline constexpr uint64_t kSoundMagic = 0x444E554F5344584Dull; // "MXDSOUND"
inline constexpr uint32_t kSoundLayout = 2;
inline constexpr double kSoundSeconds = 2.0;        // held at least, at any rate
inline constexpr uint32_t kSoundMaxFrames = 1u << 22; // more than a rate of 2 MHz would ask for

enum SoundFlags : uint32_t
{
    kSoundPlaying = 1u << 0,  // the host's transport was running: position is project time
    kSoundOffline = 1u << 1,  // offline rendering
    kSoundBypassed = 1u << 2, // the plug-in's bypass was on
    kSoundMono = 1u << 3,     // a mono bus: left = right
    kSoundFresh = 1u << 4,    // the first after a stop of the copying: what came before does not run on into it
    kSoundSilent = 1u << 5,   // silence: its frames are counted and not written, and read as zeros
};

// One block of the host's, or a part of a long one.
struct SoundBlock
{
    uint64_t start;    // frames written before it since the memory was made
    int64_t position;  // the host's project time of its first sample (0 when the host gave none)
    int64_t nanos;     // when it was written: soundNanos ()
    uint32_t frames;
    uint32_t flags;    // SoundFlags
};

struct SoundHeader
{
    std::atomic<uint64_t> magic; // set last
    uint32_t layout;
    uint32_t frames;     // the ring's length in frames: a power of two
    uint32_t blocks;     // the ring's length in blocks: a power of two
    uint32_t reserved;
    double sampleRate;
    // Frames and blocks written, raised after they are there; and claimed, raised before: while a
    // claim is more than a ring past something, that thing is being written over, or was.
    std::atomic<uint64_t> written;
    std::atomic<uint64_t> writtenBlocks;
    std::atomic<uint64_t> claimed;
    std::atomic<uint64_t> claimedBlocks;
};

static_assert (sizeof (SoundBlock) == 32 && sizeof (SoundHeader) == 64, "the sound's memory has no padding");

inline constexpr size_t kSoundBlocksAt = kLinkPage; // the blocks, then the frames: left, right, as float

// The ring for a sample rate: the power of two that holds kSoundSeconds, 0 for an unusable rate.
uint32_t soundFramesFor (double sampleRate) noexcept;
// A block for every 32 frames: hosts with shorter ones keep less than the whole ring's blocks.
constexpr uint32_t soundBlocksFor (uint32_t frames) noexcept { return frames / 32; }
constexpr size_t soundBytes (uint32_t frames, uint32_t blocks) noexcept
{
    return kSoundBlocksAt + static_cast<size_t> (blocks) * sizeof (SoundBlock) + static_cast<size_t> (frames) * 2 * sizeof (float);
}

// The steady clock, nanoseconds: the same in every process of the computer. On Windows the
// performance counter, read without entering the system.
int64_t soundNanos () noexcept;

// The writing end: one instance's. make () and close () take and give back memory and are not for
// the audio thread; add () allocates nothing, takes no lock and waits for nobody.
class SoundWriter
{
public:
    SoundWriter () = default;
    ~SoundWriter () { close (); }
    SoundWriter (const SoundWriter&) = delete;
    SoundWriter& operator= (const SoundWriter&) = delete;

    // The memory for that rate, every page of it written once here so that the audio thread
    // meets no fresh one. Already made for that rate, it is kept, with the sound in it. False
    // (and no memory) when the rate is unusable or there is no memory to be had.
    bool make (double sampleRate, std::string* error = nullptr);
    void close () noexcept;

    bool made () const noexcept { return header_ != nullptr; }
    uint64_t key () const noexcept { return key_; } // what a reader opens it by; 0: none

    // The next block is the first after a stop.
    void fresh () noexcept { fresh_ = true; }

    // With kSoundSilent in flags the sound is not looked at.
    // right may equal left (a mono bus). Values are copied as they come, NaN and infinity too:
    // the reader's to check. n <= 0 does nothing. now: when it is written (0: soundNanos ()).
    void add (const float* left, const float* right, int32_t n, int64_t position, uint32_t flags, int64_t now = 0) noexcept;
    void add (const double* left, const double* right, int32_t n, int64_t position, uint32_t flags, int64_t now = 0) noexcept;

private:
    template <typename Sample>
    void copy (const Sample* left, const Sample* right, int32_t n, int64_t position, uint32_t flags, int64_t now) noexcept;

    Os::SharedMemory memory_;
    SoundHeader* header_ = nullptr;
    SoundBlock* blocks_ = nullptr;
    float* sound_ = nullptr;
    uint64_t key_ = 0;
    uint32_t frameMask_ = 0, blockMask_ = 0;
    uint64_t written_ = 0, writtenBlocks_ = 0; // this end's own counts: never read back
    bool fresh_ = true;
};

// The reading end, for a background thread; one thread's. It never writes to the memory, and checks
// what it finds there before it uses it, since another process may have written it.
class SoundReader
{
public:
    SoundReader () = default;
    ~SoundReader () { close (); }
    SoundReader (const SoundReader&) = delete;
    SoundReader& operator= (const SoundReader&) = delete;

    // The sound with that key (Slot::sound); reading starts with what is written from now on.
    bool open (uint64_t key, std::string* error = nullptr);
    void close () noexcept;

    uint64_t key () const noexcept { return key_; } // 0: none open
    double sampleRate () const noexcept { return sampleRate_; }
    uint32_t ringFrames () const noexcept { return frames_; }

    // What was written since the last call, put in place of what the vectors held: the blocks,
    // and their sound one after the other, left and right by turns. The blocks follow each other
    // without a hole in start. Returns how many frames were lost just before the first of them:
    // written over before they could be read (with no block returned, 0: the loss comes with the
    // next). Sound on the two sides of a loss is never to be joined.
    uint64_t take (std::vector<SoundBlock>& blocks, std::vector<float>& sound);

private:
    Os::SharedMemory memory_;
    const SoundHeader* header_ = nullptr;
    const SoundBlock* ring_ = nullptr;
    const float* sound_ = nullptr;
    uint64_t key_ = 0;
    double sampleRate_ = 0.0;
    uint32_t frames_ = 0, blocks_ = 0; // checked at open, never read again from the memory
    uint64_t next_ = 0, nextBlock_ = 0;
    bool begun_ = false; // next_ is known: the end of a block taken
};

} // namespace MixDome
