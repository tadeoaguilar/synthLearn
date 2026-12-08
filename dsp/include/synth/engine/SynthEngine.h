#pragma once
// The top-level sound engine: the one object the plugin talks to.
// Lesson: docs/lessons/02-plugin-skeleton.md
//
// In Step 2 it only plays a constant sine tone, but it already has the shape
// it will keep for the whole project:
//
//   host (Ableton) ──► plugin/ (JUCE AudioProcessor) ──► SynthEngine (pure C++)
//
// The plugin translates JUCE types into plain pointers and ints and calls
// processBlock(). Everything that makes sound lives here, so it can be tested
// offline without a DAW and without JUCE.
//
// Real-time contract (docs/ARCHITECTURE.md §2): processBlock() runs on the
// host's audio thread. It must not allocate, lock, do I/O or throw.

#include <synth/oscillators/SineOscillator.h>
#include <synth/util/Decibels.h>

#include <algorithm>

namespace synth {

class SynthEngine
{
public:
    // Output level of the test tone. Quiet on purpose: a constant sine at
    // full scale is unpleasant (and can be harmful) on headphones.
    static constexpr float kLevelDb = -18.0f;
    static constexpr double kFrequencyHz = 440.0;

    // Called by the host before playback, on a non-real-time thread. It may
    // be called again later with a different sample rate or block size.
    void prepare(double sampleRate, int maxBlockSize) noexcept
    {
        osc_.prepare(sampleRate, maxBlockSize);
        osc_.setFrequency(kFrequencyHz);
        reset();
    }

    void reset() noexcept { osc_.reset(); }

    // Fill `numChannels` output buffers of `numSamples` samples each.
    //
    // `channels` is an array of pointers, one per channel: channels[0] is the
    // left channel's samples, channels[1] the right channel's. This is the
    // "non-interleaved" layout used by VST3, AU and JUCE.
    //
    //   float* const* channels
    //   └─┬──┘ └─┬─┘ └─ pointer to the array of channel pointers
    //     │      └─ the channel pointers themselves can't be reseated by us
    //     └─ but the samples they point to are writable
    //
    // numSamples can be anything from 0 up to the maxBlockSize given to
    // prepare(), and it can change from call to call.
    void processBlock(float* const* channels, int numChannels, int numSamples) noexcept
    {
        if (numChannels <= 0 || numSamples <= 0)
            return;

        // Render the (mono) sine once, into the first channel...
        float* first = channels[0];
        osc_.processBlock(first, numSamples);
        for (int i = 0; i < numSamples; ++i)
            first[i] *= gain_;

        // ...then copy it to the others. Same signal on left and right puts
        // the sound in the center of the stereo image.
        for (int ch = 1; ch < numChannels; ++ch)
            std::copy(first, first + numSamples, channels[ch]);
    }

private:
    SineOscillator osc_;
    float gain_ = dbToGain(kLevelDb);
};

} // namespace synth
