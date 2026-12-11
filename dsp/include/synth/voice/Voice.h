#pragma once
// One voice: everything needed to play one note, in stereo.
// Lessons: docs/lessons/03-midi-mono-voice.md (pitch, glide),
//          docs/lessons/04-adsr-envelope.md (envelope, retrigger),
//          docs/lessons/05-oscillators-polyblep.md (waveforms),
//          docs/lessons/06-polyphony-unison.md (unison, sub, noise, the voice pool)
//          docs/lessons/07-filters.md (the filter, key tracking)
//          docs/lessons/08-modulation.md (filter envelope, LFOs, mod matrix, control rate)
//
//                        ┌► osc 1 (-detune) ─► pan left  ─┐
//   pitch ─► note → Hz ──┼► osc 2           ─► pan ...   ─┼─► × osc level ─┐
//   (glide)    │         └► osc N (+detune) ─► pan right ─┘                 │
//              │         └► sub osc (one octave down, square) × sub level ──┼─► filter ─► × velocity × env ─► L, R
//              │            white noise × noise level ──────────────────────┘    ▲        (the "VCA")
//              └──────────► key tracking ─► cutoff (+ Cutoff, Resonance) ────────┘
//
//   filter env, LFO 1, LFO 2, velocity, key, mod wheel ─► ModMatrix ─► pitch, cutoff, resonance, level
//
// Two clocks. Audio runs every sample. Modulation runs at *control rate*: every
// kControlInterval samples a "tick" evaluates the matrix and, if something
// moved, recomputes the oscillator frequencies and filter coefficients.
//
// The engine owns a fixed pool of these (an object pool) and decides which
// voice plays which note. A voice only knows how to start, legato, release
// and render itself.

#include <synth/envelopes/Adsr.h>
#include <synth/filters/Filter.h>
#include <synth/midi/Midi.h>
#include <synth/mod/Lfo.h>
#include <synth/mod/ModMatrix.h>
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
    static constexpr double kFilterSmoothingMs = 20.0;
    static constexpr double kKeyTrackCentreNote = 60.0;   // C4: key tracking leaves this note's cutoff alone

    // Control rate: 48000 / 16 = 3000 ticks per second, one every 0.33 ms.
    static constexpr int kControlInterval = 16;
    static constexpr double kLevelModSmoothingMs = 5.0;
    static constexpr double kWheelSmoothingMs = 20.0;
    // Filter envelope defaults: a pluck shape (decays all the way to 0).
    static constexpr double kDefaultFilterEnvAttackMs = 5.0;
    static constexpr double kDefaultFilterEnvDecayMs = 300.0;
    static constexpr double kDefaultFilterEnvSustain = 0.0;
    static constexpr double kDefaultFilterEnvReleaseMs = 100.0;

    Voice() noexcept
    {
        filterEnv_.setAttackMs(kDefaultFilterEnvAttackMs);
        filterEnv_.setDecayMs(kDefaultFilterEnvDecayMs);
        filterEnv_.setSustainLevel(kDefaultFilterEnvSustain);
        filterEnv_.setReleaseMs(kDefaultFilterEnvReleaseMs);
    }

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
        filter_.prepare(sampleRate, maxBlockSize);
        filterEnv_.prepare(sampleRate, maxBlockSize);
        lfo1_.prepare(sampleRate);
        levelMod_.prepare(sampleRate, kLevelModSmoothingMs);
        // These advance once per control tick, so their "sample rate" is the
        // control rate. A smoother doesn't care what its clock is.
        const double controlRate = sampleRate / kControlInterval;
        cutoffNote_.prepare(controlRate, kFilterSmoothingMs);
        resonance_.prepare(controlRate, kFilterSmoothingMs);
        keyTrack_.prepare(controlRate, kFilterSmoothingMs);
        modWheel_.prepare(controlRate, kWheelSmoothingMs);
        matrix_.prepare(controlRate);
        // Forget what was applied: the cutoff's Nyquist clamp depends on the sample rate.
        appliedNote_ = appliedCutoffNote_ = appliedResonance_ = kNotApplied;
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
        filter_.reset();
        filterEnv_.reset();
        lfo1_.reset();
        pitchMod_ = 0.0;
        snapControlSettings();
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
        lfo1_.setSeed(seed);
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
        appliedNote_ = kNotApplied;   // the ratios changed: recompute even if the note didn't
        updateFrequencies();
    }

    // Mixer levels, 0-1, smoothed over kMixSmoothingMs.
    void setOscLevel(float level) noexcept { oscLevel_.setTarget(level); }
    void setSubLevel(float level) noexcept { subLevel_.setTarget(level); }
    void setNoiseLevel(float level) noexcept { noiseLevel_.setTarget(level); }

    // Filter. The cutoff is smoothed in semitones, not Hz: a knob move from
    // 100 to 200 Hz and one from 5 to 10 kHz are both "one octave" to the ear,
    // and should take the same, even-sounding path.
    void setFilterMode(FilterMode mode) noexcept { filter_.setMode(mode); }
    void setFilterCutoffHz(double hz) noexcept
    {
        if (exactlyEqual(hz, cutoffHz_))
            return;   // skip the log2() when nothing changed
        cutoffHz_ = hz;
        cutoffNote_.setTarget(hzToMidiNote(hz));
    }
    void setFilterResonance(float resonance) noexcept { resonance_.setTarget(resonance); }   // 0-1
    // 0 = the cutoff ignores the note; 1 = it follows the keyboard exactly
    // (one octave up the keyboard, one octave up the cutoff).
    void setFilterKeyTrack(float amount) noexcept { keyTrack_.setTarget(amount); }

    // Modulation. The filter envelope is an ADSR like the amplitude one.
    void setFilterEnvAttackMs(double ms) noexcept { filterEnv_.setAttackMs(ms); }
    void setFilterEnvDecayMs(double ms) noexcept { filterEnv_.setDecayMs(ms); }
    void setFilterEnvSustainLevel(double level) noexcept { filterEnv_.setSustainLevel(level); }
    void setFilterEnvReleaseMs(double ms) noexcept { filterEnv_.setReleaseMs(ms); }
    void setLfo1RateHz(double hz) noexcept { lfo1_.setRateHz(hz); }
    void setLfo1Shape(LfoShape shape) noexcept { lfo1_.setShape(shape); }
    void setModSlot(int slot, ModSource source, ModDestination destination, float amount) noexcept
    {
        matrix_.setSlot(slot, source, destination, amount);
    }
    void setModWheel(float position) noexcept { modWheel_.setTarget(position); }   // 0-1

    // --- Events -----------------------------------------------------------------
    // A new note with a new attack. `age` is a counter from the engine: larger
    // = started more recently (used to find the oldest voice to steal).
    void start(int note, float velocity, std::uint64_t age) noexcept
    {
        if (env_.isActive())
        {
            // Retriggered or stolen while still sounding (Lesson 04): keep the
            // phases and the envelope levels, so nothing jumps; ramp velocity.
            velocity_.setTarget(velocity);
        }
        else
        {
            // From silence: fresh phases, settings applied at once.
            randomizePhases();
            sub_.reset();
            velocity_.setCurrentAndTarget(velocity);
            snapMixLevels();
            snapControlSettings();
            filter_.reset();     // no leftover ringing from the voice's last note
            filterEnv_.reset();  // it may have been cut off mid-release
            levelModSnap_ = true;
        }
        pitch_.setCurrentAndTarget(static_cast<double>(note));   // no glide
        updateFrequencies();
        env_.noteOn();
        filterEnv_.noteOn();
        lfo1_.reset();
        samplesToTick_ = 0;      // modulation applies from the very first sample
        note_ = note;
        age_ = age;
    }

    // Mono mode: change note while a key is still held. Glide, don't retrigger.
    void legato(int note, float velocity) noexcept
    {
        velocity_.setTarget(velocity);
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

    void release() noexcept
    {
        env_.noteOff();
        filterEnv_.noteOff();
    }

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
    [[nodiscard]] const Filter& filter() const noexcept { return filter_; }
    [[nodiscard]] const Adsr& filterEnvelope() const noexcept { return filterEnv_; }

    // --- Audio ------------------------------------------------------------------
    // *Add* this voice's output to the left and right buffers: the engine sums
    // all voices into the same buffers. `lfo2` is the engine's global LFO,
    // positioned at the first sample of this stretch; it's only read.
    void renderAdd(float* left, float* right, int numSamples, const Lfo& lfo2 = Lfo{}) noexcept
    {
        for (int i = 0; i < numSamples; ++i)
        {
            if (!env_.isActive())
                return;   // the release finished: stop computing

            if (pitch_.isSmoothing())
                (void)pitch_.getNextValue();   // the glide; heard from the next tick
            (void)filterEnv_.process();        // audio rate: cheap, and keeps its times exact
            if (samplesToTick_ == 0)
            {
                controlTick(lfo2.value(i));
                samplesToTick_ = kControlInterval;
            }
            --samplesToTick_;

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
            const float filteredL = filter_.process(l * osc + centre, 0);
            const float filteredR = filter_.process(r * osc + centre, 1);
            const float amp = velocityToGain(velocity_.getNextValue()) * env_.process()
                            * levelMod_.getNextValue();

            left[i] += filteredL * amp;
            right[i] += filteredR * amp;
        }
    }

private:
    // One control tick: read the sources, run the matrix, apply the results.
    // The expensive functions (exp2, tan) run only for what actually moved.
    void controlTick(double lfo2Value) noexcept
    {
        const double lfo1 = lfo1_.value();
        lfo1_.advance(kControlInterval);
        const double wheel = static_cast<double>(modWheel_.getNextValue());
        const double keyOffset = pitch_.getCurrentValue() - kKeyTrackCentreNote;

        ModSources sources;   // all 0, including None
        sources[ModSource::FilterEnv] = static_cast<double>(filterEnv_.getLevel());
        sources[ModSource::Lfo1] = lfo1;
        sources[ModSource::Lfo2] = lfo2Value;
        sources[ModSource::Velocity] = static_cast<double>(velocity_.getCurrentValue());
        sources[ModSource::Key] = keyOffset / 60.0;
        sources[ModSource::ModWheel] = wheel;
        sources[ModSource::Lfo1ByWheel] = lfo1 * wheel;
        const ModOutputs mod = matrix_.process(sources);

        pitchMod_ = mod[ModDestination::Pitch];
        updateFrequencies();

        const double cutoffNote = cutoffNote_.getNextValue()
                                + static_cast<double>(keyTrack_.getNextValue()) * keyOffset
                                + mod[ModDestination::Cutoff];
        const double resonance = std::clamp(static_cast<double>(resonance_.getNextValue())
                                                + mod[ModDestination::Resonance], 0.0, 1.0);
        if (!exactlyEqual(cutoffNote, appliedCutoffNote_) || !exactlyEqual(resonance, appliedResonance_))
        {
            appliedCutoffNote_ = cutoffNote;
            appliedResonance_ = resonance;
            filter_.setCutoffAndResonance(midiNoteToHz(cutoffNote), resonance);
        }

        // Level steps are heard directly as clicks (a square LFO!), so this
        // destination is smoothed at audio rate.
        const float level = static_cast<float>(std::clamp(1.0 + mod[ModDestination::Level], 0.0, 2.0));
        if (levelModSnap_)
            levelMod_.setCurrentAndTarget(level);
        else
            levelMod_.setTarget(level);
        levelModSnap_ = false;
    }

    // Note + glide + pitch modulation -> Hz -> every oscillator.
    void updateFrequencies() noexcept
    {
        const double note = pitch_.getCurrentValue() + pitchMod_;
        if (exactlyEqual(note, appliedNote_))
            return;   // a steady note costs nothing
        appliedNote_ = note;
        const double hz = midiNoteToHz(note);
        for (std::size_t k = 0; k < static_cast<std::size_t>(unison_); ++k)
            oscs_[k].setFrequency(hz * ratios_[k]);
        sub_.setFrequency(hz * 0.5);   // one octave down
    }

    // Like snapMixLevels: an idle voice's smoothers didn't run, so a new note
    // starts at the current settings instead of ramping from old ones.
    void snapControlSettings() noexcept
    {
        cutoffNote_.setCurrentAndTarget(cutoffNote_.getTargetValue());
        resonance_.setCurrentAndTarget(resonance_.getTargetValue());
        keyTrack_.setCurrentAndTarget(keyTrack_.getTargetValue());
        modWheel_.setCurrentAndTarget(modWheel_.getTargetValue());
        matrix_.snapAmounts();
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
    LinearSmoother<float> velocity_;   // 0-1 as played; squared into a gain when applied
    LinearSmoother<double> pitch_;   // in semitones; double: it feeds the phase increment
    double glideMs_ = 0.0;

    LinearSmoother<float> oscLevel_ = startingAt(1.0f);
    LinearSmoother<float> subLevel_;
    LinearSmoother<float> noiseLevel_;

    Filter filter_;
    double cutoffHz_ = Filter::kDefaultCutoffHz;
    LinearSmoother<double> cutoffNote_ = startingAt(hzToMidiNote(Filter::kDefaultCutoffHz));
    LinearSmoother<float> resonance_ = startingAt(static_cast<float>(Filter::kDefaultResonance));
    LinearSmoother<float> keyTrack_;

    Adsr filterEnv_;
    Lfo lfo1_;
    ModMatrix matrix_;
    LinearSmoother<float> modWheel_;
    LinearSmoother<float> levelMod_ = startingAt(1.0f);
    bool levelModSnap_ = true;
    double pitchMod_ = 0.0;    // semitones, from the last tick
    int samplesToTick_ = 0;

    // What the oscillators and filter were last set to, to skip redundant work.
    static constexpr double kNotApplied = -1e9;
    double appliedNote_ = kNotApplied;
    double appliedCutoffNote_ = kNotApplied;
    double appliedResonance_ = kNotApplied;

    int note_ = -1;
    std::uint64_t age_ = 0;

    template <std::floating_point T>
    [[nodiscard]] static LinearSmoother<T> startingAt(T value) noexcept
    {
        LinearSmoother<T> s;
        s.setCurrentAndTarget(value);
        return s;
    }
};

} // namespace synth
