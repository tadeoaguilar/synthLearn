# synthLab Architecture

synthLab is a polyphonic subtractive synthesizer plugin (VST3, for Ableton Live) written in **C++20 + JUCE 8**. It is also a learning vehicle: every architectural choice here is taught in a lesson under [lessons/](lessons/).

## 1. The core idea: a pure DSP engine plus a thin plugin shell

```
synthLab/
├── CMakeLists.txt     top-level build; fetches dependencies (Catch2, JUCE)
├── dsp/               PURE C++20 sound engine. No JUCE. No OS calls. No allocation in process().
│   └── include/synth/ engine/  midi/  util/  analysis/  oscillators/  envelopes/  filters/  mod/  voice/  fx/
├── render/            offline only: WavWriter + render programs (file I/O, never on the audio thread)
├── plugin/            JUCE wrapper: AudioProcessor → synth::SynthEngine; later parameters and GUI
├── tests/             Catch2 unit tests and offline renders of dsp/
├── bench/             (Step 12) micro-benchmarks
├── tools/             Python helpers: plot waveforms and spectra of rendered WAVs
└── docs/              this file, ROADMAP.md, lessons/
```

**Why split?** The `dsp/` library can be tested, benchmarked and plotted *offline*: deterministic, fast, no DAW needed. The `plugin/` layer only translates between the host (Ableton) and the engine: parameters in, MIDI in, audio out. Vital and Surge are built the same way, and it means the framework could be swapped later without touching the sound.

Dependency direction is one-way: `plugin → dsp`, `render → dsp`, `tests → dsp, render`. **`dsp/` must never include JUCE.**

## 2. The real-time contract

The host calls our `processBlock()` on a high-priority audio thread every few milliseconds (for example 128 samples at 48 kHz = 2.67 ms). If we miss the deadline, the user hears a click or dropout. Therefore, **on the audio thread:**

| Forbidden | Why | Instead |
|---|---|---|
| `new` / `delete`, `std::vector::push_back`, `std::string` building | The allocator may take a lock or call the OS: unbounded time | Allocate everything in `prepare()` |
| `std::mutex`, waiting on other threads | Priority inversion: the GUI thread can stall audio | `std::atomic`, lock-free FIFOs |
| File/console I/O, logging | Syscalls, unbounded time | Push to a FIFO and log from another thread |
| Exceptions | Unwinding cost, may allocate | Validate in `prepare()`; `noexcept` process functions |
| Denormal floats | Tiny numbers make the CPU run 10-100× slower | `juce::ScopedNoDenormals` / flush-to-zero |

### Module interface pattern
Every DSP module follows the same shape:

```cpp
class Module {
public:
    void prepare(double sampleRate, int maxBlockSize); // the ONLY place that may allocate
    void reset() noexcept;                             // clear internal state (e.g. on transport stop)
    float process(float in) noexcept;                  // per sample, or:
    void processBlock(float* buffer, int numSamples) noexcept;
};
```

## 3. Signal flow

```
MIDI in ─► Arpeggiator ─► VoiceAllocator (fixed pool, e.g. 16 voices, with stealing)
                                 │
            ┌──────────── per Voice ──────────────────────────────────┐
            │ Osc A ┐                                                 │
            │ Osc B ├─► Mixer ─► Filter (ZDF SVF / Ladder) ─► VCA ────┼─► Σ all voices
            │ Sub   │               ▲ cutoff, resonance    ▲ gain     │
            │ Noise ┘               │                      │          │
            │        Filter Env, Voice LFO, Mod Matrix     Amp Env    │
            └─────────────────────────────────────────────────────────┘
Σ voices ─► FX: Drive ─► Chorus ─► Delay ─► Reverb ─► Output gain ─► Host
Global: host tempo/transport (AudioPlayHead), global LFOs, parameter smoothing
```

- **Voice**: one sounding note. Owns its oscillators, filter, envelopes and per-voice LFO state. Voices live in a fixed-size array (an *object pool*), so nothing is allocated on note-on.
- **Modulation**: a matrix of `source × destination × depth`. Sources: envelopes, LFOs, velocity, key, mod wheel. Destinations: pitch, cutoff, resonance, levels, pulse width and so on. Slow sources may run at *control rate* (once every N samples) to save CPU. Pitch and cutoff targets are smoothed or run at audio rate.
- **Effects** run once on the summed signal, not per voice.

## 4. Key technical choices

| Area | Choice | Reason | Step |
|---|---|---|---|
| Phase | `double` phase accumulator | No drift over long notes | 1 |
| Oscillators | Naive, then **PolyBLEP**; later mipmapped wavetables | Removes aliasing cheaply | 5 |
| Envelopes | Exponential-segment ADSR, explicit state machine | Analog feel, sample-accurate | 4 |
| Filter | **TPT / zero-delay-feedback SVF** (Zavalishin, Simper); ladder later | Stable under fast modulation, matches analog response | 7 |
| Parameters | `AudioProcessorValueTreeState` + per-sample smoothing | Automation in Ableton, no zipper noise | 3 |
| Timing | Split each block at MIDI event positions | Sample-accurate notes and arpeggiator | 3, 9 |
| Tempo | Host `AudioPlayHead` (BPM, PPQ position) | LFO and arpeggiator lock to Ableton | 9 |
| Nonlinearity | 2-4× oversampling around drive | Saturation creates harmonics above Nyquist | 10 |
| Delay lines | Ring buffers with fractional (interpolated) reads | Chorus, delay, reverb | 10 |
| Speed | Data-oriented voice layout, then SIMD across voices | High polyphony at low CPU | 12 |
| Sample type | `float` audio path, `double` where precision accumulates | Speed vs accuracy | all |

## 5. Quality gates
1. **Unit tests** (Catch2) for every DSP module: frequency accuracy, envelope timings, filter magnitude response vs theory, aliasing in dB.
2. **Offline renders**: write WAVs, plot them with `tools/`, and from later steps compare against stored golden renders.
3. **pluginval** (strictness ≥ 5): automated host-compliance testing of the VST3.
4. **Ableton Live**: a manual listening test at the end of each step.
5. **Benchmarks** (Step 12+): CPU cost per voice, tracked over time.
