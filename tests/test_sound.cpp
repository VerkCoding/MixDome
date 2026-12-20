// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The sound each instance keeps in shared memory (core/link/sound.h), in one thread: what comes out
// is what went in, what a late reader loses is said, and memory that is not as it should be is
// refused. A writer and readers at the same moment, in one process or two: tests/sound_stress.

#include "doctest/doctest.h"

#include "core/link/link.h"
#include "core/link/sound.h"
#include "test_support.h"

#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

using namespace MixDome;

namespace {

// Frame number f of a test's sound, different left and right, exact as a float.
float leftAt (uint64_t f) { return static_cast<float> (f & 0xFFFFFF); }
float rightAt (uint64_t f) { return -static_cast<float> ((f * 3) & 0xFFFFFF); }

struct Source
{
    uint64_t at = 0;
    std::vector<float> l, r;
    void add (SoundWriter& w, int n, int64_t position, uint32_t flags = kSoundPlaying)
    {
        l.resize (static_cast<size_t> (n));
        r.resize (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
        {
            l[static_cast<size_t> (i)] = leftAt (at + static_cast<uint64_t> (i));
            r[static_cast<size_t> (i)] = rightAt (at + static_cast<uint64_t> (i));
        }
        w.add (l.data (), r.data (), n, position, flags);
        at += static_cast<uint64_t> (n);
    }
};

// Every frame taken is the source's, where its block says it is.
bool whole (const std::vector<SoundBlock>& blocks, const std::vector<float>& sound)
{
    size_t i = 0;
    for (const SoundBlock& b : blocks)
        for (uint32_t k = 0; k < b.frames; ++k, ++i)
            if (2 * i + 1 >= sound.size () || sound[2 * i] != leftAt (b.start + k) || sound[2 * i + 1] != rightAt (b.start + k))
                return false;
    return 2 * i == sound.size ();
}

// The memory itself, as another process could have written it.
struct Raw
{
    Os::SharedMemory memory;
    explicit Raw (uint64_t key)
    {
        char name[64];
        std::snprintf (name, sizeof (name), "Local\\MixDome-sound-%u-%016llx", kSoundLayout, static_cast<unsigned long long> (key));
        std::string error;
        REQUIRE_MESSAGE (Os::openShared (name, 0, false, memory, &error), error);
    }
    ~Raw () { Os::closeShared (memory); }
    SoundHeader& header () { return *static_cast<SoundHeader*> (memory.data); }
    SoundBlock& block (uint32_t i) { return reinterpret_cast<SoundBlock*> (static_cast<uint8_t*> (memory.data) + kSoundBlocksAt)[i]; }
};

} // namespace

TEST_CASE ("sound: the ring's length by rate")
{
    CHECK (soundFramesFor (44100.0) == 131072);
    CHECK (soundFramesFor (48000.0) == 131072);
    CHECK (soundFramesFor (88200.0) == 262144);
    CHECK (soundFramesFor (96000.0) == 262144);
    CHECK (soundFramesFor (192000.0) == 524288);
    CHECK (soundFramesFor (384000.0) == 1048576);
    CHECK (soundFramesFor (8000.0) == 16384);
    for (double bad : {0.0, -48000.0, 1e9, std::numeric_limits<double>::quiet_NaN (), std::numeric_limits<double>::infinity ()})
    {
        CHECK (soundFramesFor (bad) == 0);
        SoundWriter w;
        std::string error;
        CHECK_FALSE (w.make (bad, &error));
        CHECK_FALSE (error.empty ());
        CHECK (w.key () == 0);
        const float x = 1.0f;
        w.add (&x, &x, 1, 0, 0); // nothing to write to: nothing happens
    }
    // about 1.2 MB an instance at 48 kHz
    CHECK (soundBytes (131072, soundBlocksFor (131072)) == 4096 + 131072 + 1048576);
}

TEST_CASE ("sound: what comes out is what went in, whatever the blocks")
{
    SoundWriter w;
    REQUIRE (w.make (48000.0));
    REQUIRE (w.key () != 0);
    SoundReader r;
    REQUIRE (r.open (w.key ()));
    CHECK (r.sampleRate () == 48000.0);
    CHECK (r.ringFrames () == 131072);
    Source s;
    std::vector<SoundBlock> blocks;
    std::vector<float> sound;
    CHECK (r.take (blocks, sound) == 0);
    CHECK (blocks.empty ());
    int64_t position = 1000000;
    int64_t last = soundNanos ();
    uint64_t taken = 0;
    bool first = true;
    for (int round = 0; round < 200; ++round) // some 12 rings
    {
        const uint64_t from = s.at;
        std::vector<int64_t> at;
        for (int n : {512, 1, 32, 479, 1024, 64, 4096, 2111})
        {
            at.push_back (position);
            s.add (w, n, position);
            position += n;
        }
        REQUIRE (r.take (blocks, sound) == 0);
        REQUIRE (blocks.size () == 8);
        REQUIRE (blocks.front ().start == from);
        REQUIRE (whole (blocks, sound));
        for (size_t i = 0; i < 8; ++i)
        {
            REQUIRE (blocks[i].position == at[i]);
            REQUIRE (blocks[i].flags == (kSoundPlaying | (first ? kSoundFresh : 0u)));
            REQUIRE (blocks[i].nanos >= last);
            last = blocks[i].nanos;
            first = false;
        }
        taken += sound.size () / 2;
    }
    CHECK (taken == s.at);
    CHECK (last <= soundNanos ());
}

TEST_CASE ("sound: 64 bit, mono, and values that are no numbers")
{
    SoundWriter w;
    REQUIRE (w.make (44100.0));
    SoundReader r;
    REQUIRE (r.open (w.key ()));
    const double l[3] = {0.1, -1.0, 1e300}, x[3] = {0.25, std::numeric_limits<double>::quiet_NaN (), 2.0};
    w.add (l, x, 3, 0, kSoundPlaying);
    w.add (l, l, 2, 3, kSoundPlaying | kSoundMono);
    std::vector<SoundBlock> blocks;
    std::vector<float> sound;
    CHECK (r.take (blocks, sound) == 0);
    REQUIRE (blocks.size () == 2);
    REQUIRE (sound.size () == 10);
    CHECK (sound[0] == 0.1f);
    CHECK (sound[1] == 0.25f);
    CHECK (std::isnan (sound[3]));
    CHECK (std::isinf (sound[4]));
    CHECK (sound[6] == sound[7]);
    CHECK (sound[8] == -1.0f);
    CHECK (blocks[1].flags == (kSoundPlaying | kSoundMono));
}

TEST_CASE ("sound: a late reader loses sound, says how much, and goes on")
{
    SoundWriter w;
    REQUIRE (w.make (48000.0));
    SoundReader r;
    REQUIRE (r.open (w.key ()));
    Source s;
    std::vector<SoundBlock> blocks;
    std::vector<float> sound;
    s.add (w, 480, 0);
    REQUIRE (r.take (blocks, sound) == 0);
    // within three quarters of the ring nothing is lost
    for (int i = 0; i < 190; ++i)
        s.add (w, 512, 0);
    REQUIRE (r.take (blocks, sound) == 0);
    CHECK (blocks.size () == 190);
    CHECK (whole (blocks, sound));
    // past it, the oldest is
    const uint64_t had = s.at;
    for (int i = 0; i < 1000; ++i)
        s.add (w, 512, 0);
    const uint64_t lost = r.take (blocks, sound);
    REQUIRE_FALSE (blocks.empty ());
    CHECK (whole (blocks, sound));
    CHECK (blocks.front ().start == had + lost);
    CHECK (lost + sound.size () / 2 == 1000 * 512);
    CHECK (sound.size () / 2 <= 131072 / 4 * 3);
    CHECK (sound.size () / 2 > 131072 / 4 * 3 - 512);
    // and then nothing more
    s.add (w, 512, 0);
    CHECK (r.take (blocks, sound) == 0);
    CHECK (blocks.size () == 1);
    CHECK (whole (blocks, sound));
}

TEST_CASE ("sound: blocks so short that their ring laps first")
{
    SoundWriter w;
    REQUIRE (w.make (48000.0));
    SoundReader r;
    REQUIRE (r.open (w.key ()));
    Source s;
    std::vector<SoundBlock> blocks;
    std::vector<float> sound;
    for (int i = 0; i < 10000; ++i) // 4096 blocks are held
        s.add (w, 5, i * 5);
    CHECK (r.take (blocks, sound) == 0); // the first taken: nothing is known to be lost before it
    CHECK (blocks.size () == 3072);
    CHECK (whole (blocks, sound));
    CHECK (blocks.back ().start + 5 == s.at);
    for (int i = 0; i < 10000; ++i)
        s.add (w, 5, i * 5);
    CHECK (r.take (blocks, sound) == 50000 - 3072 * 5);
    CHECK (whole (blocks, sound));
}

TEST_CASE ("sound: a block longer than the ring goes in parts")
{
    SoundWriter w;
    REQUIRE (w.make (8000.0)); // 16384 frames held
    SoundReader r;
    REQUIRE (r.open (w.key ()));
    Source s;
    s.add (w, 10000, 777);
    std::vector<SoundBlock> blocks;
    std::vector<float> sound;
    CHECK (r.take (blocks, sound) == 0);
    REQUIRE (blocks.size () == 3);
    CHECK (whole (blocks, sound));
    CHECK (blocks[0].flags == (kSoundPlaying | kSoundFresh));
    CHECK (blocks[1].flags == kSoundPlaying);
    CHECK (blocks[1].position == 777 + 4096);
    CHECK (blocks[2].frames == 10000 - 2 * 4096);
    s.add (w, 100000, 0); // six rings in one block
    CHECK (r.take (blocks, sound) > 0);
    CHECK (whole (blocks, sound));
    // the transport stopped: the host's position stands still, and so does every part's
    s.add (w, 9000, 5, 0);
    CHECK (r.take (blocks, sound) == 0);
    REQUIRE (blocks.size () == 3);
    CHECK (blocks[2].position == 5);
}

TEST_CASE ("sound: made again, and stopped for a while")
{
    SoundWriter w;
    REQUIRE (w.make (48000.0));
    const uint64_t key = w.key ();
    SoundReader r;
    REQUIRE (r.open (key));
    Source s;
    std::vector<SoundBlock> blocks;
    std::vector<float> sound;
    s.add (w, 100, 0);
    s.add (w, 100, 100);
    REQUIRE (w.make (48000.0)); // the same rate: the same memory, the sound still there
    CHECK (w.key () == key);
    s.add (w, 100, 200);
    s.add (w, 100, 300);
    CHECK (r.take (blocks, sound) == 0);
    REQUIRE (blocks.size () == 4);
    CHECK (whole (blocks, sound));
    CHECK (blocks[1].flags == kSoundPlaying);
    CHECK (blocks[2].flags == (kSoundPlaying | kSoundFresh));
    CHECK (blocks[3].flags == kSoundPlaying);
    w.fresh ();
    s.add (w, 100, 400);
    CHECK (r.take (blocks, sound) == 0);
    REQUIRE (blocks.size () == 1);
    CHECK (blocks[0].flags == (kSoundPlaying | kSoundFresh));
    // another rate: another memory. The reader keeps what it has open, and reads on from nothing.
    REQUIRE (w.make (44100.0));
    CHECK (w.key () != key);
    s.add (w, 100, 0);
    CHECK (r.take (blocks, sound) == 0);
    CHECK (blocks.empty ());
    SoundReader late;
    REQUIRE (late.open (w.key ()));
    CHECK (late.sampleRate () == 44100.0);
    CHECK (late.take (blocks, sound) == 0); // from now on only
    CHECK (blocks.empty ());
    const uint64_t second = w.key ();
    w.close ();
    late.close ();
    std::string error;
    CHECK_FALSE (late.open (second, &error)); // the last to hold it closed it
    CHECK_FALSE (error.empty ());
    CHECK_FALSE (late.open (0, &error));
}

TEST_CASE ("sound: silence is counted, not written, and read as zeros")
{
    SoundWriter w;
    REQUIRE (w.make (48000.0));
    SoundReader r;
    REQUIRE (r.open (w.key ()));
    Source s;
    Test::Noise g (5);
    std::vector<SoundBlock> blocks;
    std::vector<float> sound;
    uint64_t taken = 0, zeros = 0;
    bool same = true;
    for (int round = 0; round < 40; ++round) // six times round the ring: old sound under every silence
    {
        for (int k = 0; k < 40; ++k)
        {
            const int n = 1 + static_cast<int> (500.0 * (g.next () + 1.0));
            if (g.next () < 0.2)
                s.add (w, n, static_cast<int64_t> (s.at));
            else
            {
                w.add (static_cast<const float*> (nullptr), nullptr, n, static_cast<int64_t> (s.at), kSoundPlaying | kSoundSilent); // not looked at
                s.at += static_cast<uint64_t> (n);
            }
        }
        same = r.take (blocks, sound) == 0 && same;
        size_t i = 0;
        for (const SoundBlock& b : blocks)
        {
            same = same && b.start == taken && b.position == static_cast<int64_t> (taken);
            taken += b.frames;
            for (uint32_t k = 0; k < b.frames; ++k, ++i)
            {
                const bool silent = (b.flags & kSoundSilent) != 0;
                zeros += silent;
                same = same && sound[2 * i] == (silent ? 0.0f : leftAt (b.start + k)) && sound[2 * i + 1] == (silent ? 0.0f : rightAt (b.start + k));
            }
        }
        same = same && 2 * i == sound.size ();
    }
    CHECK (same);
    CHECK (taken == s.at);
    CHECK (zeros > taken / 5);
    CHECK (zeros < taken);
}

TEST_CASE ("sound: adding takes no memory")
{
    SoundWriter w;
    REQUIRE (w.make (96000.0));
    const std::vector<float> x = Test::noise (3, 0.5, 2048);
    const std::vector<double> y (2048, 0.5);
    const long long before = gAllocations.load ();
    for (int i = 0; i < 1000; ++i)
    {
        w.add (x.data (), x.data (), 2048, i, kSoundPlaying);
        w.add (y.data (), y.data (), 777, i, kSoundPlaying);
    }
    CHECK (gAllocations.load () == before);
}

TEST_CASE ("sound: memory that is not as it should be")
{
    Source s;
    std::vector<SoundBlock> blocks;
    std::vector<float> sound;
    SUBCASE ("a wrong header is refused")
    {
        SoundWriter w;
        REQUIRE (w.make (48000.0));
        Raw raw (w.key ());
        SoundReader r;
        const auto refused = [&] { return !r.open (w.key ()); };
        raw.header ().magic = 0;
        CHECK (refused ());
        raw.header ().magic = kSoundMagic;
        raw.header ().layout = kSoundLayout + 1;
        CHECK (refused ());
        raw.header ().layout = kSoundLayout;
        raw.header ().frames = 1u << 21; // longer than the memory
        CHECK (refused ());
        raw.header ().frames = 131072;
        raw.header ().blocks = 1u << 20;
        CHECK (refused ());
        raw.header ().blocks = 4096;
        raw.header ().sampleRate = std::numeric_limits<double>::quiet_NaN ();
        CHECK (refused ());
        raw.header ().sampleRate = 48000.0;
        CHECK (r.open (w.key ()));
    }
    SUBCASE ("wrong blocks are passed over, and the next good ones taken")
    {
        for (int how = 0; how < 6; ++how)
        {
            CAPTURE (how);
            SoundWriter w;
            REQUIRE (w.make (48000.0));
            SoundReader r;
            REQUIRE (r.open (w.key ()));
            Source one;
            one.add (w, 256, 0);
            REQUIRE (r.take (blocks, sound) == 0);
            one.add (w, 256, 256);
            one.add (w, 256, 512);
            Raw raw (w.key ());
            switch (how)
            {
                case 0: raw.block (2).frames = 0; break;
                case 1: raw.block (2).frames = 0xFFFFFFFFu; break;
                case 2: raw.block (2).start = 0xFFFFFFFFFFFFFF00ull; break;
                case 3: raw.block (1).start = 0; break;
                case 4: raw.block (2).start += 8; break;
                case 5: raw.header ().written = 300; break;
            }
            CHECK (r.take (blocks, sound) == 0);
            CHECK (blocks.empty ());
            CHECK (sound.empty ());
            one.add (w, 256, 768);
            const uint64_t lost = r.take (blocks, sound);
            CHECK (lost == 512);
            CHECK (blocks.size () == 1);
            CHECK (whole (blocks, sound));
        }
    }
    SUBCASE ("counts that go back, or far ahead")
    {
        SoundWriter w;
        REQUIRE (w.make (48000.0));
        SoundReader r;
        REQUIRE (r.open (w.key ()));
        for (int i = 0; i < 20; ++i)
            s.add (w, 256, 0);
        r.take (blocks, sound);
        Raw raw (w.key ());
        raw.header ().writtenBlocks = 3;
        r.take (blocks, sound);
        CHECK (blocks.empty ());
        raw.header ().writtenBlocks = 0xFFFFFFFFFFFFull;
        r.take (blocks, sound);
        CHECK (blocks.empty ());
    }
}

TEST_CASE ("sound: the slot's key goes with its owner")
{
    const std::string name = "Local\\MixDome-test-" + std::to_string (Os::currentProcessId ()) + "-soundkey";
    const std::shared_ptr<Link> link = Link::open (name, true);
    REQUIRE ((link != nullptr));
    uint8_t id[16];
    Link::newId (id);
    const uint64_t a = Link::newToken (), b = Link::newToken ();
    const int at = link->claimNode (a, id);
    REQUIRE (at > 0);
    Slot& slot = link->slot (static_cast<uint32_t> (at));
    CHECK (slot.sound.load () == 0);
    slot.sound.store (77);
    link->release (at, a);
    CHECK (link->claimNode (b, id) == at);
    CHECK (slot.sound.load () == 0); // the last owner's sound is not the new one's
}
