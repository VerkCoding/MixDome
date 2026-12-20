// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// os.h for Windows.

#include "os.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <tlhelp32.h>

#include <algorithm>
#include <cwctype>
#include <thread>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002 // Windows 10 1803 and later
#endif

namespace MixDome::Os {

namespace {

std::wstring widen (const std::string& s)
{
    if (s.empty ())
        return {};
    const int n = MultiByteToWideChar (CP_UTF8, 0, s.data (), static_cast<int> (s.size ()), nullptr, 0);
    std::wstring w (static_cast<size_t> (n), L'\0');
    MultiByteToWideChar (CP_UTF8, 0, s.data (), static_cast<int> (s.size ()), w.data (), n);
    return w;
}

std::wstring lower (std::wstring s)
{
    std::transform (s.begin (), s.end (), s.begin (), [] (wchar_t c) { return static_cast<wchar_t> (std::towlower (c)); });
    return s;
}

void say (std::string* error, const char* what)
{
    if (error)
        *error = std::string (what) + " (Windows error " + std::to_string (GetLastError ()) + ")";
}

struct ProcessRow
{
    uint32_t pid, parent;
    std::wstring name;
};

std::vector<ProcessRow> processes ()
{
    std::vector<ProcessRow> rows;
    const HANDLE snap = CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return rows;
    PROCESSENTRY32W e;
    e.dwSize = sizeof (e);
    if (Process32FirstW (snap, &e))
        do
            rows.push_back ({e.th32ProcessID, e.th32ParentProcessID, lower (e.szExeFile)});
        while (Process32NextW (snap, &e));
    CloseHandle (snap);
    return rows;
}

// Program files that host plug-ins for a DAW, by the start of their names.
bool isPluginHelper (const std::wstring& name)
{
    for (const wchar_t* start : {L"reaper_host", L"bitwigpluginhost", L"bitwigaudioengine"})
        if (name.rfind (start, 0) == 0)
            return true;
    return false;
}

} // namespace

bool openShared (const std::string& name, size_t size, bool create, SharedMemory& out, std::string* error)
{
    out = SharedMemory {};
    const std::wstring wide = widen (name);
    HANDLE h = nullptr;
    if (create)
    {
        const uint64_t s = size;
        h = CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, static_cast<DWORD> (s >> 32), static_cast<DWORD> (s & 0xFFFFFFFFu),
                                wide.c_str ());
        if (!h)
        {
            say (error, "cannot make the shared memory");
            return false;
        }
        out.created = GetLastError () != ERROR_ALREADY_EXISTS;
    }
    else
    {
        h = OpenFileMappingW (FILE_MAP_ALL_ACCESS, FALSE, wide.c_str ());
        if (!h)
        {
            say (error, "no such shared memory");
            return false;
        }
    }
    void* p = MapViewOfFile (h, FILE_MAP_ALL_ACCESS, 0, 0, size);
    if (!p)
    {
        say (error, "cannot map the shared memory (another size?)");
        CloseHandle (h);
        return false;
    }
    if (size == 0)
    {
        MEMORY_BASIC_INFORMATION info;
        if (VirtualQuery (p, &info, sizeof (info)) == 0)
        {
            say (error, "cannot size the shared memory");
            UnmapViewOfFile (p);
            CloseHandle (h);
            return false;
        }
        size = info.RegionSize;
    }
    out.data = p;
    out.size = size;
    out.handle = h;
    return true;
}

void closeShared (SharedMemory& memory) noexcept
{
    if (memory.data)
        UnmapViewOfFile (memory.data);
    if (memory.handle)
        CloseHandle (static_cast<HANDLE> (memory.handle));
    memory = SharedMemory {};
}

uint32_t currentProcessId () noexcept
{
    return GetCurrentProcessId ();
}

bool lowerThisThread () noexcept
{
    return SetThreadPriority (GetCurrentThread (), THREAD_PRIORITY_BELOW_NORMAL) != 0;
}

bool raiseThread (void* thread) noexcept
{
    return SetThreadPriority (static_cast<HANDLE> (thread), THREAD_PRIORITY_NORMAL) != 0;
}

uint32_t dawProcessId () noexcept
{
    uint32_t pid = GetCurrentProcessId ();
    try
    {
        const std::vector<ProcessRow> rows = processes ();
        for (int climbed = 0; climbed < 4; ++climbed)
        {
            const auto me = std::find_if (rows.begin (), rows.end (), [pid] (const ProcessRow& r) { return r.pid == pid; });
            if (me == rows.end () || !isPluginHelper (me->name))
                break;
            const uint32_t parent = me->parent;
            // a parent that began after its child is another process that got the parent's old ID
            const uint64_t parentStart = processStart (parent), myStart = processStart (pid);
            if (parentStart == 0 || (myStart != 0 && parentStart > myStart))
                break;
            pid = parent;
        }
    }
    catch (...)
    {
    }
    return pid;
}

double processSeconds () noexcept
{
    FILETIME created {}, exited {}, kernel {}, user {};
    if (!GetProcessTimes (GetCurrentProcess (), &created, &exited, &kernel, &user))
        return 0.0;
    const auto of = [] (const FILETIME& t) { return 1e-7 * static_cast<double> ((static_cast<uint64_t> (t.dwHighDateTime) << 32) | t.dwLowDateTime); };
    return of (kernel) + of (user);
}

uint64_t processStart (uint32_t pid) noexcept
{
    const HANDLE h = OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h)
        return 0;
    FILETIME created, exited, kernel, user;
    uint64_t t = 0;
    if (GetProcessTimes (h, &created, &exited, &kernel, &user))
        t = (static_cast<uint64_t> (created.dwHighDateTime) << 32) | created.dwLowDateTime;
    CloseHandle (h);
    return t;
}

bool processAlive (uint32_t pid, uint64_t start) noexcept
{
    const HANDLE h = OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid);
    if (!h)
        return GetLastError () == ERROR_ACCESS_DENIED; // it exists, and is not ours to ask: not dead
    bool alive = WaitForSingleObject (h, 0) == WAIT_TIMEOUT;
    if (alive && start != 0)
    {
        FILETIME created, exited, kernel, user;
        if (GetProcessTimes (h, &created, &exited, &kernel, &user))
            alive = ((static_cast<uint64_t> (created.dwHighDateTime) << 32) | created.dwLowDateTime) == start;
    }
    CloseHandle (h);
    return alive;
}

std::vector<uint32_t> processesNamed (const std::string& exeName)
{
    const std::wstring want = lower (widen (exeName));
    std::vector<uint32_t> out;
    for (const ProcessRow& r : processes ())
        if (r.name == want)
            out.push_back (r.pid);
    return out;
}

Sleeper::Sleeper () noexcept
    : timer_ (CreateWaitableTimerExW (nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS))
{
}

Sleeper::~Sleeper ()
{
    if (timer_)
        CloseHandle (timer_);
}

void Sleeper::until (std::chrono::steady_clock::time_point moment) noexcept
{
    const auto left = moment - std::chrono::steady_clock::now ();
    if (left <= std::chrono::steady_clock::duration::zero ())
        return;
    if (timer_)
    {
        // relative, in 100 ns, rounded up: the timer never ends before the moment
        LARGE_INTEGER due;
        due.QuadPart = -std::chrono::ceil<std::chrono::duration<long long, std::ratio<1, 10000000>>> (left).count ();
        if (SetWaitableTimer (timer_, &due, 0, nullptr, nullptr, FALSE) && WaitForSingleObject (timer_, INFINITE) == WAIT_OBJECT_0)
            return;
    }
    std::this_thread::sleep_until (moment);
}

} // namespace MixDome::Os
