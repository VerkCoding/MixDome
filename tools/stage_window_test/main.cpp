// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// stage_window_test [--seconds S] [--parts N] [--cycles C] [--open-ms MS] [--quick Q] [--hold] [--keys]
//
// The Stage's window (ui/host) outside any host, with made-up scenes: a link of its
// own with the Stage's slot held, a thread that writes a scene 20 times a second as
// the Stage's analysis does (N parts circling, each falling silent now and then), and a
// top-level window holding the Stage's window. With --cycles it opens and closes the Stage's window C times (each open --open-ms),
// then Q more times closing it within 100 ms of opening (choc's issue #71). At the end it
// prints, as JSON, what the link's viewer block counted, the page's last report, and the
// WebView2 processes of this program before, during and after. --hold keeps the window open
// until it is closed by hand. --keys writes every key message this program's own message loop
// is given (as a host's would be), to see which keys typed into the page reach a host.

#include "core/link/link.h"
#include "core/link/labels.h"
#include "core/link/scene_time.h"
#include "core/link/slot_io.h"
#include "ui/host/stage_window.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace MixDome;

namespace {

std::unique_ptr<StageWindow> stage;
std::shared_ptr<Link> link;
std::atomic<bool> stop {false};

LRESULT CALLBACK mainProc (HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_SIZE && stage)
        stage->setBounds (LOWORD (lp), HIWORD (lp));
    if (msg == WM_DESTROY)
    {
        PostQuitMessage (0);
        return 0;
    }
    return DefWindowProcW (h, msg, wp, lp);
}

// msedgewebview2.exe processes started from this one, and theirs
int webViewProcesses ()
{
    HANDLE snap = CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return -1;
    PROCESSENTRY32W e {};
    e.dwSize = sizeof (e);
    struct P { DWORD pid, parent; bool webview; };
    std::vector<P> all;
    for (BOOL ok = Process32FirstW (snap, &e); ok; ok = Process32NextW (snap, &e))
        all.push_back ({e.th32ProcessID, e.th32ParentProcessID, _wcsicmp (e.szExeFile, L"msedgewebview2.exe") == 0});
    CloseHandle (snap);
    std::vector<DWORD> mine {GetCurrentProcessId ()};
    int count = 0;
    for (bool grew = true; grew;)
    {
        grew = false;
        for (const P& p : all)
            if (p.webview && std::find (mine.begin (), mine.end (), p.pid) == mine.end () && std::find (mine.begin (), mine.end (), p.parent) != mine.end ())
            {
                mine.push_back (p.pid);
                ++count;
                grew = true;
            }
    }
    return count;
}

// a scene as the Stage's analysis writes it: behind the sequence number
void writeScenes (int parts)
{
    auto local = std::make_unique<Scene> ();
    uint64_t number = 0;
    const auto t0 = std::chrono::steady_clock::now ();
    while (!stop.load ())
    {
        const double t = std::chrono::duration<double> (std::chrono::steady_clock::now () - t0).count ();
        Scene& s = *local;
        s.number = ++number;
        s.stepMicros = 150.0 + 20.0 * std::sin (t);
        s.stepMicrosMean = 150.0;
        s.parts = static_cast<uint32_t> (parts + 1);
        s.unexplained = static_cast<float> (0.06 + 0.04 * std::sin (t * 0.2));
        s.shift = 0.02f;
        ScenePart& m = s.part[0];
        m = ScenePart {};
        m.slot = 0;
        m.flags = kSceneStage | kSceneRunning;
        m.x = 0.3f;
        m.y = 400.0f;
        m.width = 22.0f;
        for (int i = 1; i <= parts; ++i)
        {
            ScenePart& p = s.part[i];
            p = ScenePart {};
            p.slot = static_cast<uint32_t> (i);
            const double phase = t * 0.35 + i * 0.7;
            const bool silent = std::fmod (t + i * 1.3, 11.0) > 9.5; // 1.5 s of silence in every 11
            p.flags = kSceneRunning | (silent ? kSceneSilent : 0u);
            p.x = static_cast<float> (28.0 * std::sin (phase));
            p.y = static_cast<float> (std::exp2 (6.0 + 7.0 * (0.5 + 0.5 * std::sin (phase * 0.6 + i))));
            p.z = static_cast<float> (-3.0 - 25.0 * (0.5 + 0.5 * std::cos (phase * 0.8)));
            p.width = static_cast<float> (40.0 + 40.0 * std::sin (phase * 1.3));
            p.lag = 0.01f * static_cast<float> (i);
            p.lagPeak = 30.0f;
            p.hops = 25;
            p.frames = 23;
            // the first two share their sound, each naming the other
            const bool pair = parts >= 2 && i <= 2;
            p.confidence = pair ? 0.5f : 0.97f;
            p.sharesWith = pair ? static_cast<uint32_t> (3 - i) : kSceneNoSlot;
        }
        writeScene (link->scene (), s, sceneMicros ());
        std::this_thread::sleep_for (std::chrono::milliseconds (50));
    }
}

// --keys: every key message the thread's message loop is given, written out
HHOOK keyHook = nullptr;
LRESULT CALLBACK keyMessages (int code, WPARAM wp, LPARAM lp)
{
    if (code >= 0)
    {
        const MSG* m = reinterpret_cast<const MSG*> (lp);
        if (m->message >= WM_KEYFIRST && m->message <= WM_KEYLAST)
        {
            wchar_t cls[64] = {};
            GetClassNameW (m->hwnd, cls, 64);
            const char* kind = m->message == WM_KEYDOWN ? "KEYDOWN" : m->message == WM_KEYUP ? "KEYUP" : m->message == WM_CHAR ? "CHAR"
                             : m->message == WM_SYSKEYDOWN ? "SYSKEYDOWN" : m->message == WM_SYSKEYUP ? "SYSKEYUP" : "other";
            std::fprintf (stderr, "key message %s 0x%02llx to window class %ls (%s)\n", kind, static_cast<unsigned long long> (m->wParam), cls,
                          wp == PM_REMOVE ? "taken" : "looked at");
        }
    }
    return CallNextHookEx (keyHook, code, wp, lp);
}

// --keys: and every key message sent straight to a window of this thread (not through the queue)
HHOOK sentHook = nullptr;
LRESULT CALLBACK keysSent (int code, WPARAM wp, LPARAM lp)
{
    if (code >= 0)
    {
        const CWPSTRUCT* m = reinterpret_cast<const CWPSTRUCT*> (lp);
        if (m->message >= WM_KEYFIRST && m->message <= WM_KEYLAST)
        {
            wchar_t cls[64] = {};
            GetClassNameW (m->hwnd, cls, 64);
            std::fprintf (stderr, "key message 0x%04x (wParam 0x%02llx) sent to window class %ls\n", m->message,
                          static_cast<unsigned long long> (m->wParam), cls);
        }
    }
    return CallNextHookEx (sentHook, code, wp, lp);
}

// pump messages for that long
void runFor (int ms)
{
    const auto end = std::chrono::steady_clock::now () + std::chrono::milliseconds (ms);
    MSG msg;
    while (std::chrono::steady_clock::now () < end)
    {
        while (PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
                return;
            TranslateMessage (&msg);
            DispatchMessageW (&msg);
        }
        MsgWaitForMultipleObjects (0, nullptr, FALSE, 5, QS_ALLINPUT);
    }
}

// a quantile of one of the viewer's histograms (1 ms bins)
double quantileMs (const std::atomic<uint32_t> (&hist)[kViewerLatencyBins], double q)
{
    uint64_t total = 0;
    for (uint32_t i = 0; i < kViewerLatencyBins; ++i)
        total += hist[i].load ();
    if (!total)
        return -1.0;
    uint64_t acc = 0;
    for (uint32_t i = 0; i < kViewerLatencyBins; ++i)
    {
        acc += hist[i].load ();
        if (static_cast<double> (acc) >= q * static_cast<double> (total))
            return i + 1.0; // the bin's upper edge
    }
    return kViewerLatencyBins;
}

} // namespace

int main (int argc, char** argv)
{
    double seconds = 20.0;
    int parts = 16, cycles = 0, openMs = 1500, quick = 0;
    bool hold = false, keys = false;
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if (a == "--seconds" && i + 1 < argc)
            seconds = std::atof (argv[++i]);
        else if (a == "--parts" && i + 1 < argc)
            parts = std::atoi (argv[++i]);
        else if (a == "--cycles" && i + 1 < argc)
            cycles = std::atoi (argv[++i]);
        else if (a == "--open-ms" && i + 1 < argc)
            openMs = std::atoi (argv[++i]);
        else if (a == "--quick" && i + 1 < argc)
            quick = std::atoi (argv[++i]);
        else if (a == "--hold")
            hold = true;
        else if (a == "--keys")
            keys = true;
        else
        {
            std::fprintf (stderr, "usage: stage_window_test [--seconds S] [--parts N] [--cycles C] [--open-ms MS] [--quick Q] [--hold] [--keys]\n");
            return 1;
        }
    }
    if (parts < 0 || parts > static_cast<int> (kNodeSlots))
        parts = 16;
    SetProcessDpiAwarenessContext (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    std::string error;
    link = Link::open ("Local\\MixDome-window-test-" + std::to_string (GetCurrentProcessId ()), true, &error);
    if (!link)
    {
        std::fprintf (stderr, "no link: %s\n", error.c_str ());
        return 2;
    }
    // slot 0 held as the Stage holds it: a window whose link has no Stage there
    // shows no scene (a second Stage's window after the first was removed)
    {
        uint8_t id[16];
        Link::newId (id);
        if (link->claimStage (Link::newToken (), id) != 0)
        {
            std::fprintf (stderr, "the Stage's slot not taken\n");
            return 2;
        }
    }
    // the parts' slots taken, and what a host would say of their tracks: names (one in
    // Vietnamese), colours (one track with none, one in a host's plain grey)
    for (int i = 1; i <= parts; ++i)
    {
        uint8_t id[16];
        Link::newId (id);
        const int slot = link->claimNode (Link::newToken (), id);
        if (slot < 0)
            break;
        HostLabels h {};
        h.flags = kHostName | kHostIndex | (i % 5 == 3 ? 0u : kHostColour);
        h.index = i;
        h.colour = i % 5 == 4 ? 0xFF656768u : 0xFF000000u | ((static_cast<uint32_t> (i) * 2654435761u) & 0xFFFFFFu);
        putName (h.name, i == 2 ? std::string ("Bass \xC4\x90\xC3\xA0n b\xE1\xBA\xA7u") : "Track " + std::to_string (i));
        writeHostLabels (*link, static_cast<uint32_t> (slot), h);
    }
    if (keys)
    {
        keyHook = SetWindowsHookExW (WH_GETMESSAGE, keyMessages, nullptr, GetCurrentThreadId ());
        sentHook = SetWindowsHookExW (WH_CALLWNDPROC, keysSent, nullptr, GetCurrentThreadId ());
    }
    std::thread writer (writeScenes, parts);

    WNDCLASSEXW wc {};
    wc.cbSize = sizeof (wc);
    wc.lpfnWndProc = mainProc;
    wc.hInstance = GetModuleHandleW (nullptr);
    wc.hCursor = LoadCursorA (nullptr, IDC_ARROW);
    wc.lpszClassName = L"MixDomeStageWindowTest";
    RegisterClassExW (&wc);
    HWND main = CreateWindowExW (0, wc.lpszClassName, L"MixDome Stage: window test", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT,
                                 CW_USEDEFAULT, 1000, 680, nullptr, nullptr, wc.hInstance, nullptr);
    ShowWindow (main, SW_SHOW);
    RECT rc;
    GetClientRect (main, &rc);
    const int before = webViewProcesses ();
    int during = -1, maxDuring = 0;
    double openSeconds = 0.0; // a single opening's length, for the timer's rate
    auto open = [&] {
        GetClientRect (main, &rc);
        stage = std::make_unique<StageWindow> (main, rc.right - rc.left, rc.bottom - rc.top, link);
    };

    if (cycles > 0 || quick > 0)
    {
        for (int c = 0; c < cycles; ++c)
        {
            open ();
            runFor (openMs);
            maxDuring = std::max (maxDuring, webViewProcesses ());
            stage.reset ();
            runFor (300);
        }
        for (int q = 0; q < quick; ++q)
        {
            open ();
            runFor (20 + (q * 37) % 80); // closed within 100 ms of opening
            stage.reset ();
            runFor (200);
        }
        runFor (1500);
    }
    else
    {
        open ();
        const auto openedAt = std::chrono::steady_clock::now ();
        if (hold)
        {
            MSG msg;
            while (GetMessageW (&msg, nullptr, 0, 0) > 0)
            {
                TranslateMessage (&msg);
                DispatchMessageW (&msg);
            }
        }
        else
            runFor (static_cast<int> (seconds * 1000.0));
        during = webViewProcesses ();
        maxDuring = during;
        openSeconds = std::chrono::duration<double> (std::chrono::steady_clock::now () - openedAt).count ();
        stage.reset ();
        runFor (1500);
    }
    const int after = webViewProcesses ();
    stop.store (true);
    writer.join ();
    if (IsWindow (main))
        DestroyWindow (main);

    // what the page set, slot by slot
    for (int i = 1; i <= parts; ++i)
    {
        PartSettings p {};
        if (readSettings (*link, static_cast<uint32_t> (i), p) && p.flags)
            std::fprintf (stderr, "slot %d set: flags %u, colour %06x, role %u, hidden %u, name '%s'\n", i, p.flags, p.colour, p.role, p.hidden, p.name);
    }
    const Viewer& v = link->viewer ();
    std::string report;
    for (int tries = 0; tries < 100; ++tries)
    {
        const uint64_t s1 = v.reportSeq.load (std::memory_order_acquire);
        if (s1 & 1)
            continue;
        report.assign (v.report, v.reportBytes <= kViewerReportBytes ? v.reportBytes : 0);
        std::atomic_thread_fence (std::memory_order_acquire);
        if (v.reportSeq.load (std::memory_order_relaxed) == s1)
            break;
    }
    const uint64_t pushed = v.pushed.load ();
    std::printf ("{\"opened\": %llu, \"closed\": %llu, \"failed\": %llu, \"ticks\": %llu, \"seen\": %llu, \"pushed\": %llu, \"drawn\": %llu, "
                 "\"unanswered\": %llu, \"ticksPerSecond\": %.1f, \"latencyMedianMs\": %.0f, \"latencyP95Ms\": %.0f, \"fromWriteMedianMs\": %.0f, "
                 "\"fromWriteP95Ms\": %.0f, \"pushMicrosMean\": %.1f, \"reports\": %llu, "
                 "\"partsChecked\": %llu, \"partsMismatched\": %llu, \"webviewProcesses\": {\"before\": %d, \"during\": %d, \"max\": %d, \"after\": %d},\n"
                 " \"report\": %s}\n",
                 static_cast<unsigned long long> (v.opened.load ()), static_cast<unsigned long long> (v.closed.load ()),
                 static_cast<unsigned long long> (v.failed.load ()), static_cast<unsigned long long> (v.ticks.load ()),
                 static_cast<unsigned long long> (v.seen.load ()), static_cast<unsigned long long> (pushed),
                 static_cast<unsigned long long> (v.drawn.load ()), static_cast<unsigned long long> (v.unanswered.load ()),
                 openSeconds > 0.0 ? static_cast<double> (v.ticks.load ()) / openSeconds : 0.0, quantileMs (v.latency, 0.5),
                 quantileMs (v.latency, 0.95), quantileMs (v.fromWrite, 0.5), quantileMs (v.fromWrite, 0.95), pushed ? static_cast<double> (v.pushMicros.load ()) / static_cast<double> (pushed) : 0.0,
                 static_cast<unsigned long long> (v.reports.load ()), static_cast<unsigned long long> (v.partsChecked.load ()),
                 static_cast<unsigned long long> (v.partsMismatched.load ()), before, during, maxDuring, after,
                 report.empty () ? "null" : report.c_str ());
    return 0;
}
