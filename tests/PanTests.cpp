#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <synth/midi/Midi.h>
#include <synth/util/Pan.h>

#include <cmath>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

TEST_CASE("Pan: centre is 0 dB in both channels", "[pan]")
{
    const auto g = synth::equalPowerPan(0.0);
    CHECK_THAT(g.left, WithinAbs(1.0, 1e-6));
    CHECK_THAT(g.right, WithinAbs(1.0, 1e-6));
}

TEST_CASE("Pan: hard left and right", "[pan]")
{
    const auto l = synth::equalPowerPan(-1.0);
    const auto r = synth::equalPowerPan(1.0);
    CHECK_THAT(l.right, WithinAbs(0.0, 1e-6));
    CHECK_THAT(r.left, WithinAbs(0.0, 1e-6));
    CHECK_THAT(l.left, WithinAbs(std::sqrt(2.0), 1e-6));
}

TEST_CASE("Pan: equal power everywhere", "[pan]")
{
    // L^2 + R^2 is the same at every position, so a moving sound keeps its loudness.
    for (double p = -1.0; p <= 1.0; p += 0.125)
    {
        const auto g = synth::equalPowerPan(p);
        CHECK_THAT(g.left * g.left + g.right * g.right, WithinAbs(2.0, 1e-5));
    }
}

TEST_CASE("Pan: positions outside [-1, 1] are clamped", "[pan]")
{
    CHECK_THAT(synth::equalPowerPan(-5.0).right, WithinAbs(0.0, 1e-6));
    CHECK_THAT(synth::equalPowerPan(5.0).left, WithinAbs(0.0, 1e-6));
}

TEST_CASE("Cents: 1200 cents is an octave, 100 a semitone", "[pan][midi]")
{
    CHECK_THAT(synth::centsToRatio(1200.0), WithinRel(2.0, 1e-12));
    CHECK_THAT(synth::centsToRatio(-1200.0), WithinRel(0.5, 1e-12));
    CHECK_THAT(synth::centsToRatio(100.0) * 440.0, WithinRel(synth::midiNoteToHz(70.0), 1e-12));
    CHECK_THAT(synth::centsToRatio(0.0), WithinRel(1.0, 1e-12));
}
