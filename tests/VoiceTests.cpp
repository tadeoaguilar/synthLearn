#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <synth/voice/Voice.h>

#include "support/AllocationCounter.h"
#include "support/Signal.h"
#include "support/Spectrum.h"

#include <algorithm>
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
        // White noise reaches up to Nyquist, so even the wide-open default
        // low-pass (20 kHz) takes ~10 % off its RMS (Lesson 07). A 10 Hz
        // high-pass lets it through almost untouched: this tests the noise.
        v->setFilterMode(synth::FilterMode::HighPass12);
        v->setFilterCutoffHz(10.0);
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

// --- Filter (Step 7) -----------------------------------------------------------------

TEST_CASE("Voice: the filter shapes a saw's harmonics exactly as its response says", "[voice][filter]")
{
    // The same saw, open and through a 1 kHz low-pass. The filter is linear,
    // so each harmonic is scaled by |H| at its own frequency: in dB, the
    // difference between the two spectra *is* the filter's response.
    constexpr std::size_t n = 8192;
    auto open = makeVoice(0.0, Waveform::Saw);
    auto dark = makeVoice(0.0, Waveform::Saw);
    dark.setFilterCutoffHz(1000.0);
    dark.setFilterResonance(0.5f);
    open.start(69, 1.0f, 1);   // 440 Hz
    dark.start(69, 1.0f, 1);
    (void)render(open, 4800);  // let the filter's start-up transient pass
    (void)render(dark, 4800);
    const auto a = render(open, static_cast<int>(n));
    const auto b = render(dark, static_cast<int>(n));
    const auto dbOpen = synth::test::magnitudeDb(a.left);
    const auto dbDark = synth::test::magnitudeDb(b.left);

    for (int h = 1; h <= 12; ++h)
    {
        const double hz = 440.0 * h;
        const auto bin = static_cast<std::size_t>(std::lround(hz * static_cast<double>(n) / kSampleRate));
        const double expected = 20.0 * std::log10(std::abs(dark.filter().response(hz)));
        CAPTURE(h, expected);
        CHECK_THAT(dbDark[bin] - dbOpen[bin], WithinAbs(expected, 0.2));
    }
}

TEST_CASE("Voice: key tracking moves the cutoff with the note", "[voice][filter]")
{
    const auto cutoffFor = [](int note, float keyTrack) {
        auto v = makeVoice();
        v.setFilterCutoffHz(1000.0);
        v.setFilterKeyTrack(keyTrack);
        v.start(note, 1.0f, 1);
        (void)render(v, 1);
        return v.filter().getCutoffHz();
    };
    CHECK_THAT(cutoffFor(60, 1.0f), WithinRel(1000.0, 1e-9));   // C4: the centre note
    CHECK_THAT(cutoffFor(72, 1.0f), WithinRel(2000.0, 1e-9));   // an octave up: cutoff x2
    CHECK_THAT(cutoffFor(48, 1.0f), WithinRel(500.0, 1e-9));
    CHECK_THAT(cutoffFor(72, 0.5f), WithinRel(1000.0 * std::sqrt(2.0), 1e-9));   // half an octave
    CHECK_THAT(cutoffFor(72, 0.0f), WithinRel(1000.0, 1e-9));   // off
}

TEST_CASE("Voice: key tracking follows a glide", "[voice][filter]")
{
    auto v = makeVoice(100.0);   // 100 ms glide = 4800 samples
    v.setFilterCutoffHz(1000.0);
    v.setFilterKeyTrack(1.0f);
    v.start(60, 1.0f, 1);
    (void)render(v, 10);
    v.legato(72, 1.0f);
    (void)render(v, 2400);       // halfway: note 66, half an octave up
    // Within one control tick (Lesson 08): 16 samples of this glide are 0.04 semitones.
    CHECK_THAT(v.filter().getCutoffHz(), WithinRel(1000.0 * std::sqrt(2.0), 0.0025));
}

TEST_CASE("Voice: cutoff changes glide evenly in octaves, not Hz", "[voice][filter][smooth]")
{
    auto v = makeVoice();
    v.setFilterCutoffHz(100.0);
    v.start(60, 1.0f, 1);
    (void)render(v, 10);
    v.setFilterCutoffHz(400.0);  // two octaves up, over kFilterSmoothingMs (20 ms = 960 samples)
    (void)render(v, 480);
    CHECK_THAT(v.filter().getCutoffHz(), WithinRel(200.0, 1e-6));   // halfway = one octave, not 250 Hz
    (void)render(v, 480);
    CHECK_THAT(v.filter().getCutoffHz(), WithinRel(400.0, 1e-9));
}

TEST_CASE("Voice: a note from silence starts with the current filter settings", "[voice][filter]")
{
    auto v = makeVoice();
    v.start(60, 1.0f, 1);
    v.release();
    (void)render(v, 48000);      // fully released: idle
    REQUIRE_FALSE(v.isActive());
    v.setFilterCutoffHz(300.0);  // changed while idle
    v.start(60, 1.0f, 2);
    (void)render(v, 1);
    CHECK_THAT(v.filter().getCutoffHz(), WithinRel(300.0, 1e-9));   // no 20 ms ramp from 20 kHz
}

// --- Modulation (Step 8) ---------------------------------------------------------------

using synth::ModDestination;
using synth::ModSource;

TEST_CASE("Voice: the filter envelope opens the cutoff, then lets it fall", "[voice][mod]")
{
    auto v = makeVoice();
    v.setFilterCutoffHz(200.0);
    v.setFilterEnvAttackMs(10.0);
    v.setFilterEnvDecayMs(100.0);
    v.setFilterEnvSustainLevel(0.0);
    v.setModSlot(0, ModSource::FilterEnv, ModDestination::Cutoff, 0.6f);   // 36 semitones = x8
    v.start(60, 1.0f, 1);
    double highest = 0.0;
    for (int i = 0; i < 60; ++i)   // 20 ms: past the attack
    {
        (void)render(v, 16);
        highest = std::max(highest, v.filter().getCutoffHz());
    }
    CHECK_THAT(highest, WithinRel(1600.0, 0.03));   // the peak, read once per tick
    (void)render(v, 9600);
    CHECK_THAT(v.filter().getCutoffHz(), WithinRel(200.0, 1e-3));   // back to the knob
    CHECK(v.isGateOn());   // the amplitude envelope is a separate one
}

TEST_CASE("Voice: the filter envelope starts from zero on a note from silence", "[voice][mod]")
{
    auto v = makeVoice();
    v.setFilterEnvSustainLevel(1.0);
    v.setFilterEnvReleaseMs(5000.0);   // far longer than the amplitude release
    v.setReleaseMs(5.0);
    v.start(60, 1.0f, 1);
    (void)render(v, 4800);
    v.release();
    (void)render(v, 4800);
    REQUIRE_FALSE(v.isActive());
    REQUIRE(v.filterEnvelope().getLevel() > 0.5f);   // frozen mid-release
    v.start(60, 1.0f, 2);
    (void)render(v, 1);
    CHECK(v.filterEnvelope().getLevel() < 0.05f);
}

TEST_CASE("Voice: LFO to pitch is vibrato, centred on the note", "[voice][mod][lfo]")
{
    auto v = makeVoice();
    v.setLfo1RateHz(5.0);
    v.setModSlot(1, ModSource::Lfo1, ModDestination::Pitch, 0.05f);   // +-0.6 semitones
    v.start(69, 1.0f, 1);
    double low = 1e9, high = 0.0;
    for (int i = 0; i < 600; ++i)   // 9600 samples: one cycle
    {
        (void)render(v, 16);
        low = std::min(low, v.getOscillatorFrequency(0));
        high = std::max(high, v.getOscillatorFrequency(0));
    }
    CHECK_THAT(high, WithinRel(synth::midiNoteToHz(69.6), 1e-4));
    CHECK_THAT(low, WithinRel(synth::midiNoteToHz(68.4), 1e-4));
}

TEST_CASE("Voice: LFO 1 restarts with each note", "[voice][mod][lfo]")
{
    auto v = makeVoice();
    v.setLfo1RateHz(1.0);
    v.setModSlot(1, ModSource::Lfo1, ModDestination::Pitch, 1.0f);
    v.start(69, 1.0f, 1);
    (void)render(v, 12000);   // a quarter cycle: an octave up
    CHECK_THAT(v.getOscillatorFrequency(0), WithinRel(880.0, 1e-3));
    v.start(69, 1.0f, 2);
    (void)render(v, 1);
    CHECK_THAT(v.getOscillatorFrequency(0), WithinRel(440.0, 1e-9));
}

TEST_CASE("Voice: the mod wheel scales the vibrato", "[voice][mod]")
{
    const auto pitchAtPeak = [](float wheel) {
        auto v = makeVoice();
        v.setLfo1RateHz(1.0);
        v.setModSlot(1, ModSource::Lfo1ByWheel, ModDestination::Pitch, 1.0f);
        v.setModWheel(wheel);
        v.start(69, 1.0f, 1);
        (void)render(v, 12000);   // the sine LFO's peak
        return v.getOscillatorFrequency(0);
    };
    CHECK_THAT(pitchAtPeak(0.0f), WithinRel(440.0, 1e-9));
    CHECK_THAT(pitchAtPeak(0.5f), WithinRel(440.0 * std::sqrt(2.0), 1e-3));   // 6 semitones
    CHECK_THAT(pitchAtPeak(1.0f), WithinRel(880.0, 1e-3));
}

TEST_CASE("Voice: velocity and key as modulation sources", "[voice][mod]")
{
    const auto cutoffFor = [](ModSource source, int note, float velocity) {
        auto v = makeVoice();
        v.setFilterCutoffHz(500.0);
        v.setModSlot(1, source, ModDestination::Cutoff, 1.0f);
        v.start(note, velocity, 1);
        (void)render(v, 1);
        return v.filter().getCutoffHz();
    };
    CHECK_THAT(cutoffFor(ModSource::Velocity, 60, 0.2f), WithinRel(1000.0, 1e-5));   // 12 of 60 semitones
    CHECK_THAT(cutoffFor(ModSource::Key, 72, 1.0f), WithinRel(1000.0, 1e-5));   // 100 %: full key tracking
}

TEST_CASE("Voice: a square LFO on the level doesn't click", "[voice][mod][smooth]")
{
    auto v = makeVoice();
    v.setLfo1Shape(synth::LfoShape::Square);
    v.setLfo1RateHz(8.0);
    v.setModSlot(1, ModSource::Lfo1, ModDestination::Level, -1.0f);   // gain 0, 2, 0, 2 ...
    v.start(45, 1.0f, 1);   // 110 Hz
    const auto out = render(v, 48000);
    const std::span<const float> steady(out.left.data() + 1000, 47000);
    CHECK(synth::test::peak(steady) > 1.9f);   // the tremolo is really there
    // A 110 Hz sine at gain 2 moves at most 0.029 per sample; the 5 ms level
    // ramps add a little. An unsmoothed jump would be up to 2.
    CHECK(synth::test::maxStep(steady) < 0.06f);
}

TEST_CASE("Voice: a higher sample rate lifts the cutoff's Nyquist clamp", "[voice][filter]")
{
    // Key tracking asks for 80 kHz: clamped just below Nyquist. The request is
    // the same after prepare(), but the clamp isn't: the cached "already
    // applied" cutoff must not survive a new sample rate.
    auto v = makeVoice();
    v.setFilterKeyTrack(1.0f);
    v.start(84, 1.0f, 1);
    (void)render(v, 1);
    CHECK_THAT(v.filter().getCutoffHz(), WithinRel(0.49 * 48000.0, 1e-9));
    v.prepare(96000.0, 512);
    v.start(84, 1.0f, 2);
    (void)render(v, 1);
    CHECK_THAT(v.filter().getCutoffHz(), WithinRel(0.49 * 96000.0, 1e-9));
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
        v.setFilterCutoffHz(200.0 + 100.0 * i);
        v.setFilterResonance(static_cast<float>(i % 5) * 0.25f);
        v.setFilterKeyTrack(i % 2 == 0 ? 1.0f : 0.0f);
        v.setFilterMode(i % 3 == 0 ? synth::FilterMode::Notch : synth::FilterMode::LowPass12);
        v.setModSlot(i % 5, ModSource::Lfo1, i % 2 == 0 ? ModDestination::Pitch : ModDestination::Level, 0.5f);
        v.setLfo1RateHz(1.0 + i);
        v.setModWheel(static_cast<float>(i) / 50.0f);
        if (i % 10 == 0)
            v.start(48 + i, 1.0f, static_cast<std::uint64_t>(i));
        if (i % 10 == 7)
            v.release();
        v.renderAdd(left.data(), right.data(), 512);
    }
    CHECK(allocations.count() == 0);
}
