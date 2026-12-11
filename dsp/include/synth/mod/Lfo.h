#pragma once
// Low-frequency oscillator: a slow, inaudible wave used to *move* something
// (pitch, cutoff, level) instead of being heard.
// Lesson: docs/lessons/08-modulation.md
//
// Same phase accumulator as the audio oscillators (Lesson 01), two differences:
//   - no PolyBLEP: at a few Hz, aliasing is far below audibility;
//   - value() is a *pure function* of the phase. It can be asked for a moment
//     in the future without changing anything, so all the voices can read
//     one shared LFO while each renders its own stretch of audio.
//
//   sine  triangle     saw      square    sample & hold
//    ╭╮      ╱╲         ╱│     ┌──┐        ┌─┐   ┌─
//   ╯  ╰╮   ╱  ╲  ╱    ╱ │ ╱   │  │  ┌     │ │ ┌─┘      (a new random level
//       ╰╯      ╲╱       │╱       └──┘   ──┘ └─┘         every cycle)

#include <synth/util/Random.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace synth {

// The order is the plugin's menu: append new shapes at the end.
enum class LfoShape : std::uint8_t { Sine, Triangle, Saw, Square, SampleHold };

class Lfo
{
public:
    static constexpr double kDefaultRateHz = 5.0;   // a natural vibrato speed
    static constexpr double kMinRateHz = 0.01;
    static constexpr double kMaxRateHz = 30.0;

    void prepare(double sampleRate) noexcept
    {
        sampleRate_ = sampleRate;
        updateIncrement();
        reset();
    }

    // Back to the start of cycle 0.
    void reset() noexcept
    {
        phase_ = 0.0;
        cycle_ = 0;
    }

    void setShape(LfoShape shape) noexcept { shape_ = shape; }
    void setRateHz(double hz) noexcept
    {
        rateHz_ = std::clamp(hz, kMinRateHz, kMaxRateHz);
        updateIncrement();
    }
    void setSeed(std::uint32_t seed) noexcept { seed_ = seed; }   // for sample & hold

    // Move time forward.
    void advance(int numSamples) noexcept
    {
        phase_ += increment_ * numSamples;
        const double whole = std::floor(phase_);
        phase_ -= whole;
        cycle_ += static_cast<std::uint32_t>(whole);
    }

    // The value in [-1, 1], now or `samplesAhead` samples from now.
    [[nodiscard]] double value(int samplesAhead = 0) const noexcept
    {
        const double p = phase_ + increment_ * samplesAhead;
        const double whole = std::floor(p);
        const double t = p - whole;   // 0-1 within the cycle

        switch (shape_)
        {
        case LfoShape::Sine: return std::sin(2.0 * std::numbers::pi * t);
        case LfoShape::Triangle:
            return t < 0.25 ? 4.0 * t : t < 0.75 ? 2.0 - 4.0 * t : 4.0 * t - 4.0;
        case LfoShape::Saw: return 2.0 * t - 1.0;
        case LfoShape::Square: return t < 0.5 ? 1.0 : -1.0;
        case LfoShape::SampleHold:
            // "Random number n" without storing anything: hash the cycle number.
            return hashBipolar(seed_, cycle_ + static_cast<std::uint32_t>(whole));
        }
        return 0.0;
    }

private:
    void updateIncrement() noexcept { increment_ = rateHz_ / sampleRate_; }

    double sampleRate_ = 48000.0;
    double rateHz_ = kDefaultRateHz;
    double increment_ = kDefaultRateHz / 48000.0;
    double phase_ = 0.0;
    std::uint32_t cycle_ = 0;   // how many cycles so far
    std::uint32_t seed_ = 1;
    LfoShape shape_ = LfoShape::Sine;
};

} // namespace synth
