#pragma once
// The plugin's AudioProcessor: what the host (Ableton) loads and calls.
// Lesson: docs/lessons/02-plugin-skeleton.md
//
// This class is deliberately thin. It translates between JUCE's types and our
// engine (synth::SynthEngine), which does all the sound work and knows
// nothing about JUCE.

#include <juce_audio_processors/juce_audio_processors.h>

#include <synth/engine/SynthEngine.h>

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

    // --- State save/restore: Step 13 ---------------------------------------
    void getStateInformation(juce::MemoryBlock&) override {}
    void setStateInformation(const void*, int) override {}

private:
    synth::SynthEngine engine_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SynthLabProcessor)
};
