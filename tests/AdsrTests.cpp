#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <synth/envelopes/Adsr.h>

#include "support/AllocationCounter.h"

#include <cmath>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using synth::Adsr;
using Stage = synth::Adsr::Stage;

namespace {
constexpr double kSampleRate = 48000.0;

int msToSamples(double ms, double sampleRate = kSampleRate)
{
    return static_cast<int>(std::lround(ms * 0.001 * sampleRate));
}

Adsr makeEnvelope(double a, double d, double s, double r, double sampleRate = kSampleRate)
{
    Adsr env;
    env.prepare(sampleRate, 512);
    env.setAttackMs(a);
    env.setDecayMs(d);
    env.setSustainLevel(s);
    env.setReleaseMs(r);
    return env;
}

// Run until the stage changes (or a limit); return how many samples it took.
int samplesUntilStageChanges(Adsr& env, int limit = 10 * 48000)
{
    const Stage start = env.getStage();
    for (int n = 1; n <= limit; ++n)
    {
        (void)env.process();
        if (env.getStage() != start)
            return n;
    }
    return -1;
}

std::vector<float> run(Adsr& env, int samples)
{
    std::vector<float> out(static_cast<std::size_t>(samples));
    env.processBlock(out.data(), samples);
    return out;
}

float maxStep(const std::vector<float>& x, float previous)
{
    float m = 0.0f;
    for (float v : x)
    {
        m = std::max(m, std::abs(v - previous));
        previous = v;
    }
    return m;
}
} // namespace

// --- The state machine ---------------------------------------------------------

TEST_CASE("ADSR: idle and silent until note on", "[adsr]")
{
    auto env = makeEnvelope(10, 100, 0.5, 100);
    CHECK(env.getStage() == Stage::Idle);
    CHECK_FALSE(env.isActive());
    for (float v : run(env, 1000))
        CHECK_THAT(v, WithinAbs(0.0, 1e-12));
}

TEST_CASE("ADSR: walks through every stage in order", "[adsr]")
{
    auto env = makeEnvelope(10, 50, 0.5, 20);
    env.noteOn();
    CHECK(env.getStage() == Stage::Attack);
    CHECK(env.isGateOn());

    REQUIRE(samplesUntilStageChanges(env) > 0);
    CHECK(env.getStage() == Stage::Decay);
    REQUIRE(samplesUntilStageChanges(env) > 0);
    CHECK(env.getStage() == Stage::Sustain);

    env.noteOff();
    CHECK(env.getStage() == Stage::Release);
    CHECK_FALSE(env.isGateOn());
    CHECK(env.isActive());   // still sounding
    REQUIRE(samplesUntilStageChanges(env) > 0);
    CHECK(env.getStage() == Stage::Idle);
    CHECK_FALSE(env.isActive());
}

TEST_CASE("ADSR: note off when idle does nothing", "[adsr]")
{
    auto env = makeEnvelope(10, 50, 0.5, 20);
    env.noteOff();
    CHECK(env.getStage() == Stage::Idle);
}

// --- Timing: segment lengths ----------------------------------------------------

TEST_CASE("ADSR: attack reaches full level in the attack time", "[adsr]")
{
    auto env = makeEnvelope(10, 100, 0.5, 100);   // 10 ms = 480 samples
    env.noteOn();
    const int n = samplesUntilStageChanges(env);
    CHECK(std::abs(n - 480) <= 1);
    CHECK_THAT(env.getLevel(), WithinAbs(1.0, 1e-12));
}

TEST_CASE("ADSR: decay to zero takes the decay time", "[adsr]")
{
    auto env = makeEnvelope(1, 100, 0.0, 100);   // 100 ms = 4800 samples
    env.noteOn();
    (void)samplesUntilStageChanges(env);         // through the attack
    const int n = samplesUntilStageChanges(env);
    CHECK(std::abs(n - 4800) <= 1);
}

TEST_CASE("ADSR: release from full level takes the release time", "[adsr]")
{
    auto env = makeEnvelope(1, 1, 1.0, 250);   // 250 ms = 12000 samples
    env.noteOn();
    (void)run(env, 480);                        // attack done, sustaining at 1
    REQUIRE(env.getStage() == Stage::Sustain);

    env.noteOff();
    const int n = samplesUntilStageChanges(env);
    CHECK(std::abs(n - 12000) <= 1);
    CHECK_THAT(env.getLevel(), WithinAbs(0.0, 1e-12));
}

TEST_CASE("ADSR: times are rates, so a shorter fall finishes sooner", "[adsr]")
{
    // Release from 0.5 instead of 1. The distance to the aim point (-r)
    // shrinks from 0.5 + r to r instead of 1 + r to r, so the time is
    //   N * ln((0.5 + r) / r) / ln((1 + r) / r).
    auto env = makeEnvelope(1, 1, 0.5, 100);
    env.noteOn();
    (void)run(env, 4800);
    REQUIRE(env.getStage() == Stage::Sustain);

    env.noteOff();
    const int n = samplesUntilStageChanges(env);

    const double r = Adsr::kDecayReleaseTargetRatio;
    const double expected = 4800.0 * std::log((0.5 + r) / r) / std::log((1.0 + r) / r);
    CHECK(std::abs(n - expected) <= 1.0);
    CHECK(n < 4800);
}

TEST_CASE("ADSR: segment times scale with the sample rate", "[adsr]")
{
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        auto env = makeEnvelope(20, 100, 0.5, 100, rate);
        env.noteOn();
        CHECK(std::abs(samplesUntilStageChanges(env) - msToSamples(20, rate)) <= 1);
    }
}

TEST_CASE("ADSR: zero times are clamped to a click-free minimum", "[adsr]")
{
    auto env = makeEnvelope(0, 0, 1.0, 0);
    env.noteOn();
    const int n = samplesUntilStageChanges(env);
    CHECK(std::abs(n - msToSamples(Adsr::kMinTimeMs)) <= 1);   // 48 samples, not 1
}

// --- Shape: exponential curves ----------------------------------------------------

TEST_CASE("ADSR: attack is a convex, capacitor-like rise", "[adsr]")
{
    // Aiming at 1 + r from 0: level(n) = (1 + r) * (1 - coef^n), with
    // coef^N = r / (1 + r). Halfway in time: (1 + r) * (1 - sqrt(r / (1 + r))).
    auto env = makeEnvelope(100, 100, 1.0, 100);   // N = 4800
    env.noteOn();
    const auto out = run(env, 2400);

    const double r = Adsr::kAttackTargetRatio;
    const double halfway = (1.0 + r) * (1.0 - std::sqrt(r / (1.0 + r)));   // ≈ 0.675
    CHECK_THAT(out.back(), WithinAbs(halfway, 1e-4));
    CHECK(out.back() > 0.5f);   // faster than a straight line at the start
}

TEST_CASE("ADSR: release falls evenly in dB", "[adsr]")
{
    // From 1, with r = 0.0001 (-80 dB): at a quarter, half and three quarters
    // of the release time, the level is close to -20, -40 and -60 dB.
    auto env = makeEnvelope(1, 1, 1.0, 100);   // N = 4800
    env.noteOn();
    (void)run(env, 480);
    env.noteOff();

    const auto out = run(env, 4800);
    const auto db = [&](int i) { return 20.0 * std::log10(out[static_cast<std::size_t>(i - 1)]); };
    CHECK_THAT(db(1200), WithinAbs(-20.0, 0.1));
    CHECK_THAT(db(2400), WithinAbs(-40.0, 0.5));
    CHECK_THAT(db(3600), WithinAbs(-60.0, 2.5));   // the -r offset bends the very end
}

TEST_CASE("ADSR: decay settles exactly on the sustain level", "[adsr]")
{
    auto env = makeEnvelope(1, 20, 0.3, 100);
    env.noteOn();
    (void)run(env, 4800);
    CHECK(env.getStage() == Stage::Sustain);
    CHECK_THAT(env.getLevel(), WithinAbs(0.3, 1e-7));
}

// --- No clicks: every change starts from the current level ---------------------------

TEST_CASE("ADSR: note off mid-attack releases from the current level", "[adsr]")
{
    auto env = makeEnvelope(100, 100, 1.0, 100);
    env.noteOn();
    const float before = run(env, 1000).back();
    env.noteOff();
    const auto after = run(env, 100);
    CHECK(env.getStage() == Stage::Release);
    CHECK(maxStep(after, before) < 0.01f);
}

TEST_CASE("ADSR: retrigger during release attacks from the current level", "[adsr]")
{
    auto env = makeEnvelope(50, 100, 0.8, 500);
    env.noteOn();
    (void)run(env, 9600);
    env.noteOff();
    const float before = run(env, 2400).back();   // halfway down
    REQUIRE(before > 0.0f);

    env.noteOn();
    const auto after = run(env, 100);
    CHECK(env.getStage() == Stage::Attack);
    CHECK(after.front() > before);               // rising, not restarting from 0
    CHECK(maxStep(after, before) < 0.01f);
}

TEST_CASE("ADSR: moving the sustain knob while held glides, not jumps", "[adsr]")
{
    auto env = makeEnvelope(1, 1, 0.8, 100);
    env.noteOn();
    const float before = run(env, 4800).back();
    REQUIRE_THAT(before, WithinAbs(0.8, 1e-7));

    env.setSustainLevel(0.2);
    const auto after = run(env, 4800);
    CHECK(maxStep(after, before) < 0.01f);
    CHECK_THAT(after.back(), WithinAbs(0.2, 1e-7));   // and lands (float precision)
}

TEST_CASE("ADSR: sustain at zero stays exactly zero (no denormals)", "[adsr]")
{
    auto env = makeEnvelope(1, 1, 0.5, 100);
    env.noteOn();
    (void)run(env, 480);
    env.setSustainLevel(0.0);
    const auto out = run(env, 48000);   // 1 s: a pure one-pole would reach ~1e-87
    CHECK(env.getStage() == Stage::Sustain);

    // Exact zero is the point here, so classify instead of comparing within a
    // tolerance: no sample may be subnormal (Lesson 02: denormals are slow).
    bool anySubnormal = false;
    for (float v : out)
        anySubnormal = anySubnormal || std::fpclassify(v) == FP_SUBNORMAL;
    CHECK_FALSE(anySubnormal);
    CHECK(std::fpclassify(out.back()) == FP_ZERO);
}

// --- Real time --------------------------------------------------------------------------

TEST_CASE("ADSR: processing and parameter changes never allocate", "[adsr][realtime]")
{
    auto env = makeEnvelope(10, 100, 0.5, 100);
    std::vector<float> block(512);

    synth::test::AllocationCounter allocations;
    for (int i = 0; i < 100; ++i)
    {
        env.setAttackMs(i % 2 == 0 ? 10.0 : 20.0);
        env.setReleaseMs(i % 3 == 0 ? 50.0 : 100.0);
        if (i % 10 == 0)
            env.noteOn();
        if (i % 10 == 5)
            env.noteOff();
        env.processBlock(block.data(), 512);
    }
    CHECK(allocations.count() == 0);
}
