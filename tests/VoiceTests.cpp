#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <synth/voice/Voice.h>

#include "support/AllocationCounter.h"
#include "support/Signal.h"

#include <cmath>
#include <span>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using synth::Voice;
using synth::Waveform;

namespace {
constexpr double kSampleRate = 48000.0;

Voice makeVoice(double glideMs = 0.0, Waveform w = Waveform::Sine)
{
    Voice v;
    v.prepare(kSampleRate, 512);
    v.setGlideMs(glideMs);
    v.setWaveform(w);
    return v;
}

struct Stereo
{
    std::vector<float> left, right;
};

Stereo render(Voice& v, int samples)
{
    Stereo out{ std::vector<float>(static_cast<std::size_t>(samples)),
                std::vector<float>(static_cast<std::size_t>(samples)) };
    v.renderAdd(out.left.data(), out.right.data(), samples);
    return out;
}

double rms(const std::vector<float>& x)
{
    double sum = 0.0;
    for (float s : x)
        sum += static_cast<double>(s) * s;
    return std::sqrt(sum / static_cast<double>(x.size()));
}
} // namespace

// --- Notes, glide and envelope (Steps 3-4, now on the poly voice) ---------------

TEST_CASE("Voice: a started note doesn't glide", "[voice]")
{
    auto v = makeVoice(100.0);
    v.start(72, 1.0f, 1);
    (void)render(v, 1);
    CHECK_THAT(v.getCurrentNote(), WithinAbs(72.0, 1e-12));
    CHECK(v.getNote() == 72);
}

TEST_CASE("Voice: legato glides evenly in semitones", "[voice]")
{
    auto v = makeVoice(100.0);   // 100 ms = 4800 samples
    v.start(60, 1.0f, 1);
    (void)render(v, 100);
    v.legato(72, 1.0f);

    (void)render(v, 2400);       // halfway through the glide
    CHECK_THAT(v.getCurrentNote(), WithinAbs(66.0, 1e-6));
    (void)render(v, 2400);
    CHECK_THAT(v.getCurrentNote(), WithinAbs(72.0, 1e-12));
}

TEST_CASE("Voice: legato doesn't retrigger the envelope", "[voice][adsr]")
{
    auto v = makeVoice();
    v.setAttackMs(1.0);
    v.setDecayMs(10.0);
    v.setSustainLevel(0.5);
    v.start(60, 1.0f, 1);
    (void)render(v, 4800);
    REQUIRE(v.envelope().getStage() == synth::Adsr::Stage::Sustain);

    v.legato(64, 1.0f);
    CHECK(v.envelope().getStage() == synth::Adsr::Stage::Sustain);
}

TEST_CASE("Voice: start during the release retriggers without gliding", "[voice][adsr]")
{
    auto v = makeVoice(100.0);
    v.setReleaseMs(500.0);
    v.start(60, 1.0f, 1);
    (void)render(v, 4800);
    v.release();
    (void)render(v, 480);
    REQUIRE(v.isActive());

    v.start(67, 1.0f, 2);
    CHECK(v.envelope().getStage() == synth::Adsr::Stage::Attack);
    CHECK_THAT(v.getCurrentNote(), WithinAbs(67.0, 1e-12));
    CHECK(v.getAge() == 2);
}

TEST_CASE("Voice: release ends the note after the release time", "[voice]")
{
    auto v = makeVoice();
    v.setReleaseMs(5.0);
    v.start(69, 1.0f, 1);
    (void)render(v, 1000);
    v.release();
    CHECK(v.isActive());
    (void)render(v, 241);
    CHECK_FALSE(v.isActive());
}

TEST_CASE("Voice: renderAdd adds to the buffer instead of overwriting it", "[voice]")
{
    auto v = makeVoice();
    v.start(69, 1.0f, 1);
    std::vector<float> left(480, 10.0f), right(480, 10.0f);
    v.renderAdd(left.data(), right.data(), 480);
    CHECK(synth::test::peak(left) > 10.5f);   // 10 + the signal
    CHECK(left[0] >= 10.0f - 1e-6f);
}

// --- Unison ---------------------------------------------------------------------------

TEST_CASE("Voice: unison oscillators are detuned symmetrically", "[voice][unison]")
{
    auto v = makeVoice();
    v.setUnison(3, 20.0, 1.0);
    v.start(69, 1.0f, 1);   // 440 Hz

    CHECK_THAT(v.getOscillatorFrequency(0), WithinRel(440.0 * std::exp2(-20.0 / 1200.0), 1e-12));
    CHECK_THAT(v.getOscillatorFrequency(1), WithinRel(440.0, 1e-12));
    CHECK_THAT(v.getOscillatorFrequency(2), WithinRel(440.0 * std::exp2(20.0 / 1200.0), 1e-12));
}

TEST_CASE("Voice: full spread puts the outer oscillators hard left and right", "[voice][unison]")
{
    // Two oscillators, +-50 cents, spread 1: the left channel hears only the
    // flat one, the right only the sharp one.
    auto v = makeVoice();
    v.setUnison(2, 50.0, 1.0);
    v.start(69, 1.0f, 1);
    const auto out = render(v, 48000);

    const double flat = 440.0 * std::exp2(-50.0 / 1200.0);    // 427.5 Hz
    const double sharp = 440.0 * std::exp2(50.0 / 1200.0);   // 452.9 Hz
    CHECK(std::abs(synth::test::countUpwardZeroCrossings(out.left) - flat) <= 2.0);
    CHECK(std::abs(synth::test::countUpwardZeroCrossings(out.right) - sharp) <= 2.0);
}

TEST_CASE("Voice: unison keeps the level about the same", "[voice][unison]")
{
    // 1/sqrt(N) normalization: N detuned saws with random phases add up in
    // power, so the RMS stays within a dB or two of a single saw.
    auto one = makeVoice(0.0, Waveform::Saw);
    auto seven = makeVoice(0.0, Waveform::Saw);
    seven.setUnison(7, 25.0, 0.0);   // spread 0: compare like with like (both centred)
    one.start(57, 1.0f, 1);
    seven.start(57, 1.0f, 1);

    const double a = rms(render(one, 48000).left);
    const double b = rms(render(seven, 48000).left);
    CHECK(std::abs(20.0 * std::log10(b / a)) < 2.0);
}

TEST_CASE("Voice: two detuned oscillators beat at their frequency difference", "[voice][unison]")
{
    // sin(a) + sin(b) = 2 sin((a+b)/2) cos((a-b)/2): a tone whose loudness
    // swells and fades |f1 - f2| times per second.
    auto v = makeVoice();
    v.setUnison(2, 8.0, 0.0);
    v.start(69, 1.0f, 1);
    const double beatHz = v.getOscillatorFrequency(1) - v.getOscillatorFrequency(0);   // ≈ 4.07 Hz
    const auto out = render(v, 48000);

    // Loudness in 5 ms windows; count the dips into near-silence.
    int dips = 0;
    bool quiet = false;
    for (std::size_t start = 0; start + 240 <= out.left.size(); start += 240)
    {
        const float p = synth::test::peak(std::span<const float>(out.left).subspan(start, 240));
        if (!quiet && p < 0.2f)
            ++dips;
        quiet = p < 0.2f;
    }
    CHECK(std::abs(dips - beatHz) <= 1.0);
}

TEST_CASE("Voice: one oscillator starts at phase 0, a stack at random phases", "[voice][unison]")
{
    auto single = makeVoice();
    single.start(69, 1.0f, 1);
    CHECK_THAT(render(single, 1).left[0], WithinAbs(0.0, 1e-9));   // sine at phase 0

    // A stack of 5 starting in phase would make its peak right away (all
    // five aligned); with random phases the first samples are much smaller.
    auto stack = makeVoice(0.0, Waveform::Saw);
    stack.setUnison(5, 1.0, 0.0);
    stack.setAttackMs(0.0);   // 1 ms minimum
    stack.start(45, 1.0f, 1);
    const auto out = render(stack, 2000);
    CHECK(synth::test::peak(out.left) < 0.9f * std::sqrt(5.0f));
}

// --- Sub and noise ------------------------------------------------------------------

TEST_CASE("Voice: the sub oscillator is one octave down", "[voice][sub]")
{
    auto v = makeVoice();
    v.setOscLevel(0.0f);
    v.setSubLevel(1.0f);
    v.start(69, 1.0f, 1);   // 440 Hz -> sub at 220 Hz
    const auto out = render(v, 48000);
    CHECK(std::abs(synth::test::countUpwardZeroCrossings(out.left) - 220) <= 1);
}

TEST_CASE("Voice: noise is centred and different in each voice", "[voice][noise]")
{
    auto a = makeVoice();
    auto b = makeVoice();
    a.setSeed(1);
    b.setSeed(2);
    for (Voice* v : { &a, &b })
    {
        v->setOscLevel(0.0f);
        v->setNoiseLevel(1.0f);
        v->start(60, 1.0f, 1);
    }
    const auto x = render(a, 4800);
    const auto y = render(b, 4800);

    CHECK_THAT(rms(x.left), WithinRel(1.0 / std::sqrt(3.0), 0.05));
    int same = 0;
    for (std::size_t i = 0; i < x.left.size(); ++i)
    {
        CHECK_THAT(x.left[i], WithinAbs(x.right[i], 1e-9));   // centred: L == R
        same += std::abs(x.left[i] - y.left[i]) < 1e-6f ? 1 : 0;
    }
    CHECK(same < 10);   // the two voices' noise is unrelated
}

// --- Real time ------------------------------------------------------------------------

TEST_CASE("Voice: rendering and settings never allocate", "[voice][realtime]")
{
    auto v = makeVoice(10.0, Waveform::Saw);
    std::vector<float> left(512), right(512);

    synth::test::AllocationCounter allocations;
    for (int i = 0; i < 50; ++i)
    {
        v.setUnison(1 + i % 7, 10.0 + i, (i % 3) * 0.5);
        v.setSubLevel(0.5f);
        v.setNoiseLevel(0.1f);
        if (i % 10 == 0)
            v.start(48 + i, 1.0f, static_cast<std::uint64_t>(i));
        if (i % 10 == 7)
            v.release();
        v.renderAdd(left.data(), right.data(), 512);
    }
    CHECK(allocations.count() == 0);
}
