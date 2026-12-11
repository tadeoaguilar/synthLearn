#pragma once
// One voice: everything needed to play one note, in stereo.
// Lessons: docs/lessons/03-midi-mono-voice.md (pitch, glide),
//          docs/lessons/04-adsr-envelope.md (envelope, retrigger),
//          docs/lessons/05-oscillators-polyblep.md (waveforms),
//          docs/lessons/06-polyphony-unison.md (unison, sub, noise, the voice pool)
//
//                        ┌► osc 1 (-detune) ─► pan left  ─┐
//   pitch ─► note → Hz ──┼► osc 2           ─► pan ...   ─┼─► × osc level ─┐
//   (glide)              └► osc N (+detune) ─► pan right ─┘                 │
//                        └► sub osc (one octave down, square) × sub level ──┼─► × velocity × env ─► L, R
//                           white noise × noise level ──────────────────────┘
//
// The engine owns a fixed pool of these (an object pool) and decides which
// voice plays which note. A voice only knows how to start, legato, release
// and render itself.

#include <synth/envelopes/Adsr.h>
#include <synth/midi/Midi.h>
#include <synth/oscillators/Noise.h>
#include <synth/oscillators/Oscillator.h>
#include <synth/util/ExactlyEqual.h>
#include <synth/util/LinearSmoother.h>
#include <synth/util/Pan.h>
#include <synth/util/Random.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace synth {

class Voice
{
public:
    static constexpr int kMaxUnison = 7;
    static constexpr double kDefaultDetuneCents = 20.0;
    static constexpr double kDefaultSpread = 1.0;
    static constexpr double kVelocityRampMs = 5.0;
    static constexpr double kMixSmoothingMs = 20.0;

    void prepare(double sampleRate, int maxBlockSize) noexcept
    {
        for (auto& osc : oscs_)
            osc.prepare(sampleRate, maxBlockSize);
        sub_.prepare(sampleRate, maxBlockSize);
        sub_.setWaveform(Waveform::Square);   // the classic analog sub: a square an octave down
        env_.prepare(sampleRate, maxBlockSize);
        velocity_.prepare(sampleRate, kVelocityRampMs);
        pitch_.prepare(sampleRate, glideMs_);
        oscLevel_.prepare(sampleRate, kMixSmoothingMs);
        subLevel_.prepare(sampleRate, kMixSmoothingMs);
        noiseLevel_.prepare(sampleRate, kMixSmoothingMs);
        reset();
    }

    // Silence and forget everything (but keep the settings).
    void reset() noexcept
    {
        for (auto& osc : oscs_)
            osc.reset();
        sub_.reset();
        noise_.reset();
        rng_.setSeed(seed_);
        env_.reset();
        velocity_.setCurrentAndTarget(0.0f);
        pitch_.setCurrentAndTarget(69.0);
        snapMixLevels();
        updateFrequencies();
        note_ = -1;
        age_ = 0;
    }

    // Each voice in the pool gets its own seed, so their noise and unison
    // phases differ (identical noise in every voice would just add up to
    // louder mono noise). Same seed -> same output: renders stay repeatable.
    void setSeed(std::uint32_t seed) noexcept
    {
        seed_ = seed;
        noise_.setSeed(seed);
        rng_.setSeed(seed);
    }

    // --- Settings (the engine calls these once per block; cheap when unchanged)
    void setGlideMs(double ms) noexcept
    {
        glideMs_ = ms;
        pitch_.setRampMs(ms);
    }

    void setWaveform(Waveform w) noexcept
    {
        for (auto& osc : oscs_)
            osc.setWaveform(w);
    }

    void setAntiAliasing(bool on) noexcept
    {
        for (auto& osc : oscs_)
            osc.setAntiAliasing(on);
        sub_.setAntiAliasing(on);
    }

    void setAttackMs(double ms) noexcept { env_.setAttackMs(ms); }
    void setDecayMs(double ms) noexcept { env_.setDecayMs(ms); }
    void setSustainLevel(double level) noexcept { env_.setSustainLevel(level); }
    void setReleaseMs(double ms) noexcept { env_.setReleaseMs(ms); }

    // count: oscillators in the stack (1-7). detuneCents: how far the outermost
    // two are tuned below and above the note. spread: 0 = all centred, 1 = the
    // outermost two hard left and right.
    void setUnison(int count, double detuneCents, double spread) noexcept
    {
        count = std::clamp(count, 1, kMaxUnison);
        spread = std::clamp(spread, 0.0, 1.0);
        if (count == unison_ && exactlyEqual(detuneCents, detuneCents_) && exactlyEqual(spread, spread_))
            return;
        unison_ = count;
        detuneCents_ = detuneCents;
        spread_ = spread;

        // N uncorrelated signals add up in *power*, so their sum is about
        // sqrt(N) times louder. Scale by 1/sqrt(N) to keep the level steady.
        const double norm = 1.0 / std::sqrt(static_cast<double>(count));
        for (int i = 0; i < count; ++i)
        {
            // Position in the stack, -1 .. +1, evenly spaced (0 when alone).
            const double pos = count == 1 ? 0.0 : 2.0 * i / (count - 1) - 1.0;
            ratios_[static_cast<std::size_t>(i)] = centsToRatio(pos * detuneCents);
            const StereoGain g = equalPowerPan(pos * spread);
            gainLeft_[static_cast<std::size_t>(i)] = static_cast<float>(g.left * norm);
            gainRight_[static_cast<std::size_t>(i)] = static_cast<float>(g.right * norm);
        }
        updateFrequencies();
    }

    // Mixer levels, 0-1, smoothed over kMixSmoothingMs.
    void setOscLevel(float level) noexcept { oscLevel_.setTarget(level); }
    void setSubLevel(float level) noexcept { subLevel_.setTarget(level); }
    void setNoiseLevel(float level) noexcept { noiseLevel_.setTarget(level); }

    // --- Events -----------------------------------------------------------------
    // A new note with a new attack. `age` is a counter from the engine: larger
    // = started more recently (used to find the oldest voice to steal).
    void start(int note, float velocity, std::uint64_t age) noexcept
    {
        const float gain = velocityToGain(velocity);
        if (env_.isActive())
        {
            // Retriggered or stolen while still sounding (Lesson 04): keep the
            // phases and the envelope level, so nothing jumps; ramp velocity.
            velocity_.setTarget(gain);
        }
        else
        {
            // From silence: fresh phases, settings applied at once.
            randomizePhases();
            sub_.reset();
            velocity_.setCurrentAndTarget(gain);
            snapMixLevels();
        }
        pitch_.setCurrentAndTarget(static_cast<double>(note));   // no glide
        updateFrequencies();
        env_.noteOn();
        note_ = note;
        age_ = age;
    }

    // Mono mode: change note while a key is still held. Glide, don't retrigger.
    void legato(int note, float velocity) noexcept
    {
        velocity_.setTarget(velocityToGain(velocity));
        glideTo(note);
    }

    // Mono mode: fall back to an older held key.
    void glideTo(int note) noexcept
    {
        pitch_.setTarget(static_cast<double>(note));
        note_ = note;
        if (!pitch_.isSmoothing())
            updateFrequencies();
    }

    void release() noexcept { env_.noteOff(); }

    // --- State ------------------------------------------------------------------
    [[nodiscard]] bool isActive() const noexcept { return env_.isActive(); }
    [[nodiscard]] bool isGateOn() const noexcept { return env_.isGateOn(); }
    [[nodiscard]] int getNote() const noexcept { return note_; }
    [[nodiscard]] std::uint64_t getAge() const noexcept { return age_; }
    [[nodiscard]] float getEnvelopeLevel() const noexcept { return env_.getLevel(); }
    [[nodiscard]] double getCurrentNote() const noexcept { return pitch_.getCurrentValue(); }
    [[nodiscard]] const Adsr& envelope() const noexcept { return env_; }
    [[nodiscard]] int getUnison() const noexcept { return unison_; }
    [[nodiscard]] double getOscillatorFrequency(int i) const noexcept
    {
        return oscs_[static_cast<std::size_t>(i)].getFrequency();
    }

    // --- Audio ------------------------------------------------------------------
    // *Add* this voice's output to the left and right buffers: the engine sums
    // all voices into the same buffers.
    void renderAdd(float* left, float* right, int numSamples) noexcept
    {
        for (int i = 0; i < numSamples; ++i)
        {
            if (!env_.isActive())
                return;   // the release finished: stop computing

            if (pitch_.isSmoothing())
                setFrequencies(midiNoteToHz(pitch_.getNextValue()));

            float l = 0.0f;
            float r = 0.0f;
            for (std::size_t k = 0; k < static_cast<std::size_t>(unison_); ++k)
            {
                const float s = oscs_[k].process();
                l += s * gainLeft_[k];
                r += s * gainRight_[k];
            }
            const float osc = oscLevel_.getNextValue();
            const float centre = sub_.process() * subLevel_.getNextValue()
                               + noise_.process() * noiseLevel_.getNextValue();
            const float amp = velocity_.getNextValue() * env_.process();

            left[i] += (l * osc + centre) * amp;
            right[i] += (r * osc + centre) * amp;
        }
    }

private:
    void updateFrequencies() noexcept { setFrequencies(midiNoteToHz(pitch_.getCurrentValue())); }

    void setFrequencies(double hz) noexcept
    {
        for (std::size_t k = 0; k < static_cast<std::size_t>(unison_); ++k)
            oscs_[k].setFrequency(hz * ratios_[k]);
        sub_.setFrequency(hz * 0.5);   // one octave down
    }

    void randomizePhases() noexcept
    {
        if (unison_ == 1)
        {
            // A lone oscillator starts at phase 0: repeatable, and the
            // waveforms start at 0 (Lesson 05).
            oscs_[0].reset();
            return;
        }
        // A stack starting in phase would add up into one big spike and then
        // "unfold" audibly (a flanging sweep) on every note. Random phases,
        // like free-running analog oscillators, avoid that.
        for (auto& osc : oscs_)
            osc.setPhase(static_cast<double>(rng_.nextUnipolar()));
    }

    void snapMixLevels() noexcept
    {
        oscLevel_.setCurrentAndTarget(oscLevel_.getTargetValue());
        subLevel_.setCurrentAndTarget(subLevel_.getTargetValue());
        noiseLevel_.setCurrentAndTarget(noiseLevel_.getTargetValue());
    }

    std::array<Oscillator, kMaxUnison> oscs_{};
    std::array<double, kMaxUnison> ratios_{ 1.0 };
    std::array<float, kMaxUnison> gainLeft_{ 1.0f };
    std::array<float, kMaxUnison> gainRight_{ 1.0f };
    int unison_ = 1;
    double detuneCents_ = kDefaultDetuneCents;
    double spread_ = kDefaultSpread;

    Oscillator sub_;
    WhiteNoise noise_;
    XorShift32 rng_;
    std::uint32_t seed_ = 1;

    Adsr env_;
    LinearSmoother<float> velocity_;
    LinearSmoother<double> pitch_;   // in semitones; double: it feeds the phase increment
    double glideMs_ = 0.0;

    LinearSmoother<float> oscLevel_ = startingAt(1.0f);
    LinearSmoother<float> subLevel_;
    LinearSmoother<float> noiseLevel_;

    int note_ = -1;
    std::uint64_t age_ = 0;

    [[nodiscard]] static LinearSmoother<float> startingAt(float value) noexcept
    {
        LinearSmoother<float> s;
        s.setCurrentAndTarget(value);
        return s;
    }
};

} // namespace synth
