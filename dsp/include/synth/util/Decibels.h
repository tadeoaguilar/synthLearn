#pragma once
// Decibels <-> linear gain conversion.
// Lesson: docs/lessons/00-toolchain-and-cpp.md
//
// Our ears perceive loudness roughly logarithmically, so audio engineers
// talk in decibels (dB). In code, signals are multiplied by *linear* gain.
//
//   gain = 10^(dB / 20)        dB = 20 * log10(gain)
//
//   0 dB  -> 1.0   (unchanged)
//  -6 dB  -> ~0.5  (half the amplitude)
//  -20 dB -> 0.1
//  -inf   -> 0.0   (silence)

#include <algorithm>
#include <cmath>
#include <concepts>

namespace synth {

// Anything at or below this is treated as silence (-inf dB).
inline constexpr float kMinusInfinityDb = -100.0f;

// `template <std::floating_point T>` lets the same function work for float
// and double, and refuses to compile for ints (a C++20 "concept").
template <std::floating_point T>
[[nodiscard]] inline T dbToGain(T db) noexcept
{
    return db > static_cast<T>(kMinusInfinityDb)
        ? std::pow(static_cast<T>(10), db / static_cast<T>(20))
        : static_cast<T>(0);
}

template <std::floating_point T>
[[nodiscard]] inline T gainToDb(T gain) noexcept
{
    return gain > static_cast<T>(0)
        ? std::max(static_cast<T>(10)) * std::log10(gain), static_cast<T>(kMinusInfinityDb))
        : static_cast<T>(kMinusInfinityDb);
}

} // namespace synth
