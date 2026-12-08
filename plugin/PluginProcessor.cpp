#include "PluginProcessor.h"

namespace ParamIDs {
// Stable IDs: hosts store automation and saved sets by these strings.
// Never rename one once a Live set uses it.
inline constexpr const char* level = "level";
inline constexpr const char* glide = "glide";
} // namespace ParamIDs

juce::AudioProcessorValueTreeState::ParameterLayout SynthLabProcessor::createParameterLayout()
{
    using namespace juce;

    // Glide: 0-2000 ms, skewed so the middle of the knob is 200 ms. Short
    // times matter more musically, so they get more of the knob's travel.
    NormalisableRange<float> glideRange(0.0f, 2000.0f);
    glideRange.setSkewForCentre(200.0f);

    return {
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::level, 1 }, "Level",
            NormalisableRange<float>(-60.0f, 0.0f, 0.1f),
            synth::SynthEngine::kDefaultLevelDb,
            AudioParameterFloatAttributes().withLabel("dB")),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::glide, 1 }, "Glide",
            glideRange, 0.0f,
            AudioParameterFloatAttributes().withLabel("ms")),
    };
}

SynthLabProcessor::SynthLabProcessor()
    // An instrument has no audio input bus and one stereo output bus.
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      parameters_(*this, nullptr, "PARAMETERS", createParameterLayout())
{
    levelDb_ = parameters_.getRawParameterValue(ParamIDs::level);
    glideMs_ = parameters_.getRawParameterValue(ParamIDs::glide);
    jassert(levelDb_ != nullptr && glideMs_ != nullptr);

    events_.reserve(kMaxEventsPerBlock);   // the one allocation for MIDI, up front
}

void SynthLabProcessor::prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock)
{
    // Not the audio thread: allocation and logging are allowed here.
    DBG("prepareToPlay: " << sampleRate << " Hz, up to "
        << maximumExpectedSamplesPerBlock << " samples per block");

    engine_.prepare(sampleRate, maximumExpectedSamplesPerBlock);
    engine_.setLevelDb(levelDb_->load());
    engine_.setGlideMs(glideMs_->load());
    engine_.reset();   // start at the current level, without a ramp from the old one
}

void SynthLabProcessor::releaseResources()
{
    // Playback stopped; we'd free big buffers here. Nothing to free yet.
}

bool SynthLabProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    // The host proposes channel layouts; we accept mono or stereo output.
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
}

void SynthLabProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    // ---- REAL-TIME AUDIO THREAD: no new/delete, locks, I/O or exceptions ----
    juce::ScopedNoDenormals noDenormals;

    // 1. Parameters: one atomic load each. relaxed is enough: each value is
    //    independent, we only need to see *a* complete, recent float.
    engine_.setLevelDb(levelDb_->load(std::memory_order_relaxed));
    engine_.setGlideMs(glideMs_->load(std::memory_order_relaxed));

    // 2. MIDI: translate JUCE's buffer into our plain event list.
    //    clear() keeps the capacity, and we never push past it, so no allocation.
    events_.clear();
    for (const auto metadata : midi)
    {
        if (events_.size() == events_.capacity())
            break;
        if (const auto ev = synth::parseMidi(metadata.data, metadata.numBytes,
                                             metadata.samplePosition))
            events_.push_back(*ev);
    }

    // 3. Audio.
    engine_.processBlock(buffer.getArrayOfWritePointers(),
                         buffer.getNumChannels(),
                         buffer.getNumSamples(),
                         events_);
}

juce::AudioProcessorEditor* SynthLabProcessor::createEditor()
{
    // One slider per parameter, auto-generated. A real GUI comes in Step 11.
    return new juce::GenericAudioProcessorEditor(*this);
}

void SynthLabProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    // Message thread. Serialize every parameter value as XML into the blob
    // that the host stores inside the Live set.
    if (const auto xml = parameters_.copyState().createXml())
        copyXmlToBinary(*xml, destData);
}

void SynthLabProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    if (const auto xml = getXmlFromBinary(data, sizeInBytes))
        if (xml->hasTagName(parameters_.state.getType()))
            parameters_.replaceState(juce::ValueTree::fromXml(*xml));
}

// The factory function. The plugin binary is a shared library; the JUCE
// format wrapper (VST3/AU) calls this to create an instance each time you
// drop the plugin on a track. The host owns and deletes the object.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SynthLabProcessor();
}
