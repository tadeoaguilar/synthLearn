#pragma once
// A tiny, fast, deterministic pseudo-random number generator for the audio thread.
// Lesson: docs/lessons/06-polyphony-unison.md
//
// xorshift32 (George Marsaglia, 2003): three shifts and three XORs scramble a
// 32-bit state into the next one. It walks through all 2^32 - 1 non-zero
// states before repeating. Not good enough for cryptography or statistics,
// but perfect for noise and random phases:
// - 4 bytes of state, no allocation, no locks, a few cycles per number;
// - deterministic: the same seed gives the same sequence, so renders and
//   tests are repeatable.
//
// Why not std::rand()? It has hidden global state (shared by every caller,
// and on some C libraries protected by a lock), and its quality and range
// differ between platforms. std::mt19937 is excellent but carries 2.5 KB of
// state per instance: too heavy to put in every voice.

#include <cstdint>

namespace synth {

class XorShift32
{
public:
    explicit XorShift32(std::uint32_t seed = 0x9E3779B9u) noexcept { setSeed(seed); }

    // 0 is the one state xorshift can't leave (it maps to itself), so avoid it.
    void setSeed(std::uint32_t seed) noexcept { state_ = seed != 0 ? seed : 0x9E3779B9u; }

    [[nodiscard]] std::uint32_t next() noexcept
    {
        std::uint32_t x = state_;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state_ = x;
        return x;
    }

    // Uniform in [0, 1). The top 24 bits fill a float's mantissa exactly.
    [[nodiscard]] float nextUnipolar() noexcept
    {
        return static_cast<float>(next() >> 8) * (1.0f / 16777216.0f);
    }

    // Uniform in [-1, 1).
    [[nodiscard]] float nextBipolar() noexcept { return 2.0f * nextUnipolar() - 1.0f; }

private:
    std::uint32_t state_ = 0x9E3779B9u;
};

} // namespace synth
