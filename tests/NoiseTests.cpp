#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <synth/oscillators/Noise.h>
#include <synth/util/Random.h>

#include "support/Spectrum.h"

#include <cmath>
#include <numeric>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

TEST_CASE("Random: the same seed gives the same sequence", "[random]")
{
    synth::XorShift32 a(42), b(42), c(43);
    bool differsFromC = false;
    for (int i = 0; i < 100; ++i)
    {
        const auto x = a.next();
        CHECK(x == b.next());
        differsFromC = differsFromC || x != c.next();
    }
    CHECK(differsFromC);
}

TEST_CASE("Random: seed 0 doesn't get stuck", "[random]")
{
    // xorshift maps 0 to 0 forever; setSeed() must avoid that state.
    synth::XorShift32 r(0);
    CHECK(r.next() != 0u);
    CHECK(r.next() != 0u);
}

TEST_CASE("Random: unipolar values lie between 0 and 1, evenly spread", "[random]")
{
    synth::XorShift32 r(7);
    std::vector<int> histogram(10, 0);
    for (int i = 0; i < 100000; ++i)
    {
        const float v = r.nextUnipolar();
        REQUIRE(v >= 0.0f);
        REQUIRE(v < 1.0f);
        ++histogram[static_cast<std::size_t>(v * 10.0f)];
    }
    for (int count : histogram)
        CHECK(std::abs(count - 10000) < 400);   // each tenth gets ~10% (4 sigma ≈ 380)
}

TEST_CASE("Noise: zero mean, RMS of 1/sqrt(3)", "[noise]")
{
    synth::WhiteNoise noise(123);
    std::vector<float> x(96000);
    noise.processBlock(x.data(), static_cast<int>(x.size()));

    double sum = 0.0, squares = 0.0;
    for (float v : x)
    {
        sum += v;
        squares += static_cast<double>(v) * v;
    }
    const auto n = static_cast<double>(x.size());
    CHECK_THAT(sum / n, WithinAbs(0.0, 0.01));
    CHECK_THAT(std::sqrt(squares / n), WithinRel(1.0 / std::sqrt(3.0), 0.01));
}

TEST_CASE("Noise: reset repeats the sequence exactly", "[noise]")
{
    synth::WhiteNoise noise(5);
    std::vector<float> first(64), second(64);
    noise.processBlock(first.data(), 64);
    noise.reset();
    noise.processBlock(second.data(), 64);
    for (std::size_t i = 0; i < first.size(); ++i)
        CHECK_THAT(second[i], WithinAbs(first[i], 0.0));
}

TEST_CASE("Noise: white means a flat spectrum", "[noise]")
{
    // Average many spectra (one alone is very jagged), then compare the
    // energy in the lower and upper halves of the band.
    synth::WhiteNoise noise(99);
    constexpr std::size_t n = 1024;
    std::vector<double> average(n / 2 + 1, 0.0);
    std::vector<float> x(n);
    for (int frame = 0; frame < 64; ++frame)
    {
        noise.processBlock(x.data(), static_cast<int>(n));
        const auto db = synth::test::magnitudeDb(x);
        for (std::size_t k = 0; k < db.size(); ++k)
            average[k] += std::pow(10.0, db[k] / 10.0);   // back to power
    }
    const double low = std::accumulate(average.begin() + 1, average.begin() + n / 4, 0.0);
    const double high = std::accumulate(average.begin() + n / 4, average.begin() + n / 2, 0.0);
    CHECK_THAT(10.0 * std::log10(high / low), WithinAbs(0.0, 0.5));   // within 0.5 dB
}
