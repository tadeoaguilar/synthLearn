#pragma once
// Fast Fourier Transform: radix-2, iterative, in place.
// Lesson: docs/lessons/05-oscillators-polyblep.md
//
// The Discrete Fourier Transform turns N samples (time) into N complex
// numbers (frequency): bin k measures how much of the frequency k * fs / N is
// in the signal (magnitude) and where its cycle starts (phase):
//
//   X[k] = sum over n of x[n] * e^(-2*pi*i * k * n / N)
//
// Computed directly that's N^2 operations. Cooley-Tukey (1965) splits the sum
// into even and odd samples, two DFTs of half the size, and recurses:
// N log2(N) operations. For N = 8192 that's 106 thousand instead of 67 million.
//
// Used offline (tests, analysis). It doesn't allocate, but it isn't tuned for
// the audio thread either.

#include <bit>
#include <complex>
#include <cstddef>
#include <numbers>
#include <span>
#include <utility>

namespace synth {

// Transforms x in place. x.size() must be a power of two; otherwise it
// returns false and leaves x untouched.
inline bool fft(std::span<std::complex<double>> x) noexcept
{
    const std::size_t n = x.size();
    if (n == 0 || !std::has_single_bit(n))
        return false;

    // 1. Bit-reversal permutation. Recursing on "even samples, then odd
    //    samples" at every level ends up reading the input in bit-reversed
    //    index order (for N = 8: 0 4 2 6 1 5 3 7). Reorder once, up front,
    //    and the recursion becomes simple loops.
    for (std::size_t i = 1, j = 0; i < n; ++i)
    {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(x[i], x[j]);
    }

    // 2. Butterflies. Combine pairs of DFTs of size len/2 into DFTs of size len:
    //      X[k]         = E[k] + w^k * O[k]
    //      X[k + len/2] = E[k] - w^k * O[k]        w = e^(-2*pi*i / len)
    for (std::size_t len = 2; len <= n; len <<= 1)
    {
        const double angle = -2.0 * std::numbers::pi / static_cast<double>(len);
        for (std::size_t start = 0; start < n; start += len)
        {
            for (std::size_t k = 0; k < len / 2; ++k)
            {
                const auto w = std::polar(1.0, angle * static_cast<double>(k));
                const auto even = x[start + k];
                const auto odd  = w * x[start + k + len / 2];
                x[start + k]           = even + odd;
                x[start + k + len / 2] = even - odd;
            }
        }
    }
    return true;
}

} // namespace synth
