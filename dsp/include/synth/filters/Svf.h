#pragma once
// The state-variable filter (SVF), zero-delay-feedback / TPT form
// (Zavalishin, "The Art of VA Filter Design"; Simper, Cytomic).
// Lesson: docs/lessons/07-filters.md
//
// Two integrators in a loop, with a damping path. One structure gives four
// responses at once:
//
//          ┌──────────────── k·bp + lp (feedback) ─────────────────┐
//          ▼ -                                                     │
//   x ──►(+)──► hp ──► ∫ g ──► bp ──► ∫ g ──► lp                   │
//                               └──────────────────────────────────┘
//
//   lp: low-pass  (-12 dB/octave)    hp: high-pass (-12 dB/octave)
//   bp: band-pass (here k·bp: 0 dB at the peak)    notch: x - k·bp
//
//   g = tan(pi fc / fs)   (cutoff)        k = 1/Q   (damping; small k = resonance)
//
// Unlike older digital SVFs (Chamberlin, 1985), it stays stable at every
// cutoff up to Nyquist and under fast modulation, and its response matches
// the analog filter's (prewarped bilinear transform).

#include <synth/filters/Bilinear.h>

#include <algorithm>
#include <array>
#include <cstddef>

namespace synth {

class Svf
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr double kMinQ = 0.1;   // guards k = 1/Q

    struct Outputs
    {
        float lowPass;
        float bandPass;   // normalized: 0 dB at the cutoff, whatever the Q
        float highPass;
        float notch;
    };

    void prepare(double sampleRate, int /*maxBlockSize*/) noexcept
    {
        sampleRate_ = sampleRate;
        setCutoff(cutoffHz_, q_);
        reset();
    }

    void reset() noexcept
    {
        s1_.fill(0.0);
        s2_.fill(0.0);
    }

    void setCutoff(double cutoffHz, double q) noexcept
    {
        cutoffHz_ = cutoffHz;
        setCoefficients(tptGain(cutoffHz, sampleRate_), q);
    }

    // g = tan(pi fc / fs) precomputed by the caller (see Filter).
    void setCoefficients(double g, double q) noexcept
    {
        q_ = std::max(q, kMinQ);
        g_ = g;
        k_ = 1.0 / q_;
        d_ = 1.0 / (1.0 + k_ * g_ + g_ * g_);   // the zero-delay loop, solved once (lesson §2.6)
    }

    Outputs process(float input, int channel = 0) noexcept
    {
        const auto ch = static_cast<std::size_t>(channel);
        double& s1 = s1_[ch];
        double& s2 = s2_[ch];
        const double x = input;

        const double hp = (x - (k_ + g_) * s1 - s2) * d_;
        const double v1 = g_ * hp;   // first integrator
        const double bp = v1 + s1;
        s1 = bp + v1;
        const double v2 = g_ * bp;   // second integrator
        const double lp = v2 + s2;
        s2 = lp + v2;

        const double bpNorm = k_ * bp;
        return { static_cast<float>(lp), static_cast<float>(bpNorm),
                 static_cast<float>(hp), static_cast<float>(x - bpNorm) };
    }

private:
    double sampleRate_ = 48000.0;
    double cutoffHz_ = 1000.0;
    double q_ = 0.7071067811865476;
    double g_ = 0.0;
    double k_ = 1.0;
    double d_ = 1.0;
    std::array<double, kMaxChannels> s1_{};   // integrator states, per channel
    std::array<double, kMaxChannels> s2_{};
};

} // namespace synth
