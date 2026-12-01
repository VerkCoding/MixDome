// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The Stage's window, Windows: a child window inside the host's, holding choc's
// WebView with the bundled page (ui/web), fed with every new scene of the link. No host type
// here: the VST3 view (adapters/vst3/stage_view) and the test program (tools/stage_window_test)
// both use it.
//
// Everything runs on the thread that made the window (the host's UI thread): the WebView, a
// timer of 10 ms (about 64 a second: Windows fires it on its clock's tick) that looks for a new
// scene, and the page's answers. Nothing runs while no window exists. What it does is counted
// in the link's viewer block.

#pragma once

#include "core/link/link.h"

#include <functional>
#include <memory>
#include <string>

namespace MixDome {

class StageWindow
{
public:
    // parent: the host's window (HWND), on the calling thread. link may be null: the page then
    // waits for the Stage. settingsChanged: called on that thread after the page set something
    // for a part and it was written into the link, so the host can be told.
    StageWindow (void* parent, int width, int height, std::shared_ptr<Link> link, std::function<void ()> settingsChanged = {});
    ~StageWindow ();
    StageWindow (const StageWindow&) = delete;
    StageWindow& operator= (const StageWindow&) = delete;

    void setBounds (int width, int height);
    bool ok () const noexcept;

    // True while a text field of the page has the keyboard: the host should then leave
    // the keys to the page instead of taking them as its own shortcuts.
    bool typing () const noexcept;

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

// WebView2's user data folder for MixDome: %LOCALAPPDATA%\MixDome\WebView2.
std::wstring webViewDataFolder ();

} // namespace MixDome
