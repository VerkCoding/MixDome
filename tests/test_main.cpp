// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The test program: doctest's main, and operator new replaced by a counting one, so a test
// can prove that a call allocates nothing, and can have one allocation refused (as a computer
// out of memory would) to see what the code does then.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest/doctest.h"

#include "test_support.h"

#include <cstdlib>
#include <new>

#if defined(__SANITIZE_ADDRESS__)
#include <sanitizer/common_interface_defs.h>
#endif

std::atomic<long long> gAllocations {0};
std::atomic<long long> gRefuseAt {0};
std::atomic<bool> gRefuseTrace {false};

void* operator new (std::size_t size)
{
    const long long n = gAllocations.fetch_add (1, std::memory_order_relaxed) + 1;
    if (n == gRefuseAt.load (std::memory_order_relaxed))
    {
#if defined(__SANITIZE_ADDRESS__)
        // where it was refused, in a build with the address sanitizer, when a test asks
        if (gRefuseTrace.load (std::memory_order_relaxed))
            __sanitizer_print_stack_trace ();
#endif
        throw std::bad_alloc ();
    }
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
