// Filter demos: hear a cutoff sweep, or see a frequency response.
// Lesson: docs/lessons/07-filters.md
//
// Usage:
//   render_filter sweep    [type] [resonance%]            [output.wav]
//       A held C2 saw while the cutoff sweeps 60 Hz -> 12 kHz -> 60 Hz (6 s).
//       defaults: lp12 70 sweep.wav
//   render_filter response [type] [cutoffHz] [resonance%] [output.csv]
//       The filter's measured response (FFT of its impulse response) next to
//       the theory, as CSV. Plot it: python3 tools/plot_response.py response.csv
//       defaults: lp12 1000 50 response.csv
//
//   type: lp12 lp6 hp12 bp notch

#include <synth/analysis/Fft.h>
#include <synth/engine/SynthEngine.h>
#include <synth/filters/Filter.h>
#include <synth/midi/Midi.h>
#include <synth/render/WavWriter.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdio>
#include <exception>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace {

constexpr int kSampleRate = 48000;

std::optional<synth::FilterMode> parseType(const std::string& name)
{
    if (name == "lp12") return synth::FilterMode::LowPass12;
    if (name == "lp6") return synth::FilterMode::LowPass6;
    if (name == "hp12") return synth::FilterMode::HighPass12;
    if (name == "bp") return synth::FilterMode::BandPass;
    if (name == "notch") return synth::FilterMode::Notch;
    return std::nullopt;
}

int usage()
{
    std::fprintf(stderr,
                 "usage: render_filter sweep    [lp12|lp6|hp12|bp|notch] [resonance%%] [out.wav]\n"
                 "       render_filter response [lp12|lp6|hp12|bp|notch] [cutoffHz] [resonance%%] [out.csv]\n");
    return 1;
}

int sweep(synth::FilterMode mode, float resonancePercent, const std::string& path)
{
    constexpr int blockSize = 512;
    constexpr int sweepSamples = kSampleRate * 6;
    constexpr int totalSamples = sweepSamples + kSampleRate / 2;   // + the release

    synth::SynthEngine engine;
    engine.prepare(kSampleRate, blockSize);
    engine.setWaveform(synth::Waveform::Saw);   // all harmonics: the most to filter
    engine.setUnisonVoices(3);
    engine.setUnisonDetuneCents(12.0f);
    engine.setFilterMode(mode);
    engine.setFilterResonance(resonancePercent * 0.01f);
    engine.setFilterCutoffHz(60.0f);
    engine.setReleaseMs(300.0f);
    engine.setLevelDb(-18.0f);   // resonance boosts: leave headroom
    engine.reset();

    synth::WavWriter wav(path, kSampleRate, 2);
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

        // Like a host automating the Cutoff knob: a new value once per block
        // (the voice smooths in between). Up and down on a log scale: a
        // triangle from 0 to 1 and back, mapped to 60 Hz * 200^x.
        const double t = std::min(1.0, static_cast<double>(start) / sweepSamples);
        const double x = 1.0 - std::abs(2.0 * t - 1.0);
        engine.setFilterCutoffHz(static_cast<float>(60.0 * std::pow(200.0, x)));

        std::vector<synth::MidiEvent> events;
        if (start == 0)
            events.push_back({ synth::MidiEvent::Type::NoteOn, 36, 0.9f, 0 });   // C2
        if (sweepSamples >= start && sweepSamples < start + n)
            events.push_back({ synth::MidiEvent::Type::NoteOff, 36, 0.0f, sweepSamples - start });
        engine.processBlock(channels.data(), 2, n, events);

        for (int i = 0; i < n; ++i)
        {
            const auto k = static_cast<std::size_t>(i);
            interleaved[2 * k] = left[k];
            interleaved[2 * k + 1] = right[k];
            peak = std::max({ peak, std::abs(left[k]), std::abs(right[k]) });
        }
        wav.write(std::span(interleaved.data(), static_cast<std::size_t>(2 * n)));
    }
    std::printf("wrote %s: cutoff sweep 60 Hz - 12 kHz, resonance %.0f%%, peak %.2f\n",
                path.c_str(), static_cast<double>(resonancePercent), static_cast<double>(peak));
    return 0;
}

int response(synth::FilterMode mode, const std::string& typeName, double cutoffHz,
             double resonancePercent, const std::string& path)
{
    synth::Filter filter;
    filter.prepare(kSampleRate, 512);
    filter.setMode(mode);
    filter.setCutoffAndResonance(cutoffHz, resonancePercent * 0.01);

    // The impulse response: what comes out for 1, 0, 0, 0, ... Its FFT is the
    // frequency response (lesson §2.3). 8192 samples: long enough for even a
    // resonant filter's ringing to die out.
    constexpr std::size_t n = 8192;
    std::vector<std::complex<double>> h(n);
    for (std::size_t i = 0; i < n; ++i)
        h[i] = filter.process(i == 0 ? 1.0f : 0.0f);
    (void)synth::fft(h);

    std::ofstream csv(path);
    if (!csv)
    {
        std::fprintf(stderr, "could not open %s for writing\n", path.c_str());
        return 1;
    }
    const auto db = [](std::complex<double> z) { return 20.0 * std::log10(std::abs(z) + 1e-12); };
    csv << "# " << typeName << " cutoff " << filter.getCutoffHz() << " Hz, resonance "
        << resonancePercent << " %, Q " << filter.getQ() << ", " << kSampleRate << " Hz\n";
    csv << "hz,measured_db,theory_db\n";
    for (std::size_t k = 1; k < n / 2; ++k)
    {
        const double hz = static_cast<double>(k) * kSampleRate / static_cast<double>(n);
        csv << hz << ',' << db(h[k]) << ',' << db(filter.response(hz)) << '\n';
    }
    std::printf("wrote %s: %s, cutoff %.0f Hz, Q %.2f, gain at the cutoff %+.1f dB\n", path.c_str(),
                typeName.c_str(), filter.getCutoffHz(), filter.getQ(),
                db(filter.response(filter.getCutoffHz())));
    return 0;
}

} // namespace

int main(int argc, char* argv[])
{
    if (argc < 2)
        return usage();
    const std::string command = argv[1];
    const std::string typeName = argc > 2 ? argv[2] : "lp12";
    const auto mode = parseType(typeName);
    if (!mode)
        return usage();

    try
    {
        if (command == "sweep")
        {
            const float resonance = argc > 3 ? std::stof(argv[3]) : 70.0f;
            return sweep(*mode, resonance, argc > 4 ? argv[4] : "sweep.wav");
        }
        if (command == "response")
        {
            const double cutoff = argc > 3 ? std::stod(argv[3]) : 1000.0;
            const double resonance = argc > 4 ? std::stod(argv[4]) : 50.0;
            return response(*mode, typeName, cutoff, resonance, argc > 5 ? argv[5] : "response.csv");
        }
    }
    catch (const std::exception&)
    {
        return usage();
    }
    return usage();
}
