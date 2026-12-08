#pragma once
// Counts heap allocations so tests can enforce the real-time "no allocation
// in process()" rule. Lesson: docs/lessons/02-plugin-skeleton.md
//
// AllocationCounter.cpp *replaces* the global operator new for the whole test
// program. Every `new`, std::vector growth, std::string, etc. goes through it
// and bumps a counter. A test then does:
//
//   synth::test::AllocationCounter allocations;   // start counting
//   engine.processBlock(...);
//   CHECK(allocations.count() == 0);              // nothing allocated since

namespace synth::test {

// Total number of allocations since the program started.
[[nodiscard]] long totalAllocations() noexcept;

// RAII: remembers the total at construction; count() is the difference.
class AllocationCounter
{
public:
    AllocationCounter() noexcept : start_(totalAllocations()) {}
    [[nodiscard]] long count() const noexcept { return totalAllocations() - start_; }

private:
    long start_;
};

} // namespace synth::test
