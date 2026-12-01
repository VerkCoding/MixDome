// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The test program: doctest's main, and operator new replaced by a counting one, so a test
// can prove that a call allocates nothing.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest/doctest.h"

#include "test_support.h"

#include <cstdlib>
#include <new>

std::atomic<long long> gAllocations {0};

void* operator new (std::size_t size)
{
    gAllocations.fetch_add (1, std::memory_order_relaxed);
    if (void* p = std::malloc (size ? size : 1))
        return p;
    throw std::bad_alloc ();
}

void* operator new[] (std::size_t size)
{
    return operator new (size);
}

void operator delete (void* p) noexcept { std::free (p); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }
