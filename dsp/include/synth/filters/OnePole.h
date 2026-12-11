#pragma once
// The simplest IIR filter: a one-pole low-pass (and its high-pass twin),
// in its zero-delay-feedback (TPT) form.
// Lesson: docs/lessons/07-filters.md
//
//            ┌───────────────────────────┐
//   x ──►(+)─┴─► × G ──► v ──►(+)──► lp  │  lp: low-pass  (-6 dB/octave)
//         ▲ -                    ▲       │  hp: x - lp    (the rest)
//         └──────── s ◄──────────┴───────┘  s: the integrator's state
//
// One multiply, a few adds per sample. The same "move towards the input by a
// fraction" idea as the ADSR's exponential segments (Lesson 04): there the
// target was a constant, here it's the audio signal.

#include <synth/filters/Bilinear.h>

#include <array>
#include <cstddef>

namespace synth {

class OnePole
{
public:
    static constexpr int kMaxChannels = 2;   // a voice is stereo: two states, one coefficient

    struct Outputs
    {
        float lowPass;
        float highPass;
    };

    void prepare(double sampleRate, int /*maxBlockSize*/) noexcept
    {
        sampleRate_ = sampleRate;
        setCutoffHz(cutoffHz_);
        reset();
    }

    void reset() noexcept { state_.fill(0.0); }

    void setCutoffHz(double hz) noexcept
    {
        cutoffHz_ = hz;
        setGain(tptGain(hz, sampleRate_));
    }

    // g = tan(pi fc / fs), when the caller has computed it already (Filter
    // shares one tan() between this and the SVF).
    void setGain(double g) noexcept { G_ = g / (1.0 + g); }

    Outputs process(float input, int channel = 0) noexcept
    {
        double& s = state_[static_cast<std::size_t>(channel)];
        const double x = input;
        const double v = (x - s) * G_;   // solved zero-delay feedback (lesson §2.5)
        const double lp = v + s;
        s = lp + v;                      // trapezoidal integrator update
        return { static_cast<float>(lp), static_cast<float>(x - lp) };
    }

private:
    double sampleRate_ = 48000.0;
    double cutoffHz_ = 1000.0;
    double G_ = 0.0;
    std::array<double, kMaxChannels> state_{};   // double: it accumulates (CLAUDE.md)
};

} // namespace synth
