// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The only part of the link that knows the operating system: memory shared between
// processes, processes themselves, and a thread's sleep to a moment. One
// implementation file per system (only os_win.cpp so far).
// Nothing here is for an audio thread.

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace MixDome::Os {

struct SharedMemory
{
    void* data = nullptr;
    size_t size = 0;
    bool created = false;   // this call made it (it starts filled with zeros)
    void* handle = nullptr;
};

// Makes the named memory of that size, or opens it when it exists. With create false it is
// only opened (size 0: all of it). False, with a reason in error, when it cannot be had.
bool openShared (const std::string& name, size_t size, bool create, SharedMemory& out, std::string* error = nullptr);
void closeShared (SharedMemory& memory) noexcept;

uint32_t currentProcessId () noexcept;

// The process the user knows as the DAW: this one, or, when this is a DAW's helper process
// for plug-ins (REAPER's reaper_host, Bitwig's plug-in host and audio engine), the first
// process above it that is none.
uint32_t dawProcessId () noexcept;

// When a process began (a number that tells two processes with the same ID apart), or 0
// when there is no such process.
uint64_t processStart (uint32_t pid) noexcept;

// Processor time this process has used so far, seconds (for tools).
double processSeconds () noexcept;

// True while the process with that ID that began at that time still runs.
bool processAlive (uint32_t pid, uint64_t start) noexcept;

// The IDs of the running processes whose program file has this name (for tools).
std::vector<uint32_t> processesNamed (const std::string& exeName);

// The calling thread below normal priority (the Stage's analysis): on a busy computer it gives
// way to the host's threads and to other programs, so that under full load the picture slows,
// never the host. False when the system refuses it (the thread then runs as it was).
bool lowerThisThread () noexcept;

// A thread lowered so back to normal, by whoever waits for its end: under full load it might not
// get to run for seconds. thread: std::thread's native_handle ().
bool raiseThread (void* thread) noexcept;

// A thread's sleeps to moments on std::chrono::steady_clock (the Stage's analysis, a step every
// 50 ms), each ending after its moment, never before it, whatever timer the system runs
// (measured in REAPER: 0.6 to 0.7 ms after it in median, 2.6 ms at most). A plain sleep on Windows ends on the system timer's tick, 15.6 ms
// unless some program asks for a finer one, and Windows 11 may not grant a minimized program's
// request: the analysis then woke up to 18 ms late, at the tick with every other sleeper, and
// a step took a fifth longer. A high-resolution waitable timer ends on its own and
// asks the system for no finer tick; where there is none (Windows before 10 1803), a plain sleep.
// One thread's: not to be shared.
class Sleeper
{
public:
    Sleeper () noexcept;
    ~Sleeper ();
    Sleeper (const Sleeper&) = delete;
    Sleeper& operator= (const Sleeper&) = delete;

    void until (std::chrono::steady_clock::time_point moment) noexcept;
    bool precise () const noexcept { return timer_ != nullptr; } // the waitable timer, not a plain sleep

private:
    void* timer_ = nullptr;
};

} // namespace MixDome::Os
