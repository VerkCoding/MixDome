// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// activation_test <MixDome.vst3>
//
// Loads the built plug-in as a host does and calls its instances in the orders the hosts were
// seen to call them, with no DAW: this program is the DAW, and the link is its own.
// It reads the link as link_dump does, and counts the threads started inside the plug-in's
// module (the Stages' analysis, and their work by the sound).
//
//   doubled    Fender Studio Pro's doubled song load, as its trace showed (2026-11-28 and 30):
//              a first set loads its state and runs; a second set is made and loads the same
//              state while the first holds the slots; the first is made inactive (never ended)
//              and the second active; at closing the second is made inactive, the first active
//              again, and the second ended.
//   copy       a copy of an active Node (a duplicated track) keeps an identity of its own.
//   copyIdle   a copy of a Node made inactive (Cubase: an insert deactivated, its track
//              duplicated): it takes the slot with the saved identity over, carrying its own
//              track's name; the original, made active again, is then the copy.
//   stages     two Stages in one process: the slot goes to the one made active when the
//              holder is not, and only that one's threads run.
//   again      made inactive and active again with nobody else: the same slot, the same
//              generation.
//   sound      the sound a Node and the Stage keep is the sound they were given, at the place the
//              host named, in 32 and 64 bit, mono and stereo; with no Stage a Node keeps none;
//              made active again at the same rate it goes on, at another in a new memory.
//   buses      Bus First and Bus Last: made, saved, loaded, copied and loaded twice as a Node is,
//              each in a slot of its own kind with its track's name; they keep their sound; the
//              Stage's scene has no entry for them; none but the Stage has a window.
//   returns    the FX Return: a Node marked a return from the start, in the slot before it is
//              active; a role the user chose instead is saved and loaded, and a saved Node's state
//              loaded into it keeps the Node's settings.
//
// Exit code: 0 when every check passed, 1 when one failed, 2 when the plug-in could not be
// loaded.

#include "core/link/labels.h"
#include "core/link/link.h"
#include "core/link/slot_io.h"
#include "core/link/sound.h"

#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/processdata.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#endif

using namespace Steinberg;
using namespace Steinberg::Vst;
using MixDome::Link;

namespace {

int failures = 0;
int checks = 0;

void check (bool ok, const std::string& what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        std::printf ("  FAIL: %s\n", what.c_str ());
    }
    else
        std::printf ("  ok: %s\n", what.c_str ());
}

std::string hex (const uint8_t id[16])
{
    char s[9];
    std::snprintf (s, sizeof (s), "%02x%02x%02x%02x", id[0], id[1], id[2], id[3]);
    return s;
}

// The plug-in's module, and the threads started inside it.
#ifdef _WIN32
uintptr_t moduleBase = 0, moduleEnd = 0;

void findModule ()
{
    HMODULE m = GetModuleHandleW (L"MixDome.vst3");
    MODULEINFO info {};
    if (m && K32GetModuleInformation (GetCurrentProcess (), m, &info, sizeof (info)))
    {
        moduleBase = reinterpret_cast<uintptr_t> (info.lpBaseOfDll);
        moduleEnd = moduleBase + info.SizeOfImage;
    }
}

int threadsInModule ()
{
    using Query = LONG (WINAPI*) (HANDLE, int, PVOID, ULONG, PULONG);
    static const Query query = reinterpret_cast<Query> (
        reinterpret_cast<void*> (GetProcAddress (GetModuleHandleW (L"ntdll.dll"), "NtQueryInformationThread")));
    if (!query || moduleBase == 0)
        return -1;
    const DWORD me = GetCurrentProcessId ();
    HANDLE snap = CreateToolhelp32Snapshot (TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return -1;
    int n = 0;
    THREADENTRY32 t {};
    t.dwSize = sizeof (t);
    for (BOOL more = Thread32First (snap, &t); more; more = Thread32Next (snap, &t))
    {
        if (t.th32OwnerProcessID != me)
            continue;
        HANDLE h = OpenThread (THREAD_QUERY_INFORMATION, FALSE, t.th32ThreadID);
        if (!h)
            continue;
        uintptr_t start = 0;
        if (query (h, 9 /* ThreadQuerySetWin32StartAddress */, &start, sizeof (start), nullptr) == 0 && start >= moduleBase &&
            start < moduleEnd)
            ++n;
        CloseHandle (h);
    }
    CloseHandle (snap);
    return n;
}
#else
void findModule () {}
int threadsInModule () { return -1; }
#endif

// The threads the Stages of the module run, once they have settled (a thread ends a step after its
// Stage lost the slot, and starts as its Stage is made active): the analysis and the work by the
// sound, for each Stage that has the slot.
constexpr int kThreadsEach = 2;
int stageThreads (int stages)
{
    const int expected = stages * kThreadsEach;
    int n = threadsInModule ();
    for (int i = 0; i < 40 && n != expected; ++i)
    {
        std::this_thread::sleep_for (std::chrono::milliseconds (25));
        n = threadsInModule ();
    }
    return n;
}

HostApplication hostApp;
VST3::Hosting::Module::Ptr module;
VST3::UID nodeClass, returnClass, firstClass, lastClass, stageClass;

const VST3::UID& classOf (MixDome::SlotKind kind)
{
    return kind == MixDome::kSlotStage ? stageClass : kind == MixDome::kSlotFirst ? firstClass : kind == MixDome::kSlotLast ? lastClass : nodeClass;
}

struct Instance
{
    IPtr<IComponent> component;
    FUnknownPtr<IAudioProcessor> processor;
    HostProcessData data;
    bool processing = false;

    explicit Instance (bool stage) : Instance (stage ? MixDome::kSlotStage : MixDome::kSlotNode) {}
    explicit Instance (MixDome::SlotKind kind) : Instance (classOf (kind)) {}
    explicit Instance (const VST3::UID& made)
    {
        component = module->getFactory ().createInstance<IComponent> (made);
        processor = FUnknownPtr<IAudioProcessor> (component);
        component->initialize (&hostApp);
    }
    ~Instance () { end (); }
    Instance (const Instance&) = delete;
    Instance& operator= (const Instance&) = delete;

    // what the host says of the track, as the controller hands it over
    void tell (const char* name, int index)
    {
        auto message = owned (new HostMessage);
        message->setMessageID ("MixDome.hostLabels");
        IAttributeList* a = message->getAttributes ();
        a->setInt ("flags", 7);
        a->setInt ("colour", 0xff336699);
        a->setInt ("index", index);
        String128 wide {};
        for (int i = 0; name[i] && i < 127; ++i)
            wide[i] = static_cast<TChar> (name[i]);
        a->setString ("name", wide);
        FUnknownPtr<IConnectionPoint> point (component);
        point->notify (message);
    }

    void load (const std::vector<char>& state)
    {
        auto s = owned (new MemoryStream);
        int32 written = 0;
        s->write (const_cast<char*> (state.data ()), static_cast<int32> (state.size ()), &written);
        s->seek (0, IBStream::kIBSeekSet, nullptr);
        component->setState (s);
    }

    std::vector<char> save ()
    {
        auto s = owned (new MemoryStream);
        component->getState (s);
        return std::vector<char> (s->getData (), s->getData () + s->getSize ());
    }

    void activate ()
    {
        ProcessSetup setup {kRealtime, kSample32, 512, 48000.0};
        processor->setupProcessing (setup);
        component->setActive (true);
        processor->setProcessing (true);
        processing = true;
        data.prepare (*component, 512, kSample32);
        data.numSamples = 512;
    }

    void deactivate ()
    {
        if (processing)
            processor->setProcessing (false);
        processing = false;
        component->setActive (false);
    }

    void process (int blocks = 1)
    {
        for (int i = 0; i < blocks; ++i)
            processor->process (data);
    }

    void end ()
    {
        if (!component)
            return;
        if (processing)
            deactivate ();
        component->terminate ();
        processor.reset ();
        component.reset ();
    }
};

// A saved state's identity and name (state version 3).
struct Saved
{
    uint8_t id[16] {};
    std::string name;
};

Saved parse (const std::vector<char>& state)
{
    Saved out;
    if (state.size () >= 24)
        std::memcpy (out.id, state.data () + 8, 16);
    if (state.size () >= 44)
    {
        uint32_t length = 0;
        std::memcpy (&length, state.data () + 40, 4);
        if (44 + length <= state.size ())
            out.name.assign (state.data () + 44, length);
    }
    return out;
}

// The link as it is now.
struct Row
{
    int index;
    uint32_t kind;
    uint8_t id[16];
    uint32_t generation;
    uint64_t heartbeat;
    std::string hostName;
    std::string userName;
    uint32_t role;
    uint32_t setFlags; // what the user set (PartSetFlags)
};

std::vector<Row> rows (Link& link)
{
    std::vector<Row> out;
    for (uint32_t i = 0; i < MixDome::kSlotCount; ++i)
    {
        const MixDome::Slot& s = link.slot (i);
        if (s.owner.load () == 0 || s.kind.load () == MixDome::kSlotNone)
            continue;
        Row r {};
        r.index = static_cast<int> (i);
        r.kind = s.kind.load ();
        MixDome::readId (s, r.id);
        r.generation = s.generation.load ();
        r.heartbeat = s.heartbeat.load ();
        MixDome::HostLabels said {};
        if (MixDome::readHostLabels (link, i, said))
            r.hostName = said.name;
        MixDome::PartSettings set {};
        if (MixDome::readSettings (link, i, set))
        {
            r.userName = set.name;
            r.role = set.role;
            r.setFlags = set.flags;
        }
        out.push_back (r);
    }
    return out;
}

const Row* withId (const std::vector<Row>& rs, const uint8_t id[16])
{
    for (const Row& r : rs)
        if (std::memcmp (r.id, id, 16) == 0)
            return &r;
    return nullptr;
}

// The states of a first session: a Stage and two Nodes, the user's settings written into the
// slots as the Stage's window writes them.
struct Session
{
    std::vector<char> stage, kick, snare;
    Saved stageId, kickId, snareId;
};

Session firstSession (Link& link)
{
    Session out;
    Instance s (true), k (false), n (false);
    s.tell ("Main", 0);
    k.tell ("Kick", 1);
    n.tell ("Snare", 2);
    s.activate ();
    k.activate ();
    n.activate ();
    s.process ();
    k.process ();
    n.process ();
    for (const Row& r : rows (link))
    {
        MixDome::PartSettings set {};
        if (r.hostName == "Kick")
        {
            set.flags = MixDome::kSetName;
            MixDome::putName (set.name, std::string ("Kick in"));
        }
        else if (r.hostName == "Snare")
        {
            set.flags = MixDome::kSetRole;
            set.role = MixDome::kRoleBus;
        }
        else
            continue;
        MixDome::writeSettings (link, static_cast<uint32_t> (r.index), set);
    }
    out.stage = s.save ();
    out.kick = k.save ();
    out.snare = n.save ();
    out.stageId = parse (out.stage);
    out.kickId = parse (out.kick);
    out.snareId = parse (out.snare);
    return out;
}

void doubled (Link& link, const Session& saved)
{
    std::printf ("doubled: Studio Pro's doubled load\n");
    Instance sA (true), kA (false), nA (false);
    sA.tell ("Main", 0);
    kA.tell ("Kick", 1);
    nA.tell ("Snare", 2);
    sA.load (saved.stage);
    kA.load (saved.kick);
    nA.load (saved.snare);
    sA.activate ();
    kA.activate ();
    nA.activate ();
    sA.process (3);
    kA.process (3);
    nA.process (3);
    auto r = rows (link);
    check (r.size () == 3, "the first set: 3 slots (" + std::to_string (r.size ()) + ")");
    check (withId (r, saved.stageId.id) && withId (r, saved.kickId.id) && withId (r, saved.snareId.id),
           "the first set carries the saved identities");
    check (withId (r, saved.kickId.id) && withId (r, saved.kickId.id)->userName == "Kick in", "the Kick's setting loaded");
    check (stageThreads (1) == kThreadsEach, "one Stage's threads");
    const uint32_t kickGeneration = withId (r, saved.kickId.id) ? withId (r, saved.kickId.id)->generation : 0;
    const uint32_t snareGeneration = withId (r, saved.snareId.id) ? withId (r, saved.snareId.id)->generation : 0;

    // the second set, made and loaded while the first holds the slots
    Instance sB (true), kB (false), nB (false);
    sB.tell ("Main", 0);
    kB.tell ("Kick", 1);
    nB.tell ("Snare", 2);
    sB.load (saved.stage);
    kB.load (saved.kick);
    nB.load (saved.snare);
    r = rows (link);
    check (r.size () == 5, "both sets made: 5 slots, the second Stage without one (" + std::to_string (r.size ()) + ")");
    check (withId (r, saved.kickId.id) && withId (r, saved.snareId.id), "the saved identities still the first set's");

    // the first set made inactive, never ended; the second made active
    sA.deactivate ();
    kA.deactivate ();
    nA.deactivate ();
    sB.activate ();
    kB.activate ();
    nB.activate ();
    r = rows (link);
    check (r.size () == 3, "the second set active: 3 slots (" + std::to_string (r.size ()) + ")");
    const Row* kick = withId (r, saved.kickId.id);
    const Row* snare = withId (r, saved.snareId.id);
    const Row* stage = withId (r, saved.stageId.id);
    check (stage && stage->index == 0, "the Stage's slot with the saved Stage's identity");
    check (kick && snare, "the Nodes' slots with the saved identities");
    check (kick && kick->generation == kickGeneration + 1 && snare && snare->generation == snareGeneration + 1,
           "taken over: a new generation");
    check (kick && kick->userName == "Kick in", "the Kick's setting carried");
    check (snare && snare->role == MixDome::kRoleBus, "the Snare's bus mark carried");
    check (kick && kick->hostName == "Kick", "the track's name there");
    const auto before = rows (link);
    sB.process ();
    kB.process ();
    nB.process ();
    const auto after = rows (link);
    bool moved = before.size () == 3 && after.size () == 3;
    for (size_t i = 0; moved && i < 3; ++i)
        moved = after[i].heartbeat == before[i].heartbeat + 1;
    check (moved, "the second set writes its slots");
    check (stageThreads (1) == kThreadsEach, "one Stage's threads, the second's");
    const Saved savedB = parse (kB.save ());
    check (std::memcmp (savedB.id, saved.kickId.id, 16) == 0 && savedB.name == "Kick in",
           "saved again by the second set: the same identity and setting");
    const Saved savedA = parse (kA.save ());
    check (std::memcmp (savedA.id, saved.kickId.id, 16) == 0 && savedA.name == "Kick in",
           "saved by the first set, inactive: the same identity and setting");

    // closing: the second set made inactive, the first active again, the second ended
    sB.deactivate ();
    kB.deactivate ();
    nB.deactivate ();
    sA.activate ();
    kA.activate ();
    nA.activate ();
    r = rows (link);
    check (r.size () == 3 && withId (r, saved.kickId.id) && withId (r, saved.stageId.id), "the first set takes them back");
    check (withId (r, saved.kickId.id) && withId (r, saved.kickId.id)->generation == kickGeneration + 2, "a new generation again");
    sB.end ();
    kB.end ();
    nB.end ();
    r = rows (link);
    check (r.size () == 3, "the second set ended: still 3 slots");
    check (stageThreads (1) == kThreadsEach, "one Stage's threads, the first's");
    sA.end ();
    kA.end ();
    nA.end ();
    check (rows (link).empty (), "the song closed: no slot");
    check (stageThreads (0) == 0, "no Stage's threads");
}

void copy (Link& link, const Session& saved)
{
    std::printf ("copy: a copy of an active Node\n");
    Instance a (false);
    a.tell ("Kick", 1);
    a.load (saved.kick);
    a.activate ();
    Instance c (false);
    c.tell ("Kick 2", 2);
    c.load (saved.kick);
    c.activate ();
    const auto r = rows (link);
    check (r.size () == 2, "2 slots");
    const Row* original = withId (r, saved.kickId.id);
    check (original && original->hostName == "Kick", "the original keeps the identity");
    bool own = false;
    for (const Row& x : r)
        own = own || (std::memcmp (x.id, saved.kickId.id, 16) != 0 && x.hostName == "Kick 2" && x.userName == "Kick in");
    check (own, "the copy has an identity of its own, its track's name and the setting");
}

void copyIdle (Link& link, const Session& saved)
{
    std::printf ("copyIdle: a copy of a Node made inactive\n");
    Instance a (false);
    a.tell ("Kick", 1);
    a.load (saved.kick);
    a.activate ();
    a.deactivate ();
    Instance c (false);
    c.tell ("Kick 2", 2);
    c.load (saved.kick);
    c.activate ();
    auto r = rows (link);
    check (r.size () == 1, "the copy took the slot over: 1 slot (" + std::to_string (r.size ()) + ")");
    const Row* held = withId (r, saved.kickId.id);
    check (held && held->hostName == "Kick 2", "carrying its own track's name ('" + (held ? held->hostName : std::string ()) + "')");
    a.activate ();
    r = rows (link);
    check (r.size () == 2, "the original made active again: 2 slots");
    bool own = false;
    for (const Row& x : r)
        own = own || (std::memcmp (x.id, saved.kickId.id, 16) != 0 && x.hostName == "Kick" && x.userName == "Kick in");
    check (own, "the original now with an identity of its own, its track's name and the setting");
}

void stages (Link& link)
{
    std::printf ("stages: two Stages in one process\n");
    auto s1 = std::make_unique<Instance> (true);
    s1->tell ("Main", 0);
    s1->activate ();
    Instance s2 (true);
    s2.tell ("Main 2", 0);
    s2.activate ();
    auto r = rows (link);
    check (r.size () == 1 && r[0].hostName == "Main", "the second Stage, the first active: the first keeps the slot");
    check (stageThreads (1) == kThreadsEach, "one Stage's threads");
    s1->deactivate ();
    s2.deactivate ();
    s2.activate ();
    r = rows (link);
    check (r.size () == 1 && r[0].index == 0 && r[0].hostName == "Main 2", "the first made inactive: the second takes the slot");
    check (stageThreads (1) == kThreadsEach, "one Stage's threads, the second's");
    const uint64_t beat = r.empty () ? 0 : r[0].heartbeat;
    s2.process ();
    r = rows (link);
    check (!r.empty () && r[0].heartbeat == beat + 1, "the second writes it");
    s1->activate ();
    r = rows (link);
    check (r.size () == 1 && r[0].hostName == "Main 2", "the first made active while the second is: no slot for it");
    s2.end ();
    check (rows (link).empty () && stageThreads (0) == 0, "the second ended: the slot free, no thread");
    s1->deactivate ();
    s1->activate ();
    r = rows (link);
    check (r.size () == 1 && r[0].hostName == "Main", "the first made active again: the slot free, claimed");
    check (stageThreads (1) == kThreadsEach, "one Stage's threads");
    s1.reset ();
    check (rows (link).empty () && stageThreads (0) == 0, "ended: no slot, no thread");
}

void again (Link& link, const Session& saved)
{
    std::printf ("again: made inactive and active again\n");
    Instance a (false);
    a.tell ("Kick", 1);
    a.load (saved.kick);
    a.activate ();
    auto r = rows (link);
    const int index = r.empty () ? -1 : r[0].index;
    const uint32_t generation = r.empty () ? 0 : r[0].generation;
    a.deactivate ();
    a.activate ();
    r = rows (link);
    check (r.size () == 1 && r[0].index == index && r[0].generation == generation &&
               std::memcmp (r[0].id, saved.kickId.id, 16) == 0,
           "the same slot, generation and identity");
}

// One instance driven block by block with a sound of its own, and what it keeps of it.
template <typename Sample>
struct Driven
{
    Instance instance;
    ProcessContext context {};
    std::vector<Sample> in[2], out[2];
    std::vector<float> given; // left and right by turns, as they went in
    std::vector<int64_t> places;
    const int channels;
    uint32_t noise;
    bool silent = false;        // it is given zeros
    int32_t mode = kRealtime;

    template <typename Kind> // bool (a Stage or a Node) or SlotKind
    Driven (Kind which, int channelCount, double rate) : instance (which), channels (channelCount), noise (static_cast<uint32_t> (which) * 1234567u + 7u)
    {
        if (channels == 1)
        {
            SpeakerArrangement mono = SpeakerArr::kMono;
            instance.processor->setBusArrangements (&mono, 1, &mono, 1);
        }
        start (rate);
    }
    void start (double rate)
    {
        ProcessSetup setup {kRealtime, sizeof (Sample) == 8 ? kSample64 : kSample32, 4096, rate};
        instance.processor->setupProcessing (setup);
        instance.component->setActive (true);
        instance.processor->setProcessing (true);
        instance.processing = true;
        context.sampleRate = rate;
        context.state = ProcessContext::kPlaying;
    }
    bool run (int samples) // one block; false when what came out is not what went in
    {
        for (int c = 0; c < 2; ++c)
        {
            in[c].resize (static_cast<size_t> (samples));
            out[c].assign (static_cast<size_t> (samples), Sample (9));
        }
        for (int i = 0; i < samples; ++i)
            for (int c = 0; c < 2; ++c)
            {
                noise = noise * 1664525u + 1013904223u;
                const Sample v = silent ? Sample (0) : static_cast<Sample> (static_cast<int32_t> (noise)) / Sample (2147483648.0);
                in[c][static_cast<size_t> (i)] = v;
            }
        for (int i = 0; i < samples; ++i)
        {
            given.push_back (static_cast<float> (in[0][static_cast<size_t> (i)]));
            given.push_back (static_cast<float> (in[channels - 1][static_cast<size_t> (i)]));
        }
        places.push_back (context.projectTimeSamples);
        Sample* ins[2] = {in[0].data (), in[1].data ()};
        Sample* outs[2] = {out[0].data (), out[1].data ()};
        AudioBusBuffers busIn, busOut;
        busIn.numChannels = busOut.numChannels = channels;
        if constexpr (sizeof (Sample) == 8)
        {
            busIn.channelBuffers64 = ins;
            busOut.channelBuffers64 = outs;
        }
        else
        {
            busIn.channelBuffers32 = ins;
            busOut.channelBuffers32 = outs;
        }
        ProcessData d;
        d.processMode = mode;
        d.symbolicSampleSize = sizeof (Sample) == 8 ? kSample64 : kSample32;
        d.numSamples = samples;
        d.numInputs = d.numOutputs = 1;
        d.inputs = &busIn;
        d.outputs = &busOut;
        d.processContext = &context;
        instance.processor->process (d);
        context.projectTimeSamples += samples;
        bool same = true;
        for (int c = 0; c < channels; ++c)
            same = same && out[c] == in[c];
        return same;
    }
};

uint64_t soundKey (Link& link, bool stage)
{
    for (uint32_t i = stage ? 0 : 1; i < (stage ? 1 : MixDome::kSlotCount); ++i)
        if (link.slot (i).owner.load () != 0 && link.slot (i).kind.load () != MixDome::kSlotNone)
            return link.slot (i).sound.load ();
    return 0;
}

// Everything the reader finds is what the instance was given since `given` was last emptied.
template <typename Sample>
bool kept (MixDome::SoundReader& reader, Driven<Sample>& d)
{
    std::vector<MixDome::SoundBlock> blocks;
    std::vector<float> sound;
    const uint64_t lost = reader.take (blocks, sound);
    bool same = lost == 0 && sound == d.given && blocks.size () == d.places.size ();
    for (size_t i = 0; same && i < blocks.size (); ++i)
        same = blocks[i].position == d.places[i] && (blocks[i].flags & MixDome::kSoundPlaying) &&
               ((blocks[i].flags & MixDome::kSoundMono) != 0) == (d.channels == 1);
    d.given.clear ();
    d.places.clear ();
    return same;
}

template <typename Sample>
void soundOf (Link& link, int channels)
{
    const std::string as = std::string (sizeof (Sample) == 8 ? "64 bit" : "32 bit") + (channels == 1 ? ", mono" : ", stereo");
    Driven<Sample> stage (true, channels, 48000.0), node (false, channels, 48000.0);
    MixDome::SoundReader ofStage, ofNode;
    check (ofStage.open (soundKey (link, true)) && ofNode.open (soundKey (link, false)) && ofNode.sampleRate () == 48000.0,
           as + ": both keep their sound");
    bool same = true, through = true;
    int n = 0;
    for (int round = 0; round < 60; ++round)
    {
        for (int k = 0; k < 5; ++k)
        {
            const int sizes[] = {512, 64, 1, 1024, 333, 4096, 48};
            const int samples = sizes[n++ % 7];
            if (n % 50 == 0)
                stage.context.projectTimeSamples = node.context.projectTimeSamples = 48000 * n; // the user clicked elsewhere
            stage.silent = n % 11 == 3;
            node.silent = n % 4 == 1;
            through = stage.run (samples) && through;
            through = node.run (samples) && through;
        }
        same = kept (ofStage, stage) && same;
        same = kept (ofNode, node) && same;
    }
    check (same, as + ": what they keep is what they were given, where the host said");
    check (through, as + ": the sound itself passes untouched");
}

void sound (Link& link)
{
    std::printf ("sound: what the Nodes and the Stage keep of it\n");
    soundOf<float> (link, 2);
    soundOf<float> (link, 1);
    soundOf<double> (link, 2);
    soundOf<double> (link, 1);
    check (rows (link).empty (), "ended: no slot");

    Driven<float> node (false, 2, 48000.0);
    MixDome::SoundReader reader;
    check (reader.open (soundKey (link, false)), "a Node alone has its memory");
    std::vector<MixDome::SoundBlock> blocks;
    std::vector<float> got;
    for (int i = 0; i < 20; ++i)
        node.run (512);
    reader.take (blocks, got);
    check (blocks.empty (), "with no Stage it keeps nothing");
    Driven<float> stage (true, 2, 48000.0);
    node.given.clear ();
    stage.run (512);
    node.run (512);
    node.run (512);
    reader.take (blocks, got);
    check (blocks.size () == 2 && got == node.given && (blocks[0].flags & MixDome::kSoundFresh) && !(blocks[1].flags & MixDome::kSoundFresh),
           "a Stage there, it begins, and says that it begins");

    // asleep: silence is told as such, and the first block with sound is there whole
    node.silent = true;
    node.given.clear ();
    for (int i = 0; i < 100; ++i)
        node.run (512);
    node.silent = false;
    node.run (512);
    reader.take (blocks, got);
    bool told = blocks.size () == 101 && got == node.given;
    for (size_t i = 0; told && i < blocks.size (); ++i)
        told = ((blocks[i].flags & MixDome::kSoundSilent) != 0) == (i < 100);
    check (told, "silence is told as silence, and the first sound after it is whole");

    // rendering to a file: no frames, no sound, the hops go on and say so
    uint32_t at = 1;
    while (link.slot (at).sound.load () != soundKey (link, false))
        ++at;
    for (int i = 0; i < 10; ++i)
        node.run (512);
    reader.take (blocks, got);
    const uint64_t frames = link.slot (at).frameCount.load (), hops = link.slot (at).hopCount.load ();
    stage.mode = node.mode = kOffline;
    for (int i = 0; i < 200; ++i)
    {
        stage.run (512);
        node.run (512);
    }
    reader.take (blocks, got);
    check (frames > 0 && link.slot (at).frameCount.load () <= frames + 1 && link.slot (at).hopCount.load () > hops + 50 && blocks.empty (), "while the host renders it rests");
    stage.mode = node.mode = kRealtime;
    node.given.clear ();
    for (int i = 0; i < 40; ++i)
    {
        stage.run (512);
        node.run (512);
    }
    reader.take (blocks, got);
    check (blocks.size () == 40 && got == node.given && (blocks[0].flags & MixDome::kSoundFresh) && link.slot (at).frameCount.load () > frames + 5, "and goes on after");

    const uint64_t key = soundKey (link, false);
    node.instance.deactivate ();
    node.start (48000.0);
    node.given.clear ();
    node.run (512);
    reader.take (blocks, got);
    check (soundKey (link, false) == key && blocks.size () == 1 && got == node.given && (blocks[0].flags & MixDome::kSoundFresh),
           "made active again: the same memory, a fresh start");
    node.instance.deactivate ();
    node.start (96000.0);
    check (soundKey (link, false) != key && reader.open (soundKey (link, false)) && reader.sampleRate () == 96000.0, "another rate: another memory");
    node.instance.end ();
    MixDome::SoundReader late;
    reader.close ();
    // the Stage reads it too, and lets it go when it next looks (with no window, every ten seconds)
    bool there = late.open (key);
    for (int i = 0; i < 600 && there; ++i)
    {
        late.close ();
        std::this_thread::sleep_for (std::chrono::milliseconds (25));
        there = late.open (key);
    }
    check (!there, "the first rate's memory is gone");
}

// A bus's two ends on a track with Nodes around: through a save and a load, a copy, and Studio
// Pro's doubled load.
void buses (Link& link)
{
    using namespace MixDome;
    std::printf ("buses: Bus First and Bus Last\n");
    for (SlotKind kind : {kSlotNode, kSlotFirst, kSlotLast, kSlotStage})
    {
        // the controller each names as its own is there, knows the bypass, and only the Stage's has a window
        Instance one (kind);
        TUID controller {};
        one.component->getControllerClassId (controller);
        const auto c = module->getFactory ().createInstance<IEditController> (VST3::UID::fromTUID (controller));
        const bool made = c && c->initialize (&hostApp) == kResultOk;
        bool window = false;
        if (made)
        {
            if (IPlugView* view = c->createView (ViewType::kEditor))
            {
                window = true;
                view->release ();
            }
        }
        check (made && c->getParameterCount () == 1 && window == (kind == kSlotStage), "kind " + std::to_string (kind) + ": its controller");
        if (made)
            c->terminate ();
    }

    std::vector<char> savedFirst, savedLast;
    {
        Instance node (kSlotNode), first (kSlotFirst), last (kSlotLast), stage (kSlotStage);
        node.tell ("Kick", 2);
        first.tell ("Drums", 1);
        last.tell ("Drums", 1);
        stage.tell ("Master", 0);
        for (Instance* i : {&stage, &node, &first, &last})
            i->activate ();
        for (int k = 0; k < 20; ++k)
            for (Instance* i : {&node, &first, &last, &stage})
                i->process ();
        const auto r = rows (link);
        check (r.size () == 4 && r[0].kind == kSlotStage && r[1].kind == kSlotNode && r[2].kind == kSlotFirst && r[3].kind == kSlotLast,
               "four slots, each of its kind");
        check (r.size () == 4 && r[2].hostName == "Drums" && r[3].hostName == "Drums", "the bus's ends carry its track's name");
        check (r.size () == 4 && r[2].heartbeat == 20 && r[3].heartbeat == 20, "they write their slots");
        auto scene = std::make_unique<Scene> ();
        bool seen = false;
        for (int i = 0; i < 60 && !seen; ++i)
        {
            std::this_thread::sleep_for (std::chrono::milliseconds (25));
            seen = readScene (link.scene (), *scene) && scene->parts == 2;
        }
        check (seen && scene->part[0].slot == 0 && scene->part[1].slot == 1, "the scene: the mix and the Node only");
        // what a window may come to set for a bus is saved as a Node's is
        PartSettings set {};
        set.flags = kSetName;
        putName (set.name, std::string ("All drums"));
        writeSettings (link, 2, set);
        savedFirst = first.save ();
        savedLast = last.save ();
    }
    check (rows (link).empty (), "ended: no slot");
    const Saved idFirst = parse (savedFirst), idLast = parse (savedLast);
    check (std::memcmp (idFirst.id, idLast.id, 16) != 0 && idFirst.name == "All drums" && idLast.name.empty (), "saved: identities of their own, and the setting");

    // loaded twice, the sets active by turns
    Instance fA (kSlotFirst), lA (kSlotLast);
    fA.load (savedFirst);
    lA.load (savedLast);
    fA.activate ();
    lA.activate ();
    Instance fB (kSlotFirst), lB (kSlotLast);
    fB.load (savedFirst);
    lB.load (savedLast);
    fA.deactivate ();
    lA.deactivate ();
    fB.activate ();
    lB.activate ();
    auto r = rows (link);
    const Row* f = withId (r, idFirst.id);
    const Row* l = withId (r, idLast.id);
    check (r.size () == 2 && f && l && f->kind == kSlotFirst && l->kind == kSlotLast && f->userName == "All drums",
           "a doubled load: the second set takes both slots, each of its kind");
    // a copy of an active one is another bus's
    Instance copy (kSlotFirst);
    copy.load (savedFirst);
    copy.activate ();
    r = rows (link);
    check (r.size () == 3 && withId (r, idFirst.id), "a copy has a slot and an identity of its own");
    for (Instance* i : {&fA, &lA, &fB, &lB, &copy})
        i->end ();
    check (rows (link).empty (), "ended: no slot");

    Driven<float> stage (kSlotStage, 2, 48000.0), first (kSlotFirst, 2, 48000.0), last (kSlotLast, 1, 48000.0);
    SoundReader ofFirst, ofLast;
    bool same = ofFirst.open (link.slot (1).sound.load ()) && ofLast.open (link.slot (2).sound.load ());
    for (int i = 0; i < 40; ++i)
    {
        stage.run (512);
        same = first.run (512) && last.run (333) && kept (ofFirst, first) && kept (ofLast, last) && same;
    }
    check (same, "they keep their sound, and pass it untouched");
    bool measured = true;
    for (uint32_t i : {1u, 2u})
        measured = measured && link.slot (i).hopCount.load () > 0 && link.slot (i).frameCount.load () > 0;
    check (measured, "they measure as a Node does");
}

// The FX Return: a Node for an effect return, marked so from the start.
void returns (Link& link)
{
    using namespace MixDome;
    std::printf ("returns: the FX Return\n");
    const auto marked = [] (const Row* r) { return r && r->kind == kSlotNode && (r->setFlags & kSetRole) && r->role == kRoleReturn; };
    {
        // its own controller, which knows the bypass and has no window
        Instance one (returnClass), node (kSlotNode);
        TUID controller {}, nodes {};
        one.component->getControllerClassId (controller);
        node.component->getControllerClassId (nodes);
        const auto c = module->getFactory ().createInstance<IEditController> (VST3::UID::fromTUID (controller));
        const bool made = c && c->initialize (&hostApp) == kResultOk;
        bool window = false;
        if (made)
            if (IPlugView* view = c->createView (ViewType::kEditor))
            {
                window = true;
                view->release ();
            }
        check (made && std::memcmp (controller, nodes, sizeof (TUID)) != 0 && c->getParameterCount () == 1 && !window,
               "its controller: its own, the bypass, no window");
        if (made)
            c->terminate ();
    }

    std::vector<char> savedReturn, savedChanged, savedNode;
    uint8_t idReturn[16] {};
    {
        Instance stage (kSlotStage), node (kSlotNode), reverb (returnClass);
        auto r = rows (link);
        check (r.size () == 3 && marked (&r[2]) && !(r[1].setFlags & kSetRole), "made: a Node slot marked a return, before it is active; the Node's is not");
        stage.tell ("Master", 0);
        node.tell ("Vocal", 1);
        reverb.tell ("Hall", 2);
        for (Instance* i : {&stage, &node, &reverb})
            i->activate ();
        for (int k = 0; k < 20; ++k)
            for (Instance* i : {&node, &reverb, &stage})
                i->process ();
        r = rows (link);
        check (r.size () == 3 && marked (&r[2]) && r[2].hostName == "Hall" && r[2].heartbeat == 20, "active: still a return, with its track's name, writing its slot");
        auto scene = std::make_unique<Scene> ();
        bool seen = false;
        for (int i = 0; i < 60 && !seen; ++i)
        {
            std::this_thread::sleep_for (std::chrono::milliseconds (25));
            seen = readScene (link.scene (), *scene) && scene->parts == 3;
        }
        check (seen, "the scene: the mix, the Node and the return");
        std::memcpy (idReturn, r[2].id, 16);
        savedReturn = reverb.save ();
        savedNode = node.save ();
        // the user makes it a bus in the window
        PartSettings set {};
        readSettings (link, 2, set);
        set.role = kRoleBus;
        writeSettings (link, 2, set);
        savedChanged = reverb.save ();
    }
    check (rows (link).empty (), "ended: no slot");

    {
        // loaded: as saved, a return
        Instance reverb (returnClass);
        reverb.load (savedReturn);
        reverb.activate ();
        auto r = rows (link);
        check (r.size () == 1 && marked (withId (r, idReturn)), "loaded: the same identity, a return");
    }
    {
        // the role the user chose is the one loaded
        Instance reverb (returnClass);
        reverb.load (savedChanged);
        reverb.activate ();
        auto r = rows (link);
        check (r.size () == 1 && r[0].role == kRoleBus && (r[0].setFlags & kSetRole), "loaded: the role the user chose, not the return");
    }
    {
        // a Node's state, with no role set, loaded into an FX Return: the Node's settings
        Instance reverb (returnClass);
        reverb.load (savedNode);
        reverb.activate ();
        auto r = rows (link);
        check (r.size () == 1 && !(r[0].setFlags & kSetRole), "a Node's state loaded into it: the Node's settings");
    }
    {
        // Studio Pro's doubled load: the second set takes the slot over, still a return
        Instance a (returnClass);
        a.load (savedReturn);
        a.activate ();
        Instance b (returnClass);
        b.load (savedReturn);
        a.deactivate ();
        b.activate ();
        auto r = rows (link);
        check (r.size () == 1 && marked (withId (r, idReturn)), "a doubled load: the second set takes the slot over, a return");
    }
}

} // namespace

int main (int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf (stderr, "usage: activation_test <MixDome.vst3>\n");
        return 2;
    }
    std::string error;
    module = VST3::Hosting::Module::create (argv[1], error);
    if (!module)
    {
        std::fprintf (stderr, "could not load %s: %s\n", argv[1], error.c_str ());
        return 2;
    }
    for (const auto& info : module->getFactory ().classInfos ())
    {
        if (info.category () != kVstAudioEffectClass)
            continue;
        if (info.name () == "MixDome Node")
            nodeClass = info.ID ();
        else if (info.name () == "MixDome FX Return")
            returnClass = info.ID ();
        else if (info.name () == "MixDome Bus First")
            firstClass = info.ID ();
        else if (info.name () == "MixDome Bus Last")
            lastClass = info.ID ();
        else if (info.name () == "MixDome Stage")
            stageClass = info.ID ();
    }
    findModule ();
    std::shared_ptr<Link> link = Link::forThisDaw (&error);
    if (!link)
    {
        std::fprintf (stderr, "no link: %s\n", error.c_str ());
        return 2;
    }
    std::printf ("module %s, link of process %u\n", argv[1], static_cast<unsigned> (MixDome::Os::currentProcessId ()));

    const Session saved = firstSession (*link);
    check (rows (*link).empty (), "the first session ended: no slot");
    std::printf ("saved: Stage %s, Kick %s, Snare %s\n", hex (saved.stageId.id).c_str (), hex (saved.kickId.id).c_str (),
                 hex (saved.snareId.id).c_str ());
    doubled (*link, saved);
    copy (*link, saved);
    check (rows (*link).empty (), "ended: no slot");
    copyIdle (*link, saved);
    check (rows (*link).empty (), "ended: no slot");
    stages (*link);
    again (*link, saved);
    check (rows (*link).empty (), "ended: no slot");
    sound (*link);
    check (rows (*link).empty (), "ended: no slot");
    buses (*link);
    check (rows (*link).empty (), "ended: no slot");
    returns (*link);
    check (rows (*link).empty (), "ended: no slot");

    std::printf ("%s: %d of %d checks passed\n", failures == 0 ? "PASS" : "FAIL", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
