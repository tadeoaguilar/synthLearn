#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <synth/analysis/Fft.h>
#include <synth/filters/Bilinear.h>
#include <synth/filters/Filter.h>
#include <synth/filters/OnePole.h>
#include <synth/filters/Svf.h>
#include <synth/oscillators/Noise.h>

#include "support/AllocationCounter.h"

#include <cmath>
#include <complex>
#include <numbers>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using synth::Filter;
using synth::FilterMode;

namespace {
constexpr double kSampleRate = 48000.0;
constexpr double kPi = std::numbers::pi;

Filter makeFilter(FilterMode mode, double cutoffHz, double resonance = 0.0)
{
    Filter f;
    f.prepare(kSampleRate, 512);
    f.setMode(mode);
    f.setCutoffAndResonance(cutoffHz, resonance);
    return f;
}

// The filter's response at `hz`, measured the way a lab would: play a sine,
// wait for the filter to settle, then compare output to input. Correlating one
// second of output with e^(-j·phase) (a one-bin DFT over whole cycles, since
// hz is an integer) gives the gain *and* the phase shift as one complex number.
template <typename Process>
std::complex<double> measure(Process&& process, int hz)
{
    const int n = static_cast<int>(kSampleRate);
    const auto phase = [&](int i) { return 2.0 * kPi * hz * i / kSampleRate; };
    for (int i = 0; i < n; ++i)
        (void)process(static_cast<float>(std::sin(phase(i))));   // settle

    std::complex<double> acc{};
    for (int i = n; i < 2 * n; ++i)
    {
        const double y = process(static_cast<float>(std::sin(phase(i))));
        acc += y * std::polar(1.0, -phase(i));
    }
    // A sine is (e^jφ - e^-jφ)/2j: the correlation picks out H·e^jφ/2j.
    return acc * std::complex<double>{ 0.0, 2.0 } / static_cast<double>(n);
}

std::complex<double> measure(Filter& f, int hz)
{
    return measure([&](float x) { return f.process(x); }, hz);
}

double db(std::complex<double> h) { return 20.0 * std::log10(std::abs(h)); }

// The classic digital SVF (Chamberlin, "Musical Applications of
// Microprocessors", 1985): a direct translation of the analog loop with a
// one-sample delay in it. Only here to show why we don't use it.
struct ChamberlinSvf
{
    double f, q, lp = 0.0, bp = 0.0;
    ChamberlinSvf(double cutoffHz, double Q)
        : f(2.0 * std::sin(kPi * cutoffHz / kSampleRate)), q(1.0 / Q) {}
    double process(double x)
    {
        lp += f * bp;
        const double hp = x - lp - q * bp;
        bp += f * hp;
        return lp;
    }
};
} // namespace

// --- Building blocks ---------------------------------------------------------------

TEST_CASE("Bilinear: the cutoff is clamped just below Nyquist", "[filter]")
{
    CHECK_THAT(synth::tptGain(1000.0, kSampleRate), WithinRel(std::tan(kPi * 1000.0 / kSampleRate), 1e-12));
    const double top = std::tan(kPi * synth::kMaxCutoffFraction);
    CHECK_THAT(synth::tptGain(30000.0, kSampleRate), WithinRel(top, 1e-12));   // above Nyquist
    CHECK_THAT(synth::tptGain(0.0, kSampleRate),
               WithinRel(std::tan(kPi * synth::kMinCutoffHz / kSampleRate), 1e-12));
}

TEST_CASE("Filter: the resonance knob maps exponentially to Q", "[filter]")
{
    CHECK_THAT(synth::resonanceToQ(0.0), WithinRel(1.0 / std::sqrt(2.0), 1e-12));   // Butterworth
    CHECK_THAT(synth::resonanceToQ(1.0), WithinRel(synth::kFilterMaxQ, 1e-12));
    // Halfway is the geometric mean: halfway in dB.
    CHECK_THAT(synth::resonanceToQ(0.5), WithinRel(std::sqrt(synth::kFilterMinQ * synth::kFilterMaxQ), 1e-12));
    CHECK_THAT(synth::resonanceToQ(-1.0), WithinRel(synth::kFilterMinQ, 1e-12));     // clamped
    CHECK_THAT(synth::resonanceToQ(2.0), WithinRel(synth::kFilterMaxQ, 1e-12));
}

TEST_CASE("OnePole: low-pass plus high-pass gives back the input", "[filter][onepole]")
{
    synth::OnePole f;
    f.prepare(kSampleRate, 512);
    f.setCutoffHz(800.0);
    synth::WhiteNoise noise(7);
    for (int i = 0; i < 1000; ++i)
    {
        const float x = noise.process();
        const auto out = f.process(x);
        CHECK_THAT(out.lowPass + out.highPass, WithinAbs(x, 1e-6));
    }
}

TEST_CASE("Svf: notch is low-pass plus high-pass", "[filter][svf]")
{
    synth::Svf f;
    f.prepare(kSampleRate, 512);
    f.setCutoff(1200.0, 4.0);
    synth::WhiteNoise noise(7);
    for (int i = 0; i < 1000; ++i)
    {
        const auto out = f.process(noise.process());
        CHECK_THAT(out.notch, WithinAbs(out.lowPass + out.highPass, 1e-5));
    }
}

TEST_CASE("Svf: the two channels are independent", "[filter][svf]")
{
    synth::Svf f;
    f.prepare(kSampleRate, 512);
    f.setCutoff(500.0, 2.0);
    synth::Svf mono;
    mono.prepare(kSampleRate, 512);
    mono.setCutoff(500.0, 2.0);
    synth::WhiteNoise noise(3);
    for (int i = 0; i < 1000; ++i)
    {
        const float x = noise.process();
        const float left = f.process(x, 0).lowPass;
        (void)f.process(-0.5f * x + 0.1f, 1);   // something else on the right
        CHECK_THAT(left, WithinAbs(mono.process(x).lowPass, 1e-9));
    }
}

// --- Frequency response vs theory -----------------------------------------------------

TEST_CASE("Filter: measured gain and phase match the theory", "[filter][response]")
{
    const auto mode = GENERATE(FilterMode::LowPass12, FilterMode::LowPass6, FilterMode::HighPass12,
                               FilterMode::BandPass, FilterMode::Notch);
    const double cutoff = GENERATE(300.0, 4000.0);
    const double resonance = GENERATE(0.0, 0.6, 1.0);
    CAPTURE(static_cast<int>(mode), cutoff, resonance);

    auto f = makeFilter(mode, cutoff, resonance);
    for (int hz : { 50, 280, 300, 330, 1000, 3700, 4000, 4500, 12000, 20000 })
    {
        CAPTURE(hz);
        const auto measured = measure(f, hz);
        const auto theory = f.response(hz);
        // Compare the complex numbers: gain *and* phase. Relative to the
        // size of the response, with a floor for the notch's near-zero.
        CHECK(std::abs(measured - theory) < 1e-4 * std::max(1.0, std::abs(theory)));
    }
}

TEST_CASE("Filter: without resonance, the low-pass is -3 dB at the cutoff", "[filter][response]")
{
    auto f = makeFilter(FilterMode::LowPass12, 1000.0);
    CHECK_THAT(db(measure(f, 1000)), WithinAbs(-3.0103, 1e-3));   // |H| = 1/sqrt(2)
    auto g = makeFilter(FilterMode::LowPass6, 1000.0);
    CHECK_THAT(db(measure(g, 1000)), WithinAbs(-3.0103, 1e-3));
}

TEST_CASE("Filter: resonance makes a peak of Q at the cutoff", "[filter][response]")
{
    auto f = makeFilter(FilterMode::LowPass12, 1000.0, 1.0);
    CHECK_THAT(std::abs(measure(f, 1000)), WithinRel(synth::kFilterMaxQ, 1e-3));   // +21.6 dB
    // The band-pass is normalized: 0 dB at the cutoff, whatever the resonance.
    auto bp = makeFilter(FilterMode::BandPass, 1000.0, 1.0);
    CHECK_THAT(std::abs(measure(bp, 1000)), WithinRel(1.0, 1e-3));
    // And the notch removes it.
    auto notch = makeFilter(FilterMode::Notch, 1000.0, 0.0);
    CHECK(db(measure(notch, 1000)) < -60.0);
}

TEST_CASE("Filter: 12 dB per octave beyond the cutoff, 6 for the one-pole", "[filter][response]")
{
    // Well past the cutoff (3 and 4 octaves above), one octave apart.
    auto lp12 = makeFilter(FilterMode::LowPass12, 200.0);
    CHECK_THAT(db(measure(lp12, 3200)) - db(measure(lp12, 1600)), WithinAbs(-12.0, 0.3));
    auto lp6 = makeFilter(FilterMode::LowPass6, 200.0);
    CHECK_THAT(db(measure(lp6, 3200)) - db(measure(lp6, 1600)), WithinAbs(-6.0, 0.3));
    // The high-pass mirrors it: 3 and 4 octaves *below* the cutoff.
    auto hp12 = makeFilter(FilterMode::HighPass12, 4000.0);
    CHECK_THAT(db(measure(hp12, 500)) - db(measure(hp12, 250)), WithinAbs(12.0, 0.3));
}

TEST_CASE("Filter: the frequency response is the FFT of the impulse response", "[filter][response][fft]")
{
    auto f = makeFilter(FilterMode::LowPass12, 1000.0, 0.8);
    constexpr std::size_t n = 8192;   // long enough for the ringing to die out
    std::vector<std::complex<double>> h(n);
    for (std::size_t i = 0; i < n; ++i)
        h[i] = f.process(i == 0 ? 1.0f : 0.0f);   // the impulse: 1, 0, 0, ...
    REQUIRE(synth::fft(h));

    for (std::size_t k = 1; k < n / 2; ++k)
    {
        const double hz = static_cast<double>(k) * kSampleRate / n;
        CAPTURE(hz);
        CHECK(std::abs(h[k] - f.response(hz)) < 1e-4);
    }
}

// --- Stability ---------------------------------------------------------------------------

TEST_CASE("Svf: stable at every cutoff, even under wild modulation", "[filter][svf]")
{
    auto f = makeFilter(FilterMode::LowPass12, 1000.0, 1.0);
    synth::WhiteNoise noise(11);
    synth::XorShift32 rng(5);
    float peak = 0.0f;
    for (int i = 0; i < 48000; ++i)
    {
        // A new random cutoff, 10 Hz to just below Nyquist, *every sample*.
        const double cutoff = 10.0 * std::pow(2400.0, static_cast<double>(rng.nextUnipolar()));
        f.setCutoffAndResonance(cutoff, 1.0);
        const float y = f.process(noise.process());
        REQUIRE(std::isfinite(y));
        peak = std::max(peak, std::abs(y));
    }
    CHECK(peak < 50.0f);   // loud (max resonance, random jumps) but bounded
}

TEST_CASE("Svf: the classic Chamberlin SVF blows up at high cutoffs, the TPT SVF doesn't", "[filter][svf]")
{
    ChamberlinSvf old(12000.0, 1.0 / std::sqrt(2.0));
    auto tpt = makeFilter(FilterMode::LowPass12, 12000.0);
    synth::WhiteNoise noise(1);
    double oldPeak = 0.0;
    float tptPeak = 0.0f;
    for (int i = 0; i < 2000; ++i)
    {
        const float x = noise.process();
        oldPeak = std::max(oldPeak, std::abs(old.process(x)));
        tptPeak = std::max(tptPeak, std::abs(tpt.process(x)));
    }
    CHECK((oldPeak > 1e6 || !std::isfinite(oldPeak)));   // exploded
    CHECK(tptPeak < 2.0f);
}

TEST_CASE("Filter: reset forgets the past", "[filter]")
{
    auto a = makeFilter(FilterMode::LowPass12, 500.0, 1.0);
    auto b = makeFilter(FilterMode::LowPass12, 500.0, 1.0);
    synth::WhiteNoise noise(2);
    for (int i = 0; i < 500; ++i)
        (void)a.process(noise.process());   // a rings...
    a.reset();                              // ...until reset
    for (int i = 0; i < 500; ++i)
    {
        const float x = i == 0 ? 1.0f : 0.0f;
        CHECK_THAT(a.process(x), WithinAbs(b.process(x), 1e-9));
    }
}

TEST_CASE("Filter: the one-pole ignores resonance", "[filter][onepole]")
{
    auto a = makeFilter(FilterMode::LowPass6, 1000.0, 0.0);
    auto b = makeFilter(FilterMode::LowPass6, 1000.0, 1.0);
    CHECK_THAT(std::abs(measure(a, 1000)), WithinRel(std::abs(measure(b, 1000)), 1e-6));
}

TEST_CASE("Filter: processing and coefficient changes never allocate", "[filter][realtime]")
{
    auto f = makeFilter(FilterMode::LowPass12, 1000.0);
    synth::test::AllocationCounter counter;
    float sum = 0.0f;
    for (int i = 0; i < 1000; ++i)
    {
        f.setCutoffAndResonance(100.0 + i, 0.5);
        f.setMode(i % 2 == 0 ? FilterMode::LowPass6 : FilterMode::Notch);
        sum += f.process(0.1f, i % 2);
    }
    CHECK(counter.count() == 0);
    CHECK(std::isfinite(sum));
}
