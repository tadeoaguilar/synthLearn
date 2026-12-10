#pragma once
// ADSR envelope: the amplitude contour of a note, as a finite state machine.
// Lesson: docs/lessons/04-adsr-envelope.md
//
//   level
//   1 ┤   ╭╮
//     │  ╱  ╲___
//   S ┤ │       ‾‾‾‾‾‾‾‾‾‾‾╲          A = attack:  rise to 1 after note on
//     │╱                    ╲         D = decay:   fall to the sustain level S
//   0 ┼──────────────────────╲___     S = sustain: hold while the key is down
//     note on            note off     R = release: fall to 0 after note off
//
//   noteOn()                      noteOff()
//   Idle ──► Attack ──► Decay ──► Sustain ──► Release ──► Idle
//              ▲  reached 1   reached S          │   reached 0
//              └──────── noteOn() (retrigger) ───┘
//
// Every segment uses the same one-pole update: move a fixed fraction of the
// remaining distance toward a target each sample,
//
//   level = target + (level - target) * coef          (0 < coef < 1)
//
// which traces an exponential curve, like a capacitor charging through a
// resistor in an analog synth. A pure exponential never *arrives*, so each
// segment aims slightly past where it should end (the "target ratio") and
// switches stage when it crosses the real end point. That makes every segment
// take a finite, exact time.
//
// Times are *rates*: the time a full-scale move (0 -> 1, or 1 -> 0) takes.
// Releasing from a sustain level of 0.5 therefore finishes a bit sooner than
// the release time, just as on most analog synths.

#include <synth/util/ExactlyEqual.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace synth {

class Adsr
{
public:
    enum class Stage : std::uint8_t { Idle, Attack, Decay, Sustain, Release };

    // Defaults: a quick attack, full sustain, short release.
    static constexpr double kDefaultAttackMs  = 5.0;
    static constexpr double kDefaultDecayMs   = 300.0;
    static constexpr double kDefaultSustain   = 1.0;
    static constexpr double kDefaultReleaseMs = 100.0;

    // Shortest segment allowed. A 0 ms attack or release would jump in one
    // sample: a click (Lesson 03). 1 ms is too short to hear as a fade.
    static constexpr double kMinTimeMs = 1.0;

    // How far past its end point each segment aims, as a fraction of full
    // scale. Attack: 0.3 gives the gently convex "analog" rise. Decay and
    // release: 0.0001 (-80 dB) makes them almost pure exponentials, which
    // sound like an even fade because the ear hears in dB.
    static constexpr double kAttackTargetRatio = 0.3;
    static constexpr double kDecayReleaseTargetRatio = 0.0001;

    // If the sustain knob moves while a key is held, glide to the new level
    // with this time constant instead of jumping.
    static constexpr double kSustainSmoothingMs = 5.0;

    // Usable even before prepare(): coefficients for the default sample rate.
    Adsr() noexcept { updateAllCoefficients(); }

    void prepare(double sampleRate, int /*maxBlockSize*/) noexcept
    {
        sampleRate_ = sampleRate;
        updateAllCoefficients();
        reset();
    }

    void reset() noexcept
    {
        stage_ = Stage::Idle;
        level_ = 0.0;
    }

    // --- Parameters (cheap to call every block: work only on change) --------
    void setAttackMs(double ms) noexcept
    {
        if (exactlyEqual(ms, attackMs_))
            return;
        attackMs_ = ms;
        attackCoef_ = segmentCoefficient(ms, kAttackTargetRatio);
    }

    void setDecayMs(double ms) noexcept
    {
        if (exactlyEqual(ms, decayMs_))
            return;
        decayMs_ = ms;
        decayCoef_ = segmentCoefficient(ms, kDecayReleaseTargetRatio);
    }

    // 0-1 (a linear gain, not dB). Takes effect at once, even mid-note.
    void setSustainLevel(double level) noexcept { sustain_ = std::clamp(level, 0.0, 1.0); }

    void setReleaseMs(double ms) noexcept
    {
        if (exactlyEqual(ms, releaseMs_))
            return;
        releaseMs_ = ms;
        releaseCoef_ = segmentCoefficient(ms, kDecayReleaseTargetRatio);
    }

    // --- Events ---------------------------------------------------------------
    // Key down. Attack starts from the *current* level, so retriggering a
    // note that is still releasing doesn't jump to 0 first (a click).
    void noteOn() noexcept { stage_ = Stage::Attack; }

    // Key up: release from wherever we are (even mid-attack).
    void noteOff() noexcept
    {
        if (stage_ != Stage::Idle)
            stage_ = Stage::Release;
    }

    // --- Audio ------------------------------------------------------------------
    // Advance one sample and return the level, in [0, 1].
    [[nodiscard]] float process() noexcept
    {
        switch (stage_)
        {
        case Stage::Idle:
            break;

        case Stage::Attack:
            level_ = approach(1.0 + kAttackTargetRatio, attackCoef_);
            if (level_ >= 1.0)
            {
                level_ = 1.0;
                stage_ = Stage::Decay;
            }
            break;

        case Stage::Decay:
            level_ = approach(sustain_ - kDecayReleaseTargetRatio, decayCoef_);
            if (level_ <= sustain_)
                stage_ = Stage::Sustain;   // Sustain's smoothing lands it exactly
            break;

        case Stage::Sustain:
            level_ = approach(sustain_, sustainCoef_);
            // A one-pole only gets *close*. Snap when the difference is
            // inaudible, so the level is exact and never decays into
            // denormal numbers (Lesson 02) when sustain is 0.
            if (std::abs(level_ - sustain_) < kSnapDistance)
                level_ = sustain_;
            break;

        case Stage::Release:
            level_ = approach(-kDecayReleaseTargetRatio, releaseCoef_);
            if (level_ <= 0.0)
            {
                level_ = 0.0;
                stage_ = Stage::Idle;
            }
            break;
        }
        return static_cast<float>(level_);
    }

    // Fill a buffer with envelope values. Same as calling process() n times.
    void processBlock(float* out, int numSamples) noexcept
    {
        for (int i = 0; i < numSamples; ++i)
            out[i] = process();
    }

    [[nodiscard]] Stage getStage() const noexcept { return stage_; }
    [[nodiscard]] float getLevel() const noexcept { return static_cast<float>(level_); }

    // Making sound (or about to): anything but Idle.
    [[nodiscard]] bool isActive() const noexcept { return stage_ != Stage::Idle; }

    // The key is down ("gate on" in analog-synth language): Attack, Decay or Sustain.
    [[nodiscard]] bool isGateOn() const noexcept
    {
        return stage_ == Stage::Attack || stage_ == Stage::Decay || stage_ == Stage::Sustain;
    }

private:
    static constexpr double kSnapDistance = 1e-6;   // -120 dB

    [[nodiscard]] double approach(double target, double coef) const noexcept
    {
        return target + (level_ - target) * coef;
    }

    // The coefficient that takes a segment from full scale to its end point in
    // `ms`. Distance to the aim point shrinks from (1 + ratio) to ratio, by a
    // factor coef each sample, over N samples:
    //
    //   coef^N = ratio / (1 + ratio)   =>   coef = exp(-ln((1 + ratio) / ratio) / N)
    [[nodiscard]] double segmentCoefficient(double ms, double ratio) const noexcept
    {
        const double samples = std::max(ms, kMinTimeMs) * 0.001 * sampleRate_;
        return std::exp(-std::log((1.0 + ratio) / ratio) / samples);
    }

    void updateAllCoefficients() noexcept
    {
        attackCoef_  = segmentCoefficient(attackMs_, kAttackTargetRatio);
        decayCoef_   = segmentCoefficient(decayMs_, kDecayReleaseTargetRatio);
        releaseCoef_ = segmentCoefficient(releaseMs_, kDecayReleaseTargetRatio);
        // A plain time constant: after tau, 63% of the way there; after 5 tau, 99.3%.
        sustainCoef_ = std::exp(-1.0 / (kSustainSmoothingMs * 0.001 * sampleRate_));
    }

    double sampleRate_ = 48000.0;

    double attackMs_  = kDefaultAttackMs;
    double decayMs_   = kDefaultDecayMs;
    double sustain_   = kDefaultSustain;
    double releaseMs_ = kDefaultReleaseMs;

    // Per-sample multipliers, recomputed when a time or the sample rate changes.
    double attackCoef_  = 0.0;
    double decayCoef_   = 0.0;
    double releaseCoef_ = 0.0;
    double sustainCoef_ = 0.0;

    Stage stage_ = Stage::Idle;
    double level_ = 0.0;   // double: it's recursive state, fed back every sample
};

} // namespace synth
