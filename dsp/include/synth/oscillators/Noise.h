#pragma once
// White noise: every sample an independent random value.
// Lesson: docs/lessons/06-polyphony-unison.md
//
// "White" means equal power at every frequency, like white light contains
// every color. Because each sample is unrelated to the previous one, the
// signal has no pitch at all: it's the "shhh" of breath, wind, snare drums
// and hi-hats, and a common ingredient of percussive and breathy patches.
//
// Uniform values in [-1, 1) have an RMS of 1/sqrt(3), about 0.577 (-4.8 dB):
// about the same loudness as a saw.

#include <synth/util/Random.h>

#include <cstdint>

namespace synth {

class WhiteNoise
{
public:
    explicit WhiteNoise(std::uint32_t seed = 1) noexcept : seed_(seed), rng_(seed) {}

    void setSeed(std::uint32_t seed) noexcept
    {
        seed_ = seed;
        rng_.setSeed(seed);
    }

    // Restart the sequence: after reset(), the output repeats exactly.
    void reset() noexcept { rng_.setSeed(seed_); }

    [[nodiscard]] float process() noexcept { return rng_.nextBipolar(); }

    void processBlock(float* out, int numSamples) noexcept
    {
        for (int i = 0; i < numSamples; ++i)
            out[i] = process();
    }

private:
    std::uint32_t seed_;
    XorShift32 rng_;
};

} // namespace synth
