#pragma once
// The plugin's AudioProcessor: what the host (Ableton) loads and calls.
// Lessons: docs/lessons/02-plugin-skeleton.md, docs/lessons/03-midi-mono-voice.md,
//          docs/lessons/04-adsr-envelope.md, docs/lessons/05-oscillators-polyblep.md,
//          docs/lessons/06-polyphony-unison.md, docs/lessons/07-filters.md,
//          docs/lessons/08-modulation.md
//
// This class is deliberately thin. It translates between JUCE's types and our
// engine (synth::SynthEngine), which does all the sound work and knows
// nothing about JUCE.

#include <juce_audio_processors/juce_audio_processors.h>

#include <synth/engine/SynthEngine.h>
#include <synth/midi/Midi.h>

#include <array>
#include <atomic>
#include <vector>

class SynthLabProcessor final : public juce::AudioProcessor
{
public:
    SynthLabProcessor();

    // --- Lifecycle (called by the host on a non-real-time thread) ----------
    void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;

    // --- The audio callback (called on the real-time audio thread) ---------
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;

    // --- Editor (GUI) ------------------------------------------------------
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    // --- Identity and capabilities ------------------------------------------
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    // --- Programs (factory presets): unused, but the host asks --------------
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    // --- State save/restore (minimal now; presets and versioning in Step 13)
    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void pushParametersToEngine() noexcept;   // atomics -> engine setters

    // Upper bound on MIDI events per block. Real blocks carry a handful;
    // anything beyond this is dropped rather than allocating on the audio thread.
    static constexpr std::size_t kMaxEventsPerBlock = 1024;

    juce::AudioProcessorValueTreeState parameters_;

    // Owned by parameters_. The host/GUI thread writes them, the audio
    // thread reads them: std::atomic makes that safe without a lock.
    std::atomic<float>* levelDb_ = nullptr;
    std::atomic<float>* glideMs_ = nullptr;
    std::atomic<float>* attackMs_ = nullptr;
    std::atomic<float>* decayMs_ = nullptr;
    std::atomic<float>* sustainPercent_ = nullptr;
    std::atomic<float>* releaseMs_ = nullptr;
    std::atomic<float>* waveform_ = nullptr;       // choice index, as a float
    std::atomic<float>* antiAliasing_ = nullptr;   // 0 or 1
    std::atomic<float>* polyphony_ = nullptr;      // whole numbers, as floats
    std::atomic<float>* unison_ = nullptr;
    std::atomic<float>* detuneCents_ = nullptr;
    std::atomic<float>* spreadPercent_ = nullptr;
    std::atomic<float>* oscLevelPercent_ = nullptr;
    std::atomic<float>* subLevelPercent_ = nullptr;
    std::atomic<float>* noiseLevelPercent_ = nullptr;
    std::atomic<float>* filterMode_ = nullptr;     // choice index, as a float
    std::atomic<float>* cutoffHz_ = nullptr;
    std::atomic<float>* resonancePercent_ = nullptr;
    std::atomic<float>* keyTrackPercent_ = nullptr;
    std::atomic<float>* filterEnvAmountPercent_ = nullptr;
    std::atomic<float>* filterEnvAttackMs_ = nullptr;
    std::atomic<float>* filterEnvDecayMs_ = nullptr;
    std::atomic<float>* filterEnvSustainPercent_ = nullptr;
    std::atomic<float>* filterEnvReleaseMs_ = nullptr;
    std::atomic<float>* lfo1RateHz_ = nullptr;
    std::atomic<float>* lfo1Shape_ = nullptr;
    std::atomic<float>* lfo2RateHz_ = nullptr;
    std::atomic<float>* lfo2Shape_ = nullptr;

    struct ModSlotParams   // one row of the mod matrix
    {
        std::atomic<float>* source = nullptr;
        std::atomic<float>* destination = nullptr;
        std::atomic<float>* amountPercent = nullptr;
    };
    std::array<ModSlotParams, static_cast<std::size_t>(synth::SynthEngine::kNumUserModSlots)> modSlots_{};

    std::vector<synth::MidiEvent> events_;   // capacity reserved in the constructor
    synth::SynthEngine engine_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SynthLabProcessor)
};
