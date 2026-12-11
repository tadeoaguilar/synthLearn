#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <synth/engine/SynthEngine.h>
#include <synth/midi/Midi.h>
#include <synth/util/Decibels.h>

#include "support/AllocationCounter.h"
#include "support/Signal.h"
#include "support/Spectrum.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <span>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using synth::MidiEvent;
using synth::test::countUpwardZeroCrossings;
using synth::test::maxStep;
using synth::test::peak;

namespace {
constexpr double kSampleRate = 48000.0;
constexpr int kSecond = 48000;
constexpr int kMaxBlock = 512;

MidiEvent noteOn(int note, int offset = 0, float velocity = 1.0f)
{
    return { MidiEvent::Type::NoteOn, note, velocity, offset };
}

MidiEvent noteOff(int note, int offset = 0)
{
    return { MidiEvent::Type::NoteOff, note, 0.0f, offset };
}

// Most tests use a sine (easy to measure: zero crossings, max slope) and a
// "gate" envelope: 5 ms in, full sustain, 5 ms out. That keeps notes at a
// steady, full level to measure, like Step 3's on/off.
constexpr float kGateMs = 5.0f;

synth::SynthEngine makeEngine(float levelDb = 0.0f)
{
    synth::SynthEngine engine;
    engine.prepare(kSampleRate, kMaxBlock);
    engine.setWaveform(synth::Waveform::Sine);
    engine.setAttackMs(kGateMs);
    engine.setSustainLevel(1.0f);
    engine.setReleaseMs(kGateMs);
    engine.setLevelDb(levelDb);
    engine.reset();   // apply the level now, without its 20 ms ramp
    return engine;
}

// Render `total` samples (left channel) like a host would: in blocks whose
// sizes cycle through `blockSizes`, handing each block the events that fall
// inside it, with offsets relative to the block start. `events` use absolute
// sample positions and must be sorted.
std::vector<float> render(synth::SynthEngine& engine, int total,
                          const std::vector<MidiEvent>& events = {},
                          const std::vector<int>& blockSizes = { kMaxBlock })
{
    std::vector<float> out;
    std::vector<float> left(kMaxBlock), right(kMaxBlock);
    std::array<float*, 2> channels{ left.data(), right.data() };
    std::vector<MidiEvent> blockEvents;
    std::size_t nextEvent = 0, nextSize = 0;

    while (static_cast<int>(out.size()) < total)
    {
        const int start = static_cast<int>(out.size());
        const int n = std::min(blockSizes[nextSize++ % blockSizes.size()], total - start);

        blockEvents.clear();
        // An event belongs to this block if start <= pos < start + n. A 0-sample
        // block takes the events at its position (it can't hold any otherwise).
        while (nextEvent < events.size() &&
               (events[nextEvent].sampleOffset < start + n ||
                (n == 0 && events[nextEvent].sampleOffset == start)))
        {
            MidiEvent ev = events[nextEvent++];
            ev.sampleOffset -= start;
            blockEvents.push_back(ev);
        }

        engine.processBlock(channels.data(), 2, n, blockEvents);
        out.insert(out.end(), left.begin(), left.begin() + n);
    }
    return out;
}

std::span<const float> slice(const std::vector<float>& x, int from, int count)
{
    return std::span<const float>(x).subspan(static_cast<std::size_t>(from),
                                              static_cast<std::size_t>(count));
}

// Element-wise comparison with a matcher (project rule: never == on floats).
void checkSameSignal(std::span<const float> a, std::span<const float> b)
{
    REQUIRE(a.size() == b.size());
    for (std::size_t i = 0; i < a.size(); ++i)
        CHECK_THAT(b[i], WithinAbs(a[i], 1e-7));
}
} // namespace

// --- Basics -----------------------------------------------------------------

TEST_CASE("Engine: silent until a note is played", "[engine]")
{
    auto engine = makeEngine();
    const auto out = render(engine, 4800);
    CHECK_THAT(peak(out), WithinAbs(0.0, 1e-9));
}

TEST_CASE("Engine: a held note plays at its MIDI pitch", "[engine][midi]")
{
    auto engine = makeEngine();
    const auto out = render(engine, kSecond, { noteOn(81) });   // A5 = 880 Hz
    CHECK(countUpwardZeroCrossings(out) == 879);                // first cycle has no "before"
}

TEST_CASE("Engine: velocity sets the loudness", "[engine][midi]")
{
    auto loud = makeEngine();
    auto soft = makeEngine();
    const auto a = render(loud, 4800, { noteOn(69, 0, 1.0f) });
    const auto b = render(soft, 4800, { noteOn(69, 0, 0.5f) });
    // Skip the 5 ms attack, then compare peaks: square law, 0.5² = 0.25.
    CHECK_THAT(peak(slice(b, 480, 4320)) / peak(slice(a, 480, 4320)), WithinRel(0.25f, 1e-3f));
}

// --- Timing: block splitting -------------------------------------------------

TEST_CASE("Engine: a note starts on its exact sample", "[engine][timing]")
{
    auto engine = makeEngine();
    const auto out = render(engine, kMaxBlock, { noteOn(69, 300) });

    CHECK_THAT(peak(slice(out, 0, 300)), WithinAbs(0.0, 1e-9));   // nothing before
    CHECK(peak(slice(out, 300, 10)) > 0.0f);                       // sound right after
}

TEST_CASE("Engine: output does not depend on the block size", "[engine][timing]")
{
    // Same notes, chopped into very different blocks (including empty ones):
    // sample-for-sample identical. This is what block splitting buys.
    const std::vector<MidiEvent> events = {
        noteOn(60, 100), noteOn(64, 3000), noteOff(64, 5000), noteOff(60, 7000), noteOn(67, 7001),
    };
    auto reference = makeEngine();
    auto irregular = makeEngine();
    const auto a = render(reference, 9600, events);
    const auto b = render(irregular, 9600, events, { 1, 7, 128, 0, 511, 64, 3 });
    checkSameSignal(a, b);
}

TEST_CASE("Engine: a note-on in a zero-sample block is not lost", "[engine][timing]")
{
    auto engine = makeEngine();
    std::array<float*, 2> none{ nullptr, nullptr };
    const std::array<MidiEvent, 1> events{ noteOn(69) };
    engine.processBlock(none.data(), 2, 0, events);   // 0 samples: buffers never touched

    const auto out = render(engine, 480);
    CHECK(peak(out) > 0.0f);
}

TEST_CASE("Engine: out-of-range event offsets are clamped, not trusted", "[engine][timing]")
{
    auto engine = makeEngine();
    std::vector<float> left(64), right(64);
    std::array<float*, 2> channels{ left.data(), right.data() };
    const std::array<MidiEvent, 2> events{ noteOn(69, -50), noteOff(69, 100000) };
    engine.processBlock(channels.data(), 2, 64, events);   // must not write outside 64 samples
    CHECK(peak(left) > 0.0f);
}

// --- Mono mode (polyphony 1): note priority --------------------------------------------------------

TEST_CASE("Engine: last-note priority, falling back when released", "[engine][midi][mono]")
{
    // Hold A3 (220 Hz), press A4 (440 Hz) one second later, release A4 after
    // another second: back to A3, without a new attack.
    auto engine = makeEngine();
    engine.setPolyphony(1);
    const auto out = render(engine, 3 * kSecond,
                            { noteOn(57, 0), noteOn(69, kSecond), noteOff(69, 2 * kSecond) });

    CHECK(countUpwardZeroCrossings(slice(out, 0, kSecond)) == 219);
    CHECK(std::abs(countUpwardZeroCrossings(slice(out, kSecond, kSecond)) - 440) <= 1);
    CHECK(std::abs(countUpwardZeroCrossings(slice(out, 2 * kSecond, kSecond)) - 220) <= 1);
}

TEST_CASE("Engine: releasing an older key doesn't change the pitch", "[engine][midi][mono]")
{
    auto engine = makeEngine();
    engine.setPolyphony(1);
    const auto out = render(engine, 2 * kSecond,
                            { noteOn(57, 0), noteOn(69, 10), noteOff(57, kSecond) });
    CHECK(std::abs(countUpwardZeroCrossings(slice(out, kSecond, kSecond)) - 440) <= 1);
}

TEST_CASE("Engine: note off for a key that isn't held is ignored", "[engine][midi]")
{
    auto engine = makeEngine();
    const auto out = render(engine, 4800, { noteOn(69, 0), noteOff(70, 100) });
    CHECK(peak(slice(out, 2400, 2400)) > 0.9f);
}

TEST_CASE("Engine: all notes off silences everything", "[engine][midi]")
{
    auto engine = makeEngine();
    const MidiEvent panic{ MidiEvent::Type::AllNotesOff, 0, 0.0f, 1000 };
    const auto out = render(engine, 4800, { noteOn(60, 0), noteOn(64, 0), panic });
    CHECK_THAT(peak(slice(out, 1000 + 480, 4800 - 1480)), WithinAbs(0.0, 1e-9));
}

// --- Smoothing: no clicks --------------------------------------------------------

TEST_CASE("Engine: note off fades out instead of clicking", "[engine][smooth]")
{
    // Stop a full-scale sine near its peak. Without the 5 ms release, the
    // output would jump from ~1 to 0 in one sample.
    auto engine = makeEngine();
    const int stopAt = 4800 + 27;   // a quarter cycle of 440 Hz ≈ 27 samples: near the peak
    const auto out = render(engine, 9600, { noteOn(69, 0), noteOff(69, stopAt) });

    const float sineSlope = 2.0f * 3.14159265f * 440.0f / 48000.0f;   // ≈ 0.058 per sample
    CHECK(maxStep(slice(out, stopAt - 10, 300)) < sineSlope * 1.1f);
    CHECK_THAT(peak(slice(out, stopAt + 241, 9600 - stopAt - 241)), WithinAbs(0.0, 1e-9));
}

TEST_CASE("Engine: level changes are smoothed", "[engine][smooth]")
{
    auto engine = makeEngine(0.0f);
    auto out = render(engine, 4800, { noteOn(69) });
    CHECK(peak(slice(out, 2400, 2400)) > 0.99f);

    engine.setLevelDb(-60.0f);   // a sudden knob move: 1.0 -> 0.001
    out = render(engine, 4800);

    // Still loud in the first 10 ms (ramping down), quiet after the 20 ms ramp.
    CHECK(peak(slice(out, 0, 480)) > 0.4f);
    CHECK_THAT(peak(slice(out, 960, 4800 - 960)), WithinRel(synth::dbToGain(-60.0f), 1e-2f));
    CHECK(maxStep(out) < 0.07f);   // no click (sine slope ≈ 0.058)
}

// --- Envelope -----------------------------------------------------------------------

TEST_CASE("Engine: the envelope decays to the sustain level", "[engine][adsr]")
{
    auto engine = makeEngine();
    engine.setDecayMs(50.0f);
    engine.setSustainLevel(0.25f);
    const auto out = render(engine, kSecond, { noteOn(69) });

    CHECK(peak(slice(out, 240, 480)) > 0.9f);                              // just after the attack
    CHECK_THAT(peak(slice(out, kSecond / 2, 4800)), WithinAbs(0.25, 1e-3)); // sustaining
}

TEST_CASE("Engine: the release continues after the key is up", "[engine][adsr]")
{
    auto engine = makeEngine();
    engine.setReleaseMs(500.0f);
    const auto out = render(engine, kSecond, { noteOn(69, 0), noteOff(69, 4800) });

    // 100 ms after the key-up, about a fifth of the way through the release:
    // well down, but clearly sounding (-80 dB / 5 = about -16 dB).
    const float level = peak(slice(out, 4800 + 4800, 480));
    CHECK(level > 0.1f);
    CHECK(level < 0.2f);
    CHECK_THAT(peak(slice(out, 4800 + 24001, kSecond - 4800 - 24001)), WithinAbs(0.0, 1e-9));
}

TEST_CASE("Engine: a fast retrigger doesn't click", "[engine][adsr][smooth]")
{
    // Note off, then a new note 10 ms later while the first is still
    // releasing. The envelope attacks from where it is, never from 0.
    auto engine = makeEngine();
    engine.setReleaseMs(300.0f);
    const auto out = render(engine, 9600, { noteOn(69, 0), noteOff(69, 4800), noteOn(69, 5280) });
    CHECK(maxStep(out) < 0.07f);   // sine slope ≈ 0.058
}

// --- Oscillator -------------------------------------------------------------------------

TEST_CASE("Engine: the waveform parameter changes the harmonics", "[engine][osc]")
{
    // Note 69 = 440 Hz isn't on an FFT bin, so look for the 2nd harmonic
    // (880 Hz, around bin 150 of 8192) as the loudest bin near it.
    const auto secondHarmonicDb = [](synth::Waveform w) {
        auto engine = makeEngine();
        engine.setWaveform(w);
        const auto out = render(engine, 9600 + 8192, { noteOn(69) });
        const auto db = synth::test::magnitudeDb(slice(out, 9600, 8192));
        return *std::max_element(db.begin() + 145, db.begin() + 156);
    };
    CHECK(secondHarmonicDb(synth::Waveform::Sine) < -80.0);
    CHECK(secondHarmonicDb(synth::Waveform::Saw) > -12.0);   // (2/pi)/2: about -10 dB
}

// --- Polyphony ---------------------------------------------------------------------

TEST_CASE("Engine: a chord plays one voice per note", "[engine][poly]")
{
    auto engine = makeEngine();
    (void)render(engine, 4800, { noteOn(60), noteOn(64), noteOn(67) });
    CHECK(engine.activeVoiceCount() == 3);
}

TEST_CASE("Engine: note off releases only its own note", "[engine][poly]")
{
    auto engine = makeEngine();
    (void)render(engine, 4800, { noteOn(60), noteOn(64), noteOn(67), noteOff(64, 2400) });
    CHECK(engine.activeVoiceCount() == 2);   // 5 ms release long over
    for (int i = 0; i < synth::SynthEngine::kMaxVoices; ++i)
        if (engine.voice(i).isActive())
            CHECK(engine.voice(i).getNote() != 64);
}

TEST_CASE("Engine: the same note twice reuses its voice", "[engine][poly]")
{
    auto engine = makeEngine();
    (void)render(engine, 4800, { noteOn(60, 0), noteOn(60, 2400) });
    CHECK(engine.activeVoiceCount() == 1);
}

TEST_CASE("Engine: a chord sounds both pitches", "[engine][poly]")
{
    // A3 + A4 (220 + 440 Hz): the spectrum has both, at the same level.
    auto engine = makeEngine();
    const auto out = render(engine, 9600 + 8192, { noteOn(57), noteOn(69) });
    const auto db = synth::test::magnitudeDb(slice(out, 9600, 8192));
    const auto loudestNear = [&](double hz) {
        const auto bin = static_cast<std::ptrdiff_t>(hz / kSampleRate * 8192.0);
        return *std::max_element(db.begin() + bin - 3, db.begin() + bin + 4);
    };
    CHECK_THAT(loudestNear(220.0), WithinAbs(loudestNear(440.0), 1.5));
    CHECK(loudestNear(220.0) > -6.0);
}

TEST_CASE("Engine: at the polyphony limit, the oldest held note is stolen", "[engine][poly][steal]")
{
    auto engine = makeEngine();
    engine.setPolyphony(2);
    (void)render(engine, 4800, { noteOn(60, 0), noteOn(64, 100), noteOn(67, 200) });

    CHECK(engine.activeVoiceCount() == 2);
    std::vector<int> notes;
    for (int i = 0; i < 2; ++i)
        notes.push_back(engine.voice(i).getNote());
    std::sort(notes.begin(), notes.end());
    CHECK(notes == std::vector<int>{ 64, 67 });   // 60, the oldest, was stolen
}

TEST_CASE("Engine: a releasing voice is stolen before a held one", "[engine][poly][steal]")
{
    auto engine = makeEngine();
    engine.setPolyphony(2);
    engine.setReleaseMs(2000.0f);
    (void)render(engine, 9600, { noteOn(60, 0), noteOn(64, 100), noteOff(64, 4800),
                                 noteOn(67, 9000) });
    // 60 is older, but still held; 64 was released, so 67 takes its voice.
    std::vector<int> notes{ engine.voice(0).getNote(), engine.voice(1).getNote() };
    std::sort(notes.begin(), notes.end());
    CHECK(notes == std::vector<int>{ 60, 67 });
}

TEST_CASE("Engine: stealing a voice doesn't click", "[engine][poly][steal][smooth]")
{
    // The stolen voice keeps its phase and envelope level (like a retrigger,
    // Lesson 04), so the waveform bends but never jumps.
    auto engine = makeEngine();
    engine.setPolyphony(2);
    const auto out = render(engine, 9600, { noteOn(57, 0), noteOn(60, 100), noteOn(64, 4800) });
    // Two full-scale sines at most 330 + 262 Hz: slope <= 2*pi*(330+262)/48000 ≈ 0.078.
    CHECK(maxStep(out) < 0.09f);
}

TEST_CASE("Engine: lowering the polyphony releases the extra voices", "[engine][poly]")
{
    auto engine = makeEngine();
    (void)render(engine, 4800, { noteOn(60), noteOn(64), noteOn(67) });
    engine.setPolyphony(1);
    (void)render(engine, 4800);
    CHECK(engine.activeVoiceCount() == 1);
}

// --- Stereo -------------------------------------------------------------------------

TEST_CASE("Engine: unison spread makes the channels differ", "[engine][unison]")
{
    auto engine = makeEngine();
    engine.setUnisonVoices(3);
    engine.setUnisonDetuneCents(30.0f);
    engine.setStereoSpread(1.0f);
    std::vector<float> left(kMaxBlock), right(kMaxBlock);
    std::array<float*, 2> channels{ left.data(), right.data() };
    const std::array<MidiEvent, 1> events{ noteOn(69) };
    for (int block = 0; block < 20; ++block)
        engine.processBlock(channels.data(), 2, kMaxBlock, block == 0 ? std::span(events) : std::span<const MidiEvent>{});

    float maxDiff = 0.0f;
    for (int i = 0; i < kMaxBlock; ++i)
        maxDiff = std::max(maxDiff, std::abs(left[static_cast<std::size_t>(i)] - right[static_cast<std::size_t>(i)]));
    CHECK(maxDiff > 0.1f);
}

TEST_CASE("Engine: a mono output gets the average of left and right", "[engine]")
{
    auto stereo = makeEngine();
    auto mono = makeEngine();
    for (auto* e : { &stereo, &mono })
    {
        e->setUnisonVoices(2);
        e->setStereoSpread(1.0f);
    }
    std::vector<float> left(kMaxBlock), right(kMaxBlock), single(kMaxBlock);
    std::array<float*, 2> two{ left.data(), right.data() };
    std::array<float*, 1> one{ single.data() };
    const std::array<MidiEvent, 1> events{ noteOn(69) };
    stereo.processBlock(two.data(), 2, kMaxBlock, events);
    mono.processBlock(one.data(), 1, kMaxBlock, events);
    for (std::size_t i = 0; i < single.size(); ++i)
        CHECK_THAT(single[i], WithinAbs(0.5f * (left[i] + right[i]), 1e-6));
}

// --- Channels and real-time rules ---------------------------------------------

TEST_CASE("Engine: every channel gets the same signal", "[engine]")
{
    auto engine = makeEngine();
    std::vector<float> left(kMaxBlock), right(kMaxBlock);
    std::array<float*, 2> channels{ left.data(), right.data() };
    const std::array<MidiEvent, 1> events{ noteOn(69) };
    engine.processBlock(channels.data(), 2, kMaxBlock, events);
    checkSameSignal(left, right);
    CHECK(peak(left) > 0.0f);
}

// --- Filter ----------------------------------------------------------------------

TEST_CASE("Engine: a low cutoff darkens the sound", "[engine][filter]")
{
    auto open = makeEngine();
    auto dark = makeEngine();
    for (auto* e : { &open, &dark })
        e->setWaveform(synth::Waveform::Saw);
    dark.setFilterCutoffHz(300.0f);
    dark.reset();   // apply now, without the 20 ms glide from 20 kHz

    const auto a = render(open, 9600, { noteOn(45) });   // A2, 110 Hz
    const auto b = render(dark, 9600, { noteOn(45) });
    // Same pitch, but the high harmonics are gone, and with them the saw's
    // sharp edge (a jump needs high frequencies): the wave is rounded off.
    CHECK(countUpwardZeroCrossings(slice(b, 4800, 4800)) == countUpwardZeroCrossings(slice(a, 4800, 4800)));
    CHECK(maxStep(slice(b, 4800, 4800)) < 0.05f * maxStep(slice(a, 4800, 4800)));
}

TEST_CASE("Engine: the default filter leaves a sine untouched", "[engine][filter]")
{
    // Wide open (20 kHz, no resonance): a 440 Hz sine loses less than 0.001 dB.
    auto engine = makeEngine();
    const auto out = render(engine, 9600, { noteOn(69) });
    CHECK_THAT(peak(slice(out, 4800, 4800)), WithinAbs(1.0, 1e-4));
}

// --- Modulation --------------------------------------------------------------------

TEST_CASE("Engine: modulation doesn't depend on the block size", "[engine][mod][timing]")
{
    // Control ticks are counted in samples, not blocks, and the global LFO is
    // read at each tick's own time: any block size gives the same audio.
    const auto play = [](const std::vector<int>& blockSizes) {
        auto engine = makeEngine(-12.0f);
        engine.setWaveform(synth::Waveform::Saw);
        engine.setFilterCutoffHz(400.0f);
        engine.setFilterEnvAmount(0.5f);
        engine.setLfo1RateHz(6.0f);
        engine.setLfo2RateHz(3.0f);
        engine.setModSlot(0, synth::ModSource::Lfo1ByWheel, synth::ModDestination::Pitch, 0.1f);
        engine.setModSlot(1, synth::ModSource::Lfo2, synth::ModDestination::Cutoff, 0.3f);
        engine.setModSlot(2, synth::ModSource::Lfo2, synth::ModDestination::Level, 0.5f);
        MidiEvent wheel;
        wheel.type = MidiEvent::Type::ModWheel;
        wheel.value = 0.7f;
        wheel.sampleOffset = 1234;
        return render(engine, 24000, { noteOn(45, 10), wheel, noteOn(52, 5003), noteOff(45, 15001) }, blockSizes);
    };
    checkSameSignal(play({ 512 }), play({ 1, 37, 256, 5, 480 }));
}

TEST_CASE("Engine: LFO 2 is shared, LFO 1 belongs to each note", "[engine][mod][lfo]")
{
    const auto ratio = [](synth::ModSource source) {
        auto engine = makeEngine();
        engine.setLfo1RateHz(1.0f);
        engine.setLfo2RateHz(1.0f);
        engine.setModSlot(0, source, synth::ModDestination::Pitch, 1.0f);
        // The same two notes an octave apart, the second a quarter cycle later.
        (void)render(engine, 24000, { noteOn(57, 0), noteOn(69, 12000) });
        return engine.voice(1).getOscillatorFrequency(0) / engine.voice(0).getOscillatorFrequency(0);
    };
    CHECK_THAT(ratio(synth::ModSource::Lfo2), WithinRel(2.0, 1e-2));   // moving together
    CHECK(ratio(synth::ModSource::Lfo1) > 3.5);   // half a cycle in vs a quarter: 2 x 2
}

TEST_CASE("Engine: the mod wheel reaches every voice", "[engine][mod][midi]")
{
    auto engine = makeEngine();
    engine.setModSlot(0, synth::ModSource::ModWheel, synth::ModDestination::Pitch, 1.0f);
    MidiEvent wheel;
    wheel.type = MidiEvent::Type::ModWheel;
    wheel.value = 1.0f;
    wheel.sampleOffset = 1000;
    (void)render(engine, 9600, { noteOn(57, 0), wheel, noteOn(69, 5000) });
    CHECK_THAT(engine.voice(0).getOscillatorFrequency(0), WithinRel(440.0, 1e-6));   // held through it
    CHECK_THAT(engine.voice(1).getOscillatorFrequency(0), WithinRel(880.0, 1e-6));   // started after it
}

TEST_CASE("Engine: processBlock with MIDI never allocates", "[engine][realtime]")
{
    auto engine = makeEngine();
    std::vector<float> left(kMaxBlock), right(kMaxBlock);
    std::array<float*, 2> channels{ left.data(), right.data() };
    // A busy block: a 5-note chord with only 3 voices (two steals), unison 7,
    // sub and noise, then releases.
    const std::array<MidiEvent, 9> events{ noteOn(60, 0), noteOn(64, 50), noteOn(67, 100),
                                           noteOn(71, 150), noteOn(74, 200), noteOff(60, 300),
                                           noteOff(64, 310), noteOff(67, 320), noteOff(71, 330) };
    engine.setGlideMs(50.0f);
    engine.setPolyphony(3);
    engine.setUnisonVoices(7);
    engine.setSubLevel(0.5f);
    engine.setNoiseLevel(0.2f);
    engine.setWaveform(synth::Waveform::Saw);

    synth::test::AllocationCounter allocations;
    for (int block = 0; block < 100; ++block)
    {
        engine.setLevelDb(block % 2 == 0 ? -6.0f : -12.0f);
        engine.setAttackMs(block % 2 == 0 ? 5.0f : 50.0f);
        engine.setDecayMs(block % 3 == 0 ? 100.0f : 200.0f);
        engine.setSustainLevel(block % 2 == 0 ? 0.5f : 0.7f);
        engine.setReleaseMs(block % 2 == 0 ? 20.0f : 300.0f);
        engine.setUnisonDetuneCents(block % 2 == 0 ? 10.0f : 30.0f);
        engine.setStereoSpread(block % 2 == 0 ? 0.5f : 1.0f);
        engine.setFilterMode(block % 2 == 0 ? synth::FilterMode::LowPass12 : synth::FilterMode::LowPass6);
        engine.setFilterCutoffHz(block % 2 == 0 ? 500.0f : 5000.0f);
        engine.setFilterResonance(block % 2 == 0 ? 0.2f : 0.9f);
        engine.setFilterKeyTrack(block % 2 == 0 ? 0.0f : 1.0f);
        engine.setFilterEnvAmount(block % 2 == 0 ? 0.5f : -0.5f);
        engine.setLfo2RateHz(block % 2 == 0 ? 3.0f : 6.0f);
        engine.setLfo2Shape(synth::LfoShape::SampleHold);
        engine.setModSlot(block % 4, synth::ModSource::Lfo2, synth::ModDestination::Pitch, 0.1f);
        engine.processBlock(channels.data(), 2, kMaxBlock, events);
    }
    CHECK(allocations.count() == 0);
}

TEST_CASE("Engine: parameter atomics are lock-free", "[engine][realtime]")
{
    // The plugin shares parameter values through std::atomic<float>. If this
    // platform implemented that with a hidden mutex, reading a parameter on
    // the audio thread could block. Checked at compile time.
    STATIC_REQUIRE(std::atomic<float>::is_always_lock_free);
}

TEST_CASE("Engine: the allocation counter actually counts", "[engine][realtime]")
{
    // Guards the guard: if operator new were not replaced, the test above
    // would pass for the wrong reason. We call ::operator new directly: the
    // optimizer may remove a `new int` / `delete` pair it can see through.
    synth::test::AllocationCounter allocations;
    void* p = ::operator new(16);
    ::operator delete(p);
    CHECK(allocations.count() == 1);
}

TEST_CASE("Engine: reset silences a sounding note", "[engine]")
{
    auto engine = makeEngine();
    (void)render(engine, 4800, { noteOn(69) });
    engine.reset();
    const auto out = render(engine, 4800);
    CHECK_THAT(peak(out), WithinAbs(0.0, 1e-9));
}
