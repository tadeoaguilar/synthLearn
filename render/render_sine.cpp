// Renders a sine wave to a .wav file.
// Lesson: docs/lessons/01-sine-to-wav.md
//
// Usage: render_sine [frequencyHz] [seconds] [output.wav]
//   defaults: 440 Hz, 2 seconds, sine.wav (in the current directory)

#include <synth/oscillators/SineOscillator.h>
#include <synth/render/WavWriter.h>
#include <synth/util/Decibels.h>

#include <algorithm>
#include <cstdio>
#include <exception>
#include <span>
#include <string>
#include <vector>

int main(int argc, char* argv[])
{
    // Offline code: exceptions and allocation are fine here (not the audio thread).
    double frequency = 440.0;
    double seconds   = 2.0;
    std::string path = "sine.wav";
    try
    {
        if (argc > 1) frequency = std::stod(argv[1]);
        if (argc > 2) seconds   = std::stod(argv[2]);
        if (argc > 3) path      = argv[3];
    }
    catch (const std::exception&)
    {
        std::fprintf(stderr, "usage: render_sine [frequencyHz] [seconds] [output.wav]\n");
        return 1;
    }

    constexpr int sampleRate = 48000;
    constexpr int blockSize  = 512;          // render in blocks, like a plugin host does
    const float gain = synth::dbToGain(-6.0f); // leave headroom: peak at about 0.5

    synth::SineOscillator osc;
    osc.prepare(sampleRate, blockSize);
    osc.setFrequency(frequency);

    synth::WavWriter wav(path, sampleRate, 1);
    if (!wav.isOpen())
    {
        std::fprintf(stderr, "could not open %s for writing\n", path.c_str());
        return 1;
    }

    std::vector<float> block(blockSize);     // allocated once, before the loop
    auto remaining = static_cast<long long>(seconds * sampleRate);
    while (remaining > 0)
    {
        const int n = static_cast<int>(std::min<long long>(remaining, blockSize));
        osc.processBlock(block.data(), n);
        for (int i = 0; i < n; ++i)
            block[static_cast<std::size_t>(i)] *= gain;
        wav.write(std::span(block.data(), static_cast<std::size_t>(n)));
        remaining -= n;
    }

    std::printf("wrote %s: %.1f Hz, %.2f s, %d Hz sample rate\n",
                path.c_str(), frequency, seconds, sampleRate);
    return 0;
}   // `wav` goes out of scope here: its destructor patches the header and closes the file
