#pragma once
// MIDI: decoding raw messages, note number -> frequency, velocity -> gain.
// Lesson: docs/lessons/03-midi-mono-voice.md
//
// A MIDI message is 1-3 bytes. The first is the *status* byte: its high
// nibble says what kind of message it is, its low nibble the channel (0-15).
//
//   0x9n note velocity   note on   (velocity 0 means note OFF: running-status trick)
//   0x8n note velocity   note off
//   0xBn 1    value      mod wheel (controller 1, Lesson 08)
//   0xBn 123  0          "all notes off" (a controller message)
//   0xBn 120  0          "all sound off"
//
// Data bytes are 7-bit (0-127). We ignore the channel ("omni" mode).

#include <cmath>
#include <cstdint>
#include <optional>

namespace synth {

struct MidiEvent
{
    enum class Type : std::uint8_t { NoteOn, NoteOff, AllNotesOff, ModWheel };

    Type type = Type::NoteOn;
    int note = 0;            // 0-127; 60 = middle C, 69 = A4
    float velocity = 0.0f;   // 0-1 (the 7-bit value / 127)
    int sampleOffset = 0;    // when, in samples from the start of the current block
    float value = 0.0f;      // ModWheel: its position, 0-1
};

// Decode one raw MIDI message. Returns std::nullopt for messages we don't use
// (pitch bend, other controllers, clock, SysEx...). Never allocates or throws.
[[nodiscard]] inline std::optional<MidiEvent> parseMidi(const std::uint8_t* data, int size,
                                                        int sampleOffset) noexcept
{
    if (data == nullptr || size < 3)
        return std::nullopt;

    const int kind = data[0] & 0xF0;   // high nibble: message type; low nibble: channel
    const int d1 = data[1] & 0x7F;
    const int d2 = data[2] & 0x7F;

    MidiEvent ev;
    ev.sampleOffset = sampleOffset;
    ev.note = d1;
    ev.velocity = static_cast<float>(d2) / 127.0f;

    switch (kind)
    {
    case 0x90:
        ev.type = d2 > 0 ? MidiEvent::Type::NoteOn : MidiEvent::Type::NoteOff;
        return ev;
    case 0x80:
        ev.type = MidiEvent::Type::NoteOff;
        return ev;
    case 0xB0:
        if (d1 == 1)
        {
            ev.type = MidiEvent::Type::ModWheel;
            ev.value = static_cast<float>(d2) / 127.0f;
            return ev;
        }
        if (d1 == 120 || d1 == 123)
        {
            ev.type = MidiEvent::Type::AllNotesOff;
            return ev;
        }
        return std::nullopt;
    default:
        return std::nullopt;
    }
}

// Equal temperament (12-TET): each semitone multiplies frequency by 2^(1/12),
// so 12 semitones double it (one octave). Note 69 (A4) is the reference.
//
//   f = 440 * 2^((note - 69) / 12)
//
// `note` is a double so fractional notes work: 69.5 is a quarter tone above
// A4. Glide (portamento) slides through fractional notes.
[[nodiscard]] inline double midiNoteToHz(double note, double a4Hz = 440.0) noexcept
{
    return a4Hz * std::exp2((note - 69.0) / 12.0);
}

// The inverse: frequency -> (fractional) note number. Lets a frequency, such
// as a filter cutoff, be smoothed and offset in semitones (Lesson 07).
[[nodiscard]] inline double hzToMidiNote(double hz, double a4Hz = 440.0) noexcept
{
    return 69.0 + 12.0 * std::log2(hz / a4Hz);
}

// A pitch offset in cents (1/100 of a semitone) as a frequency ratio:
// 1200 cents = one octave = x2. Used for unison detune (Lesson 06).
[[nodiscard]] inline double centsToRatio(double cents) noexcept
{
    return std::exp2(cents / 1200.0);
}

// Velocity (0-1) to linear gain. A square law: half velocity -> 0.25 gain,
// about -12 dB. Linear (gain = velocity) feels too compressed, because
// loudness perception is roughly logarithmic (Lesson 00).
[[nodiscard]] inline float velocityToGain(float velocity) noexcept
{
    return velocity * velocity;
}

} // namespace synth
