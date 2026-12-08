#pragma once
// A linear ramp from the current value to a target over a fixed time.
// Lesson: docs/lessons/03-midi-mono-voice.md
//
// Why: parameter changes arrive once per block (or at a note event), as a
// step. Multiplying audio by a value that jumps creates a discontinuity in
// the waveform, heard as a click, or for a knob turned slowly, a buzzy
// "zipper" noise. The smoother turns each step into a short ramp:
//
//   target:  ────┐                  smoothed:  ────╮
//                └────────                         ╰─────── (over rampMs)
//
// Each call to getNextValue() moves one sample along the ramp. Setting a new
// target mid-ramp starts a new ramp from wherever we are, so there is never
// a jump.

#include <synth/util/ExactlyEqual.h>

#include <algorithm>
#include <cmath>
#include <concepts>

namespace synth {

template <std::floating_point T>
class LinearSmoother
{
public:
    void prepare(double sampleRate, double rampMs) noexcept
    {
        sampleRate_ = sampleRate;
        setRampMs(rampMs);
    }

    // Takes effect for the *next* setTarget(); a ramp in progress keeps going.
    void setRampMs(double rampMs) noexcept
    {
        rampSamples_ = std::max(0, static_cast<int>(std::lround(rampMs * 0.001 * sampleRate_)));
    }

    // Jump straight to a value, no ramp (e.g. on reset or the first note).
    void setCurrentAndTarget(T value) noexcept
    {
        current_ = target_ = value;
        remaining_ = 0;
    }

    void setTarget(T value) noexcept
    {
        if (exactlyEqual(value, target_))
            return;   // already heading there: don't restart the ramp
        target_ = value;
        if (rampSamples_ == 0)
        {
            setCurrentAndTarget(value);
            return;
        }
        remaining_ = rampSamples_;
        step_ = (target_ - current_) / static_cast<T>(remaining_);
    }

    // Advance one sample and return the new value.
    [[nodiscard]] T getNextValue() noexcept
    {
        if (remaining_ > 0)
        {
            current_ += step_;
            if (--remaining_ == 0)
                current_ = target_;   // land exactly, despite rounding in step_
        }
        return current_;
    }

    [[nodiscard]] bool isSmoothing() const noexcept { return remaining_ > 0; }
    [[nodiscard]] T getCurrentValue() const noexcept { return current_; }
    [[nodiscard]] T getTargetValue() const noexcept { return target_; }

private:
    double sampleRate_ = 48000.0;
    int rampSamples_ = 0;
    int remaining_ = 0;
    T current_ = 0;
    T target_ = 0;
    T step_ = 0;
};

} // namespace synth
