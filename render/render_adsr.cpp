// Renders one note through the synth engine to show its ADSR envelope.
// Lesson: docs/lessons/04-adsr-envelope.md
//
// Usage: render_adsr [attackMs decayMs sustain(0-1) releaseMs] [output.wav]
//   defaults: 50 200 0.4 400 adsr.wav
//
// The note (A3, 220 Hz) is held for 600 ms, then released; the file is
// 1.2 s long. Plot it with:  python3 tools/plot_wav.py adsr.wav 1200

#include <synth/engine/SynthEngine.h>
#include <synth/midi/Midi.h>
#include <synth/render/WavWriter.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <exception>
#include <span>
#include <string>
#include <vector>

int main(int argc, char* argv[])
{
    // Offline code: exceptions and allocation are fine here.
    float attackMs = 50.0f, decayMs = 200.0f, sustain = 0.4f, releaseMs = 400.0f;
    std::string path = "adsr.wav";
    try
    {
        if (argc > 4)
        {
            attackMs  = std::stof(argv[1]);
            decayMs   = std::stof(argv[2]);
            sustain   = std::stof(argv[3]);
            releaseMs = std::stof(argv[4]);
        }
        if (argc == 2) path = argv[1];
        if (argc > 5)  path = argv[5];
    }
    catch (const std::exception&)
    {
        std::fprintf(stderr, "usage: render_adsr [attackMs decayMs sustain releaseMs] [output.wav]\n");
        return 1;
    }

    constexpr int sampleRate = 48000;
    constexpr int blockSize  = 512;
    constexpr int totalSamples = sampleRate * 12 / 10;   // 1.2 s
    constexpr int noteOffAt    = sampleRate * 6 / 10;    // 600 ms

    synth::SynthEngine engine;
    engine.prepare(sampleRate, blockSize);
    engine.setLevelDb(0.0f);   // full scale, so the plot's ±1 is the envelope's 0-1
    engine.setAttackMs(attackMs);
    engine.setDecayMs(decayMs);
    engine.setSustainLevel(sustain);
    engine.setReleaseMs(releaseMs);
    engine.reset();            // apply the level without its ramp

    synth::WavWriter wav(path, sampleRate, 1);
    if (!wav.isOpen())
    {
        std::fprintf(stderr, "could not open %s for writing\n", path.c_str());
        return 1;
    }

    std::vector<float> block(blockSize);
    std::array<float*, 1> channels{ block.data() };
    for (int start = 0; start < totalSamples; start += blockSize)
    {
        const int n = std::min(blockSize, totalSamples - start);

        // Hand each block the events that fall inside it, with offsets
        // relative to the block, exactly as a host does.
        std::vector<synth::MidiEvent> events;
        if (start == 0)
            events.push_back({ synth::MidiEvent::Type::NoteOn, 57, 1.0f, 0 });
        if (noteOffAt >= start && noteOffAt < start + n)
            events.push_back({ synth::MidiEvent::Type::NoteOff, 57, 0.0f, noteOffAt - start });

        engine.processBlock(channels.data(), 1, n, events);
        wav.write(std::span(block.data(), static_cast<std::size_t>(n)));
    }

    std::printf("wrote %s: A %.0f ms, D %.0f ms, S %.2f, R %.0f ms; note off at 600 ms\n",
                path.c_str(), static_cast<double>(attackMs), static_cast<double>(decayMs),
                static_cast<double>(sustain), static_cast<double>(releaseMs));
    return 0;
}
