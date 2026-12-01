# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 VerkCoding
"""The threads a process runs that were started inside one module, seen from outside.

    python threads_in.py --pid <process ID> [--module MixDome.vst3]

Prints one line of JSON: the process's thread count, its private memory, where the module
lies, and every thread whose start address lies inside the module, with the CPU time it has
used (two ways: Windows' user and kernel times, counted on the system timer's tick, and the
thread's cycle count turned into seconds by the counter's rate, measured on this script's own
thread); and the WebView2 processes (msedgewebview2.exe) descended from the process.
MixDome is built with the static runtime (/MT), so a std::thread it starts begins in the
module's own copy of the runtime: such threads are MixDome's, and only MixDome's.

Use it for the Stage's analysis thread: its cost (CPU time over a stretch of wall time) and
that none is left behind when the Stage is removed.

The tick count charges a whole tick to the thread that runs when the tick comes: right for a
thread that wakes at random times, far off for one that wakes on the tick itself, as the Stage's
analysis does (a step every 50 ms on the clock). The cycle count has no such fault.
Windows only; ctypes, no other package. Exit code 0 when the process was read, 2 otherwise.
"""
from __future__ import annotations

import argparse
import ctypes
import json
import sys
import time
from ctypes import wintypes

TH32CS_SNAPTHREAD = 0x4
TH32CS_SNAPMODULE = 0x8
TH32CS_SNAPMODULE32 = 0x10
THREAD_QUERY_INFORMATION = 0x40
PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
PROCESS_VM_READ = 0x10
INVALID_HANDLE = ctypes.c_void_p(-1).value
ThreadQuerySetWin32StartAddress = 9


class THREADENTRY32(ctypes.Structure):
    _fields_ = [("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD), ("th32ThreadID", wintypes.DWORD),
                ("th32OwnerProcessID", wintypes.DWORD), ("tpBasePri", wintypes.LONG), ("tpDeltaPri", wintypes.LONG),
                ("dwFlags", wintypes.DWORD)]


class MODULEENTRY32W(ctypes.Structure):
    _fields_ = [("dwSize", wintypes.DWORD), ("th32ModuleID", wintypes.DWORD), ("th32ProcessID", wintypes.DWORD),
                ("GlblcntUsage", wintypes.DWORD), ("ProccntUsage", wintypes.DWORD), ("modBaseAddr", ctypes.c_void_p),
                ("modBaseSize", wintypes.DWORD), ("hModule", wintypes.HMODULE), ("szModule", ctypes.c_wchar * 256),
                ("szExePath", ctypes.c_wchar * 260)]


class PROCESS_MEMORY_COUNTERS_EX(ctypes.Structure):
    _fields_ = [("cb", wintypes.DWORD), ("PageFaultCount", wintypes.DWORD), ("PeakWorkingSetSize", ctypes.c_size_t),
                ("WorkingSetSize", ctypes.c_size_t), ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
                ("QuotaPagedPoolUsage", ctypes.c_size_t), ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
                ("QuotaNonPagedPoolUsage", ctypes.c_size_t), ("PagefileUsage", ctypes.c_size_t),
                ("PeakPagefileUsage", ctypes.c_size_t), ("PrivateUsage", ctypes.c_size_t)]


k32 = ctypes.WinDLL("kernel32", use_last_error=True)
ntdll = ctypes.WinDLL("ntdll")
psapi = ctypes.WinDLL("psapi")
k32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
k32.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
k32.Thread32First.argtypes = k32.Thread32Next.argtypes = [wintypes.HANDLE, ctypes.POINTER(THREADENTRY32)]
k32.Module32FirstW.argtypes = k32.Module32NextW.argtypes = [wintypes.HANDLE, ctypes.POINTER(MODULEENTRY32W)]
k32.OpenThread.restype = wintypes.HANDLE
k32.OpenThread.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
k32.OpenProcess.restype = wintypes.HANDLE
k32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
k32.CloseHandle.argtypes = [wintypes.HANDLE]
k32.GetThreadTimes.argtypes = [wintypes.HANDLE] + [ctypes.POINTER(wintypes.FILETIME)] * 4
k32.QueryThreadCycleTime.argtypes = [wintypes.HANDLE, ctypes.POINTER(ctypes.c_ulonglong)]
k32.GetCurrentThread.restype = wintypes.HANDLE
ntdll.NtQueryInformationThread.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.ULONG, ctypes.c_void_p]
psapi.GetProcessMemoryInfo.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD]


def ft_seconds(ft: wintypes.FILETIME) -> float:
    return ((ft.dwHighDateTime << 32) | ft.dwLowDateTime) / 1e7


def module_range(pid: int, name: str):
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid)
    if snap == INVALID_HANDLE:
        return None
    try:
        e = MODULEENTRY32W()
        e.dwSize = ctypes.sizeof(e)
        ok = k32.Module32FirstW(snap, ctypes.byref(e))
        while ok:
            if e.szModule.lower() == name.lower():
                return e.modBaseAddr, e.modBaseAddr + e.modBaseSize, e.szExePath
            ok = k32.Module32NextW(snap, ctypes.byref(e))
    finally:
        k32.CloseHandle(snap)
    return None


def threads_of(pid: int) -> list[int]:
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0)
    if snap == INVALID_HANDLE:
        return []
    out = []
    try:
        e = THREADENTRY32()
        e.dwSize = ctypes.sizeof(e)
        ok = k32.Thread32First(snap, ctypes.byref(e))
        while ok:
            if e.th32OwnerProcessID == pid:
                out.append(e.th32ThreadID)
            ok = k32.Thread32Next(snap, ctypes.byref(e))
    finally:
        k32.CloseHandle(snap)
    return out


class PROCESSENTRY32W(ctypes.Structure):
    _fields_ = [("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD), ("th32ProcessID", wintypes.DWORD),
                ("th32DefaultHeapID", ctypes.c_void_p), ("th32ModuleID", wintypes.DWORD), ("cntThreads", wintypes.DWORD),
                ("th32ParentProcessID", wintypes.DWORD), ("pcPriClassBase", wintypes.LONG), ("dwFlags", wintypes.DWORD),
                ("szExeFile", ctypes.c_wchar * 260)]


TH32CS_SNAPPROCESS = 0x2
k32.Process32FirstW.argtypes = k32.Process32NextW.argtypes = [wintypes.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]


def webview_processes(pid: int) -> int:
    """msedgewebview2.exe processes started from that process, and theirs (the Stage's window)."""
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    if snap == INVALID_HANDLE:
        return -1
    procs = []
    try:
        e = PROCESSENTRY32W()
        e.dwSize = ctypes.sizeof(e)
        ok = k32.Process32FirstW(snap, ctypes.byref(e))
        while ok:
            procs.append((e.th32ProcessID, e.th32ParentProcessID, e.szExeFile.lower() == "msedgewebview2.exe"))
            ok = k32.Process32NextW(snap, ctypes.byref(e))
    finally:
        k32.CloseHandle(snap)
    mine, count, grew = {pid}, 0, True
    while grew:
        grew = False
        for p, parent, webview in procs:
            if webview and p not in mine and parent in mine:
                mine.add(p)
                count += 1
                grew = True
    return count


def cycles(h) -> int | None:
    n = ctypes.c_ulonglong()
    return n.value if k32.QueryThreadCycleTime(h, ctypes.byref(n)) else None


def cycle_rate() -> float | None:
    """Cycles a second of the counter QueryThreadCycleTime reads (the processor's time-stamp
    counter, which runs at one rate whatever the clock speed): this thread's own count over
    50 ms of spinning, the most of five tries, since a switch away only lowers it."""
    me, best = k32.GetCurrentThread(), 0.0
    for _ in range(5):
        c0, t0 = cycles(me), time.perf_counter()
        while time.perf_counter() - t0 < 0.05:
            pass
        c1, t1 = cycles(me), time.perf_counter()
        if c0 is None or c1 is None:
            return None
        best = max(best, (c1 - c0) / (t1 - t0))
    return best


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--pid", type=int, required=True)
    ap.add_argument("--module", default="MixDome.vst3")
    a = ap.parse_args()

    tids = threads_of(a.pid)
    if not tids:
        print(json.dumps({"error": f"no process {a.pid}"}))
        return 2
    report = {"pid": a.pid, "threads": len(tids), "module": None, "inModule": [], "webviewProcesses": webview_processes(a.pid)}
    proc = k32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, False, a.pid)
    if proc:
        pmc = PROCESS_MEMORY_COUNTERS_EX()
        pmc.cb = ctypes.sizeof(pmc)
        if psapi.GetProcessMemoryInfo(proc, ctypes.byref(pmc), pmc.cb):
            report["privateBytes"] = pmc.PrivateUsage
        k32.CloseHandle(proc)
    rng = module_range(a.pid, a.module)
    if rng:
        lo, hi, path = rng
        report["module"] = {"name": a.module, "path": path, "base": hex(lo), "size": hi - lo}
        report["cycleRate"] = cycle_rate()
        for tid in tids:
            h = k32.OpenThread(THREAD_QUERY_INFORMATION, False, tid)
            if not h:
                continue
            try:
                start = ctypes.c_void_p()
                if ntdll.NtQueryInformationThread(h, ThreadQuerySetWin32StartAddress, ctypes.byref(start), ctypes.sizeof(start), None) != 0:
                    continue
                if start.value is None or not (lo <= start.value < hi):
                    continue
                c, x, k, u = (wintypes.FILETIME() for _ in range(4))
                timed = k32.GetThreadTimes(h, ctypes.byref(c), ctypes.byref(x), ctypes.byref(k), ctypes.byref(u))
                # Windows gives a freed thread ID to a new thread: the ID with its creation time names one thread
                # (the time as text: 100-ns ticks since 1601 are more than a double holds exactly)
                report["inModule"].append({"tid": tid, "created": str((c.dwHighDateTime << 32) | c.dwLowDateTime) if timed else None,
                                           "start": hex(start.value), "cpu": ft_seconds(k) + ft_seconds(u) if timed else None,
                                           "cycles": cycles(h)})
            finally:
                k32.CloseHandle(h)
    print(json.dumps(report))
    return 0


if __name__ == "__main__":
    sys.exit(main())
