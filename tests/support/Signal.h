#pragma once
// Small helpers for measuring rendered audio in tests.

#include <algorithm>
#include <cmath>
#include <span>

namespace synth::test {

// Number of upward zero crossings (from < 0 to >= 0). Over one second of a
// steady tone this is its frequency in Hz (minus one, for the first cycle).
[[nodiscard]] inline int countUpwardZeroCrossings(std::span<const float> x)
{
    int crossings = 0;
    for (std::size_t i = 1; i < x.size(); ++i)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f)
            ++crossings;
    return crossings;
}

[[nodiscard]] inline float peak(std::span<const float> x)
{
    float p = 0.0f;
    for (float v : x)
        p = std::max(p, std::abs(v));
    return p;
}

// Largest jump between neighbouring samples. A click is a big jump; a smooth
// sine of frequency f and amplitude A never jumps more than about 2*pi*f/fs*A.
[[nodiscard]] inline float maxStep(std::span<const float> x)
{
    float m = 0.0f;
    for (std::size_t i = 1; i < x.size(); ++i)
        m = std::max(m, std::abs(x[i] - x[i - 1]));
    return m;
}

} // namespace synth::test
