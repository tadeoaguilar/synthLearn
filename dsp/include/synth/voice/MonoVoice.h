#pragma once
// One sounding note: an oscillator shaped by an ADSR envelope.
// Lessons: docs/lessons/03-midi-mono-voice.md, docs/lessons/04-adsr-envelope.md,
//          docs/lessons/05-oscillators-polyblep.md
//
//   pitch smoother (in semitones) ──► midiNoteToHz ──► Oscillator ──────► × velocity × env ──► out
//                                                                             ▲          ▲
//                         velocity smoother (5 ms ramp on change) ────────────┘          │
//                         Adsr (attack, decay, sustain, release) ────────────────────────┘
//
// - env_ is the "VCA" contour. It starts on note on and releases on note off,
//   and the voice is active exactly as long as the envelope is.
// - velocity_ ramps over kVelocityRampMs when a legato note arrives with a
//   different velocity, so the loudness change doesn't click.
// - pitch_ glides between notes over the "glide" time. It smooths the *note
//   number*, not Hz, so the slide is even in musical terms (Lesson 03).
//
// What a new note does depends on the envelope's state:
//   key already held (gate on) -> legato: glide, envelope keeps going
//   still releasing            -> retrigger the envelope from its current level;
//                                 jump to the new pitch; keep the oscillator phase
//   idle (silent)              -> start fresh: phase 0, no glide, attack from 0

#include <synth/envelopes/Adsr.h>
#include <synth/midi/Midi.h>
#include <synth/oscillators/Oscillator.h>
#include <synth/util/LinearSmoother.h>

namespace synth {

class MonoVoice
{
public:
    static constexpr double kVelocityRampMs = 5.0;

    void prepare(double sampleRate, int maxBlockSize) noexcept
    {
        osc_.prepare(sampleRate, maxBlockSize);
        env_.prepare(sampleRate, maxBlockSize);
        velocity_.prepare(sampleRate, kVelocityRampMs);
        pitch_.prepare(sampleRate, glideMs_);
        reset();
    }

    void reset() noexcept
    {
        osc_.reset();
        env_.reset();
        velocity_.setCurrentAndTarget(0.0f);
        pitch_.setCurrentAndTarget(69.0);
        osc_.setFrequency(midiNoteToHz(69.0));
    }

    // --- Parameters -----------------------------------------------------------
    void setGlideMs(double ms) noexcept
    {
        glideMs_ = ms;
        pitch_.setRampMs(ms);
    }

    // Takes effect at once, even mid-note: a sudden change of waveform can
    // click (Lesson 05, exercise 5).
    void setWaveform(Waveform w) noexcept { osc_.setWaveform(w); }
    void setAntiAliasing(bool on) noexcept { osc_.setAntiAliasing(on); }

    void setAttackMs(double ms) noexcept { env_.setAttackMs(ms); }
    void setDecayMs(double ms) noexcept { env_.setDecayMs(ms); }
    void setSustainLevel(double level) noexcept { env_.setSustainLevel(level); }
    void setReleaseMs(double ms) noexcept { env_.setReleaseMs(ms); }

    // --- Events -----------------------------------------------------------------
    void noteOn(int note, float velocity) noexcept
    {
        const auto n = static_cast<double>(note);
        const float gain = velocityToGain(velocity);

        if (env_.isGateOn())
        {
            // Legato: a key is already down. Glide; don't restart the envelope.
            pitch_.setTarget(n);
            velocity_.setTarget(gain);
        }
        else if (env_.isActive())
        {
            // Releasing (all keys were up, sound still fading). This is a new,
            // detached note: no glide, new attack. But the old note is still
            // audible, so don't reset the phase or the level: either would jump.
            pitch_.setCurrentAndTarget(n);
            velocity_.setTarget(gain);
            env_.noteOn();
        }
        else
        {
            // From silence: restart the waveform at phase 0 so every note
            // starts the same way. Nothing is audible, so jumps are fine.
            osc_.reset();
            pitch_.setCurrentAndTarget(n);
            velocity_.setCurrentAndTarget(gain);
            env_.noteOn();
        }
        updateFrequencyIfSettled();
    }

    // Change pitch without retriggering (used when a key is released and an
    // older held key takes over).
    void glideTo(int note) noexcept
    {
        pitch_.setTarget(static_cast<double>(note));
        updateFrequencyIfSettled();
    }

    void noteOff() noexcept { env_.noteOff(); }

    // Making sound, or still releasing.
    [[nodiscard]] bool isActive() const noexcept { return env_.isActive(); }

    [[nodiscard]] double getCurrentNote() const noexcept { return pitch_.getCurrentValue(); }
    [[nodiscard]] const Adsr& envelope() const noexcept { return env_; }

    // --- Audio ------------------------------------------------------------------
    [[nodiscard]] float process() noexcept
    {
        if (!env_.isActive())
            return 0.0f;   // silent: skip the oscillator entirely

        if (pitch_.isSmoothing())
            osc_.setFrequency(midiNoteToHz(pitch_.getNextValue()));

        return osc_.process() * velocity_.getNextValue() * env_.process();
    }

private:
    // With glide 0 (or when snapping), the smoother is already at its target
    // and process() won't update the oscillator, so do it here.
    void updateFrequencyIfSettled() noexcept
    {
        if (!pitch_.isSmoothing())
            osc_.setFrequency(midiNoteToHz(pitch_.getCurrentValue()));
    }

    Oscillator osc_;
    Adsr env_;
    LinearSmoother<float> velocity_;
    LinearSmoother<double> pitch_;   // double: it feeds the phase increment
    double glideMs_ = 0.0;
};

} // namespace synth
