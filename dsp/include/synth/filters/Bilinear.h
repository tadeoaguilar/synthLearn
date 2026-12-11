#pragma once
// The one formula every filter in this folder shares: the prewarped
// integrator gain of the bilinear transform (TPT, "topology-preserving
// transform").
// Lesson: docs/lessons/07-filters.md
//
// An analog filter is built from integrators. The bilinear transform replaces
// each one by the trapezoidal rule; prewarping picks the integrator gain so
// that the digital cutoff lands exactly where the analog one was:
//
//   g = tan(pi * fc / fs)
//
// tan() goes to infinity at fc = fs/2 (Nyquist), so the cutoff is clamped
// just below it.

#include <algorithm>
#include <cmath>
#include <numbers>

namespace synth {

inline constexpr double kMinCutoffHz = 10.0;
inline constexpr double kMaxCutoffFraction = 0.49;   // of the sample rate: just below Nyquist

[[nodiscard]] inline double clampCutoffHz(double cutoffHz, double sampleRate) noexcept
{
    return std::clamp(cutoffHz, kMinCutoffHz, kMaxCutoffFraction * sampleRate);
}

[[nodiscard]] inline double tptGain(double cutoffHz, double sampleRate) noexcept
{
    return std::tan(std::numbers::pi * clampCutoffHz(cutoffHz, sampleRate) / sampleRate);
}

} // namespace synth
