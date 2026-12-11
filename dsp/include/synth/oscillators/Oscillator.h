#pragma once
// The classic analog waveforms (sine, saw, square, triangle), band-limited
// with PolyBLEP / PolyBLAMP so they don't alias.
// Lesson: docs/lessons/05-oscillators-polyblep.md
//
// Same phase accumulator as SineOscillator (Lesson 01): phase t in [0, 1)
// advances by dt = frequency / sampleRate every sample. Each waveform is a
// function of t. Sine, saw and triangle start at 0 and rise at t = 0; the
// square starts on its rising edge:
//
//   sine       saw          square        triangle
//    ╭╮          ╱│          ┌──┐            ╱╲
//   ╯  ╰╮     ╱  │ ╱         │  │  ┌       ╱  ╲  ╱
//        ╰╯      │╱          ┘  └──┘          ╲╱
//
// The "naive" saw and square jump instantly (a discontinuity), and the naive
// triangle has sharp corners. Those contain harmonics far above Nyquist,
// which fold back down as inharmonic *aliases*. PolyBLEP smooths each jump,
// and PolyBLAMP each corner, over the two samples around it. That removes
// most of the aliasing for a few multiply-adds per sample.

#include <cmath>
#include <cstdint>
#include <numbers>

namespace synth {

enum class Waveform : std::uint8_t { Sine, Saw, Square, Triangle };

// The correction for a *jump* (step) of height 2, from -1 to +1, at t = 0.
// Non-zero only within one sample of the jump: t in [0, dt) just after it,
// t in (1 - dt, 1) just before it (the phase wraps there). It's the
// difference between a band-limited step (approximated by a 2nd-order
// polynomial) and the naive instant step. Lesson 05, §2.4.
[[nodiscard]] inline double polyBlep(double t, double dt) noexcept
{
    if (t < dt)
    {
        const double x = t / dt;          // 0..1: samples since the jump
        return x + x - x * x - 1.0;       // -(1 - x)^2
    }
    if (t > 1.0 - dt)
    {
        const double x = (t - 1.0) / dt;  // -1..0: samples until the jump
        return x * x + x + x + 1.0;       // (1 + x)^2
    }
    return 0.0;
}

// The correction for a *corner* (a change of slope by 1 per sample) at t = 0:
// the integral of the PolyBLEP correction. Multiply by the slope change.
// Lesson 05, §2.5.
[[nodiscard]] inline double polyBlamp(double t, double dt) noexcept
{
    double x = 0.0;   // |samples from the corner|, 0..1
    if (t < dt)
        x = t / dt;
    else if (t > 1.0 - dt)
        x = (1.0 - t) / dt;
    else
        return 0.0;
    const double y = 1.0 - x;
    return y * y * y / 6.0;
}

class Oscillator
{
public:
    static constexpr Waveform kDefaultWaveform = Waveform::Saw;

    void prepare(double sampleRate, int /*maxBlockSize*/) noexcept
    {
        sampleRate_ = sampleRate;
        updateIncrement();
    }

    void reset() noexcept { phase_ = 0.0; }

    // Jump to a phase (wrapped into [0, 1)). Unison starts its oscillators
    // at random phases (Lesson 06).
    void setPhase(double phase) noexcept { phase_ = phase - std::floor(phase); }

    // Must stay below sampleRate / 2. PolyBLEP assumes at most one jump per
    // sample, which holds as long as dt < 0.5. MIDI's top note (12.5 kHz) is
    // well inside that at 44.1 kHz and above.
    void setFrequency(double hz) noexcept
    {
        frequency_ = hz;
        updateIncrement();
    }

    void setWaveform(Waveform w) noexcept { waveform_ = w; }

    // false = the naive waveforms, aliasing included. For listening tests and
    // the lesson's measurements; a real synth always leaves this on.
    void setAntiAliasing(bool on) noexcept { antiAliasing_ = on; }

    [[nodiscard]] Waveform getWaveform() const noexcept { return waveform_; }
    [[nodiscard]] double getFrequency() const noexcept { return frequency_; }
    [[nodiscard]] double getPhase() const noexcept { return phase_; }

    // One sample in about [-1, 1], then advance the phase.
    [[nodiscard]] float process() noexcept
    {
        const double out = render(phase_);

        phase_ += increment_;
        if (phase_ >= 1.0)
            phase_ -= 1.0;

        return static_cast<float>(out);
    }

    void processBlock(float* buffer, int numSamples) noexcept
    {
        for (int i = 0; i < numSamples; ++i)
            buffer[i] = process();
    }

private:
    static constexpr double kTwoPi = 2.0 * std::numbers::pi;

    // Wrap into [0, 1). Phase offsets below are always < 1, so one
    // subtraction is enough.
    [[nodiscard]] static double wrap(double t) noexcept { return t >= 1.0 ? t - 1.0 : t; }

    [[nodiscard]] double render(double t) const noexcept
    {
        const double dt = increment_;
        switch (waveform_)
        {
        case Waveform::Sine:
            return std::sin(kTwoPi * t);   // no harmonics: nothing to alias

        case Waveform::Saw:
        {
            // Shifted half a cycle so it starts at 0; it jumps from +1 down
            // to -1 where u wraps (at t = 0.5). A jump *down* by 2: subtract.
            const double u = wrap(t + 0.5);
            double out = 2.0 * u - 1.0;
            if (antiAliasing_)
                out -= polyBlep(u, dt);
            return out;
        }

        case Waveform::Square:
        {
            // +1 for the first half, -1 for the second: a jump up by 2 at
            // t = 0 and a jump down by 2 at t = 0.5.
            double out = t < 0.5 ? 1.0 : -1.0;
            if (antiAliasing_)
                out += polyBlep(t, dt) - polyBlep(wrap(t + 0.5), dt);
            return out;
        }

        case Waveform::Triangle:
        {
            // Shifted a quarter cycle so it starts at 0, rising. In terms of
            // u: up from -1 to +1 over the first half, down over the second.
            // Slope is +-4 per cycle = +-4*dt per sample, so each corner
            // changes the slope by 8*dt: up at the bottom (u = 0), down at
            // the top (u = 0.5).
            const double u = wrap(t + 0.25);
            double out = u < 0.5 ? 4.0 * u - 1.0 : 3.0 - 4.0 * u;
            if (antiAliasing_)
                out += 8.0 * dt * (polyBlamp(u, dt) - polyBlamp(wrap(u + 0.5), dt));
            return out;
        }
        }
        return 0.0;
    }

    void updateIncrement() noexcept
    {
        increment_ = frequency_ / sampleRate_;
        increment_ -= std::floor(increment_);   // see SineOscillator
    }

    double sampleRate_ = 48000.0;
    double frequency_  = 440.0;
    double increment_  = 440.0 / 48000.0;
    double phase_      = 0.0;
    Waveform waveform_ = kDefaultWaveform;
    bool antiAliasing_ = true;
};

} // namespace synth
