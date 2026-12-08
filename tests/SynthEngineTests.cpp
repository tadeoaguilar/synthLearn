#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <synth/engine/SynthEngine.h>
#include <synth/midi/Midi.h>
#include <synth/util/Decibels.h>

#include "support/AllocationCounter.h"
#include "support/Signal.h"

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

synth::SynthEngine makeEngine(float levelDb = 0.0f)
{
    synth::SynthEngine engine;
    engine.prepare(kSampleRate, kMaxBlock);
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
    // Skip the 5 ms fade-in, then compare peaks: square law, 0.5² = 0.25.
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

// --- Mono note priority --------------------------------------------------------

TEST_CASE("Engine: last-note priority, falling back when released", "[engine][midi]")
{
    // Hold A3 (220 Hz), press A4 (440 Hz) one second later, release A4 after
    // another second: back to A3, without a new attack.
    auto engine = makeEngine();
    const auto out = render(engine, 3 * kSecond,
                            { noteOn(57, 0), noteOn(69, kSecond), noteOff(69, 2 * kSecond) });

    CHECK(countUpwardZeroCrossings(slice(out, 0, kSecond)) == 219);
    CHECK(std::abs(countUpwardZeroCrossings(slice(out, kSecond, kSecond)) - 440) <= 1);
    CHECK(std::abs(countUpwardZeroCrossings(slice(out, 2 * kSecond, kSecond)) - 220) <= 1);
}

TEST_CASE("Engine: releasing an older key doesn't change the pitch", "[engine][midi]")
{
    auto engine = makeEngine();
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
    // Stop a full-scale sine near its peak. Without the 5 ms fade, the output
    // would jump from ~1 to 0 in one sample.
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

TEST_CASE("Engine: processBlock with MIDI never allocates", "[engine][realtime]")
{
    auto engine = makeEngine();
    std::vector<float> left(kMaxBlock), right(kMaxBlock);
    std::array<float*, 2> channels{ left.data(), right.data() };
    const std::array<MidiEvent, 4> events{ noteOn(60, 0), noteOn(64, 100), noteOff(64, 200),
                                           noteOff(60, 300) };
    engine.setGlideMs(50.0f);

    synth::test::AllocationCounter allocations;
    for (int block = 0; block < 100; ++block)
    {
        engine.setLevelDb(block % 2 == 0 ? -6.0f : -12.0f);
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
