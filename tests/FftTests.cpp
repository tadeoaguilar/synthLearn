#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <synth/analysis/Fft.h>

#include "support/Spectrum.h"

#include <cmath>
#include <complex>
#include <numbers>
#include <vector>

using Catch::Matchers::WithinAbs;
using cd = std::complex<double>;

namespace {
constexpr double kTwoPi = 2.0 * std::numbers::pi;

// The definition, straight from the formula: O(N^2). The reference to check
// the fast version against.
std::vector<cd> directDft(const std::vector<cd>& x)
{
    const std::size_t n = x.size();
    std::vector<cd> out(n);
    for (std::size_t k = 0; k < n; ++k)
        for (std::size_t i = 0; i < n; ++i)
            out[k] += x[i] * std::polar(1.0, -kTwoPi * static_cast<double>(k * i) / static_cast<double>(n));
    return out;
}
} // namespace

TEST_CASE("FFT: refuses sizes that aren't a power of two", "[fft]")
{
    std::vector<cd> x(12, cd{ 1.0, 0.0 });
    CHECK_FALSE(synth::fft(x));
    CHECK_THAT(x[0].real(), WithinAbs(1.0, 0.0));   // untouched
}

TEST_CASE("FFT: an impulse contains every frequency equally", "[fft]")
{
    std::vector<cd> x(16);
    x[0] = 1.0;
    REQUIRE(synth::fft(x));
    for (const cd& v : x)
    {
        CHECK_THAT(v.real(), WithinAbs(1.0, 1e-12));
        CHECK_THAT(v.imag(), WithinAbs(0.0, 1e-12));
    }
}

TEST_CASE("FFT: a cosine lands in its bin (and its mirror)", "[fft]")
{
    constexpr std::size_t n = 64, k = 5;
    std::vector<cd> x(n);
    for (std::size_t i = 0; i < n; ++i)
        x[i] = std::cos(kTwoPi * static_cast<double>(k * i) / n);
    REQUIRE(synth::fft(x));

    // A real cosine = two complex exponentials, at +k and -k (bin N - k),
    // each carrying half the amplitude: |X| = N/2.
    for (std::size_t b = 0; b < n; ++b)
    {
        const double expected = (b == k || b == n - k) ? n / 2.0 : 0.0;
        CHECK_THAT(std::abs(x[b]), WithinAbs(expected, 1e-9));
    }
}

TEST_CASE("FFT: matches the direct DFT", "[fft]")
{
    std::vector<cd> x(128);
    for (std::size_t i = 0; i < x.size(); ++i)   // arbitrary, deterministic input
        x[i] = { std::sin(0.37 * static_cast<double>(i * i)), std::cos(1.3 * static_cast<double>(i)) };

    const auto expected = directDft(x);
    REQUIRE(synth::fft(x));
    for (std::size_t k = 0; k < x.size(); ++k)
    {
        CHECK_THAT(x[k].real(), WithinAbs(expected[k].real(), 1e-9));
        CHECK_THAT(x[k].imag(), WithinAbs(expected[k].imag(), 1e-9));
    }
}

TEST_CASE("FFT: energy is the same in time and frequency (Parseval)", "[fft]")
{
    std::vector<cd> x(256);
    double timeEnergy = 0.0;
    for (std::size_t i = 0; i < x.size(); ++i)
    {
        x[i] = std::sin(0.1 * static_cast<double>(i)) + 0.5 * std::cos(2.9 * static_cast<double>(i));
        timeEnergy += std::norm(x[i]);
    }
    REQUIRE(synth::fft(x));
    double freqEnergy = 0.0;
    for (const cd& v : x)
        freqEnergy += std::norm(v);
    CHECK_THAT(freqEnergy / static_cast<double>(x.size()), WithinAbs(timeEnergy, 1e-9));
}

TEST_CASE("Spectrum: a full-scale sine on a bin reads 0 dB", "[fft]")
{
    constexpr std::size_t n = 1024, k = 40;
    std::vector<float> x(n);
    for (std::size_t i = 0; i < n; ++i)
        x[i] = static_cast<float>(std::sin(kTwoPi * static_cast<double>(k * i) / n));
    const auto db = synth::test::magnitudeDb(x);
    CHECK_THAT(db[k], WithinAbs(0.0, 1e-3));
    CHECK(db[k + 5] < -100.0);   // and nothing far from it
}
