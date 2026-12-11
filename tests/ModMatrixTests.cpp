#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <synth/mod/ModMatrix.h>

using Catch::Matchers::WithinAbs;
using synth::ModDestination;
using synth::ModMatrix;
using synth::ModSource;
using synth::ModSources;

TEST_CASE("ModMatrix: empty means no modulation", "[mod]")
{
    ModMatrix m;
    m.prepare(3000.0);
    ModSources s;
    s[ModSource::Lfo1] = 1.0;
    const auto out = m.process(s);
    for (double v : out.values)
        CHECK_THAT(v, WithinAbs(0.0, 1e-12));
}

TEST_CASE("ModMatrix: source x amount, in the destination's unit", "[mod]")
{
    ModMatrix m;
    m.prepare(3000.0);
    m.setSlot(1, ModSource::Lfo1, ModDestination::Pitch, 0.5f);
    m.setSlot(2, ModSource::Velocity, ModDestination::Cutoff, -0.2f);   // inverted
    m.snapAmounts();
    ModSources s;
    s[ModSource::Lfo1] = -1.0;
    s[ModSource::Velocity] = 0.5;
    const auto out = m.process(s);
    CHECK_THAT(out[ModDestination::Pitch], WithinAbs(-6.0, 1e-6));    // half of 12 semitones
    CHECK_THAT(out[ModDestination::Cutoff], WithinAbs(-6.0, 1e-5));   // 0.5 x -0.2 x 60
    CHECK_THAT(out[ModDestination::Level], WithinAbs(0.0, 1e-12));
}

TEST_CASE("ModMatrix: routes to the same destination add up", "[mod]")
{
    ModMatrix m;
    m.prepare(3000.0);
    m.setSlot(0, ModSource::FilterEnv, ModDestination::Cutoff, 0.5f);
    m.setSlot(1, ModSource::Lfo2, ModDestination::Cutoff, 0.25f);
    m.snapAmounts();
    ModSources s;
    s[ModSource::FilterEnv] = 1.0;
    s[ModSource::Lfo2] = 1.0;
    CHECK_THAT(m.process(s)[ModDestination::Cutoff], WithinAbs(45.0, 1e-6));
}

TEST_CASE("ModMatrix: amounts glide instead of jumping", "[mod][smooth]")
{
    ModMatrix m;
    m.prepare(3000.0);   // 20 ms = 60 ticks
    m.setSlot(0, ModSource::ModWheel, ModDestination::Resonance, 1.0f);
    ModSources s;
    s[ModSource::ModWheel] = 1.0;
    double value = 0.0;
    for (int i = 0; i < 30; ++i)
        value = m.process(s)[ModDestination::Resonance];
    CHECK_THAT(value, WithinAbs(0.5, 1e-5));   // halfway
    for (int i = 0; i < 30; ++i)
        value = m.process(s)[ModDestination::Resonance];
    CHECK_THAT(value, WithinAbs(1.0, 1e-9));
}
