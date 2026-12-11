#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <synth/mod/Lfo.h>

#include <algorithm>
#include <cmath>
#include <set>

using Catch::Matchers::WithinAbs;
using synth::Lfo;
using synth::LfoShape;

namespace {
Lfo makeLfo(LfoShape shape, double hz = 1.0)
{
    Lfo lfo;
    lfo.prepare(48000.0);
    lfo.setShape(shape);
    lfo.setRateHz(hz);
    return lfo;
}
} // namespace

TEST_CASE("LFO: shapes at the quarters of a cycle", "[lfo]")
{
    // 1 Hz at 48 kHz: a quarter cycle is 12000 samples. Measured an eighth
    // into each quarter, away from the jumps.
    const auto at = [](LfoShape s, double cycles) {
        return makeLfo(s).value(static_cast<int>(std::lround(cycles * 48000.0)));
    };
    CHECK_THAT(at(LfoShape::Sine, 0.0), WithinAbs(0.0, 1e-9));
    CHECK_THAT(at(LfoShape::Sine, 0.25), WithinAbs(1.0, 1e-9));
    CHECK_THAT(at(LfoShape::Sine, 0.75), WithinAbs(-1.0, 1e-9));
    CHECK_THAT(at(LfoShape::Triangle, 0.0), WithinAbs(0.0, 1e-9));
    CHECK_THAT(at(LfoShape::Triangle, 0.125), WithinAbs(0.5, 1e-9));
    CHECK_THAT(at(LfoShape::Triangle, 0.25), WithinAbs(1.0, 1e-9));
    CHECK_THAT(at(LfoShape::Triangle, 0.625), WithinAbs(-0.5, 1e-9));
    CHECK_THAT(at(LfoShape::Saw, 0.0), WithinAbs(-1.0, 1e-9));
    CHECK_THAT(at(LfoShape::Saw, 0.75), WithinAbs(0.5, 1e-9));
    CHECK_THAT(at(LfoShape::Square, 0.1), WithinAbs(1.0, 1e-9));
    CHECK_THAT(at(LfoShape::Square, 0.6), WithinAbs(-1.0, 1e-9));
}

TEST_CASE("LFO: looking ahead equals moving ahead", "[lfo]")
{
    const auto shape = GENERATE(LfoShape::Sine, LfoShape::Triangle, LfoShape::SampleHold);
    auto moving = makeLfo(shape, 7.3);
    const auto still = moving;
    for (int n = 0; n <= 48000; n += 16)
    {
        CHECK_THAT(moving.value(), WithinAbs(still.value(n), 1e-9));
        moving.advance(16);
    }
}

TEST_CASE("LFO: sample and hold keeps one random level per cycle", "[lfo][random]")
{
    auto lfo = makeLfo(LfoShape::SampleHold, 10.0);   // a cycle is 4800 samples
    std::set<double> levels;
    double lowest = 1.0, highest = -1.0;
    for (int cycle = 0; cycle < 200; ++cycle)
    {
        const double start = lfo.value(100);
        CHECK_THAT(lfo.value(4700), WithinAbs(start, 1e-12));   // held
        levels.insert(start);
        lowest = std::min(lowest, start);
        highest = std::max(highest, start);
        lfo.advance(4800);
    }
    CHECK(levels.size() == 200);   // every cycle a new level
    CHECK(lowest >= -1.0);
    CHECK(lowest < -0.9);          // and they use the whole range
    CHECK(highest > 0.9);
    CHECK(highest < 1.0);

    lfo.reset();                   // deterministic: the same sequence again
    CHECK(levels.count(lfo.value(100)) == 1);
}

TEST_CASE("LFO: a rate change keeps the phase", "[lfo]")
{
    auto lfo = makeLfo(LfoShape::Sine, 2.0);
    lfo.advance(5000);
    const double before = lfo.value();
    lfo.setRateHz(9.0);
    CHECK_THAT(lfo.value(), WithinAbs(before, 1e-12));
}
