#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <synth/oscillators/Oscillator.h>

#include "support/AllocationCounter.h"
#include "support/Signal.h"
#include "support/Spectrum.h"

#include <cmath>
#include <numbers>
#include <vector>

using Catch::Matchers::WithinAbs;
using synth::Oscillator;
using synth::Waveform;
using synth::test::magnitudeDb;
using synth::test::worstAliasDb;

namespace {
constexpr double kSampleRate = 48000.0;
constexpr std::size_t kFftSize = 8192;

// Frequencies exactly on an FFT bin (bin * fs / N), so every harmonic and
// every alias also lands exactly on a bin. Odd bin numbers keep the aliases
// from folding exactly onto harmonics, where they'd be invisible.
constexpr std::size_t kLowBin  = 37;     // 216.8 Hz, around A3
constexpr std::size_t kHighBin = 301;    // 1763.7 Hz, around A6

double binHz(std::size_t bin) { return static_cast<double>(bin) * kSampleRate / kFftSize; }
std::size_t hzToBin(double hz) { return static_cast<std::size_t>(hz / kSampleRate * kFftSize); }

std::vector<float> render(Waveform w, double hz, int samples, bool antiAliasing = true)
{
    Oscillator osc;
    osc.prepare(kSampleRate, 512);
    osc.setWaveform(w);
    osc.setAntiAliasing(antiAliasing);
    osc.setFrequency(hz);
    std::vector<float> out(static_cast<std::size_t>(samples));
    osc.processBlock(out.data(), samples);
    return out;
}

double ampToDb(double a) { return 20.0 * std::log10(a); }

const char* name(Waveform w)
{
    switch (w)
    {
    case Waveform::Sine: return "sine";
    case Waveform::Saw: return "saw";
    case Waveform::Square: return "square";
    case Waveform::Triangle: return "triangle";
    }
    return "?";
}
} // namespace

// --- Time domain ---------------------------------------------------------------------

TEST_CASE("Oscillator: every waveform plays at the set frequency", "[osc]")
{
    const auto w = GENERATE(Waveform::Sine, Waveform::Saw, Waveform::Square, Waveform::Triangle);
    CAPTURE(name(w));
    const auto out = render(w, 440.0, 48000);
    // 440 cycles; the first crossing has no "before" sample (as in the engine tests).
    CHECK(std::abs(synth::test::countUpwardZeroCrossings(out) - 439) <= 1);
}

TEST_CASE("Oscillator: sine, saw and triangle start at 0, rising", "[osc]")
{
    const auto w = GENERATE(Waveform::Sine, Waveform::Saw, Waveform::Triangle);
    CAPTURE(name(w));
    const auto out = render(w, 440.0, 2);
    CHECK_THAT(out[0], WithinAbs(0.0, 1e-9));
    CHECK(out[1] > out[0]);
}

TEST_CASE("Oscillator: no DC offset", "[osc]")
{
    // 375 Hz is exactly 128 samples per cycle: average over whole cycles.
    const auto w = GENERATE(Waveform::Sine, Waveform::Saw, Waveform::Square, Waveform::Triangle);
    CAPTURE(name(w));
    const auto out = render(w, 375.0, 128 * 100);
    double sum = 0.0;
    for (float v : out)
        sum += v;
    CHECK_THAT(sum / static_cast<double>(out.size()), WithinAbs(0.0, 1e-6));
}

TEST_CASE("Oscillator: stays within [-1, 1]", "[osc]")
{
    const auto w = GENERATE(Waveform::Sine, Waveform::Saw, Waveform::Square, Waveform::Triangle);
    const auto hz = GENERATE(55.0, 1000.0, 7040.0);
    CAPTURE(name(w), hz);
    CHECK(synth::test::peak(render(w, hz, 48000)) <= 1.0f + 1e-6f);
}

TEST_CASE("Oscillator: PolyBLEP only touches the samples next to a jump", "[osc][polyblep]")
{
    // A saw jumps once per cycle. At 375 Hz (128 samples per cycle), the
    // corrected and naive versions differ in at most 2 samples per cycle.
    const auto smooth = render(Waveform::Saw, 375.0, 1280);
    const auto naive = render(Waveform::Saw, 375.0, 1280, false);
    int differ = 0;
    for (std::size_t i = 0; i < smooth.size(); ++i)
        if (std::abs(smooth[i] - naive[i]) > 1e-6f)
            ++differ;
    CHECK(differ > 0);
    CHECK(differ <= 2 * 10);
}

TEST_CASE("PolyBLEP: the corrected step is continuous", "[polyblep]")
{
    // Naive saw: +1 just before the jump, -1 just after. Subtract the
    // correction and both sides meet at 0.
    constexpr double dt = 0.01;
    CHECK_THAT(1.0 - synth::polyBlep(1.0 - 1e-9, dt), WithinAbs(0.0, 1e-6));
    CHECK_THAT(-1.0 - synth::polyBlep(0.0, dt), WithinAbs(0.0, 1e-12));
    // ...and fades out by one sample away from the jump.
    CHECK_THAT(synth::polyBlep(dt, dt), WithinAbs(0.0, 1e-12));
    CHECK_THAT(synth::polyBlep(0.5, dt), WithinAbs(0.0, 0.0));
}

TEST_CASE("PolyBLAMP: peaks at the corner, fades out one sample away", "[polyblep]")
{
    constexpr double dt = 0.01;
    CHECK_THAT(synth::polyBlamp(0.0, dt), WithinAbs(1.0 / 6.0, 1e-12));
    CHECK_THAT(synth::polyBlamp(dt * 0.999999, dt), WithinAbs(0.0, 1e-12));
    CHECK_THAT(synth::polyBlamp(1.0 - dt * 0.5, dt), WithinAbs(0.125 / 6.0, 1e-9));   // symmetric
    CHECK_THAT(synth::polyBlamp(0.5, dt), WithinAbs(0.0, 0.0));
}

// --- Frequency domain: Fourier series ------------------------------------------------------

TEST_CASE("Oscillator: harmonics follow the Fourier series", "[osc][fourier]")
{
    // At a low note the band-limiting barely touches the lower harmonics, so
    // they match the textbook series:
    //   saw:      (2/pi)   * 1/h    for every h
    //   square:   (4/pi)   * 1/h    odd h only
    //   triangle: (8/pi^2) * 1/h^2  odd h only (alternating sign)
    const double hz = binHz(kLowBin);
    const auto pi = std::numbers::pi;

    SECTION("saw")
    {
        const auto db = magnitudeDb(render(Waveform::Saw, hz, kFftSize));
        for (int h = 1; h <= 6; ++h)
            CHECK_THAT(db[kLowBin * static_cast<std::size_t>(h)], WithinAbs(ampToDb(2.0 / pi / h), 0.05));
    }
    SECTION("square")
    {
        const auto db = magnitudeDb(render(Waveform::Square, hz, kFftSize));
        for (int h = 1; h <= 7; h += 2)
            CHECK_THAT(db[kLowBin * static_cast<std::size_t>(h)], WithinAbs(ampToDb(4.0 / pi / h), 0.05));
        for (int h = 2; h <= 8; h += 2)
            CHECK(db[kLowBin * static_cast<std::size_t>(h)] < -100.0);   // even: absent
    }
    SECTION("triangle")
    {
        const auto db = magnitudeDb(render(Waveform::Triangle, hz, kFftSize));
        for (int h = 1; h <= 7; h += 2)
            CHECK_THAT(db[kLowBin * static_cast<std::size_t>(h)],
                       WithinAbs(ampToDb(8.0 / (pi * pi) / (h * h)), 0.05));
        for (int h = 2; h <= 8; h += 2)
            CHECK(db[kLowBin * static_cast<std::size_t>(h)] < -100.0);
    }
}

// --- Aliasing ----------------------------------------------------------------------------

TEST_CASE("Oscillator: a sine has nothing to alias", "[osc][alias]")
{
    const auto db = magnitudeDb(render(Waveform::Sine, binHz(kHighBin), kFftSize));
    CHECK(worstAliasDb(db, kHighBin) < -120.0);
}

TEST_CASE("Oscillator: PolyBLEP removes most audible aliasing", "[osc][alias]")
{
    // The loudest non-harmonic component below 8 kHz (where the ear is most
    // sensitive and aliases are least masked), relative to the fundamental.
    // Measured values (Lesson 05, §5): naive -27 dB, PolyBLEP -57 dB.
    const auto w = GENERATE(Waveform::Saw, Waveform::Square);
    CAPTURE(name(w));
    const double hz = binHz(kHighBin);
    const auto band = hzToBin(8000.0);

    const double naive = worstAliasDb(magnitudeDb(render(w, hz, kFftSize, false)), kHighBin, band);
    const double blep = worstAliasDb(magnitudeDb(render(w, hz, kFftSize, true)), kHighBin, band);
    CHECK(naive > -35.0);          // clearly audible
    CHECK(blep < -55.0);           // well hidden under the harmonics
    CHECK(naive - blep > 25.0);
}

TEST_CASE("Oscillator: PolyBLAMP de-aliases the triangle", "[osc][alias]")
{
    // The triangle's harmonics fall at 1/h^2 (12 dB per octave), so even the
    // naive one aliases less than a saw. Its corners still need smoothing.
    const double hz = binHz(kHighBin);
    const auto band = hzToBin(8000.0);
    const double naive = worstAliasDb(magnitudeDb(render(Waveform::Triangle, hz, kFftSize, false)), kHighBin, band);
    const double blamp = worstAliasDb(magnitudeDb(render(Waveform::Triangle, hz, kFftSize, true)), kHighBin, band);
    CHECK(naive > -60.0);
    CHECK(blamp < -80.0);
}

TEST_CASE("Oscillator: aliasing is worse at high notes", "[osc][alias]")
{
    // Higher fundamental -> fewer harmonics fit below Nyquist -> the first
    // ones to fold back are louder (amplitude 1/h, and h is smaller).
    const auto band = hzToBin(8000.0);
    const double low = worstAliasDb(magnitudeDb(render(Waveform::Saw, binHz(kLowBin), kFftSize, false)), kLowBin, band);
    const double high = worstAliasDb(magnitudeDb(render(Waveform::Saw, binHz(kHighBin), kFftSize, false)), kHighBin, band);
    CHECK(high > low + 10.0);
}

// --- Real time -----------------------------------------------------------------------------

TEST_CASE("Oscillator: process never allocates", "[osc][realtime]")
{
    Oscillator osc;
    osc.prepare(kSampleRate, 512);
    std::vector<float> block(512);

    synth::test::AllocationCounter allocations;
    for (int i = 0; i < 40; ++i)
    {
        osc.setWaveform(static_cast<Waveform>(i % 4));
        osc.setAntiAliasing(i % 3 != 0);
        osc.setFrequency(100.0 + 50.0 * i);
        osc.processBlock(block.data(), 512);
    }
    CHECK(allocations.count() == 0);
}
