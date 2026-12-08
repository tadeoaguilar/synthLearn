#pragma once
// Deliberate exact floating-point comparison.
// Lesson: docs/lessons/03-midi-mono-voice.md
//
// `a == b` on floats is usually a bug: 0.1f + 0.2f != 0.3f because of
// rounding. So the plugin build (JUCE's warning set) enables -Wfloat-equal.
// But sometimes exactness is the point: "is this the *same* value the host
// sent last block?" asks whether the bits are unchanged, not whether two
// computations agree. This helper says so explicitly. (JUCE has the same
// idea: juce::exactlyEqual.)

#include <concepts>
#include <functional>

namespace synth {

template <std::floating_point T>
[[nodiscard]] constexpr bool exactlyEqual(T a, T b) noexcept
{
    return std::equal_to<T>{}(a, b);
}

} // namespace synth
