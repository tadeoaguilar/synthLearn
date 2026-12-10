#pragma once
// Frequency-domain measurements for tests: magnitude spectrum and aliasing.
// Lesson: docs/lessons/05-oscillators-polyblep.md

#include <synth/analysis/Fft.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <span>
#include <vector>

namespace synth::test {

// Magnitude spectrum in dB, bins 0..N/2, of a Hann-windowed signal. N must be
// a power of two. Scaled so a full-scale sine exactly on a bin reads 0 dB.
[[nodiscard]] inline std::vector<double> magnitudeDb(std::span<const float> x)
{
    const std::size_t n = x.size();
    std::vector<std::complex<double>> bins(n);
    for (std::size_t i = 0; i < n; ++i)
    {
        // Hann window: fades the ends to 0, so the cut at the edges doesn't
        // smear energy across the spectrum ("leakage").
        const double w = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(i)
                                               / static_cast<double>(n));
        bins[i] = x[i] * w;
    }
    (void)synth::fft(bins);

    // Amplitude A on a bin gives |X| = A * N/2 (two-sided split) * 0.5 (the
    // window's average gain): so divide by N/4.
    std::vector<double> db(n / 2 + 1);
    for (std::size_t k = 0; k < db.size(); ++k)
        db[k] = 20.0 * std::log10(std::abs(bins[k]) / (static_cast<double>(n) / 4.0) + 1e-20);
    return db;
}

// For a periodic tone whose fundamental sits exactly on bin `fundamentalBin`:
// the loudest spectral component that is *not* one of its harmonics, in dB
// relative to the fundamental. That's the loudest alias (or noise). Only bins
// up to `maxBin` are searched (default: all, up to Nyquist).
[[nodiscard]] inline double worstAliasDb(const std::vector<double>& db, std::size_t fundamentalBin,
                                         std::size_t maxBin = 0)
{
    constexpr std::size_t kGuard = 2;   // a Hann-windowed line covers its bin +-1
    const std::size_t top = maxBin == 0 ? db.size() - 1 : std::min(maxBin, db.size() - 1);

    std::vector<bool> harmonic(db.size(), false);
    for (std::size_t h = 0; h * fundamentalBin <= db.size() - 1; ++h)   // h = 0: DC
    {
        const std::size_t centre = h * fundamentalBin;
        for (std::size_t k = centre > kGuard ? centre - kGuard : 0;
             k <= std::min(centre + kGuard, db.size() - 1); ++k)
            harmonic[k] = true;
    }

    double worst = -400.0;
    for (std::size_t k = 0; k <= top; ++k)
        if (!harmonic[k])
            worst = std::max(worst, db[k]);
    return worst - db[fundamentalBin];
}

} // namespace synth::test
