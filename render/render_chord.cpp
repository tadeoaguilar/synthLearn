// Renders a chord through the polyphonic engine to a stereo .wav file.
// Lesson: docs/lessons/06-polyphony-unison.md
//
// Usage: render_chord [unison 1-7] [detuneCents] [output.wav]
//   defaults: 7 25 chord.wav: a supersaw Cmaj7 chord, held 2 s, 1 s release.
//
// Try `render_chord 1 0 plain.wav` against the default and listen to both
// (afplay chord.wav): the unison version is wide, thick and shimmering.

#include <synth/engine/SynthEngine.h>
#include <synth/midi/Midi.h>
#include <synth/render/WavWriter.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <span>
#include <string>
#include <vector>

int main(int argc, char* argv[])
{
    int unison = 7;
    float detune = 25.0f;
    std::string path = "chord.wav";
    try
    {
        if (argc > 1) unison = std::stoi(argv[1]);
        if (argc > 2) detune = std::stof(argv[2]);
        if (argc > 3) path = argv[3];
    }
    catch (const std::exception&)
    {
        std::fprintf(stderr, "usage: render_chord [unison 1-7] [detuneCents] [output.wav]\n");
        return 1;
    }

    constexpr int sampleRate = 48000;
    constexpr int blockSize = 512;
    constexpr int totalSamples = sampleRate * 3;
    constexpr int noteOffAt = sampleRate * 2;
    constexpr std::array<int, 4> chord{ 48, 52, 55, 59 };   // C3 E3 G3 B3: Cmaj7

    synth::SynthEngine engine;
    engine.prepare(sampleRate, blockSize);
    engine.setWaveform(synth::Waveform::Saw);
    engine.setUnisonVoices(unison);
    engine.setUnisonDetuneCents(detune);
    engine.setStereoSpread(1.0f);
    engine.setSubLevel(0.3f);
    engine.setAttackMs(30.0f);
    engine.setReleaseMs(1000.0f);
    engine.setLevelDb(-15.0f);   // four voices add up: leave headroom
    engine.reset();

    synth::WavWriter wav(path, sampleRate, 2);
    if (!wav.isOpen())
    {
        std::fprintf(stderr, "could not open %s for writing\n", path.c_str());
        return 1;
    }

    std::vector<float> left(blockSize), right(blockSize), interleaved(2 * blockSize);
    std::array<float*, 2> channels{ left.data(), right.data() };
    float peak = 0.0f;
    for (int start = 0; start < totalSamples; start += blockSize)
    {
        const int n = std::min(blockSize, totalSamples - start);
        std::vector<synth::MidiEvent> events;
        for (int note : chord)
        {
            if (start == 0)
                events.push_back({ synth::MidiEvent::Type::NoteOn, note, 0.8f, 0 });
            if (noteOffAt >= start && noteOffAt < start + n)
                events.push_back({ synth::MidiEvent::Type::NoteOff, note, 0.0f, noteOffAt - start });
        }
        engine.processBlock(channels.data(), 2, n, events);

        // WAV stores stereo interleaved: L R L R ...
        for (int i = 0; i < n; ++i)
        {
            const auto k = static_cast<std::size_t>(i);
            interleaved[2 * k] = left[k];
            interleaved[2 * k + 1] = right[k];
            peak = std::max({ peak, std::abs(left[k]), std::abs(right[k]) });
        }
        wav.write(std::span(interleaved.data(), static_cast<std::size_t>(2 * n)));
    }

    std::printf("wrote %s: Cmaj7, unison %d, detune %.1f cents, peak %.2f\n",
                path.c_str(), unison, static_cast<double>(detune), static_cast<double>(peak));
    return 0;
}
