#include "PluginProcessor.h"

#include <algorithm>
#include <cmath>

namespace ParamIDs {
// Stable IDs: hosts store automation and saved sets by these strings.
// Never rename one once a Live set uses it.
inline constexpr const char* level = "level";
inline constexpr const char* glide = "glide";
inline constexpr const char* attack = "attack";
inline constexpr const char* decay = "decay";
inline constexpr const char* sustain = "sustain";
inline constexpr const char* release = "release";
inline constexpr const char* waveform = "waveform";
inline constexpr const char* antiAliasing = "antialias";
inline constexpr const char* polyphony = "polyphony";
inline constexpr const char* unison = "unison";
inline constexpr const char* detune = "detune";
inline constexpr const char* spread = "spread";
inline constexpr const char* oscLevel = "osc_level";
inline constexpr const char* subLevel = "sub_level";
inline constexpr const char* noiseLevel = "noise_level";
inline constexpr const char* filterMode = "filter_mode";
inline constexpr const char* cutoff = "cutoff";
inline constexpr const char* resonance = "resonance";
inline constexpr const char* keyTrack = "key_track";
inline constexpr const char* filterEnvAmount = "fenv_amount";
inline constexpr const char* filterEnvAttack = "fenv_attack";
inline constexpr const char* filterEnvDecay = "fenv_decay";
inline constexpr const char* filterEnvSustain = "fenv_sustain";
inline constexpr const char* filterEnvRelease = "fenv_release";
inline constexpr const char* lfo1Rate = "lfo1_rate";
inline constexpr const char* lfo1Shape = "lfo1_shape";
inline constexpr const char* lfo2Rate = "lfo2_rate";
inline constexpr const char* lfo2Shape = "lfo2_shape";

// The mod slots are numbered: "mod1_source", "mod1_dest", "mod1_amount", "mod2_...".
// Builds a string (allocates): only for setup code, never the audio thread.
static juce::String modSlot(int index, const char* field)
{
    return "mod" + juce::String(index + 1) + "_" + field;
}
} // namespace ParamIDs

juce::AudioProcessorValueTreeState::ParameterLayout SynthLabProcessor::createParameterLayout()
{
    using namespace juce;

    // Glide: 0-2000 ms, skewed so the middle of the knob is 200 ms. Short
    // times matter more musically, so they get more of the knob's travel.
    NormalisableRange<float> glideRange(0.0f, 2000.0f);
    glideRange.setSkewForCentre(200.0f);

    // Envelope times span 1000x (a 1 ms click to a 10 s swell), so they get
    // the same treatment: skewed so the knob's middle is a musical time.
    // Below synth::Adsr::kMinTimeMs (1 ms) the engine clamps, so 0 is safe.
    NormalisableRange<float> attackDecayRange(0.0f, 5000.0f);
    attackDecayRange.setSkewForCentre(200.0f);
    NormalisableRange<float> releaseRange(0.0f, 10000.0f);
    releaseRange.setSkewForCentre(400.0f);

    // A truly logarithmic knob: every octave gets the same travel, as the ear
    // hears pitch, cutoff and rhythm. value = low * (high / low)^x for knob
    // position x in 0-1. The three lambdas tell JUCE how to map both ways and
    // how to snap to a legal value.
    const auto logRange = [](float low, float high) {
        return NormalisableRange<float>(
            low, high,
            [](float start, float end, float x) { return start * std::pow(end / start, x); },
            [](float start, float end, float hz) { return std::log(hz / start) / std::log(end / start); },
            [](float start, float end, float hz) { return std::clamp(hz, start, end); });
    };
    const auto cutoffRange = logRange(20.0f, 20000.0f);
    const auto lfoRange = logRange(static_cast<float>(synth::Lfo::kMinRateHz),
                                   static_cast<float>(synth::Lfo::kMaxRateHz));

    using Adsr = synth::Adsr;
    const auto ms = AudioParameterFloatAttributes().withLabel("ms");
    const NormalisableRange<float> percentRange(0.0f, 100.0f, 0.1f);
    const auto percent = AudioParameterFloatAttributes().withLabel("%");

    // Version hint 2: these parameters were added in Step 4, after level and
    // glide (version 1). AU hosts use the hint to keep the order of
    // existing parameters stable when new ones appear.
    AudioProcessorValueTreeState::ParameterLayout layout{
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::level, 1 }, "Level",
            NormalisableRange<float>(-60.0f, 0.0f, 0.1f),
            synth::SynthEngine::kDefaultLevelDb,
            AudioParameterFloatAttributes().withLabel("dB")),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::glide, 1 }, "Glide",
            glideRange, 0.0f, ms),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::attack, 2 }, "Attack",
            attackDecayRange, static_cast<float>(Adsr::kDefaultAttackMs), ms),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::decay, 2 }, "Decay",
            attackDecayRange, static_cast<float>(Adsr::kDefaultDecayMs), ms),
        // Sustain is a level, shown as 0-100 %; the engine takes 0-1.
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::sustain, 2 }, "Sustain",
            NormalisableRange<float>(0.0f, 100.0f, 0.1f),
            static_cast<float>(Adsr::kDefaultSustain * 100.0),
            AudioParameterFloatAttributes().withLabel("%")),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::release, 2 }, "Release",
            releaseRange, static_cast<float>(Adsr::kDefaultReleaseMs), ms),

        // Step 5 (version hint 3). A choice parameter is an index into this
        // list, in the same order as synth::Waveform. Append new waveforms at
        // the end: saved sets store the index.
        std::make_unique<AudioParameterChoice>(
            ParameterID{ ParamIDs::waveform, 3 }, "Waveform",
            StringArray{ "Sine", "Saw", "Square", "Triangle" },
            static_cast<int>(synth::Oscillator::kDefaultWaveform)),
        // A learning switch: turn PolyBLEP off to *hear* aliasing.
        std::make_unique<AudioParameterBool>(
            ParameterID{ ParamIDs::antiAliasing, 3 }, "Anti-aliasing", true),

        // Step 6 (version hint 4): voices, unison and the mixer.
        // AudioParameterInt: whole numbers only; the host shows a stepped control.
        std::make_unique<AudioParameterInt>(
            ParameterID{ ParamIDs::polyphony, 4 }, "Voices",
            1, synth::SynthEngine::kMaxVoices, synth::SynthEngine::kDefaultPolyphony),
        std::make_unique<AudioParameterInt>(
            ParameterID{ ParamIDs::unison, 4 }, "Unison", 1, synth::Voice::kMaxUnison, 1),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::detune, 4 }, "Detune",
            NormalisableRange<float>(0.0f, 100.0f, 0.1f),
            static_cast<float>(synth::Voice::kDefaultDetuneCents),
            AudioParameterFloatAttributes().withLabel("ct")),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::spread, 4 }, "Stereo Spread",
            percentRange, static_cast<float>(synth::Voice::kDefaultSpread * 100.0), percent),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::oscLevel, 4 }, "Osc Level", percentRange, 100.0f, percent),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::subLevel, 4 }, "Sub Level", percentRange, 0.0f, percent),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::noiseLevel, 4 }, "Noise Level", percentRange, 0.0f, percent),

        // Step 7 (version hint 5): the filter. The menu order is synth::FilterMode.
        std::make_unique<AudioParameterChoice>(
            ParameterID{ ParamIDs::filterMode, 5 }, "Filter Type",
            StringArray{ "Low-pass 12 dB", "Low-pass 6 dB", "High-pass 12 dB", "Band-pass", "Notch" },
            static_cast<int>(synth::Filter::kDefaultMode)),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::cutoff, 5 }, "Cutoff", cutoffRange,
            static_cast<float>(synth::Filter::kDefaultCutoffHz),
            AudioParameterFloatAttributes().withLabel("Hz")),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::resonance, 5 }, "Resonance", percentRange,
            static_cast<float>(synth::Filter::kDefaultResonance * 100.0), percent),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::keyTrack, 5 }, "Key Track", percentRange, 0.0f, percent),
    };

    // Step 8 (version hint 6): modulation. Amounts are bipolar: negative
    // values turn the modulation upside down. The menus are in the order of
    // synth::LfoShape, ModSource and ModDestination.
    const NormalisableRange<float> amountRange(-100.0f, 100.0f, 0.1f);
    const auto hertz = AudioParameterFloatAttributes().withLabel("Hz");
    const StringArray shapes{ "Sine", "Triangle", "Saw", "Square", "Sample & Hold" };
    const StringArray sources{ "None", "Filter Env", "LFO 1", "LFO 2", "Velocity", "Key",
                               "Mod Wheel", "LFO 1 x Mod Wheel" };
    const StringArray destinations{ "None", "Pitch", "Cutoff", "Resonance", "Level" };
    jassert(sources.size() == static_cast<int>(synth::kNumModSources));
    jassert(destinations.size() == static_cast<int>(synth::kNumModDestinations));

    using Voice = synth::Voice;
    layout.add(
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::filterEnvAmount, 6 }, "Filter Env Amount", amountRange, 0.0f, percent),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::filterEnvAttack, 6 }, "Filter Attack",
            attackDecayRange, static_cast<float>(Voice::kDefaultFilterEnvAttackMs), ms),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::filterEnvDecay, 6 }, "Filter Decay",
            attackDecayRange, static_cast<float>(Voice::kDefaultFilterEnvDecayMs), ms),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::filterEnvSustain, 6 }, "Filter Sustain",
            percentRange, static_cast<float>(Voice::kDefaultFilterEnvSustain * 100.0), percent),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::filterEnvRelease, 6 }, "Filter Release",
            releaseRange, static_cast<float>(Voice::kDefaultFilterEnvReleaseMs), ms),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::lfo1Rate, 6 }, "LFO 1 Rate",
            lfoRange, static_cast<float>(synth::Lfo::kDefaultRateHz), hertz),
        std::make_unique<AudioParameterChoice>(
            ParameterID{ ParamIDs::lfo1Shape, 6 }, "LFO 1 Shape", shapes, 0),
        std::make_unique<AudioParameterFloat>(
            ParameterID{ ParamIDs::lfo2Rate, 6 }, "LFO 2 Rate",
            lfoRange, static_cast<float>(synth::Lfo::kDefaultRateHz), hertz),
        std::make_unique<AudioParameterChoice>(
            ParameterID{ ParamIDs::lfo2Shape, 6 }, "LFO 2 Shape", shapes, 0));

    for (int i = 0; i < synth::SynthEngine::kNumUserModSlots; ++i)
    {
        const String name = "Mod " + String(i + 1) + " ";
        layout.add(
            std::make_unique<AudioParameterChoice>(
                ParameterID{ ParamIDs::modSlot(i, "source"), 6 }, name + "Source", sources, 0),
            std::make_unique<AudioParameterChoice>(
                ParameterID{ ParamIDs::modSlot(i, "dest"), 6 }, name + "Destination", destinations, 0),
            std::make_unique<AudioParameterFloat>(
                ParameterID{ ParamIDs::modSlot(i, "amount"), 6 }, name + "Amount", amountRange, 0.0f, percent));
    }
    return layout;
}

SynthLabProcessor::SynthLabProcessor()
    // An instrument has no audio input bus and one stereo output bus.
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      parameters_(*this, nullptr, "PARAMETERS", createParameterLayout())
{
    levelDb_ = parameters_.getRawParameterValue(ParamIDs::level);
    glideMs_ = parameters_.getRawParameterValue(ParamIDs::glide);
    attackMs_ = parameters_.getRawParameterValue(ParamIDs::attack);
    decayMs_ = parameters_.getRawParameterValue(ParamIDs::decay);
    sustainPercent_ = parameters_.getRawParameterValue(ParamIDs::sustain);
    releaseMs_ = parameters_.getRawParameterValue(ParamIDs::release);
    waveform_ = parameters_.getRawParameterValue(ParamIDs::waveform);
    antiAliasing_ = parameters_.getRawParameterValue(ParamIDs::antiAliasing);
    polyphony_ = parameters_.getRawParameterValue(ParamIDs::polyphony);
    unison_ = parameters_.getRawParameterValue(ParamIDs::unison);
    detuneCents_ = parameters_.getRawParameterValue(ParamIDs::detune);
    spreadPercent_ = parameters_.getRawParameterValue(ParamIDs::spread);
    oscLevelPercent_ = parameters_.getRawParameterValue(ParamIDs::oscLevel);
    subLevelPercent_ = parameters_.getRawParameterValue(ParamIDs::subLevel);
    noiseLevelPercent_ = parameters_.getRawParameterValue(ParamIDs::noiseLevel);
    filterMode_ = parameters_.getRawParameterValue(ParamIDs::filterMode);
    cutoffHz_ = parameters_.getRawParameterValue(ParamIDs::cutoff);
    resonancePercent_ = parameters_.getRawParameterValue(ParamIDs::resonance);
    keyTrackPercent_ = parameters_.getRawParameterValue(ParamIDs::keyTrack);
    filterEnvAmountPercent_ = parameters_.getRawParameterValue(ParamIDs::filterEnvAmount);
    filterEnvAttackMs_ = parameters_.getRawParameterValue(ParamIDs::filterEnvAttack);
    filterEnvDecayMs_ = parameters_.getRawParameterValue(ParamIDs::filterEnvDecay);
    filterEnvSustainPercent_ = parameters_.getRawParameterValue(ParamIDs::filterEnvSustain);
    filterEnvReleaseMs_ = parameters_.getRawParameterValue(ParamIDs::filterEnvRelease);
    lfo1RateHz_ = parameters_.getRawParameterValue(ParamIDs::lfo1Rate);
    lfo1Shape_ = parameters_.getRawParameterValue(ParamIDs::lfo1Shape);
    lfo2RateHz_ = parameters_.getRawParameterValue(ParamIDs::lfo2Rate);
    lfo2Shape_ = parameters_.getRawParameterValue(ParamIDs::lfo2Shape);
    for (const auto* p : { levelDb_, glideMs_, attackMs_, decayMs_, sustainPercent_, releaseMs_,
                           waveform_, antiAliasing_, polyphony_, unison_, detuneCents_,
                           spreadPercent_, oscLevelPercent_, subLevelPercent_, noiseLevelPercent_,
                           filterMode_, cutoffHz_, resonancePercent_, keyTrackPercent_,
                           filterEnvAmountPercent_, filterEnvAttackMs_, filterEnvDecayMs_,
                           filterEnvSustainPercent_, filterEnvReleaseMs_,
                           lfo1RateHz_, lfo1Shape_, lfo2RateHz_, lfo2Shape_ })
    {
        jassert(p != nullptr);   // a typo in an ID would give nullptr
        juce::ignoreUnused(p);   // jassert compiles to nothing in Release
    }

    for (int i = 0; i < synth::SynthEngine::kNumUserModSlots; ++i)
    {
        auto& slot = modSlots_[static_cast<std::size_t>(i)];
        slot.source = parameters_.getRawParameterValue(ParamIDs::modSlot(i, "source"));
        slot.destination = parameters_.getRawParameterValue(ParamIDs::modSlot(i, "dest"));
        slot.amountPercent = parameters_.getRawParameterValue(ParamIDs::modSlot(i, "amount"));
        jassert(slot.source != nullptr && slot.destination != nullptr && slot.amountPercent != nullptr);
    }

    events_.reserve(kMaxEventsPerBlock);   // the one allocation for MIDI, up front
}

void SynthLabProcessor::prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock)
{
    // Not the audio thread: allocation and logging are allowed here.
    DBG("prepareToPlay: " << sampleRate << " Hz, up to "
        << maximumExpectedSamplesPerBlock << " samples per block");

    engine_.prepare(sampleRate, maximumExpectedSamplesPerBlock);
    pushParametersToEngine();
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

    // 1. Parameters: one atomic load each (see pushParametersToEngine).
    pushParametersToEngine();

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

void SynthLabProcessor::pushParametersToEngine() noexcept
{
    // Called from processBlock() (audio thread) and prepareToPlay(). relaxed is enough: each value is
    // independent, we only need to see *a* complete, recent float. The engine
    // setters do real work (exp, log) only when a value changed.
    constexpr auto relaxed = std::memory_order_relaxed;
    engine_.setLevelDb(levelDb_->load(relaxed));
    engine_.setGlideMs(glideMs_->load(relaxed));
    engine_.setAttackMs(attackMs_->load(relaxed));
    engine_.setDecayMs(decayMs_->load(relaxed));
    engine_.setSustainLevel(sustainPercent_->load(relaxed) * 0.01f);
    engine_.setReleaseMs(releaseMs_->load(relaxed));

    // Choice and bool parameters are stored as floats too: the index
    // (0, 1, 2, 3) and 0 or 1. Round rather than truncate, to be safe
    // against a value like 2.9999.
    const int waveIndex = std::clamp(static_cast<int>(std::lround(waveform_->load(relaxed))), 0, 3);
    engine_.setWaveform(static_cast<synth::Waveform>(waveIndex));
    engine_.setAntiAliasing(antiAliasing_->load(relaxed) >= 0.5f);

    engine_.setPolyphony(static_cast<int>(std::lround(polyphony_->load(relaxed))));
    engine_.setUnisonVoices(static_cast<int>(std::lround(unison_->load(relaxed))));
    engine_.setUnisonDetuneCents(detuneCents_->load(relaxed));
    engine_.setStereoSpread(spreadPercent_->load(relaxed) * 0.01f);
    engine_.setOscLevel(oscLevelPercent_->load(relaxed) * 0.01f);
    engine_.setSubLevel(subLevelPercent_->load(relaxed) * 0.01f);
    engine_.setNoiseLevel(noiseLevelPercent_->load(relaxed) * 0.01f);

    const int modeIndex = std::clamp(static_cast<int>(std::lround(filterMode_->load(relaxed))), 0, 4);
    engine_.setFilterMode(static_cast<synth::FilterMode>(modeIndex));
    engine_.setFilterCutoffHz(cutoffHz_->load(relaxed));
    engine_.setFilterResonance(resonancePercent_->load(relaxed) * 0.01f);
    engine_.setFilterKeyTrack(keyTrackPercent_->load(relaxed) * 0.01f);

    engine_.setFilterEnvAmount(filterEnvAmountPercent_->load(relaxed) * 0.01f);
    engine_.setFilterEnvAttackMs(filterEnvAttackMs_->load(relaxed));
    engine_.setFilterEnvDecayMs(filterEnvDecayMs_->load(relaxed));
    engine_.setFilterEnvSustainLevel(filterEnvSustainPercent_->load(relaxed) * 0.01f);
    engine_.setFilterEnvReleaseMs(filterEnvReleaseMs_->load(relaxed));

    // A menu index stored as a float -> an int in [0, count).
    const auto choice = [](const std::atomic<float>* p, int count) {
        return std::clamp(static_cast<int>(std::lround(p->load(relaxed))), 0, count - 1);
    };
    engine_.setLfo1RateHz(lfo1RateHz_->load(relaxed));
    engine_.setLfo1Shape(static_cast<synth::LfoShape>(choice(lfo1Shape_, 5)));
    engine_.setLfo2RateHz(lfo2RateHz_->load(relaxed));
    engine_.setLfo2Shape(static_cast<synth::LfoShape>(choice(lfo2Shape_, 5)));
    for (int i = 0; i < synth::SynthEngine::kNumUserModSlots; ++i)
    {
        const auto& slot = modSlots_[static_cast<std::size_t>(i)];
        engine_.setModSlot(
            i,
            static_cast<synth::ModSource>(choice(slot.source, static_cast<int>(synth::kNumModSources))),
            static_cast<synth::ModDestination>(choice(slot.destination, static_cast<int>(synth::kNumModDestinations))),
            slot.amountPercent->load(relaxed) * 0.01f);
    }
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
