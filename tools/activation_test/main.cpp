// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// activation_test <MixDome.vst3>
//
// Loads the built plug-in as a host does and calls its instances in the orders the hosts were
// seen to call them, with no DAW: this program is the DAW, and the link is its own.
// It reads the link as link_dump does, and counts the threads started inside the plug-in's
// module (the Stages' analysis).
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
//              holder is not, and only one analysis thread runs.
//   again      made inactive and active again with nobody else: the same slot, the same
//              generation.
//
// Exit code: 0 when every check passed, 1 when one failed, 2 when the plug-in could not be
// loaded.

#include "core/link/labels.h"
#include "core/link/link.h"
#include "core/link/slot_io.h"

#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivstmessage.h"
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

// The analysis threads in the module, once they have settled (a thread ends a step after its
// Stage lost the slot, and starts as its Stage is made active).
int analysisThreads (int expected)
{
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
VST3::UID nodeClass, stageClass;

struct Instance
{
    IPtr<IComponent> component;
    FUnknownPtr<IAudioProcessor> processor;
    HostProcessData data;
    bool processing = false;

    explicit Instance (bool stage)
    {
        component = module->getFactory ().createInstance<IComponent> (stage ? stageClass : nodeClass);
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
    uint8_t id[16];
    uint32_t generation;
    uint64_t heartbeat;
    std::string hostName;
    std::string userName;
    uint32_t role;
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
    check (analysisThreads (1) == 1, "one analysis thread");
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
    check (analysisThreads (1) == 1, "one analysis thread, the second Stage's");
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
    check (analysisThreads (1) == 1, "one analysis thread, the first Stage's");
    sA.end ();
    kA.end ();
    nA.end ();
    check (rows (link).empty (), "the song closed: no slot");
    check (analysisThreads (0) == 0, "no analysis thread");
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
    check (analysisThreads (1) == 1, "one analysis thread");
    s1->deactivate ();
    s2.deactivate ();
    s2.activate ();
    r = rows (link);
    check (r.size () == 1 && r[0].index == 0 && r[0].hostName == "Main 2", "the first made inactive: the second takes the slot");
    check (analysisThreads (1) == 1, "one analysis thread, the second's");
    const uint64_t beat = r.empty () ? 0 : r[0].heartbeat;
    s2.process ();
    r = rows (link);
    check (!r.empty () && r[0].heartbeat == beat + 1, "the second writes it");
    s1->activate ();
    r = rows (link);
    check (r.size () == 1 && r[0].hostName == "Main 2", "the first made active while the second is: no slot for it");
    s2.end ();
    check (rows (link).empty () && analysisThreads (0) == 0, "the second ended: the slot free, no thread");
    s1->deactivate ();
    s1->activate ();
    r = rows (link);
    check (r.size () == 1 && r[0].hostName == "Main", "the first made active again: the slot free, claimed");
    check (analysisThreads (1) == 1, "one analysis thread");
    s1.reset ();
    check (rows (link).empty () && analysisThreads (0) == 0, "ended: no slot, no thread");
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

    std::printf ("%s: %d of %d checks passed\n", failures == 0 ? "PASS" : "FAIL", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
