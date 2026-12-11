#pragma once
// The top-level sound engine: the one object the plugin talks to.
// Lessons: docs/lessons/02-plugin-skeleton.md, docs/lessons/03-midi-mono-voice.md,
//          docs/lessons/04-adsr-envelope.md, docs/lessons/05-oscillators-polyblep.md,
//          docs/lessons/06-polyphony-unison.md, docs/lessons/07-filters.md,
//          docs/lessons/08-modulation.md
//
//   host (Ableton) ──► plugin/ (JUCE AudioProcessor) ──► SynthEngine (pure C++)
//
// Step 6: polyphonic. A fixed pool of kMaxVoices voices (an *object pool*:
// allocated once, inside the engine, never on note on). Each note on picks a
// voice (chooseVoice); when all are busy, one is *stolen*. With polyphony 1
// the engine is the Step 3 mono synth: last-note priority, legato, glide.
//
// MIDI events arrive with a sample offset inside the block; processBlock()
// renders up to each event, applies it, and continues ("block splitting",
// Lesson 03), so every note starts on its exact sample.
//
// Real-time contract (docs/ARCHITECTURE.md §2): processBlock() runs on the
// host's audio thread. It must not allocate, lock, do I/O or throw. Only
// prepare() allocates (the stereo scratch buffers).

#include <synth/midi/Midi.h>
#include <synth/util/Decibels.h>
#include <synth/util/ExactlyEqual.h>
#include <synth/util/LinearSmoother.h>
#include <synth/voice/NoteStack.h>
#include <synth/voice/Voice.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace synth {

class SynthEngine
{
public:
    static constexpr float kDefaultLevelDb = -12.0f;
    static constexpr double kLevelSmoothingMs = 20.0;
    static constexpr int kMaxVoices = 16;
    static constexpr int kDefaultPolyphony = 8;

    // Called by the host before playback, on a non-real-time thread. It may
    // be called again later with a different sample rate or block size.
    void prepare(double sampleRate, int maxBlockSize)
    {
        for (std::size_t i = 0; i < voices_.size(); ++i)
        {
            voices_[i].setSeed(static_cast<std::uint32_t>(0x5EED0000u + i));
            voices_[i].prepare(sampleRate, maxBlockSize);
        }
        lfo2_.prepare(sampleRate);
        level_.prepare(sampleRate, kLevelSmoothingMs);
        // The only allocation: room to mix one block in stereo.
        const auto size = static_cast<std::size_t>(std::max(maxBlockSize, 1));
        scratchLeft_.assign(size, 0.0f);
        scratchRight_.assign(size, 0.0f);
        reset();
    }

    // Silence everything immediately (transport jump, plugin re-activation).
    void reset() noexcept
    {
        for (auto& v : voices_)
            v.reset();
        lfo2_.reset();
        heldNotes_.clear();
        noteCounter_ = 0;
        level_.setCurrentAndTarget(dbToGain(levelDb_));
    }

    // --- Parameters: call once per block, before processBlock() -----------
    void setLevelDb(float db) noexcept
    {
        if (exactlyEqual(db, levelDb_))
            return;   // skip the pow() when nothing changed (the usual case)
        levelDb_ = db;
        level_.setTarget(dbToGain(db));
    }

    // How many voices may sound at once (1-16). 1 = mono: last-note priority,
    // legato and glide. Lowering it releases the voices above the new limit.
    void setPolyphony(int voices) noexcept
    {
        voices = std::clamp(voices, 1, kMaxVoices);
        if (voices == polyphony_)
            return;
        for (std::size_t i = static_cast<std::size_t>(voices); i < voices_.size(); ++i)
            voices_[i].release();
        polyphony_ = voices;
    }

    void setGlideMs(float ms) noexcept { forEachVoice([=](Voice& v) { v.setGlideMs(ms); }); }

    // Oscillators.
    void setWaveform(Waveform w) noexcept { forEachVoice([=](Voice& v) { v.setWaveform(w); }); }
    void setAntiAliasing(bool on) noexcept { forEachVoice([=](Voice& v) { v.setAntiAliasing(on); }); }

    void setUnisonVoices(int count) noexcept { unison_ = count; updateUnison(); }
    void setUnisonDetuneCents(float cents) noexcept { detuneCents_ = cents; updateUnison(); }
    void setStereoSpread(float spread) noexcept { spread_ = spread; updateUnison(); }

    // Mixer, 0-1.
    void setOscLevel(float level) noexcept { forEachVoice([=](Voice& v) { v.setOscLevel(level); }); }
    void setSubLevel(float level) noexcept { forEachVoice([=](Voice& v) { v.setSubLevel(level); }); }
    void setNoiseLevel(float level) noexcept { forEachVoice([=](Voice& v) { v.setNoiseLevel(level); }); }

    // Filter (one per voice). Cutoff in Hz; resonance and key tracking 0-1.
    void setFilterMode(FilterMode mode) noexcept { forEachVoice([=](Voice& v) { v.setFilterMode(mode); }); }
    void setFilterCutoffHz(float hz) noexcept { forEachVoice([=](Voice& v) { v.setFilterCutoffHz(hz); }); }
    void setFilterResonance(float r) noexcept { forEachVoice([=](Voice& v) { v.setFilterResonance(r); }); }
    void setFilterKeyTrack(float amount) noexcept { forEachVoice([=](Voice& v) { v.setFilterKeyTrack(amount); }); }

    // Envelope. Times in ms; sustain is a level from 0 to 1.
    void setAttackMs(float ms) noexcept { forEachVoice([=](Voice& v) { v.setAttackMs(ms); }); }
    void setDecayMs(float ms) noexcept { forEachVoice([=](Voice& v) { v.setDecayMs(ms); }); }
    void setSustainLevel(float level) noexcept { forEachVoice([=](Voice& v) { v.setSustainLevel(level); }); }
    void setReleaseMs(float ms) noexcept { forEachVoice([=](Voice& v) { v.setReleaseMs(ms); }); }

    // Modulation. Filter envelope: like the amplitude envelope; its amount
    // (-1 to 1, 1 = five octaves up) is the matrix's built-in slot 0.
    void setFilterEnvAttackMs(float ms) noexcept { forEachVoice([=](Voice& v) { v.setFilterEnvAttackMs(ms); }); }
    void setFilterEnvDecayMs(float ms) noexcept { forEachVoice([=](Voice& v) { v.setFilterEnvDecayMs(ms); }); }
    void setFilterEnvSustainLevel(float s) noexcept { forEachVoice([=](Voice& v) { v.setFilterEnvSustainLevel(s); }); }
    void setFilterEnvReleaseMs(float ms) noexcept { forEachVoice([=](Voice& v) { v.setFilterEnvReleaseMs(ms); }); }
    void setFilterEnvAmount(float amount) noexcept
    {
        forEachVoice([=](Voice& v) { v.setModSlot(0, ModSource::FilterEnv, ModDestination::Cutoff, amount); });
    }

    // LFO 1: one per voice, restarting with each note. LFO 2: one for the
    // whole synth, always running, so all voices move together.
    void setLfo1RateHz(float hz) noexcept { forEachVoice([=](Voice& v) { v.setLfo1RateHz(hz); }); }
    void setLfo1Shape(LfoShape shape) noexcept { forEachVoice([=](Voice& v) { v.setLfo1Shape(shape); }); }
    void setLfo2RateHz(float hz) noexcept { lfo2_.setRateHz(hz); }
    void setLfo2Shape(LfoShape shape) noexcept { lfo2_.setShape(shape); }

    // The free routes, slot 0 to kNumUserModSlots - 1. amount: -1 to 1.
    static constexpr int kNumUserModSlots = ModMatrix::kNumSlots - 1;
    void setModSlot(int slot, ModSource source, ModDestination destination, float amount) noexcept
    {
        forEachVoice([=](Voice& v) { v.setModSlot(slot + 1, source, destination, amount); });
    }

    // --- Audio ---------------------------------------------------------------
    // channels: one pointer per output channel (non-interleaved), see Lesson 02.
    //           2 channels: left, right. 1 channel: the mono mix (L + R) / 2.
    //           Channels beyond 2 are silenced.
    // events:   MIDI for this block, sorted by sampleOffset in [0, numSamples).
    void processBlock(float* const* channels, int numChannels, int numSamples,
                      std::span<const MidiEvent> events = {}) noexcept
    {
        // No early return for numSamples == 0: hosts can deliver MIDI in an
        // empty block, and a note-on there must still be applied.
        if (numChannels <= 0 || numSamples < 0)
            return;

        int pos = 0;
        for (const MidiEvent& ev : events)
        {
            // Clamp: a misbehaving host could send offsets outside the
            // block or out of order. Never index outside the buffer.
            const int eventPos = std::clamp(ev.sampleOffset, pos, numSamples);
            render(channels, numChannels, pos, eventPos - pos);   // audio *before* the event
            handleEvent(ev);                                       // the event, exactly here
            pos = eventPos;
        }
        render(channels, numChannels, pos, numSamples - pos);     // the rest of the block
    }

    // --- Inspection (tests, and later the GUI) ------------------------------------
    [[nodiscard]] const Voice& voice(int index) const noexcept
    {
        return voices_[static_cast<std::size_t>(index)];
    }
    [[nodiscard]] int activeVoiceCount() const noexcept
    {
        return static_cast<int>(std::count_if(voices_.begin(), voices_.end(),
                                              [](const Voice& v) { return v.isActive(); }));
    }
    [[nodiscard]] int getPolyphony() const noexcept { return polyphony_; }

private:
    template <typename F>
    void forEachVoice(F&& f) noexcept
    {
        for (auto& v : voices_)
            f(v);
    }

    void updateUnison() noexcept
    {
        forEachVoice([this](Voice& v) { v.setUnison(unison_, detuneCents_, spread_); });
    }

    // Mix the active voices into the scratch buffers, apply the level, and
    // write channels[..][start, start + count). In chunks, in case a host
    // sends a block bigger than it announced in prepare().
    void render(float* const* channels, int numChannels, int start, int count) noexcept
    {
        const int chunk = static_cast<int>(scratchLeft_.size());
        if (chunk == 0)
            return;   // not prepared

        while (count > 0)
        {
            const int n = std::min(count, chunk);
            float* left = scratchLeft_.data();
            float* right = scratchRight_.data();
            std::fill_n(left, n, 0.0f);
            std::fill_n(right, n, 0.0f);

            // Voice by voice, a whole chunk at a time: each voice's state stays
            // hot in registers and cache, and silent voices cost nothing.
            for (auto& v : voices_)
                if (v.isActive())
                    v.renderAdd(left, right, n, lfo2_);
            lfo2_.advance(n);   // only now: every voice read the same stretch of it

            for (int i = 0; i < n; ++i)
            {
                const float g = level_.getNextValue();
                left[i] *= g;
                right[i] *= g;
            }

            if (numChannels == 1)
            {
                for (int i = 0; i < n; ++i)
                    channels[0][start + i] = 0.5f * (left[i] + right[i]);
            }
            else
            {
                std::copy(left, left + n, channels[0] + start);
                std::copy(right, right + n, channels[1] + start);
                for (int ch = 2; ch < numChannels; ++ch)
                    std::fill_n(channels[ch] + start, n, 0.0f);
            }
            start += n;
            count -= n;
        }
    }

    void handleEvent(const MidiEvent& ev) noexcept
    {
        switch (ev.type)
        {
        case MidiEvent::Type::NoteOn:
            heldNotes_.push(ev.note);
            if (polyphony_ == 1)
                monoNoteOn(ev.note, ev.velocity);
            else
                voices_[chooseVoice(ev.note)].start(ev.note, ev.velocity, ++noteCounter_);
            break;

        case MidiEvent::Type::NoteOff:
            if (polyphony_ == 1)
            {
                monoNoteOff(ev.note);
            }
            else
            {
                heldNotes_.remove(ev.note);
                for (auto& v : voices_)
                    if (v.isGateOn() && v.getNote() == ev.note)
                        v.release();
            }
            break;

        case MidiEvent::Type::AllNotesOff:
            // CC 123 means "release every note", not "cut" (Lesson 04).
            heldNotes_.clear();
            for (auto& v : voices_)
                v.release();
            break;

        case MidiEvent::Type::ModWheel:
            forEachVoice([&](Voice& v) { v.setModWheel(ev.value); });
            break;
        }
    }

    // --- Poly: which voice plays a new note? -------------------------------------
    // In order of preference, among the first polyphony_ voices:
    //   1. one already playing this note: retrigger it (two voices on the same
    //      pitch would only sound like one louder, phasey note);
    //   2. a free (idle) voice;
    //   3. steal the quietest voice that is releasing (its key is already up);
    //   4. steal the oldest voice whose key is still held.
    std::size_t chooseVoice(int note) const noexcept
    {
        const auto limit = static_cast<std::size_t>(polyphony_);

        for (std::size_t i = 0; i < limit; ++i)
            if (voices_[i].isActive() && voices_[i].getNote() == note)
                return i;

        for (std::size_t i = 0; i < limit; ++i)
            if (!voices_[i].isActive())
                return i;

        std::size_t best = limit;
        float quietest = 2.0f;
        for (std::size_t i = 0; i < limit; ++i)
            if (!voices_[i].isGateOn() && voices_[i].getEnvelopeLevel() < quietest)
            {
                quietest = voices_[i].getEnvelopeLevel();
                best = i;
            }
        if (best < limit)
            return best;

        best = 0;
        for (std::size_t i = 1; i < limit; ++i)
            if (voices_[i].getAge() < voices_[best].getAge())
                best = i;
        return best;
    }

    // --- Mono: one voice, last-note priority (Lesson 03) --------------------------
    void monoNoteOn(int note, float velocity) noexcept
    {
        Voice& v = voices_[0];
        if (v.isGateOn())
            v.legato(note, velocity);            // a key is still held: glide
        else
            v.start(note, velocity, ++noteCounter_);
    }

    void monoNoteOff(int note) noexcept
    {
        const bool wasTop = !heldNotes_.empty() && heldNotes_.top() == note;
        if (!heldNotes_.remove(note))
            return;                              // wasn't held: ignore
        if (heldNotes_.empty())
            voices_[0].release();                // last key up: release
        else if (wasTop)
            voices_[0].glideTo(heldNotes_.top()); // fall back to the previous key
    }

    std::array<Voice, kMaxVoices> voices_{};
    NoteStack heldNotes_;
    std::uint64_t noteCounter_ = 0;
    int polyphony_ = kDefaultPolyphony;

    int unison_ = 1;
    float detuneCents_ = static_cast<float>(Voice::kDefaultDetuneCents);
    float spread_ = static_cast<float>(Voice::kDefaultSpread);

    Lfo lfo2_;

    LinearSmoother<float> level_;
    float levelDb_ = kDefaultLevelDb;

    std::vector<float> scratchLeft_;
    std::vector<float> scratchRight_;
};

} // namespace synth
