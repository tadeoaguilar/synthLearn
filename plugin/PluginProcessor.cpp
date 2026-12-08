#include "PluginProcessor.h"

SynthLabProcessor::SynthLabProcessor()
    // An instrument has no audio input bus and one stereo output bus.
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true))
{
}

void SynthLabProcessor::prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock)
{
    // Not the audio thread: allocation and logging are allowed here.
    // DBG prints in Debug builds only (Xcode console / stderr of the host).
    DBG("prepareToPlay: " << sampleRate << " Hz, up to "
        << maximumExpectedSamplesPerBlock << " samples per block");

    engine_.prepare(sampleRate, maximumExpectedSamplesPerBlock);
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

void SynthLabProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& /*midi*/)
{
    // ---- REAL-TIME AUDIO THREAD: no new/delete, locks, I/O or exceptions ----

    // Tiny "denormal" floats make some CPUs 10-100x slower; this flushes them
    // to zero for the duration of the call (RAII: restored at the closing }).
    juce::ScopedNoDenormals noDenormals;

    // The MIDI buffer is ignored until Step 3, so the tone plays all the time.
    engine_.processBlock(buffer.getArrayOfWritePointers(),
                         buffer.getNumChannels(),
                         buffer.getNumSamples());
}

juce::AudioProcessorEditor* SynthLabProcessor::createEditor()
{
    // A blank auto-generated editor until we build a real GUI in Step 11.
    return new juce::GenericAudioProcessorEditor(*this);
}

// The factory function. The plugin binary is a shared library; the JUCE
// format wrapper (VST3/AU) calls this to create an instance each time you
// drop the plugin on a track. The host owns and deletes the object.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SynthLabProcessor();
}
