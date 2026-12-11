// Modulation demos: four classic sounds that only exist because something moves.
// Lesson: docs/lessons/08-modulation.md
//
// Usage: render_mod [pluck|wobble|vibrato|random] [output.wav]
//   pluck    filter envelope: every note opens bright and closes quickly
//   wobble   LFO 2 -> cutoff: the dubstep "wub"
//   vibrato  LFO 1 -> pitch, brought in by the mod wheel halfway through
//   random   sample & hold LFO 1 -> cutoff, with resonance: "computer" burbling
//   defaults: pluck <name>.wav

#include <synth/engine/SynthEngine.h>
#include <synth/midi/Midi.h>
#include <synth/render/WavWriter.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <span>
#include <string>
#include <vector>

namespace {
constexpr int kSampleRate = 48000;
constexpr int kTotalSamples = kSampleRate * 4;

using synth::MidiEvent;
using synth::ModDestination;
using synth::ModSource;

// One note, from `start` for `length` seconds.
void addNote(std::vector<MidiEvent>& events, int note, double start, double length)
{
    const auto at = [](double seconds) { return static_cast<int>(seconds * kSampleRate); };
    events.push_back({ MidiEvent::Type::NoteOn, note, 0.9f, at(start) });
    events.push_back({ MidiEvent::Type::NoteOff, note, 0.0f, at(start + length) });
}

// Set up a sound and its notes (positions in samples from the start).
bool configure(const std::string& name, synth::SynthEngine& engine, std::vector<MidiEvent>& events)
{
    engine.setWaveform(synth::Waveform::Saw);
    engine.setLevelDb(-15.0f);
    if (name == "pluck")
    {
        engine.setFilterCutoffHz(150.0f);
        engine.setFilterResonance(0.4f);
        engine.setFilterEnvAmount(0.8f);   // +48 semitones: 150 Hz -> 2400 Hz
        engine.setFilterEnvAttackMs(1.0f);
        engine.setFilterEnvDecayMs(250.0f);
        constexpr std::array<int, 8> riff{ 36, 48, 43, 48, 39, 51, 46, 51 };
        for (std::size_t i = 0; i < 16; ++i)
            addNote(events, riff[i % riff.size()], 0.225 * static_cast<double>(i), 0.2);
        return true;
    }
    if (name == "wobble")
    {
        engine.setUnisonVoices(3);
        engine.setSubLevel(0.5f);
        engine.setFilterCutoffHz(400.0f);
        engine.setFilterResonance(0.5f);
        engine.setLfo2RateHz(3.0f);
        engine.setModSlot(0, ModSource::Lfo2, ModDestination::Cutoff, 0.4f);   // +-2 octaves
        addNote(events, 33, 0.0, 3.7);
        return true;
    }
    if (name == "vibrato")
    {
        engine.setWaveform(synth::Waveform::Triangle);
        engine.setLfo1RateHz(5.5f);
        engine.setModSlot(0, ModSource::Lfo1ByWheel, ModDestination::Pitch, 0.05f);   // +-0.6 semitones
        addNote(events, 69, 0.0, 3.7);
        for (int i = 0; i <= 32; ++i)   // the wheel rises from 1.5 s to 2.5 s
        {
            MidiEvent wheel;
            wheel.type = MidiEvent::Type::ModWheel;
            wheel.value = static_cast<float>(i) / 32.0f;
            wheel.sampleOffset = static_cast<int>((1.5 + i / 32.0) * kSampleRate);
            events.push_back(wheel);
        }
        return true;
    }
    if (name == "random")
    {
        engine.setFilterCutoffHz(700.0f);
        engine.setFilterResonance(0.8f);
        engine.setLfo1Shape(synth::LfoShape::SampleHold);
        engine.setLfo1RateHz(8.0f);
        engine.setModSlot(0, ModSource::Lfo1, ModDestination::Cutoff, 0.4f);
        addNote(events, 45, 0.0, 3.7);
        return true;
    }
    return false;
}
} // namespace

int main(int argc, char* argv[])
{
    const std::string name = argc > 1 ? argv[1] : "pluck";
    const std::string path = argc > 2 ? argv[2] : name + ".wav";
    constexpr int blockSize = 512;

    synth::SynthEngine engine;
    engine.prepare(kSampleRate, blockSize);
    std::vector<MidiEvent> events;
    if (!configure(name, engine, events))
    {
        std::fprintf(stderr, "usage: render_mod [pluck|wobble|vibrato|random] [output.wav]\n");
        return 1;
    }
    engine.reset();   // start at these settings, without ramps
    std::stable_sort(events.begin(), events.end(), [](const MidiEvent& a, const MidiEvent& b) {
        return a.sampleOffset < b.sampleOffset;
    });

    synth::WavWriter wav(path, kSampleRate, 2);
    if (!wav.isOpen())
    {
        std::fprintf(stderr, "could not open %s for writing\n", path.c_str());
        return 1;
    }

    std::vector<float> left(blockSize), right(blockSize), interleaved(2 * blockSize);
    std::array<float*, 2> channels{ left.data(), right.data() };
    std::vector<MidiEvent> blockEvents;
    std::size_t next = 0;
    float peak = 0.0f;
    for (int start = 0; start < kTotalSamples; start += blockSize)
    {
        const int n = std::min(blockSize, kTotalSamples - start);
        blockEvents.clear();
        for (; next < events.size() && events[next].sampleOffset < start + n; ++next)
        {
            blockEvents.push_back(events[next]);
            blockEvents.back().sampleOffset -= start;
        }
        engine.processBlock(channels.data(), 2, n, blockEvents);
        for (int i = 0; i < n; ++i)
        {
            const auto k = static_cast<std::size_t>(i);
            interleaved[2 * k] = left[k];
            interleaved[2 * k + 1] = right[k];
            peak = std::max({ peak, std::abs(left[k]), std::abs(right[k]) });
        }
        wav.write(std::span(interleaved.data(), static_cast<std::size_t>(2 * n)));
    }
    std::printf("wrote %s: %s, peak %.2f\n", path.c_str(), name.c_str(), static_cast<double>(peak));
    return 0;
}
