// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// A part's labels in the link: what the host says of its track (written by the Node's
// processor alone) and what the user set in the Stage's window (written by the window, or by
// the Node when its saved state is loaded: two writers, so the sequence number is taken by
// compare-and-swap). Every write bumps the header's labelsSeq, which the window watches.
//
// For UI threads only (a writer may wait for another): never on an audio thread.

#pragma once

#include "link.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>

namespace MixDome {

// UTF-8 into a name field: at most kNameBytes - 1 bytes and a zero, never half a character.
inline void putName (char (&out)[kNameBytes], const char* utf8, size_t length) noexcept
{
    size_t n = length < kNameBytes - 1 ? length : kNameBytes - 1;
    if (n < length)
        while (n > 0 && (static_cast<unsigned char> (utf8[n]) & 0xC0) == 0x80)
            --n; // utf8[n] continues a character that would be cut: end before that character
    std::memcpy (out, utf8, n);
    std::memset (out + n, 0, kNameBytes - n);
}

inline void putName (char (&out)[kNameBytes], const std::string& utf8) noexcept { putName (out, utf8.data (), utf8.size ()); }

// UTF-16 (VST3's strings) to UTF-8; an unpaired surrogate becomes U+FFFD.
inline std::string utf8Of (const char16_t* s, size_t max = static_cast<size_t> (-1))
{
    std::string out;
    for (size_t i = 0; i < max && s[i] != 0; ++i)
    {
        uint32_t c = s[i];
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < max && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF)
            c = 0x10000 + ((c - 0xD800) << 10) + (static_cast<uint32_t> (s[++i]) - 0xDC00);
        else if (c >= 0xD800 && c <= 0xDFFF)
            c = 0xFFFD;
        if (c < 0x80)
            out += static_cast<char> (c);
        else if (c < 0x800)
        {
            out += static_cast<char> (0xC0 | (c >> 6));
            out += static_cast<char> (0x80 | (c & 0x3F));
        }
        else if (c < 0x10000)
        {
            out += static_cast<char> (0xE0 | (c >> 12));
            out += static_cast<char> (0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char> (0x80 | (c & 0x3F));
        }
        else
        {
            out += static_cast<char> (0xF0 | (c >> 18));
            out += static_cast<char> (0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char> (0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char> (0x80 | (c & 0x3F));
        }
    }
    return out;
}

namespace detail {

template <typename T>
bool readBehind (const std::atomic<uint64_t>& seq, const T& shared, T& out, int tries) noexcept
{
    for (int i = 0; i < tries; ++i)
    {
        const uint64_t s1 = seq.load (std::memory_order_acquire);
        if (s1 & 1)
        {
            std::this_thread::yield ();
            continue;
        }
        std::memcpy (&out, &shared, sizeof (T));
        std::atomic_thread_fence (std::memory_order_acquire);
        if (seq.load (std::memory_order_relaxed) == s1)
            return true;
    }
    return false;
}

} // namespace detail

// What a host says in a new call laid over what it said before. Some name a channel and colour it in
// separate calls (Ableton Live is reported to), the one for the colour with an empty name: what a
// call does not speak of stays. A call with a name and no colour means that there is none.
inline HostLabels labelsAfter (const HostLabels& before, const HostLabels& said) noexcept
{
    HostLabels now = said;
    if (!(said.flags & kHostName) || said.name[0] == 0)
    {
        now.flags = (now.flags & ~static_cast<uint32_t> (kHostName)) | (before.flags & kHostName);
        std::memcpy (now.name, before.name, kNameBytes);
        if (!(said.flags & kHostColour))
        {
            now.flags |= before.flags & kHostColour;
            now.colour = before.colour;
        }
    }
    if (!(said.flags & kHostIndex))
    {
        now.flags |= before.flags & kHostIndex;
        now.index = before.index;
    }
    return now;
}

// What the host says, from the slot's one writer (the instance's processor).
inline void writeHostLabels (Link& link, uint32_t index, const HostLabels& labels) noexcept
{
    Slot& s = link.slot (index);
    const uint64_t seq = s.hostSeq.load (std::memory_order_relaxed);
    s.hostSeq.store (seq + 1, std::memory_order_relaxed);
    std::atomic_thread_fence (std::memory_order_release);
    std::memcpy (&s.host, &labels, sizeof (HostLabels));
    s.hostSeq.store (seq + 2, std::memory_order_release);
    link.headerMut ().labelsSeq.fetch_add (1, std::memory_order_acq_rel);
}

inline bool readHostLabels (const Link& link, uint32_t index, HostLabels& out, int tries = 1000) noexcept
{
    const Slot& s = link.slot (index);
    return detail::readBehind (s.hostSeq, s.host, out, tries);
}

// What the user set, from either writer: the sequence number is taken (even to odd) by
// compare-and-swap, so a second writer waits for the first instead of mixing their bytes.
// False when the other writer never finished (its process ended halfway): nothing written.
inline bool writeSettings (Link& link, uint32_t index, const PartSettings& settings, int tries = 100000) noexcept
{
    Slot& s = link.slot (index);
    uint64_t seq = s.settingsSeq.load (std::memory_order_relaxed);
    for (int i = 0;; ++i)
    {
        if (i >= tries)
            return false;
        if (seq & 1)
        {
            std::this_thread::yield ();
            seq = s.settingsSeq.load (std::memory_order_relaxed);
            continue;
        }
        if (s.settingsSeq.compare_exchange_weak (seq, seq + 1, std::memory_order_acquire, std::memory_order_relaxed))
            break;
    }
    std::atomic_thread_fence (std::memory_order_release);
    std::memcpy (&s.settings, &settings, sizeof (PartSettings));
    s.settingsSeq.store (seq + 2, std::memory_order_release);
    link.headerMut ().labelsSeq.fetch_add (1, std::memory_order_acq_rel);
    return true;
}

inline bool readSettings (const Link& link, uint32_t index, PartSettings& out, int tries = 1000) noexcept
{
    const Slot& s = link.slot (index);
    return detail::readBehind (s.settingsSeq, s.settings, out, tries);
}

} // namespace MixDome
