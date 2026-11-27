#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <synth/oscillators/SineOscillator.h>

#include <algorithm>
#include <array>
#include <cmath>

using Catch::Matchers::WithinAbs;

namespace {
constexpr double kSampleRate = 48000.0;

synth::SineOscillator makeOsc(double hz)
{
    synth::SineOscillator osc;
    osc.prepare(kSampleRate, 512);
    osc.setFrequency(hz);
    return osc;
}

// Distance between two phases on the [0, 1) circle (0.999 and 0.001 are close).
double phaseDistance(double a, double b)
{
    const double d = std::abs(a - b);
    return std::min(d, 1.0 - d);
}
} // namespace

TEST_CASE("Sine: quarter-rate sine hits 0, 1, 0, -1", "[osc][sine]")
{
    // f = sampleRate / 4 means exactly 4 samples per cycle.
    auto osc = makeOsc(kSampleRate / 4.0);
    for (float expected : { 0.0f, 1.0f, 0.0f, -1.0f, 0.0f, 1.0f })
        CHECK_THAT(osc.process(), WithinAbs(expected, 1e-6));
}

TEST_CASE("Sine: amplitude stays within [-1, 1] and reaches the peak", "[osc][sine]")
{
    auto osc = makeOsc(440.0);
    float peak = 0.0f;
    for (int i = 0; i < 48000; ++i)
        peak = std::max(peak, std::abs(osc.process()));

    CHECK(peak <= 1.0f);
    CHECK(peak > 0.999f);
}

TEST_CASE("Sine: 440 Hz has 440 cycles per second", "[osc][sine]")
{
    // Count upward zero crossings over one second. The first cycle starts at
    // sample 0 with no "previous" sample, so we expect 439, not 440.
    auto osc = makeOsc(440.0);
    float previous = osc.process();
    int crossings = 0;
    for (int i = 1; i < 48000; ++i)
    {
        const float current = osc.process();
        if (previous < 0.0f && current >= 0.0f)
            ++crossings;
        previous = current;
    }
    CHECK(crossings == 439);
}

TEST_CASE("Sine: double phase does not drift over a minute", "[osc][sine]")
{
    const double hz = 441.7;
    auto osc = makeOsc(hz);
    constexpr long long n = 60 * 48000;   // one minute of samples
    for (long long i = 0; i < n; ++i)
        (void)osc.process();              // (void) = "I'm ignoring [[nodiscard]] on purpose"

    const double expected = std::fmod(static_cast<double>(n) * hz / kSampleRate, 1.0);
    CHECK(phaseDistance(osc.getPhase(), expected) < 1e-6);
    CHECK(osc.getPhase() >= 0.0);
    CHECK(osc.getPhase() < 1.0);
}

TEST_CASE("Sine: aliasing, f and f + sampleRate are the same signal", "[osc][sine][alias]")
{
    auto a = makeOsc(440.0);
    auto b = makeOsc(440.0 + kSampleRate);    // 48440 Hz: far above Nyquist
    auto c = makeOsc(kSampleRate - 440.0);    // 47560 Hz: looks like -440 Hz
    for (int i = 0; i < 1000; ++i)
    {
        const float x = a.process();
        CHECK_THAT(b.process(), WithinAbs(x, 1e-5));
        CHECK_THAT(c.process(), WithinAbs(-x, 1e-5));   // same pitch, inverted
    }
}

TEST_CASE("Sine: processBlock matches process", "[osc][sine]")
{
    auto perSample = makeOsc(1000.0);
    auto perBlock  = makeOsc(1000.0);

    std::array<float, 64> block{};
    perBlock.processBlock(block.data(), static_cast<int>(block.size()));

    for (float x : block)
        CHECK_THAT(x, WithinAbs(perSample.process(), 1e-7));
}

TEST_CASE("Sine: reset restarts at phase 0", "[osc][sine]")
{
    auto osc = makeOsc(440.0);
    for (int i = 0; i < 100; ++i)
        (void)osc.process();

    osc.reset();
    CHECK(osc.getPhase() == 0.0);                       // exact: we assigned 0.0
    CHECK_THAT(osc.process(), WithinAbs(0.0, 1e-7));    // sin(0) = 0
}

TEST_CASE("Sine: prepare with a new sample rate keeps the pitch", "[osc][sine]")
{
    synth::SineOscillator osc;
    osc.setFrequency(1000.0);
    osc.prepare(44100.0, 512);   // increment must be recomputed for 44.1 kHz

    (void)osc.process();
    CHECK_THAT(osc.getPhase(), WithinAbs(1000.0 / 44100.0, 1e-12));
}
