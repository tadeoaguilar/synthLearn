#pragma once
// The top-level sound engine: the one object the plugin talks to.
// Lessons: docs/lessons/02-plugin-skeleton.md, docs/lessons/03-midi-mono-voice.md,
//          docs/lessons/04-adsr-envelope.md, docs/lessons/05-oscillators-polyblep.md
//
//   host (Ableton) ──► plugin/ (JUCE AudioProcessor) ──► SynthEngine (pure C++)
//
// Step 3: a monophonic synth. MIDI events arrive with a sample offset inside
// the block; processBlock() renders up to each event, applies it, and
// continues ("block splitting"), so every note starts on its exact sample
// whatever the host's buffer size. Step 4: each note is shaped by an ADSR
// envelope inside the voice. Step 5: band-limited saw, square and triangle.
//
// Real-time contract (docs/ARCHITECTURE.md §2): processBlock() runs on the
// host's audio thread. It must not allocate, lock, do I/O or throw.

#include <synth/midi/Midi.h>
#include <synth/util/Decibels.h>
#include <synth/util/ExactlyEqual.h>
#include <synth/util/LinearSmoother.h>
#include <synth/voice/MonoVoice.h>
#include <synth/voice/NoteStack.h>

#include <algorithm>
#include <span>

namespace synth {

class SynthEngine
{
public:
    static constexpr float kDefaultLevelDb = -12.0f;
    static constexpr double kLevelSmoothingMs = 20.0;

    // Called by the host before playback, on a non-real-time thread. It may
    // be called again later with a different sample rate or block size.
    void prepare(double sampleRate, int maxBlockSize) noexcept
    {
        voice_.prepare(sampleRate, maxBlockSize);
        level_.prepare(sampleRate, kLevelSmoothingMs);
        reset();
    }

    // Silence everything immediately (transport jump, plugin re-activation).
    void reset() noexcept
    {
        voice_.reset();
        heldNotes_.clear();
        level_.setCurrentAndTarget(dbToGain(levelDb_));
    }

    // --- Parameters: call once per block, before processBlock() -----------
    void setLevelDb(float db) noexcept
    {
        if (exactlyEqual(db, levelDb_))
            return;   // skip the pow() when nothing changed (the usual case)
        levelDb_ = db;
        level_.setTarget(dbToGain(db));
    }

    void setGlideMs(float ms) noexcept { voice_.setGlideMs(ms); }

    // Oscillator.
    void setWaveform(Waveform w) noexcept { voice_.setWaveform(w); }
    void setAntiAliasing(bool on) noexcept { voice_.setAntiAliasing(on); }

    // Envelope. Times in ms; sustain is a level from 0 to 1.
    void setAttackMs(float ms) noexcept { voice_.setAttackMs(ms); }
    void setDecayMs(float ms) noexcept { voice_.setDecayMs(ms); }
    void setSustainLevel(float level) noexcept { voice_.setSustainLevel(level); }
    void setReleaseMs(float ms) noexcept { voice_.setReleaseMs(ms); }

    // --- Audio ---------------------------------------------------------------
    // channels: one pointer per output channel (non-interleaved), see Lesson 02.
    // events:   MIDI for this block, sorted by sampleOffset in [0, numSamples).
    void processBlock(float* const* channels, int numChannels, int numSamples,
                      std::span<const MidiEvent> events = {}) noexcept
    {
        // No early return for numSamples == 0: hosts can deliver MIDI in an
        // empty block, and a note-on there must still be applied.
        if (numChannels <= 0 || numSamples < 0)
            return;

        float* out = channels[0];
        int pos = 0;
        for (const MidiEvent& ev : events)
        {
            // Clamp: a misbehaving host could send offsets outside the
            // block or out of order. Never index outside the buffer.
            const int eventPos = std::clamp(ev.sampleOffset, pos, numSamples);
            render(out + pos, eventPos - pos);   // audio *before* the event
            handleEvent(ev);                     // the event, exactly here
            pos = eventPos;
        }
        render(out + pos, numSamples - pos);     // the rest of the block

        for (int ch = 1; ch < numChannels; ++ch)
            std::copy(out, out + numSamples, channels[ch]);
    }

    [[nodiscard]] const MonoVoice& voice() const noexcept { return voice_; }

private:
    void render(float* out, int numSamples) noexcept
    {
        for (int i = 0; i < numSamples; ++i)
            out[i] = voice_.process() * level_.getNextValue();
    }

    void handleEvent(const MidiEvent& ev) noexcept
    {
        switch (ev.type)
        {
        case MidiEvent::Type::NoteOn:
            heldNotes_.push(ev.note);
            voice_.noteOn(ev.note, ev.velocity);
            break;

        case MidiEvent::Type::NoteOff:
        {
            const bool wasTop = !heldNotes_.empty() && heldNotes_.top() == ev.note;
            if (!heldNotes_.remove(ev.note))
                break;                          // wasn't held: ignore
            if (heldNotes_.empty())
                voice_.noteOff();               // last key up: release
            else if (wasTop)
                voice_.glideTo(heldNotes_.top()); // fall back to the previous key
            break;
        }

        case MidiEvent::Type::AllNotesOff:
            // CC 123 means "release every note", not "cut": the envelope's
            // release still plays. reset() is the hard stop.
            heldNotes_.clear();
            voice_.noteOff();
            break;
        }
    }

    MonoVoice voice_;
    NoteStack heldNotes_;
    LinearSmoother<float> level_;
    float levelDb_ = kDefaultLevelDb;
};

} // namespace synth
