#pragma once
// The modulation matrix: "source x amount -> destination", in a few slots.
// Lesson: docs/lessons/08-modulation.md
//
//                    Pitch   Cutoff   Resonance   Level
//   Filter Env               +40 %                            each slot is one
//   LFO 1             +2 %                                    cell of this
//   Velocity                 +20 %                            (sparse) matrix
//   Mod Wheel                          +50 %
//
// Contributions to the same destination add up. Every voice has its own
// matrix object: the routes are the same, but the sources differ.

#include <synth/util/LinearSmoother.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace synth {

// Both orders are the plugin's menus: append new entries at the end.
enum class ModSource : std::uint8_t
{
    None,
    FilterEnv,     // 0 to 1
    Lfo1,          // -1 to 1, one per voice, restarts with each note
    Lfo2,          // -1 to 1, shared by all voices, free-running
    Velocity,      // 0 to 1
    Key,           // (note - 60) / 60: 0 at C4, +-1 five octaves away
    ModWheel,      // 0 to 1
    Lfo1ByWheel,   // LFO 1 x mod wheel: the classic "wheel brings in vibrato"
};
inline constexpr std::size_t kNumModSources = 8;

enum class ModDestination : std::uint8_t { None, Pitch, Cutoff, Resonance, Level };
inline constexpr std::size_t kNumModDestinations = 5;

// What a source at 1 and an amount of 100 % do, in each destination's unit.
inline constexpr double kPitchModRange = 12.0;    // semitones: one octave
inline constexpr double kCutoffModRange = 60.0;   // semitones: five octaves
inline constexpr std::array<double, kNumModDestinations> kModRanges{
    0.0,               // None
    kPitchModRange,
    kCutoffModRange,
    1.0,               // Resonance: the whole knob
    1.0,               // Level: gain = 1 + modulation
};

// Values indexed by an enum class: a fixed-size array with typed access.
template <typename Enum, std::size_t N>
struct EnumArray
{
    std::array<double, N> values{};
    [[nodiscard]] double& operator[](Enum e) noexcept { return values[static_cast<std::size_t>(e)]; }
    [[nodiscard]] double operator[](Enum e) const noexcept { return values[static_cast<std::size_t>(e)]; }
};
using ModSources = EnumArray<ModSource, kNumModSources>;
using ModOutputs = EnumArray<ModDestination, kNumModDestinations>;

class ModMatrix
{
public:
    static constexpr int kNumSlots = 5;   // slot 0 is the fixed Filter Env -> Cutoff route
    static constexpr double kAmountSmoothingMs = 20.0;

    // `controlRate`: how many times per second process() will be called.
    void prepare(double controlRate) noexcept
    {
        for (auto& slot : slots_)
            slot.amount.prepare(controlRate, kAmountSmoothingMs);
        snapAmounts();
    }

    // amount: -1 to 1. Negative amounts invert the source.
    void setSlot(int index, ModSource source, ModDestination destination, float amount) noexcept
    {
        Slot& slot = slots_[static_cast<std::size_t>(index)];
        slot.source = source;
        slot.destination = destination;
        slot.amount.setTarget(std::clamp(amount, -1.0f, 1.0f));
    }

    // Skip the ramps (a new note from silence).
    void snapAmounts() noexcept
    {
        for (auto& slot : slots_)
            slot.amount.setCurrentAndTarget(slot.amount.getTargetValue());
    }

    // One control tick: sources in, summed destinations out, in semitones
    // (pitch, cutoff) or knob units (resonance, level). No special case for
    // None: that source is always 0, and nobody reads that destination.
    [[nodiscard]] ModOutputs process(const ModSources& sources) noexcept
    {
        ModOutputs out;
        for (auto& slot : slots_)
        {
            const double amount = static_cast<double>(slot.amount.getNextValue());
            out[slot.destination] += sources[slot.source] * amount
                                   * kModRanges[static_cast<std::size_t>(slot.destination)];
        }
        return out;
    }

private:
    struct Slot
    {
        ModSource source = ModSource::None;
        ModDestination destination = ModDestination::None;
        LinearSmoother<float> amount;
    };
    std::array<Slot, kNumSlots> slots_{};
};

} // namespace synth
