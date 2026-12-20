// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "stage_window.h"

#include "core/link/labels.h"
#include "core/link/scene_time.h"
#include "core/link/slot_io.h"
#include "page_bundle.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <knownfolders.h>
#include <shlobj.h>

// choc's WebView keeps WebView2's data where MixDome says (external/choc/MIXDOME.md)
#define CHOC_WEBVIEW_USER_DATA_FOLDER ::MixDome::webViewDataFolder ()
#include "choc/gui/choc_WebView.h"
#include "choc/text/choc_JSON.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace MixDome {

std::wstring webViewDataFolder ()
{
    PWSTR base = nullptr;
    std::wstring folder;
    if (SHGetKnownFolderPath (FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &base) == S_OK && base)
    {
        folder = std::wstring (base) + L"\\MixDome\\WebView2";
        SHCreateDirectoryExW (nullptr, folder.c_str (), nullptr); // made if absent; WebView2 fills it
    }
    CoTaskMemFree (base);
    return folder;
}

namespace {

using Clock = std::chrono::steady_clock;
constexpr UINT_PTR kTimerId = 1;
// Windows fires a timer on its clock's tick, 15.6 ms unless some program asks for a finer one:
// asked for 16 ms it came every 26.6 ms here (up to 33 ms), asked for 10 ms every 16 ms (up to
// 22 ms), about 64 a second
constexpr UINT kTimerMs = 10;
constexpr auto kAnswerWait = std::chrono::milliseconds (500);          // an unanswered scene is given up after this
constexpr auto kStartWait = std::chrono::seconds (20);                 // a WebView not started by then is given up
constexpr const wchar_t* kClassName = L"MixDomeStageHost3";
int liveWindows = 0; // the UI thread's own count: the window class goes when the last window does

// The page's theme and language as it last told a window (mixdomeTheme, mixdomeLanguage): the
// theme for painting the window in the page's background before WebView2 has drawn the page, the
// language for the window's own words when WebView2 cannot start. Each kept as its name in a file
// in %LOCALAPPDATA%\MixDome (stage-theme, stage-language), so a window opened later, in this
// process or another, starts in it. UI thread only.
const char* const kThemes[] = { "dark", "light", "black", "white" };   // as the page names them
const COLORREF kThemeGround[] = { RGB (0x16, 0x14, 0x06), RGB (0xf2, 0xe9, 0xd0), RGB (0x00, 0x00, 0x00), RGB (0xff, 0xff, 0xff) }; // --bg
const COLORREF kThemeInk[] = { RGB (0xf6, 0xee, 0xda), RGB (0x29, 0x27, 0x16), RGB (0xf2, 0xf2, 0xf2), RGB (0x14, 0x14, 0x14) };    // --ink
const char* const kLanguages[] = { "en", "vi" };
int themeNow = -1;    // -1 not read yet, else an index into kThemes
int languageNow = -1; // -1 not read yet, else an index into kLanguages

std::wstring settingFile (const wchar_t* name)
{
    PWSTR base = nullptr;
    std::wstring file;
    if (SHGetKnownFolderPath (FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &base) == S_OK && base)
        file = std::wstring (base) + L"\\MixDome\\" + name;
    CoTaskMemFree (base);
    return file;
}

// the index of the name the file holds among names, or -1 (no file, or a name not known)
template <size_t N>
int readSetting (const wchar_t* fileName, const char* const (&names)[N])
{
    const std::wstring file = settingFile (fileName);
    FILE* f = nullptr;
    if (file.empty () || _wfopen_s (&f, file.c_str (), L"rb") != 0 || !f)
        return -1;
    char text[16] = {};
    fread (text, 1, sizeof (text) - 1, f);
    fclose (f);
    for (size_t i = 0; i < N; ++i)
        if (std::strncmp (text, names[i], std::strlen (names[i])) == 0)
            return static_cast<int> (i);
    return -1;
}

// the folder is there, made with WebView2's (webViewDataFolder)
void writeSetting (const wchar_t* fileName, const char* name)
{
    const std::wstring file = settingFile (fileName);
    FILE* f = nullptr;
    if (!file.empty () && _wfopen_s (&f, file.c_str (), L"wb") == 0 && f)
    {
        fputs (name, f);
        fclose (f);
    }
}

int theme ()
{
    if (themeNow < 0)
        themeNow = std::max (0, readSetting (L"stage-theme", kThemes));
    return themeNow;
}

// true when it changed; a name not known changes nothing
bool setTheme (std::string_view name)
{
    for (int i = 0; i < 4; ++i)
        if (name == kThemes[i])
        {
            if (theme () == i)
                return false;
            themeNow = i;
            writeSetting (L"stage-theme", kThemes[i]);
            return true;
        }
    return false;
}

// Vietnamese when the page last said so, or before it ever has, when Windows' display language is
int language ()
{
    if (languageNow < 0)
    {
        languageNow = readSetting (L"stage-language", kLanguages);
        if (languageNow < 0)
            languageNow = PRIMARYLANGID (GetUserDefaultUILanguage ()) == LANG_VIETNAMESE ? 1 : 0;
    }
    return languageNow;
}

void setLanguage (std::string_view name)
{
    for (int i = 0; i < 2; ++i)
        if (name == kLanguages[i] && language () != i)
        {
            languageNow = i;
            writeSetting (L"stage-language", kLanguages[i]);
        }
}

HINSTANCE thisModule ()
{
    HMODULE m = nullptr;
    GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                        reinterpret_cast<LPCWSTR> (&thisModule), &m);
    return m;
}

// a number for JavaScript: never NaN or infinite
double finite (double v) { return std::isfinite (v) ? v : 0.0; }

// Whether a WebView2 runtime is there to start, asked of the loader choc carries:
// without one choc's WebView still reports itself made, its start fails unseen, and the window
// stayed empty, the message below never shown. When the loader cannot say, choc is let try.
bool webView2Runtime ()
{
    auto loader = choc::ui::getWebview2LoaderDLL ();
    if (!loader)
        return true;
    using GetVersion = HRESULT (STDAPICALLTYPE*) (PCWSTR, LPWSTR*);
    auto get = reinterpret_cast<GetVersion> (loader.findFunction ("GetAvailableCoreWebView2BrowserVersionString"));
    if (!get)
        return true;
    LPWSTR version = nullptr;
    const HRESULT hr = get (nullptr, &version);
    const bool found = SUCCEEDED (hr) && version != nullptr && version[0] != 0;
    CoTaskMemFree (version);
    return found;
}

// One scene as handed to the page, kept to hold the page's report against.
struct Sent
{
    uint64_t number = 0;
    std::vector<std::array<double, 6>> parts; // slot, x, y, z, width (the layer drawn), heard centre
};

} // namespace

struct StageWindow::Impl
{
    HWND host = nullptr;
    std::shared_ptr<Link> link;
    std::function<void ()> settingsChanged;
    uint64_t labelsSeen = ~uint64_t (0); // the header's labels counter when the page last got them
    std::unique_ptr<choc::ui::WebView> view;
    std::unique_ptr<Scene> scene = std::make_unique<Scene> ();
    bool failed = false, pageReady = false, typing = false;
    bool webViewUp = false;               // choc's WebView has started (ready ())
    Clock::time_point openedAt;

    uint64_t lastSeq = 0;                 // the scene block's sequence number at the last look
    bool pending = false;                 // a scene seen and not yet handed over
    bool stageHeld = true;                // a Stage holds the session's stage (slot 0)
    bool goneSent = false;                // the page told there is none
    Clock::time_point pendingSeenAt;
    uint64_t inFlight = 0;                // the number handed over and not yet answered
    Clock::time_point inFlightSeenAt, inFlightSentAt;
    uint32_t inFlightWritten = 0;         // when the analysis wrote it (sceneMicros)
    std::array<Sent, 4> sent {};          // the last scenes handed over
    size_t sentNext = 0;
    std::string script;

    Viewer* viewer () { return link ? &link->viewer () : nullptr; }

    static LRESULT CALLBACK wndProc (HWND h, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* self = reinterpret_cast<Impl*> (GetWindowLongPtrW (h, GWLP_USERDATA));
        switch (msg)
        {
        case WM_TIMER:
            if (self && wp == kTimerId)
                self->tick ();
            return 0;
        case WM_SIZE:
            if (self && self->view)
                if (HWND v = static_cast<HWND> (self->view->getViewHandle ()))
                    SetWindowPos (v, nullptr, 0, 0, LOWORD (lp), HIWORD (lp), SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint (h, &ps);
            RECT r;
            GetClientRect (h, &r);
            const int th = theme ();
            HBRUSH bg = CreateSolidBrush (kThemeGround[th]); // the page's own background
            FillRect (dc, &r, bg);
            DeleteObject (bg);
            if (self && self->failed)
            {
                SetBkMode (dc, TRANSPARENT);
                SetTextColor (dc, kThemeInk[th]); // the page's text
                const wchar_t* text = language () == 1
                    ? L"Cửa sổ Stage cần Microsoft Edge WebView2, nhưng không khởi động được.\n"
                      L"Hãy cài Microsoft WebView2 Runtime, rồi mở lại cửa sổ này."
                    : L"The stage needs Microsoft Edge WebView2, which could not be started.\n"
                      L"Install Microsoft's WebView2 Runtime, then open this window again.";
                RECT t = r; // the text's height at this width, to centre it
                DrawTextW (dc, text, -1, &t, DT_CENTER | DT_WORDBREAK | DT_CALCRECT);
                RECT d = r;
                d.top = r.top + std::max (0L, ((r.bottom - r.top) - (t.bottom - t.top)) / 2);
                DrawTextW (dc, text, -1, &d, DT_CENTER | DT_WORDBREAK);
            }
            EndPaint (h, &ps);
            return 0;
        }
        default:
            return DefWindowProcW (h, msg, wp, lp);
        }
    }

    static bool registerClass ()
    {
        if (liveWindows++ > 0)
            return true;
        WNDCLASSEXW wc {};
        wc.cbSize = sizeof (wc);
        wc.lpfnWndProc = &Impl::wndProc;
        wc.hInstance = thisModule ();
        wc.hCursor = LoadCursorA (nullptr, IDC_ARROW);
        wc.lpszClassName = kClassName;
        return RegisterClassExW (&wc) != 0 || GetLastError () == ERROR_CLASS_ALREADY_EXISTS;
    }
    static void unregisterClass ()
    {
        if (--liveWindows == 0)
            UnregisterClassW (kClassName, thisModule ());
    }

    void open (HWND parent, int w, int h)
    {
        registerClass ();
        host = CreateWindowExW (0, kClassName, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, w, h, parent, nullptr, thisModule (), nullptr);
        if (!host)
        {
            failed = true;
            unregisterClass (); // close () will not: no window
            return;
        }
        SetWindowLongPtrW (host, GWLP_USERDATA, reinterpret_cast<LONG_PTR> (this));
        if (Viewer* v = viewer ())
            v->opened.fetch_add (1, std::memory_order_relaxed);

        choc::ui::WebView::Options options;
        options.enableDebugMode = GetEnvironmentVariableW (L"MIXDOME_DEVTOOLS", nullptr, 0) != 0; // the browser's own tools, for development
        options.fetchResource = [] (const std::string& path) -> std::optional<choc::ui::WebView::Options::Resource> {
            const std::string want = path == "/" || path.empty () ? std::string ("index.html") : path.substr (path[0] == '/' ? 1 : 0);
            for (size_t i = 0; i < kPageFileCount; ++i)
                if (want == kPageFiles[i].path)
                    return choc::ui::WebView::Options::Resource (
                        std::string_view (reinterpret_cast<const char*> (kPageFiles[i].data), kPageFiles[i].size), kPageFiles[i].mime);
            return {};
        };
        options.shouldAllowRequest = [] (const choc::ui::WebView::Options::Request&) { return false; }; // only the page itself
        options.webviewIsReady = [this] (choc::ui::WebView& wv) { ready (wv); };

        if (!webView2Runtime ())
        {
            giveUp ();
            return;
        }
        openedAt = Clock::now ();
        view = std::make_unique<choc::ui::WebView> (options);
        HWND v = static_cast<HWND> (view->getViewHandle ());
        if (!view->loadedOK () || !v)
        {
            giveUp ();
            return;
        }
        // choc makes a top-level popup: it becomes a child of ours, filling it
        LONG_PTR style = GetWindowLongPtrW (v, GWL_STYLE);
        style = (style & ~static_cast<LONG_PTR> (WS_POPUP | WS_CAPTION | WS_THICKFRAME)) | WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN;
        SetWindowLongPtrW (v, GWL_STYLE, style);
        LONG_PTR ex = GetWindowLongPtrW (v, GWL_EXSTYLE);
        SetWindowLongPtrW (v, GWL_EXSTYLE, ex & ~static_cast<LONG_PTR> (WS_EX_APPWINDOW));
        SetParent (v, host);
        SetWindowPos (v, nullptr, 0, 0, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        SetTimer (host, kTimerId, kTimerMs, nullptr);
    }

    // The WebView cannot start: the window says so instead (WM_PAINT), and asks nothing more of it.
    void giveUp ()
    {
        failed = true;
        view.reset ();
        if (Viewer* vw = viewer ())
            vw->failed.fetch_add (1, std::memory_order_relaxed);
        if (host)
        {
            KillTimer (host, kTimerId);
            InvalidateRect (host, nullptr, TRUE);
        }
    }

    void close ()
    {
        if (host)
            KillTimer (host, kTimerId);
        if (link && host)
            link->headerMut ().focus.store (0, std::memory_order_relaxed); // no window, no masking to work out
        view.reset (); // choc's own guard covers a WebView2 still starting (its issue #71)
        if (host)
        {
            SetWindowLongPtrW (host, GWLP_USERDATA, 0);
            DestroyWindow (host);
            host = nullptr;
            if (Viewer* v = viewer ())
                v->closed.fetch_add (1, std::memory_order_relaxed);
            unregisterClass ();
        }
    }

    // The WebView has started: the page's calls bound, then the page loaded again, so that the
    // bindings are in it whatever choc's first navigation did.
    void ready (choc::ui::WebView& wv)
    {
        webViewUp = true;
        wv.bind ("mixdomeReady", [this] (const choc::value::ValueView&) -> choc::value::Value {
            pageReady = true;
            inFlight = 0;
            lastSeq = 0; // the current scene, at once
            goneSent = false; // and, if no Stage holds the stage, that again
            labelsSeen = ~uint64_t (0); // and the names
            return {};
        });
        wv.bind ("mixdomeTyping", [this] (const choc::value::ValueView& args) -> choc::value::Value {
            typing = args.size () > 0 && args[0].getWithDefault<bool> (false);
            return {};
        });
        wv.bind ("mixdomeSet", [this] (const choc::value::ValueView& args) -> choc::value::Value {
            return choc::value::createBool (args.size () > 1 && set (args[0], args[1]));
        });
        wv.bind ("mixdomeDrawn", [this] (const choc::value::ValueView& args) -> choc::value::Value {
            drawn (args.size () > 0 ? static_cast<uint64_t> (args[0].getWithDefault<double> (0.0)) : 0);
            return {};
        });
        wv.bind ("mixdomeReport", [this] (const choc::value::ValueView& args) -> choc::value::Value {
            if (args.size () > 0 && args[0].isString ())
                report (args[0].getString ());
            return {};
        });
        wv.bind ("mixdomeResponse", [this] (const choc::value::ValueView& args) -> choc::value::Value {
            return choc::value::createBool (args.size () > 0 && setResponse (args[0]));
        });
        wv.bind ("mixdomeListening", [this] (const choc::value::ValueView& args) -> choc::value::Value {
            return choc::value::createBool (args.size () > 0 && setListening (args[0]));
        });
        wv.bind ("mixdomeFocus", [this] (const choc::value::ValueView& args) -> choc::value::Value {
            return choc::value::createBool (args.size () > 0 && setFocus (args[0]));
        });
        wv.bind ("mixdomeTheme", [this] (const choc::value::ValueView& args) -> choc::value::Value {
            if (args.size () > 0 && args[0].isString () && setTheme (args[0].getString ()) && host)
                InvalidateRect (host, nullptr, FALSE);
            return {};
        });
        wv.bind ("mixdomeLanguage", [] (const choc::value::ValueView& args) -> choc::value::Value {
            if (args.size () > 0 && args[0].isString ())
                setLanguage (args[0].getString ());
            return {};
        });
        wv.navigate ({});
    }

    void tick ()
    {
        // a runtime that is there and still does not start (its data folder not writable, say)
        if (!webViewUp && view && Clock::now () - openedAt > kStartWait)
        {
            giveUp ();
            return;
        }
        Viewer* v = viewer ();
        if (!v)
            return;
        v->ticks.fetch_add (1, std::memory_order_relaxed);
        // No Stage holds the session's stage (this window is a second Stage's, and the first was
        // removed): the scene left in the link is the last one it wrote, not a live one.
        // The page is told once and empties; scenes are handed over again when a Stage holds it.
        const Slot& stage = link->slot (0);
        stageHeld = stage.kind.load (std::memory_order_acquire) == kSlotStage && stage.owner.load (std::memory_order_acquire) != 0;
        if (!stageHeld)
        {
            pending = false;
            if (!goneSent && pageReady && view && view->evaluateJavascript ("mixdome.scene(null)"))
            {
                goneSent = true;
                inFlight = 0;
            }
        }
        else if (goneSent)
        {
            goneSent = false;
            lastSeq = 0; // the current scene, at once
        }
        const uint64_t seq = link->scene ().seq.load (std::memory_order_acquire);
        const auto now = Clock::now ();
        if (seq != lastSeq && !(seq & 1))
        {
            lastSeq = seq;
            v->seen.fetch_add (1, std::memory_order_relaxed);
            pending = true;
            pendingSeenAt = now; // a scene still waiting is replaced by the newer one
        }
        if (inFlight && now - inFlightSentAt > kAnswerWait)
        {
            v->unanswered.fetch_add (1, std::memory_order_relaxed);
            inFlight = 0;
        }
        push ();
        const uint64_t labels = link->header ().labelsSeq.load (std::memory_order_acquire);
        if (pageReady && view && labels != labelsSeen)
        {
            labelsSeen = labels;
            pushLabels ();
        }
    }

    // Every live part's labels: what the host says and what the user set, to the page,
    // only when something changed. One entry per slot in use:
    //   s slot, hf hc hi hn: the host's flags, colour, index and name, f c r h n: what the user
    //   set (its flags, colour, role, hidden, name)
    void pushLabels ()
    {
        auto list = choc::value::createEmptyArray ();
        for (uint32_t i = 0; i < kSlotCount; ++i)
        {
            const Slot& s = link->slot (i);
            if (s.owner.load (std::memory_order_acquire) == 0 || s.kind.load (std::memory_order_acquire) == kSlotNone)
                continue;
            HostLabels h {};
            PartSettings p {};
            readHostLabels (*link, i, h);
            readSettings (*link, i, p);
            list.addArrayElement (choc::value::createObject (
                "", "s", static_cast<int32_t> (i), "hf", static_cast<int64_t> (h.flags), "hc", static_cast<int64_t> (h.colour), "hi", static_cast<int64_t> (h.index),
                "hn", std::string (h.name, strnlen (h.name, kNameBytes)), "f", static_cast<int64_t> (p.flags), "c", static_cast<int64_t> (p.colour),
                "r", static_cast<int64_t> (p.role), "h", static_cast<int64_t> (p.hidden), "n", std::string (p.name, strnlen (p.name, kNameBytes))));
        }
        view->evaluateJavascript ("mixdome.labels(" + choc::json::toString (list, false) + ")");
        if (Viewer* v = viewer ())
        {
            v->labelsSeqPushed.store (labelsSeen, std::memory_order_relaxed);
            v->labelsPushes.fetch_add (1, std::memory_order_relaxed);
        }
    }

    // A setting from the page: {name, colour, role, hidden, whole}, each a value to set, or null
    // to give it back to the host; a key left out is left as it is. Only a live Node's, or a live
    // Bus Last's, which its bus's are kept in: it has no role, and only it can be one shape (whole).
    bool set (const choc::value::ValueView& slotArg, const choc::value::ValueView& what)
    {
        if (!link || !what.isObject ())
            return false;
        const double slotNumber = slotArg.getWithDefault<double> (-1.0);
        if (!(slotNumber >= 1.0 && slotNumber < static_cast<double> (kSlotCount)))
            return false;
        const uint32_t i = static_cast<uint32_t> (slotNumber);
        const Slot& s = link->slot (i);
        const uint32_t kind = s.kind.load (std::memory_order_acquire);
        if (s.owner.load (std::memory_order_acquire) == 0 || (kind != kSlotNode && kind != kSlotLast))
            return false;
        PartSettings p {};
        if (!readSettings (*link, i, p))
            return false;
        const auto field = [&] (const char* key, uint32_t flag, auto apply) {
            if (!what.hasObjectMember (key))
                return;
            const auto v = what[key];
            if (v.isVoid ())
                p.flags &= ~flag;
            else
            {
                apply (v);
                p.flags |= flag;
            }
        };
        field ("name", kSetName, [&] (const choc::value::ValueView& v) { putName (p.name, v.isString () ? std::string (v.getString ()) : std::string ()); });
        field ("colour", kSetColour, [&] (const choc::value::ValueView& v) { p.colour = static_cast<uint32_t> (v.getWithDefault<double> (0.0)) & 0xFFFFFFu; });
        if (kind == kSlotNode)
            field ("role", kSetRole, [&] (const choc::value::ValueView& v) {
                const double r = v.getWithDefault<double> (0.0);
                p.role = r == 1.0 ? kRoleBus : r == 2.0 ? kRoleReturn : r == 3.0 ? kRoleAfter : kRolePart;
            });
        else if (what.hasObjectMember ("whole"))
            p.flags = what["whole"].isBool () && what["whole"].getBool () ? p.flags | kSetWhole : p.flags & ~static_cast<uint32_t> (kSetWhole);
        field ("hidden", kSetHidden, [&] (const choc::value::ValueView& v) { p.hidden = v.getWithDefault<bool> (false) ? 1u : 0u; });
        if (!(p.flags & kSetName))
            std::memset (p.name, 0, kNameBytes);
        if (!writeSettings (*link, i, p))
            return false;
        if (settingsChanged)
            settingsChanged ();
        return true;
    }

    // The response setting from the page: "fast", "normal" or "slow", into the link's
    // header, where the analysis reads it at its next step. The page keeps it per user and sends it
    // when it is ready and when the user changes it.
    bool setResponse (const choc::value::ValueView& what)
    {
        if (!link || !what.isString ())
            return false;
        const std::string_view r = what.getString ();
        const uint32_t value = r == "fast" ? kResponseFast : r == "slow" ? kResponseSlow : r == "normal" ? kResponseNormal : ~0u;
        if (value == ~0u)
            return false;
        link->headerMut ().response.store (value, std::memory_order_relaxed);
        return true;
    }

    // The listening level from the page: "quiet", "normal" or "loud", likewise (Hearing's levels).
    bool setListening (const choc::value::ValueView& what)
    {
        if (!link || !what.isString ())
            return false;
        const std::string_view r = what.getString ();
        const uint32_t value = r == "quiet" ? kListeningQuiet : r == "loud" ? kListeningLoud : r == "normal" ? kListeningNormal : ~0u;
        if (value == ~0u)
            return false;
        link->headerMut ().listening.store (value, std::memory_order_relaxed);
        return true;
    }

    // The part the user points at or has selected, from the page: its slot, or -1 for none, into
    // the header, where the analysis takes it as the part whose masking it works out.
    bool setFocus (const choc::value::ValueView& what)
    {
        if (!link || !(what.isInt () || what.isFloat ()))
            return false;
        const double slot = what.getWithDefault<double> (-1.0);
        const uint32_t value = slot >= 0.0 && slot < static_cast<double> (kSlotCount) ? static_cast<uint32_t> (slot) + 1 : 0u;
        link->headerMut ().focus.store (value, std::memory_order_relaxed);
        return true;
    }

    // The newest scene to the page, if it is free to take one.
    void push ()
    {
        Viewer* v = viewer ();
        if (!v || !view || !pageReady || inFlight || !pending || !stageHeld)
            return;
        const auto t0 = Clock::now ();
        if (!readScene (link->scene (), *scene))
            return; // being written: the next tick
        pending = false;
        const Scene& s = *scene;
        Sent& keep = sent[sentNext++ % sent.size ()];
        keep.number = s.number;
        keep.parts.clear ();
        script.clear ();
        char buf[1024];
        // the share of the mix no Node explains (-1 before the estimate's first solve) and the size
        // of the mix's time shift (samples); the tap in use (-1: none), the detector's cause and
        // evidence, the share the master's processing adds, in all and per band, and how fast it
        // moves its gain per band (dB)
        std::snprintf (buf, sizeof (buf), "mixdome.scene({\"n\":%llu,\"us\":%.1f,\"r\":%u,\"x\":%.4g,\"sh\":%.4g,\"t\":%d,\"d\":%u,\"ev\":%.4g,\"ad\":%.4g,\"ab\":[",
                       static_cast<unsigned long long> (s.number), finite (s.stepMicros), s.response, std::isfinite (s.unexplained) ? static_cast<double> (s.unexplained) : -1.0, finite (s.shift),
                       s.tapSlot == kSceneNoSlot || s.tapSlot >= kSlotCount ? -1 : static_cast<int> (s.tapSlot), s.detector, finite (s.evidence), finite (s.added));
        script += buf;
        for (int b = 0; b < kBands; ++b)
        {
            std::snprintf (buf, sizeof (buf), "%s%.4g", b ? "," : "", finite (s.addedBand[b]));
            script += buf;
        }
        script += "],\"mv\":[";
        for (int b = 0; b < kBands; ++b)
        {
            std::snprintf (buf, sizeof (buf), "%s%.4g", b ? "," : "", finite (s.movement[b]));
            script += buf;
        }
        // what the sound has a say in, how late its figures are (s), and the buses: the slots of their
        // two ends, the bus each goes into (-1: none), flags (SceneBusFlags), the shares left
        // unexplained at the two ends, and how many go into it
        const auto slotOr = [] (uint32_t slot) { return slot >= kSlotCount ? -1 : static_cast<int> (slot); };
        std::snprintf (buf, sizeof (buf), "],\"w\":%u,\"la\":%.3g,\"bu\":[", s.way, finite (s.late));
        script += buf;
        for (uint32_t i = 0; i < s.buses && i < kSceneBuses; ++i)
        {
            const SceneBus& b = s.bus[i];
            std::snprintf (buf, sizeof (buf), "%s[%d,%d,%d,%u,%.3g,%.3g,%u]", i ? "," : "", slotOr (b.first), slotOr (b.last), slotOr (b.into), b.flags,
                           finite (b.leftAtStart), finite (b.leftAtEnd), b.children);
            script += buf;
        }
        script += "],\"p\":[";
        for (uint32_t i = 0; i < s.parts; ++i)
        {
            const ScenePart& p = s.part[i];
            // slot, flags, Own x y z width, lag, its peak, offset, Estimated x y z width, fit; Hearing's
            // centre, its quarter points, its loudness (sones) and its octave bands; the confidence,
            // the part it shares its sound with (-1: none), why it is not drawn as sure (SceneWhy),
            // its sure bands, the bus it goes into, the one that why is about, and how far off its
            // level can be (dB)
            std::snprintf (buf, sizeof (buf), "%s[%u,%u,%.7g,%.7g,%.7g,%.7g,%.5g,%.4g,%lld,%.7g,%.7g,%.7g,%.7g,%.4g,%.7g,%.6g,%.6g,%.5g,[", i ? "," : "",
                           p.slot, p.flags, finite (p.x), finite (p.y), finite (p.z), finite (p.width), finite (p.lag), finite (p.lagPeak),
                           static_cast<long long> (p.offset), finite (p.ex), finite (p.ey), finite (p.ez), finite (p.ew), finite (p.fit), finite (p.hy),
                           finite (p.hyLow), finite (p.hyHigh), finite (p.sone));
            script += buf;
            for (int o = 0; o < kSceneOctaves; ++o)
            {
                std::snprintf (buf, sizeof (buf), "%s%.4g", o ? "," : "", finite (p.octave[o]));
                script += buf;
            }
            std::snprintf (buf, sizeof (buf), "],%.4g,%d,%u,%u,%d,%d,%.3g]", finite (p.confidence), slotOr (p.sharesWith), p.why, p.sureBands, slotOr (p.bus),
                           slotOr (p.whyBus), finite (p.doubt));
            script += buf;
            // what the page is to draw: the Estimated layer where the part has it
            if (p.flags & kSceneEstimated)
                keep.parts.push_back ({static_cast<double> (p.slot), finite (p.ex), finite (p.ey), finite (p.ez), finite (p.ew), finite (p.hy)});
            else
                keep.parts.push_back ({static_cast<double> (p.slot), finite (p.x), finite (p.y), finite (p.z), finite (p.width), finite (p.hy)});
        }
        // the focus's masking: slot (-1 none), flags, heard out (dB), the octave bands' margins
        // (dB), the parts covering it most with their shares and whether much of each goes with it;
        // -1000 where there is no value
        const SceneMasking& m = s.masking;
        std::snprintf (buf, sizeof (buf), "],\"m\":[%d,%u,%.4g,[", m.slot == kSceneNoSlot ? -1 : static_cast<int> (m.slot), m.flags, finite (m.heardOutDb));
        script += buf;
        for (int o = 0; o < kSceneOctaves; ++o)
        {
            std::snprintf (buf, sizeof (buf), "%s%.4g", o ? "," : "", finite (m.marginDb[o]));
            script += buf;
        }
        script += "],[";
        for (int c = 0, n = 0; c < kSceneCovers; ++c)
            if (m.coverSlot[c] != kSceneNoSlot)
            {
                std::snprintf (buf, sizeof (buf), "%s[%u,%.4g,%u]", n++ ? "," : "", m.coverSlot[c], finite (m.coverShare[c]), (m.coverWith >> c) & 1u);
                script += buf;
            }
        script += "]]})";
        if (view->evaluateJavascript (script))
        {
            inFlight = s.number;
            inFlightSeenAt = pendingSeenAt;
            inFlightSentAt = Clock::now ();
            inFlightWritten = s.writtenMicros;
            v->pushed.fetch_add (1, std::memory_order_relaxed);
        }
        v->pushMicros.fetch_add (static_cast<uint64_t> (std::chrono::duration_cast<std::chrono::microseconds> (Clock::now () - t0).count ()),
                                 std::memory_order_relaxed);
    }

    void drawn (uint64_t number)
    {
        Viewer* v = viewer ();
        if (!v || !inFlight || number != inFlight)
            return;
        const auto binOf = [] (double ms) { return ms >= kViewerLatencyBins - 1 ? kViewerLatencyBins - 1 : static_cast<uint32_t> (ms); };
        v->latency[binOf (std::chrono::duration<double, std::milli> (Clock::now () - inFlightSeenAt).count ())].fetch_add (1, std::memory_order_relaxed);
        // from the analysis's writing: the wait for the timer's tick included (DESIGN.md section 10)
        v->fromWrite[binOf (static_cast<double> (sceneMicros () - inFlightWritten) / 1000.0)].fetch_add (1, std::memory_order_relaxed);
        v->drawn.fetch_add (1, std::memory_order_relaxed);
        v->lastDrawn.store (number, std::memory_order_relaxed);
        inFlight = 0;
        push (); // the next one at once, if one waits
    }

    // The page's report: kept in the viewer block for the tests, and each part's values held
    // against the scene that was handed over.
    void report (std::string_view text)
    {
        Viewer* v = viewer ();
        if (!v)
            return;
        v->reports.fetch_add (1, std::memory_order_relaxed);
        const uint64_t s = v->reportSeq.load (std::memory_order_relaxed);
        v->reportSeq.store (s + 1, std::memory_order_relaxed);
        std::atomic_thread_fence (std::memory_order_release);
        // a report longer than the block (about 230 parts and more) is not kept at all: cut, it
        // would not be JSON (the check below still reads it whole)
        const size_t n = text.size () <= kViewerReportBytes ? text.size () : 0;
        std::memcpy (v->report, text.data (), n);
        v->reportBytes = static_cast<uint32_t> (n);
        v->reportSeq.store (s + 2, std::memory_order_release);

        try
        {
            const auto r = choc::json::parse (text);
            const uint64_t number = static_cast<uint64_t> (r["n"].getWithDefault<double> (0.0));
            const Sent* match = nullptr;
            for (const Sent& x : sent)
                if (x.number == number && number != 0)
                    match = &x;
            if (!match)
                return;
            // the height the page drew by: Signal's centre, or Hearing's
            const bool hearing = r.hasObjectMember ("height") && r["height"].getWithDefault<std::string> ({}) == "hearing";
            const auto ps = r["parts"];
            for (uint32_t i = 0; i < ps.size (); ++i)
            {
                const auto p = ps[i];
                if (p.hasObjectMember ("none") || p["fading"].getWithDefault<double> (0.0) != 0.0)
                    continue; // nothing drawn, or the last heard values on purpose
                const double slot = p["s"].getWithDefault<double> (-1.0);
                for (const auto& q : match->parts)
                    if (q[0] == slot && !(hearing && !(q[5] > 0.0))) // with no heard centre yet the page keeps another height on purpose
                    {
                        const double got[4] = {p["x"].getWithDefault<double> (1e30), p["hz"].getWithDefault<double> (1e30),
                                               p["z"].getWithDefault<double> (1e30), p["w"].getWithDefault<double> (1e30)};
                        const double want[4] = {q[1], hearing ? q[5] : q[2], q[3], q[4]};
                        bool same = true;
                        for (int k = 0; k < 4; ++k)
                            same = same && std::fabs (got[k] - want[k]) <= 1e-5 * (1.0 + std::fabs (want[k]));
                        v->partsChecked.fetch_add (1, std::memory_order_relaxed);
                        if (!same)
                            v->partsMismatched.fetch_add (1, std::memory_order_relaxed);
                    }
            }
        }
        catch (...)
        {
        }
    }
};

StageWindow::StageWindow (void* parent, int width, int height, std::shared_ptr<Link> link, std::function<void ()> settingsChanged)
: impl_ (std::make_unique<Impl> ())
{
    impl_->link = std::move (link);
    impl_->settingsChanged = std::move (settingsChanged);
    impl_->open (static_cast<HWND> (parent), width, height);
}

StageWindow::~StageWindow ()
{
    impl_->close ();
}

void StageWindow::setBounds (int width, int height)
{
    if (impl_->host)
        SetWindowPos (impl_->host, nullptr, 0, 0, width, height, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE);
}

bool StageWindow::ok () const noexcept
{
    return impl_->host && !impl_->failed;
}

bool StageWindow::typing () const noexcept
{
    return impl_->typing;
}

} // namespace MixDome
