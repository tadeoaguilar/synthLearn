#pragma once
// A sine oscillator built on a phase accumulator.
// Lesson: docs/lessons/01-sine-to-wav.md
//
// The oscillator keeps a *phase* in [0, 1) that means "how far through the
// current cycle we are". Every sample, phase advances by
//
//   increment = frequency / sampleRate      (cycles per sample)
//
// and wraps back into [0, 1). The output is sin(2*pi*phase).
//
// Phase is a double: it is accumulated millions of times, and float rounding
// errors would add up to an audible pitch drift (see the lesson's exercises).

#include <cmath>
#include <numbers>

namespace synth {

class SineOscillator
{
public:
    // Called before playback starts. The only place a module may allocate
    // (this one doesn't need to). maxBlockSize is unused here, but every
    // module takes it so they all share one interface.
    void prepare(double sampleRate, int /*maxBlockSize*/) noexcept
    {
        sampleRate_ = sampleRate;
        updateIncrement();
    }

    // Restart the waveform at phase 0 (sin(0) = 0, so it starts silently).
    void reset() noexcept { phase_ = 0.0; }

    // Frequency in Hz. Anything above sampleRate / 2 (the Nyquist frequency)
    // cannot be represented and *aliases* to a lower frequency.
    void setFrequency(double hz) noexcept
    {
        frequency_ = hz;
        updateIncrement();
    }

    [[nodiscard]] double getFrequency() const noexcept { return frequency_; }
    [[nodiscard]] double getPhase() const noexcept { return phase_; }

    // Produce one sample in [-1, 1] and advance the phase.
    [[nodiscard]] float process() noexcept
    {
        const auto out = static_cast<float>(std::sin(kTwoPi * phase_));

        phase_ += increment_;
        if (phase_ >= 1.0)
            phase_ -= 1.0;   // increment_ is always in [0, 1), so one wrap is enough

        return out;
    }

    // Fill a whole buffer. Same result as calling process() numSamples times.
    void processBlock(float* buffer, int numSamples) noexcept
    {
        for (int i = 0; i < numSamples; ++i)
            buffer[i] = process();
    }

private:
    static constexpr double kTwoPi = 2.0 * std::numbers::pi;

    void updateIncrement() noexcept
    {
        increment_ = frequency_ / sampleRate_;
        // In discrete time, f and f + sampleRate produce *identical* samples,
        // so we can keep only the fractional part. This also maps negative
        // frequencies into [0, 1), so process() needs only one wrap check.
        increment_ -= std::floor(increment_);
    }

    double sampleRate_ = 48000.0;
    double frequency_  = 440.0;
    double increment_  = 440.0 / 48000.0;
    double phase_      = 0.0;
};

} // namespace synth
