#pragma once
// The voice's multimode filter: picks one response from the SVF (or the
// one-pole), maps the 0-1 Resonance knob to Q, and knows its own theoretical
// frequency response.
// Lesson: docs/lessons/07-filters.md

#include <synth/filters/Bilinear.h>
#include <synth/filters/OnePole.h>
#include <synth/filters/Svf.h>
#include <synth/util/ExactlyEqual.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

namespace synth {

// The order is the plugin's Filter Type menu: append new modes at the end
// (saved sets store the index).
enum class FilterMode
{
    LowPass12,    // SVF low-pass, 12 dB/octave: the classic subtractive filter
    LowPass6,     // one-pole low-pass, 6 dB/octave: gentle; ignores resonance
    HighPass12,   // SVF high-pass
    BandPass,     // SVF band-pass, 0 dB at the cutoff
    Notch,        // SVF notch: removes a band around the cutoff
};

// Resonance knob (0-1) -> Q. Exponential, because each step up the knob
// should sound like the same amount *more* resonance (the ear hears the
// peak's height in dB, and 20·log10(Q) is linear in the knob this way).
//   0 -> Q = 0.707 (Butterworth: the flattest response without a peak)
//   1 -> Q = 12    (a +21.6 dB peak at the cutoff)
inline constexpr double kFilterMinQ = std::numbers::sqrt2 / 2.0;
inline constexpr double kFilterMaxQ = 12.0;

[[nodiscard]] inline double resonanceToQ(double resonance) noexcept
{
    return kFilterMinQ * std::pow(kFilterMaxQ / kFilterMinQ, std::clamp(resonance, 0.0, 1.0));
}

// The ideal response H at frequency `hz` (below Nyquist): the analog
// prototype evaluated at the prewarped frequency. This is exactly what the
// digital filters compute, so tests compare against it; later the GUI can
// draw it (Step 11). |H| is the gain, arg(H) the phase shift.
[[nodiscard]] inline std::complex<double> filterResponse(FilterMode mode, double hz, double cutoffHz,
                                                         double q, double sampleRate) noexcept
{
    using std::numbers::pi;
    const double w = std::tan(pi * hz / sampleRate)
                   / std::tan(pi * clampCutoffHz(cutoffHz, sampleRate) / sampleRate);
    const std::complex<double> s{ 0.0, w };   // s = jω, with the cutoff at ω = 1
    const double k = 1.0 / std::max(q, Svf::kMinQ);
    const std::complex<double> den = s * s + k * s + 1.0;

    switch (mode)
    {
    case FilterMode::LowPass12: return 1.0 / den;
    case FilterMode::LowPass6: return 1.0 / (s + 1.0);
    case FilterMode::HighPass12: return s * s / den;
    case FilterMode::BandPass: return k * s / den;
    case FilterMode::Notch: return (s * s + 1.0) / den;
    }
    return 1.0;
}

class Filter
{
public:
    static constexpr double kDefaultCutoffHz = 20000.0;   // wide open: as before Step 7
    static constexpr double kDefaultResonance = 0.0;
    static constexpr FilterMode kDefaultMode = FilterMode::LowPass12;

    void prepare(double sampleRate, int maxBlockSize) noexcept
    {
        sampleRate_ = sampleRate;
        svf_.prepare(sampleRate, maxBlockSize);
        onePole_.prepare(sampleRate, maxBlockSize);
        setCutoffAndResonance(cutoffHz_, resonance_);
        reset();
    }

    void reset() noexcept
    {
        svf_.reset();
        onePole_.reset();
    }

    void setMode(FilterMode mode) noexcept
    {
        if (mode == mode_)
            return;
        // Only the active filter runs. Switching between the SVF and the
        // one-pole wakes up a filter whose state is stale: clear it.
        // (Switching between SVF outputs keeps the state: it's one filter.)
        if ((mode == FilterMode::LowPass6) != (mode_ == FilterMode::LowPass6))
            reset();
        mode_ = mode;
    }

    // The expensive part: one tan(), plus one pow() if the resonance changed.
    // Call it only when something actually moved, not every sample.
    void setCutoffAndResonance(double cutoffHz, double resonance) noexcept
    {
        cutoffHz_ = clampCutoffHz(cutoffHz, sampleRate_);
        if (!exactlyEqual(resonance, resonance_))   // an envelope moves the cutoff only: skip the pow()
        {
            resonance_ = resonance;
            q_ = resonanceToQ(resonance);
        }
        const double g = tptGain(cutoffHz_, sampleRate_);   // shared by both filters
        svf_.setCoefficients(g, q_);
        onePole_.setGain(g);
    }

    float process(float x, int channel = 0) noexcept
    {
        // Every case listed, no `default:`: add a mode to the enum and the
        // compiler points here (-Wswitch-enum in the plugin build).
        switch (mode_)
        {
        case FilterMode::LowPass6: return onePole_.process(x, channel).lowPass;
        case FilterMode::LowPass12: return svf_.process(x, channel).lowPass;
        case FilterMode::HighPass12: return svf_.process(x, channel).highPass;
        case FilterMode::BandPass: return svf_.process(x, channel).bandPass;
        case FilterMode::Notch: return svf_.process(x, channel).notch;
        }
        return x;
    }

    [[nodiscard]] FilterMode getMode() const noexcept { return mode_; }
    [[nodiscard]] double getCutoffHz() const noexcept { return cutoffHz_; }   // after clamping
    [[nodiscard]] double getQ() const noexcept { return q_; }

    // The theoretical response at the current settings.
    [[nodiscard]] std::complex<double> response(double hz) const noexcept
    {
        return filterResponse(mode_, hz, cutoffHz_, q_, sampleRate_);
    }

private:
    Svf svf_;
    OnePole onePole_;
    FilterMode mode_ = kDefaultMode;
    double sampleRate_ = 48000.0;
    double cutoffHz_ = kDefaultCutoffHz;
    double resonance_ = kDefaultResonance;
    double q_ = kFilterMinQ;
};

} // namespace synth
