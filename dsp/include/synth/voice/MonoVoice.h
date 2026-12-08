#pragma once
// One sounding note: an oscillator plus the smoothing that keeps it click-free.
// Lesson: docs/lessons/03-midi-mono-voice.md
//
//   pitch smoother (in semitones) ──► midiNoteToHz ──► SineOscillator ──► × amp ──► out
//                                                                          ▲
//                    amp smoother (velocity gain, or 0 when released) ─────┘
//
// - amp_ ramps over kDeclickMs on every change: note on, note off, and a new
//   velocity. That's a crude on/off envelope; Step 4 replaces it with ADSR.
// - pitch_ glides between notes over the "glide" time. It smooths the *note
//   number*, not Hz, so the slide is even in musical terms: C3 -> C5 spends
//   as long on each octave.

#include <synth/midi/Midi.h>
#include <synth/oscillators/SineOscillator.h>
#include <synth/util/LinearSmoother.h>

namespace synth {

class MonoVoice
{
public:
    static constexpr double kDeclickMs = 5.0;

    void prepare(double sampleRate, int maxBlockSize) noexcept
    {
        osc_.prepare(sampleRate, maxBlockSize);
        amp_.prepare(sampleRate, kDeclickMs);
        pitch_.prepare(sampleRate, glideMs_);
        reset();
    }

    void reset() noexcept
    {
        osc_.reset();
        amp_.setCurrentAndTarget(0.0f);
        pitch_.setCurrentAndTarget(69.0);
        osc_.setFrequency(midiNoteToHz(69.0));
    }

    void setGlideMs(double ms) noexcept
    {
        glideMs_ = ms;
        pitch_.setRampMs(ms);
    }

    // Start a note, or (if one is already sounding) glide to it: "legato".
    void noteOn(int note, float velocity) noexcept
    {
        if (isActive())
        {
            pitch_.setTarget(static_cast<double>(note));
        }
        else
        {
            // From silence: no glide, and restart the waveform at phase 0
            // so every note starts the same way.
            osc_.reset();
            pitch_.setCurrentAndTarget(static_cast<double>(note));
        }
        updateFrequencyIfSettled();
        amp_.setTarget(velocityToGain(velocity));
    }

    // Change pitch without retriggering (used when a key is released and an
    // older held key takes over).
    void glideTo(int note) noexcept
    {
        pitch_.setTarget(static_cast<double>(note));
        updateFrequencyIfSettled();
    }

    void noteOff() noexcept { amp_.setTarget(0.0f); }

    // Making sound, or still fading out.
    [[nodiscard]] bool isActive() const noexcept
    {
        return amp_.getCurrentValue() > 0.0f || amp_.getTargetValue() > 0.0f;
    }

    [[nodiscard]] double getCurrentNote() const noexcept { return pitch_.getCurrentValue(); }

    [[nodiscard]] float process() noexcept
    {
        if (!isActive())
            return 0.0f;   // silent: skip the oscillator entirely

        if (pitch_.isSmoothing())
            osc_.setFrequency(midiNoteToHz(pitch_.getNextValue()));

        return osc_.process() * amp_.getNextValue();
    }

private:
    // With glide 0 (or when snapping), the smoother is already at its target
    // and process() won't update the oscillator, so do it here.
    void updateFrequencyIfSettled() noexcept
    {
        if (!pitch_.isSmoothing())
            osc_.setFrequency(midiNoteToHz(pitch_.getCurrentValue()));
    }

    SineOscillator osc_;
    LinearSmoother<float> amp_;
    LinearSmoother<double> pitch_;   // double: it feeds the phase increment
    double glideMs_ = 0.0;
};

} // namespace synth
