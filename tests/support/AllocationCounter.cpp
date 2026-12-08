// Replaces the global allocation functions for the test executable.
//
// C++ lets a program supply its own `operator new` / `operator delete`. The
// linker then uses ours instead of the standard library's, for *every*
// allocation in the program (including inside Catch2 and the standard
// library). We count, then forward to malloc/free.
//
// The nothrow and array forms are specified to call these by default, so
// replacing the plain ones is enough. The over-aligned forms
// (std::align_val_t) are left alone; nothing in dsp/ uses them yet.

#include "AllocationCounter.h"

#include <atomic>
#include <cstdlib>
#include <new>

namespace {
// atomic: allocations may happen on any thread.
std::atomic<long> gAllocations{0};
} // namespace

long synth::test::totalAllocations() noexcept
{
    return gAllocations.load(std::memory_order_relaxed);
}

void* operator new(std::size_t size)
{
    gAllocations.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(size == 0 ? 1 : size))   // new must never return nullptr
        return p;
    throw std::bad_alloc{};
}

void* operator new[](std::size_t size)
{
    return ::operator new(size);
}

void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
