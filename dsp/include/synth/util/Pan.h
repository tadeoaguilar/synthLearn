#pragma once
// Placing a mono signal in the stereo field.
// Lesson: docs/lessons/06-polyphony-unison.md
//
// A pan law decides the left/right gains for a position p in [-1, +1]
// (hard left .. centre .. hard right). Equal-power: gains are cos and sin of
// an angle from 0 to 90 degrees, so L^2 + R^2 is constant and a sound keeps
// the same loudness as it moves. Classically that puts -3 dB in each channel
// at the centre; we scale by sqrt(2) so the centre is 0 dB (gain 1 in both
// channels), and a single centred voice sounds exactly as before Step 6.
//
//   p    -1        -0.5      0        +0.5      +1
//   L    1.414     1.307     1        0.541     0
//   R    0         0.541     1        1.307     1.414

#include <algorithm>
#include <cmath>
#include <numbers>

namespace synth {

struct StereoGain
{
    float left = 1.0f;
    float right = 1.0f;
};

[[nodiscard]] inline StereoGain equalPowerPan(double position) noexcept
{
    const double angle = (std::clamp(position, -1.0, 1.0) + 1.0) * std::numbers::pi / 4.0;
    return { static_cast<float>(std::numbers::sqrt2 * std::cos(angle)),
             static_cast<float>(std::numbers::sqrt2 * std::sin(angle)) };
}

} // namespace synth
