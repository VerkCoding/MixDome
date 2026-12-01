// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The page's files (ui/web), turned into bytes at build time (cmake/embed_page.cmake writes
// page_bundle.cpp into the build), served to the WebView from memory.

#pragma once

#include <cstddef>

namespace MixDome {

struct BundledFile
{
    const char* path; // as the page names it, e.g. "stage.js", "vendor/three/three.module.min.js"
    const char* mime;
    const unsigned char* data;
    size_t size;
};

extern const BundledFile kPageFiles[];
extern const size_t kPageFileCount;

} // namespace MixDome
