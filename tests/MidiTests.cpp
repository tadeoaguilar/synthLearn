#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <synth/midi/Midi.h>

#include <array>
#include <cstdint>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using synth::MidiEvent;

namespace {
std::optional<MidiEvent> parse(std::array<std::uint8_t, 3> bytes, int offset = 0)
{
    return synth::parseMidi(bytes.data(), static_cast<int>(bytes.size()), offset);
}
} // namespace

TEST_CASE("MIDI: note number to Hz (12-TET, A4 = 440)", "[midi]")
{
    CHECK_THAT(synth::midiNoteToHz(69), WithinRel(440.0, 1e-12));      // A4
    CHECK_THAT(synth::midiNoteToHz(81), WithinRel(880.0, 1e-12));      // A5: +12 = ×2
    CHECK_THAT(synth::midiNoteToHz(57), WithinRel(220.0, 1e-12));      // A3: −12 = ÷2
    CHECK_THAT(synth::midiNoteToHz(60), WithinRel(261.6255653, 1e-9)); // middle C
    CHECK_THAT(synth::midiNoteToHz(0), WithinRel(8.1757989, 1e-7));    // lowest MIDI note
    CHECK_THAT(synth::midiNoteToHz(70) / synth::midiNoteToHz(69),
               WithinRel(1.0594630943592953, 1e-12));                   // one semitone = 2^(1/12)
}

TEST_CASE("MIDI: fractional notes and other tunings", "[midi]")
{
    // A quarter tone: half a semitone = 2^(1/24).
    CHECK_THAT(synth::midiNoteToHz(69.5), WithinRel(440.0 * 1.0293022366434921, 1e-12));
    CHECK_THAT(synth::midiNoteToHz(69, 432.0), WithinRel(432.0, 1e-12));
}

TEST_CASE("MIDI: velocity curve", "[midi]")
{
    CHECK_THAT(synth::velocityToGain(1.0f), WithinAbs(1.0, 1e-7));
    CHECK_THAT(synth::velocityToGain(0.0f), WithinAbs(0.0, 1e-7));
    CHECK_THAT(synth::velocityToGain(0.5f), WithinAbs(0.25, 1e-7));    // about −12 dB
}

TEST_CASE("MIDI: note on and note off", "[midi]")
{
    const auto on = parse({ 0x90, 60, 127 }, 17);
    REQUIRE(on.has_value());
    CHECK(on->type == MidiEvent::Type::NoteOn);
    CHECK(on->note == 60);
    CHECK_THAT(on->velocity, WithinAbs(1.0, 1e-7));
    CHECK(on->sampleOffset == 17);

    const auto off = parse({ 0x80, 60, 64 });
    REQUIRE(off.has_value());
    CHECK(off->type == MidiEvent::Type::NoteOff);
    CHECK(off->note == 60);
}

TEST_CASE("MIDI: note on with velocity 0 is a note off", "[midi]")
{
    // Many keyboards send this instead of 0x80 (it allows "running status").
    const auto ev = parse({ 0x90, 64, 0 });
    REQUIRE(ev.has_value());
    CHECK(ev->type == MidiEvent::Type::NoteOff);
}

TEST_CASE("MIDI: the channel is ignored (omni)", "[midi]")
{
    const auto ch16 = parse({ 0x9F, 60, 100 });   // low nibble F = channel 16
    REQUIRE(ch16.has_value());
    CHECK(ch16->type == MidiEvent::Type::NoteOn);
}

TEST_CASE("MIDI: all notes off / all sound off", "[midi]")
{
    for (std::uint8_t controller : { std::uint8_t{ 120 }, std::uint8_t{ 123 } })
    {
        const auto ev = parse({ 0xB0, controller, 0 });
        REQUIRE(ev.has_value());
        CHECK(ev->type == MidiEvent::Type::AllNotesOff);
    }
}

TEST_CASE("MIDI: controller 1 is the mod wheel", "[midi][mod]")
{
    const auto ev = parse({ 0xB0, 1, 127 }, 9);
    REQUIRE(ev.has_value());
    CHECK(ev->type == MidiEvent::Type::ModWheel);
    CHECK_THAT(ev->value, WithinAbs(1.0, 1e-7));
    CHECK(ev->sampleOffset == 9);
}

TEST_CASE("MIDI: messages we don't use are ignored", "[midi]")
{
    CHECK_FALSE(parse({ 0xE0, 0, 64 }).has_value());   // pitch bend (later idea)
    CHECK_FALSE(parse({ 0xB0, 7, 64 }).has_value());   // channel volume
    const std::uint8_t clock = 0xF8;                     // 1-byte timing clock
    CHECK_FALSE(synth::parseMidi(&clock, 1, 0).has_value());
    CHECK_FALSE(synth::parseMidi(nullptr, 3, 0).has_value());
}
