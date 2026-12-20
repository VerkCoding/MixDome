// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "sound.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <new>
#include <random>

namespace MixDome {

namespace {

std::string soundName (uint64_t key)
{
    static const char digits[] = "0123456789abcdef";
    std::string name = "Local\\MixDome-sound-" + std::to_string (kSoundLayout) + "-";
    for (int shift = 60; shift >= 0; shift -= 4)
        name += digits[(key >> shift) & 15];
    return name;
}

void say (std::string* error, const char* what)
{
    if (error)
        *error = what;
}

} // namespace

uint32_t soundFramesFor (double sampleRate) noexcept
{
    if (!std::isfinite (sampleRate) || sampleRate <= 0.0 || sampleRate * kSoundSeconds > static_cast<double> (kSoundMaxFrames))
        return 0;
    uint32_t frames = 1u << 12;
    while (static_cast<double> (frames) < sampleRate * kSoundSeconds)
        frames <<= 1;
    return frames;
}

int64_t soundNanos () noexcept
{
    using namespace std::chrono;
    return duration_cast<nanoseconds> (steady_clock::now ().time_since_epoch ()).count ();
}

bool SoundWriter::make (double sampleRate, std::string* error)
{
    fresh_ = true;
    if (header_ && header_->sampleRate == sampleRate)
        return true;
    close ();
    const uint32_t frames = soundFramesFor (sampleRate), blocks = soundBlocksFor (frames);
    if (frames == 0)
    {
        say (error, "no sound is kept at this sample rate");
        return false;
    }
    // A new key for each memory: what another rate left behind is never taken for this one's.
    std::random_device device;
    uint64_t key = 0;
    for (int tries = 0; tries < 8 && !memory_.created; ++tries)
    {
        Os::closeShared (memory_); // a key already in use (by chance, or not): another
        key = (static_cast<uint64_t> (device ()) << 32) | device ();
        if (key != 0 && !Os::openShared (soundName (key), soundBytes (frames, blocks), true, memory_, error))
            return false;
    }
    if (!memory_.created)
    {
        Os::closeShared (memory_);
        say (error, "no free name for the sound's memory");
        return false;
    }
    uint8_t* base = static_cast<uint8_t*> (memory_.data);
    std::memset (base, 0, soundBytes (frames, blocks));
    header_ = new (base) SoundHeader {};
    header_->layout = kSoundLayout;
    header_->frames = frames;
    header_->blocks = blocks;
    header_->sampleRate = sampleRate;
    blocks_ = reinterpret_cast<SoundBlock*> (base + kSoundBlocksAt);
    sound_ = reinterpret_cast<float*> (base + kSoundBlocksAt + static_cast<size_t> (blocks) * sizeof (SoundBlock));
    frameMask_ = frames - 1;
    blockMask_ = blocks - 1;
    written_ = writtenBlocks_ = 0;
    key_ = key;
    header_->magic.store (kSoundMagic, std::memory_order_release);
    return true;
}

void SoundWriter::close () noexcept
{
    header_ = nullptr;
    blocks_ = nullptr;
    sound_ = nullptr;
    key_ = 0;
    Os::closeShared (memory_); // a reader that has it open keeps it until it closes it
}

template <typename Sample>
void SoundWriter::copy (const Sample* left, const Sample* right, int32_t n, int64_t position, uint32_t flags, int64_t now) noexcept
{
    if (!header_ || n <= 0)
        return;
    if (now == 0)
        now = soundNanos ();
    const uint32_t most = (frameMask_ + 1) / 4; // a longer block goes in parts, so that a reader can keep up
    for (uint32_t done = 0, all = static_cast<uint32_t> (n); done < all;)
    {
        const uint32_t part = std::min (all - done, most);
        // said before it is done: a reader that sees any of the new sound sees the claim too
        header_->claimed.store (written_ + part, std::memory_order_relaxed);
        header_->claimedBlocks.store (writtenBlocks_ + 1, std::memory_order_relaxed);
        std::atomic_thread_fence (std::memory_order_release);

        const uint32_t at = static_cast<uint32_t> (written_) & frameMask_;
        const uint32_t before = std::min (part, frameMask_ + 1 - at); // up to the ring's end
        const auto put = [] (float* to, const Sample* l, const Sample* r, uint32_t count) {
            for (uint32_t i = 0; i < count; ++i)
            {
                to[2 * i] = static_cast<float> (l[i]);
                to[2 * i + 1] = static_cast<float> (r[i]);
            }
        };
        if (!(flags & kSoundSilent))
        {
            put (sound_ + 2 * static_cast<size_t> (at), left + done, right + done, before);
            put (sound_, left + done + before, right + done + before, part - before);
        }

        SoundBlock& block = blocks_[static_cast<uint32_t> (writtenBlocks_) & blockMask_];
        block.start = written_;
        block.position = position + ((flags & kSoundPlaying) ? static_cast<int64_t> (done) : 0);
        block.nanos = now;
        block.frames = part;
        block.flags = flags | (fresh_ ? static_cast<uint32_t> (kSoundFresh) : 0u);
        fresh_ = false;

        written_ += part;
        ++writtenBlocks_;
        header_->written.store (written_, std::memory_order_release);
        header_->writtenBlocks.store (writtenBlocks_, std::memory_order_release);
        done += part;
    }
}

void SoundWriter::add (const float* left, const float* right, int32_t n, int64_t position, uint32_t flags, int64_t now) noexcept
{
    copy (left, right, n, position, flags, now);
}

void SoundWriter::add (const double* left, const double* right, int32_t n, int64_t position, uint32_t flags, int64_t now) noexcept
{
    copy (left, right, n, position, flags, now);
}

bool SoundReader::open (uint64_t key, std::string* error)
{
    close ();
    if (key == 0)
    {
        say (error, "no sound is kept");
        return false;
    }
    if (!Os::openShared (soundName (key), 0, false, memory_, error))
        return false;
    const uint8_t* base = static_cast<const uint8_t*> (memory_.data);
    const SoundHeader* h = reinterpret_cast<const SoundHeader*> (base);
    uint32_t frames = 0, blocks = 0;
    double rate = 0.0;
    bool good = memory_.size >= sizeof (SoundHeader) && h->magic.load (std::memory_order_acquire) == kSoundMagic && h->layout == kSoundLayout;
    if (good)
    {
        frames = h->frames;
        blocks = h->blocks;
        rate = h->sampleRate;
        good = std::isfinite (rate) && rate > 0.0 && frames != 0 && frames == soundFramesFor (rate) && blocks == soundBlocksFor (frames) &&
               memory_.size >= soundBytes (frames, blocks);
    }
    if (!good)
    {
        Os::closeShared (memory_);
        say (error, "the sound's memory is not finished, or has another layout than this build");
        return false;
    }
    header_ = h;
    ring_ = reinterpret_cast<const SoundBlock*> (base + kSoundBlocksAt);
    sound_ = reinterpret_cast<const float*> (base + kSoundBlocksAt + static_cast<size_t> (blocks) * sizeof (SoundBlock));
    key_ = key;
    sampleRate_ = rate;
    frames_ = frames;
    blocks_ = blocks;
    nextBlock_ = h->writtenBlocks.load (std::memory_order_acquire);
    begun_ = false;
    return true;
}

void SoundReader::close () noexcept
{
    header_ = nullptr;
    ring_ = nullptr;
    sound_ = nullptr;
    key_ = 0;
    sampleRate_ = 0.0;
    Os::closeShared (memory_);
}

uint64_t SoundReader::take (std::vector<SoundBlock>& blocks, std::vector<float>& sound)
{
    blocks.clear ();
    sound.clear ();
    if (!header_)
        return 0;

    // The blocks. Too far behind, the oldest are left: there must be time to read what is taken.
    const uint64_t last = header_->writtenBlocks.load (std::memory_order_acquire);
    if (last == nextBlock_)
        return 0;
    if (last < nextBlock_ || last - nextBlock_ > blocks_ / 4 * 3)
        nextBlock_ = last - std::min<uint64_t> (last, blocks_ / 4 * 3);
    const uint32_t count = static_cast<uint32_t> (last - nextBlock_);
    blocks.resize (count);
    const uint32_t from = static_cast<uint32_t> (nextBlock_) & (blocks_ - 1), upToEnd = std::min (count, blocks_ - from);
    std::memcpy (blocks.data (), ring_ + from, upToEnd * sizeof (SoundBlock));
    std::memcpy (blocks.data () + upToEnd, ring_, (count - upToEnd) * sizeof (SoundBlock));
    std::atomic_thread_fence (std::memory_order_acquire);
    const uint64_t claimedBlocks = header_->claimedBlocks.load (std::memory_order_relaxed);
    const uint64_t oldestBlock = claimedBlocks > blocks_ ? claimedBlocks - blocks_ : 0; // those before it may be torn
    size_t drop = oldestBlock > nextBlock_ ? static_cast<size_t> (std::min<uint64_t> (oldestBlock - nextBlock_, count)) : 0;
    nextBlock_ = last;

    // Their sound, the same way: the blocks whose sound is about to be written over are left.
    const uint64_t written = header_->written.load (std::memory_order_acquire);
    const uint64_t keep = frames_ / 4 * 3;
    while (drop < count && written > keep && blocks[drop].start < written - keep)
        ++drop;
    const auto leave = [&] {
        blocks.erase (blocks.begin (), blocks.begin () + static_cast<std::ptrdiff_t> (drop));
    };
    leave ();
    // what another process wrote is checked before it is used as a place in memory
    for (size_t i = 0; i < blocks.size (); ++i)
    {
        const SoundBlock& b = blocks[i];
        const uint64_t before = i ? blocks[i - 1].start + blocks[i - 1].frames : begun_ ? std::max (next_, b.start) : b.start;
        if (b.frames == 0 || b.frames > frames_ / 4 || b.start != before || b.start > written || b.frames > written - b.start)
        {
            blocks.clear ();
            break;
        }
    }
    if (blocks.empty ())
        return 0;
    const uint64_t start = blocks.front ().start;
    const uint32_t frames = static_cast<uint32_t> (blocks.back ().start + blocks.back ().frames - start);
    sound.resize (static_cast<size_t> (frames) * 2);
    for (size_t i = 0; i < blocks.size ();)
    {
        // blocks on end, all silent or none
        const uint32_t silent = blocks[i].flags & kSoundSilent;
        const uint64_t begin = blocks[i].start;
        while (i < blocks.size () && (blocks[i].flags & kSoundSilent) == silent)
            ++i;
        const uint32_t n = static_cast<uint32_t> (blocks[i - 1].start + blocks[i - 1].frames - begin);
        float* to = sound.data () + 2 * static_cast<size_t> (begin - start);
        if (silent)
        {
            std::fill_n (to, 2 * static_cast<size_t> (n), 0.0f);
            continue;
        }
        const uint32_t at = static_cast<uint32_t> (begin) & (frames_ - 1), first = std::min (n, frames_ - at);
        std::memcpy (to, sound_ + 2 * static_cast<size_t> (at), static_cast<size_t> (first) * 2 * sizeof (float));
        std::memcpy (to + 2 * static_cast<size_t> (first), sound_, static_cast<size_t> (n - first) * 2 * sizeof (float));
    }
    std::atomic_thread_fence (std::memory_order_acquire);
    const uint64_t claimed = header_->claimed.load (std::memory_order_relaxed);
    const uint64_t oldest = claimed > frames_ ? claimed - frames_ : 0; // frames before it may be torn
    if (start < oldest)
    {
        drop = 0;
        while (drop < blocks.size () && blocks[drop].start < oldest)
            ++drop;
        leave ();
        if (blocks.empty ())
        {
            sound.clear ();
            return 0;
        }
        sound.erase (sound.begin (), sound.begin () + static_cast<std::ptrdiff_t> (2 * (blocks.front ().start - start)));
    }
    const uint64_t lost = begun_ ? blocks.front ().start - next_ : 0;
    next_ = blocks.back ().start + blocks.back ().frames;
    begun_ = true;
    return lost;
}

} // namespace MixDome
