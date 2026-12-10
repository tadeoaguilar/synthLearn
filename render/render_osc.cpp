// Renders one oscillator waveform to a .wav file, with or without PolyBLEP.
// Lesson: docs/lessons/05-oscillators-polyblep.md
//
// Usage: render_osc [sine|saw|square|triangle] [frequencyHz] [blep|naive] [output.wav]
//   defaults: saw 1760 blep osc.wav   (1 second, at -6 dB)
//
// Compare the spectra:
//   render_osc saw 1760 naive naive.wav && python3 tools/plot_spectrum.py naive.wav 1760
//   render_osc saw 1760 blep  blep.wav  && python3 tools/plot_spectrum.py blep.wav 1760

#include <synth/oscillators/Oscillator.h>
#include <synth/render/WavWriter.h>
#include <synth/util/Decibels.h>

#include <cstdio>
#include <exception>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace {
std::optional<synth::Waveform> parseWaveform(const std::string& s)
{
    if (s == "sine") return synth::Waveform::Sine;
    if (s == "saw") return synth::Waveform::Saw;
    if (s == "square") return synth::Waveform::Square;
    if (s == "triangle") return synth::Waveform::Triangle;
    return std::nullopt;
}
} // namespace

int main(int argc, char* argv[])
{
    std::string waveName = "saw";
    double frequency = 1760.0;
    bool antiAliasing = true;
    std::string path = "osc.wav";
    try
    {
        if (argc > 1) waveName = argv[1];
        if (argc > 2) frequency = std::stod(argv[2]);
        if (argc > 3) antiAliasing = std::string(argv[3]) != "naive";
        if (argc > 4) path = argv[4];
    }
    catch (const std::exception&)
    {
        waveName.clear();   // falls through to the usage message
    }
    const auto waveform = parseWaveform(waveName);
    if (!waveform)
    {
        std::fprintf(stderr, "usage: render_osc [sine|saw|square|triangle] [frequencyHz] [blep|naive] [output.wav]\n");
        return 1;
    }

    constexpr int sampleRate = 48000;
    constexpr int blockSize = 512;
    const float gain = synth::dbToGain(-6.0f);

    synth::Oscillator osc;
    osc.prepare(sampleRate, blockSize);
    osc.setWaveform(*waveform);
    osc.setAntiAliasing(antiAliasing);
    osc.setFrequency(frequency);

    synth::WavWriter wav(path, sampleRate, 1);
    if (!wav.isOpen())
    {
        std::fprintf(stderr, "could not open %s for writing\n", path.c_str());
        return 1;
    }

    std::vector<float> block(blockSize);
    for (int done = 0; done < sampleRate; done += blockSize)   // 1 second (rounded up a block)
    {
        osc.processBlock(block.data(), blockSize);
        for (float& v : block)
            v *= gain;
        wav.write(std::span<const float>(block));
    }

    std::printf("wrote %s: %s, %.1f Hz, %s\n", path.c_str(), waveName.c_str(), frequency,
                antiAliasing ? "PolyBLEP" : "naive");
    return 0;
}
