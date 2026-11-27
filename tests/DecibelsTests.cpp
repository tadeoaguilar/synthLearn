#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <synth/util/Decibels.h>

using Catch::Matchers::WithinAbs;

TEST_CASE("Decibels: known reference points", "[util][decibels]")
{
    CHECK_THAT(synth::dbToGain(0.0f), WithinAbs(1.0, 1e-6));
    CHECK_THAT(synth::dbToGain(-20.0f), WithinAbs(0.1, 1e-6));
    CHECK_THAT(synth::dbToGain(-6.0206), WithinAbs(0.5, 1e-6)); // double works too
    CHECK(synth::dbToGain(-200.0f) == 0.0f);                    // below floor = silence
}

TEST_CASE("Decibels: round trip gain -> dB -> gain", "[util][decibels]")
{
    for (float gain : { 0.001f, 0.25f, 0.5f, 1.0f, 2.0f })
        CHECK_THAT(synth::dbToGain(synth::gainToDb(gain)), WithinAbs(gain, 1e-5));
}

TEST_CASE("Decibels: silence maps to the floor", "[util][decibels]")
{
    CHECK(synth::gainToDb(0.0f) == synth::kMinusInfinityDb);
    CHECK(synth::gainToDb(-1.0f) == synth::kMinusInfinityDb); // negative gain is not a level
}

