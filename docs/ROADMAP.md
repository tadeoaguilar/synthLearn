# synthLab Roadmap

Each step produces:
- a lesson in `docs/lessons/NN-topic.md` (**Concept → Math → CS mapping → Code walkthrough → Exercises**);
- code with tests;
- something you can **hear** or **see**;
- a git tag `step-NN`.

Don't skip ahead: every step uses ideas from the previous ones.

| # | Step | Sound engineering | Computer science | Result |
|---|---|---|---|---|
| 0 | Toolchain + C++ primer | dB vs linear gain | CMake, compile/link, headers, namespaces, templates, concepts, unit tests | Tests pass |
| 1 | Offline sine → WAV | Sampling, Nyquist, amplitude, phase, frequency | Discrete time, float precision, phase accumulator, binary file formats | `sine.wav` + plot |
| 2 | JUCE plugin skeleton | Audio callback, buffer size, latency | Real-time threads, callback model, no-alloc rule | Sine in Ableton; pluginval passes |
| 3 | MIDI + mono voice + smoothing | MIDI note → Hz (12-TET), velocity, clicks | Events, sample-accurate block splitting, atomics, interpolation | Playable mono synth |
| 4 | ADSR envelope | Amplitude contour, exponential curves | Finite state machines | Natural note shapes |
| 5 | Oscillators + PolyBLEP | Harmonics, Fourier series, aliasing | Band-limiting, FFT analysis | Clean saw/square/triangle |
| 6 | Polyphony, sub osc, noise, unison | Chords, beating, detune, stereo | Object pools, voice stealing, data-oriented design | Polyphonic supersaw |
| 7 | Filters (one-pole → ZDF SVF) | Frequency response, resonance, key tracking | Difference equations, IIR, stability, bilinear transform | Subtractive synthesis |
| 8 | Filter env, LFOs, mod matrix | Modulation, vibrato, wobble | Routing graphs, control vs audio rate | Movement |
| 9 | Tempo sync + arpeggiator | Rhythm, swing, gate | Event scheduling, host transport | Arp locked to Ableton |
| 10 | Effects | Saturation, chorus, delay, reverb | Ring buffers, fractional delay, oversampling, feedback matrices | Finished sound |
| 11 | GUI | — | MVC, thread-safe UI ↔ audio | Usable interface |
| 12 | Performance | CPU budget | Profiling, SIMD, cache locality, benchmarks | 16+ voices, low CPU |
| 13 | Presets + state | — | Serialization, versioning | Save/recall in Live sets |

Later ideas: wavetable oscillators, ladder filter, FM, MPE, microtuning.

## Progress checklist
- [x] Step 0: toolchain installed, `ctest` green, lesson 00 read
- [x] Step 1: `SineOscillator`, `WavWriter`, `render_sine`, `tools/plot_wav.py`, lesson 01
- [x] Step 2: `SynthEngine`, JUCE `plugin/` (VST3 + AU + Standalone), no-allocation test, pluginval strictness 10, lesson 02
- [x] Step 3: MIDI parsing, note → Hz, velocity, `LinearSmoother`, `NoteStack`, `MonoVoice` (legato + glide), sample-accurate block splitting, Level/Glide parameters via atomics, lesson 03
- [x] Step 4: `Adsr` (exponential segments, explicit FSM, retrigger from current level, rates not times), `MonoVoice` legato vs retrigger, Attack/Decay/Sustain/Release parameters, `render_adsr`, lesson 04
- [x] Step 5: `Oscillator` (sine, saw, square, triangle; PolyBLEP + PolyBLAMP), `fft` + spectrum/aliasing tests, Waveform and Anti-aliasing parameters, `render_osc`, `tools/plot_spectrum.py`, lesson 05
- [x] Step 6: 16-voice pool in `SynthEngine` (allocation, stealing, mono mode at Voices = 1), `Voice` with unison (detune, equal-power stereo spread, random phases), sub oscillator, white noise (`XorShift32`), stereo output, Voices/Unison/Detune/Spread/mixer parameters, `render_chord`, lesson 06
- [x] Step 7: `OnePole` and `Svf` (TPT / zero-delay feedback, prewarped bilinear transform), multimode `Filter` (LP 12, LP 6, HP 12, BP, notch) with `filterResponse()` theory, per-voice filter with key tracking and cutoff smoothing in semitones, Filter Type/Cutoff/Resonance/Key Track parameters, `render_filter` (sweep, response), `tools/plot_response.py`, lesson 07
- [x] Step 8: filter envelope, `Lfo` (5 shapes; LFO 1 per voice, LFO 2 global), `ModMatrix` (4 free slots; sources: envelope, LFOs, velocity, key, mod wheel; destinations: pitch, cutoff, resonance, level), control-rate ticks every 16 samples, MIDI mod wheel, 21 parameters, `render_mod`, lesson 08
- [ ] Step 9
- [ ] Step 10
- [ ] Step 11
- [ ] Step 12
- [ ] Step 13
