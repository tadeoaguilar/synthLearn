#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <synth/util/LinearSmoother.h>

using Catch::Matchers::WithinAbs;

namespace {
// 10 ms at 1 kHz = exactly 10 samples, which keeps the arithmetic readable.
synth::LinearSmoother<float> makeSmoother()
{
    synth::LinearSmoother<float> s;
    s.prepare(1000.0, 10.0);
    s.setCurrentAndTarget(0.0f);
    return s;
}
} // namespace

TEST_CASE("Smoother: ramps linearly and lands exactly on the target", "[smooth]")
{
    auto s = makeSmoother();
    s.setTarget(1.0f);
    for (int i = 1; i <= 10; ++i)
        CHECK_THAT(s.getNextValue(), WithinAbs(0.1 * i, 1e-6));

    CHECK_FALSE(s.isSmoothing());
    CHECK_THAT(s.getNextValue(), WithinAbs(1.0, 1e-7));   // and stays there
}

TEST_CASE("Smoother: a new target mid-ramp continues from the current value", "[smooth]")
{
    auto s = makeSmoother();
    s.setTarget(1.0f);
    for (int i = 0; i < 5; ++i)
        (void)s.getNextValue();                     // now at 0.5

    s.setTarget(0.0f);                              // turn around
    CHECK_THAT(s.getNextValue(), WithinAbs(0.45, 1e-6));   // no jump: 0.5 − 0.5/10
    for (int i = 0; i < 9; ++i)
        (void)s.getNextValue();
    CHECK_THAT(s.getCurrentValue(), WithinAbs(0.0, 1e-7));
}

TEST_CASE("Smoother: setting the same target again doesn't restart the ramp", "[smooth]")
{
    auto s = makeSmoother();
    s.setTarget(1.0f);
    for (int i = 0; i < 5; ++i)
        (void)s.getNextValue();
    s.setTarget(1.0f);   // e.g. the host re-sends an unchanged parameter every block
    for (int i = 0; i < 5; ++i)
        (void)s.getNextValue();
    CHECK_FALSE(s.isSmoothing());
}

TEST_CASE("Smoother: zero ramp time jumps immediately", "[smooth]")
{
    synth::LinearSmoother<double> s;
    s.prepare(48000.0, 0.0);
    s.setTarget(3.0);
    CHECK_FALSE(s.isSmoothing());
    CHECK_THAT(s.getNextValue(), WithinAbs(3.0, 1e-12));
}

TEST_CASE("Smoother: ramp length scales with the sample rate", "[smooth]")
{
    synth::LinearSmoother<float> s;
    s.prepare(48000.0, 20.0);   // 20 ms = 960 samples
    s.setCurrentAndTarget(0.0f);
    s.setTarget(1.0f);
    for (int i = 0; i < 959; ++i)
        (void)s.getNextValue();
    CHECK(s.isSmoothing());
    (void)s.getNextValue();
    CHECK_FALSE(s.isSmoothing());
}
