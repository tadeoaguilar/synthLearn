#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <synth/engine/SynthEngine.h>
#include <synth/util/Decibels.h>

#include "support/AllocationCounter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {
constexpr double kSampleRate = 48000.0;
constexpr int kMaxBlock = 512;

// A stereo buffer in the same layout the host gives the plugin: one array of
// samples per channel, plus an array of pointers to them.
struct StereoBuffer
{
    explicit StereoBuffer(int numSamples) : left(numSamples), right(numSamples) {}
    std::vector<float> left, right;
    std::array<float*, 2> channels{ left.data(), right.data() };
};

synth::SynthEngine makeEngine()
{
    synth::SynthEngine engine;
    engine.prepare(kSampleRate, kMaxBlock);
    return engine;
}

// Render `total` samples of the left channel, in blocks whose sizes cycle
// through `blockSizes`, like a host that changes its buffer size.
std::vector<float> renderInBlocks(synth::SynthEngine& engine, int total,
                                  const std::vector<int>& blockSizes)
{
    std::vector<float> out;
    StereoBuffer buffer(kMaxBlock);
    std::size_t next = 0;
    while (static_cast<int>(out.size()) < total)
    {
        const int remaining = total - static_cast<int>(out.size());
        const int n = std::min(blockSizes[next++ % blockSizes.size()], remaining);
        engine.processBlock(buffer.channels.data(), 2, n);
        out.insert(out.end(), buffer.left.begin(), buffer.left.begin() + n);
    }
    return out;
}

// Element-wise comparison with a matcher (project rule: never == on floats).
void checkSameSignal(const std::vector<float>& a, const std::vector<float>& b)
{
    REQUIRE(a.size() == b.size());
    for (std::size_t i = 0; i < a.size(); ++i)
        CHECK_THAT(b[i], WithinAbs(a[i], 1e-7));
}
} // namespace

TEST_CASE("Engine: output does not depend on the block size", "[engine]")
{
    // The host decides the block size, and it may change between calls.
    // The audio must be the same sample for sample, however it is chopped up.
    auto oneBlock = makeEngine();
    auto irregular = makeEngine();

    const auto a = renderInBlocks(oneBlock, 4800, { kMaxBlock });
    const auto b = renderInBlocks(irregular, 4800, { 1, 7, 128, 0, 511, 64, 3 });

    checkSameSignal(a, b);
}

TEST_CASE("Engine: every channel gets the same signal", "[engine]")
{
    auto engine = makeEngine();
    StereoBuffer buffer(kMaxBlock);
    engine.processBlock(buffer.channels.data(), 2, kMaxBlock);

    checkSameSignal(buffer.left, buffer.right);
}

TEST_CASE("Engine: output level is kLevelDb", "[engine]")
{
    auto engine = makeEngine();
    StereoBuffer buffer(kMaxBlock);
    float peak = 0.0f;
    for (int block = 0; block < 10; ++block)   // 10 × 512 samples ≈ 47 cycles at 440 Hz
    {
        engine.processBlock(buffer.channels.data(), 2, kMaxBlock);
        for (float x : buffer.left)
            peak = std::max(peak, std::abs(x));
    }
    CHECK_THAT(peak, WithinRel(synth::dbToGain(synth::SynthEngine::kLevelDb), 1e-3f));
}

TEST_CASE("Engine: a zero-sample block is a no-op", "[engine]")
{
    // Some hosts really do call process with 0 samples (e.g. to flush
    // parameter changes). It must not crash or advance the oscillator.
    auto withEmptyCall = makeEngine();
    auto without = makeEngine();

    StereoBuffer a(kMaxBlock), b(kMaxBlock);
    withEmptyCall.processBlock(a.channels.data(), 2, 0);
    withEmptyCall.processBlock(a.channels.data(), 2, 64);
    without.processBlock(b.channels.data(), 2, 64);

    checkSameSignal(a.left, b.left);
}

TEST_CASE("Engine: mono output works", "[engine]")
{
    auto engine = makeEngine();
    std::vector<float> mono(kMaxBlock, 0.0f);
    float* channels[] = { mono.data() };
    engine.processBlock(channels, 1, kMaxBlock);

    const float peak = std::abs(*std::max_element(mono.begin(), mono.end(),
        [](float x, float y) { return std::abs(x) < std::abs(y); }));
    CHECK_THAT(peak, WithinRel(synth::dbToGain(synth::SynthEngine::kLevelDb), 1e-2f));
}

TEST_CASE("Engine: processBlock never allocates", "[engine][realtime]")
{
    auto engine = makeEngine();
    StereoBuffer buffer(kMaxBlock);   // allocated here, outside the measured region

    synth::test::AllocationCounter allocations;
    for (int block = 0; block < 100; ++block)
        engine.processBlock(buffer.channels.data(), 2, kMaxBlock);

    CHECK(allocations.count() == 0);
}

TEST_CASE("Engine: the allocation counter actually counts", "[engine][realtime]")
{
    // Guards the guard: if operator new were not replaced, the test above
    // would pass for the wrong reason.
    // We call ::operator new directly: the optimizer is allowed to remove a
    // `new int` / `delete` pair it can see through, but not an explicit call.
    synth::test::AllocationCounter allocations;
    void* p = ::operator new(16);
    ::operator delete(p);
    CHECK(allocations.count() == 1);
}

TEST_CASE("Engine: reset restarts the tone", "[engine]")
{
    auto engine = makeEngine();
    StereoBuffer first(64), again(64);
    engine.processBlock(first.channels.data(), 2, 64);

    StereoBuffer scratch(kMaxBlock);
    engine.processBlock(scratch.channels.data(), 2, 300);   // move somewhere else

    engine.reset();
    engine.processBlock(again.channels.data(), 2, 64);
    checkSameSignal(first.left, again.left);
}
