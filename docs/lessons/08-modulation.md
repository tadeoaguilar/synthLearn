# Lesson 08: Modulation: Filter Envelope, LFOs and the Mod Matrix

**Goal:** make the sound *move*. Give each note a second envelope that opens and closes the filter, add two slow oscillators (LFOs), and connect any source to any destination through a small **modulation matrix**. Do it at **control rate**, so constant movement costs almost nothing. Understand every line of:
- `dsp/include/synth/mod/Lfo.h`: a low-frequency oscillator whose value is a pure function of time
- `dsp/include/synth/mod/ModMatrix.h`: source × amount → destination, in five slots
- `dsp/include/synth/voice/Voice.h`: the filter envelope, LFO 1 and the control tick
- `dsp/include/synth/engine/SynthEngine.h`: the shared LFO 2 and the mod wheel
- `plugin/PluginProcessor.*`: 21 new parameters, 12 of them generated in a loop
- `render/render_mod.cpp`: pluck, wobble, vibrato, random

---

## 1. Concept

### 1.1 Modulation

Hold a note on the Step 7 synth and, after the attack, nothing changes. Real instruments never do that: a plucked string starts bright and gets darker, a singer's pitch wavers. **Modulation** is one signal controlling a *parameter* of another:

```
source  ──×amount──►  destination
(moves)               (pitch, cutoff, resonance, level)
```

You've already built one: the ADSR modulates the level. Step 8 generalizes the idea.

### 1.2 The filter envelope

A second ADSR per voice, added to the cutoff. With a low Cutoff and a positive **Filter Env Amount**, every note opens bright and closes as the envelope decays. This is *the* subtractive synth sound: plucks, basses, brass.

| Sound | Filter Attack | Filter Decay | Filter Sustain | Amount |
|---|---|---|---|---|
| Pluck, bass | 1 ms | 100-300 ms | 0 % | +50-80 % |
| Brass | 50-100 ms | 300 ms | 60 % | +40 % |
| Slow pad | 1-3 s | 2 s | 70 % | +30 % |
| Reverse, "sucking in" | 1 ms | 400 ms | 0 % | negative |

It's separate from the amplitude envelope, so the tone and the loudness can follow different curves.

### 1.3 LFOs

A **low-frequency oscillator** runs too slowly to be heard (here 0.01-30 Hz). You hear what it *moves*:

| LFO → destination | Name | Typical setting |
|---|---|---|
| Pitch | **Vibrato** | sine, 5-6 Hz, 1-5 % |
| Level | **Tremolo** | sine or triangle, 4-8 Hz |
| Cutoff | **Wobble**, auto-wah | 0.1-8 Hz, 20-50 % |
| Anything, **sample & hold** | "Computer" burbling | 5-10 Hz |

**Sample & hold** picks a new random level each cycle and holds it.

Our two LFOs differ in who owns them:
- **LFO 1** is **per voice** and restarts with each note. Every note gets the same movement from its start, and the notes of a chord played unevenly drift independently.
- **LFO 2** is **global** and never restarts. All voices move together, so a chord wobbles as one.

### 1.4 The mod wheel

The wheel left of a keyboard sends MIDI controller 1, with 128 positions. Its classic job isn't to bend anything by itself but to *bring in* vibrato. That's a product of two sources, so it has its own menu entry: **LFO 1 x Mod Wheel**.

### 1.5 The matrix

Hard-wiring "an LFO 1 to Pitch knob, an LFO 1 to Cutoff knob, ..." needs sources × destinations knobs. A **mod matrix** gives you a few rows instead, each with a source, a destination and an amount. Rows with the same destination add up.

| Parameter | Range | Default |
|---|---|---|
| Filter Env Amount | −100 to +100 % (100 % = 5 octaves) | 0 % |
| Filter Attack / Decay / Sustain / Release | as the amplitude ADSR | 5 ms / 300 ms / 0 % / 100 ms |
| LFO 1 Rate, LFO 2 Rate | 0.01-30 Hz, logarithmic | 5 Hz |
| LFO 1 Shape, LFO 2 Shape | Sine, Triangle, Saw, Square, Sample & Hold | Sine |
| Mod 1-4 Source | None, Filter Env, LFO 1, LFO 2, Velocity, Key, Mod Wheel, LFO 1 x Mod Wheel | None |
| Mod 1-4 Destination | None, Pitch, Cutoff, Resonance, Level | None |
| Mod 1-4 Amount | −100 to +100 % | 0 % |

With the defaults nothing is modulated, so older Live sets sound the same.

## 2. Math

### 2.1 Unipolar and bipolar

Envelopes, velocity and the wheel are **unipolar** (0 to 1): they push one way from the knob's setting. LFOs and Key are **bipolar** (−1 to 1): they swing around it. So vibrato stays centred on the note.

### 2.2 What 100 % means

| Destination | Effect of source = 1, amount = 100 % | Handy values |
|---|---|---|
| Pitch | +12 semitones | 1 % = 12 cents |
| Cutoff | +60 semitones (5 octaves, ×32) | 20 % = 1 octave |
| Resonance | + the whole knob (clamped to 0-100 %) | |
| Level | gain = 1 + modulation, clamped to 0-2 | 100 % LFO: silence to +6 dB |

Pitch and cutoff are modulated **in semitones**, so a swing covers the same musical distance up and down. In Hz, ±220 Hz around 440 would be −12 semitones but only +7.

```
note   = glide + 12 · Σ(source · amount)
cutoff = knob + keyTrack · (note − 60) + 60 · Σ(source · amount)      (in note numbers)
```

Key is (note − 60)/60, so **Key → Cutoff at 100 % is exactly full key tracking** (Lesson 07): 60 · (note − 60)/60 = note − 60.

### 2.3 Control rate

In Lesson 07, a moving cutoff nearly doubled the CPU cost, because `exp2` and `tan` ran for every sample. But an LFO at 5 Hz barely moves in 1/48000 s. So we split time in two:

```
audio rate     every sample             oscillators, filter, envelopes, level
control rate   every 16 samples         matrix, pitch → Hz, cutoff → coefficients
               (3000/s at 48 kHz)
```

That's the sampling theorem again: 3000 Hz is plenty for signals up to 30 Hz. The fastest source is a 1 ms envelope attack, which still gets 3 ticks.

Measured (Release, 16 voices × 7 saws, sub, noise; % of one core):

| Tick every | Nothing moving | Cutoff knob moving | LFOs on cutoff, pitch, level |
|---|---|---|---|
| 1 sample | 7.4 | 9.6 | 11.3 |
| **16 samples** | **4.1** | **4.2** | **4.6** |
| 64 samples | 4.0 | 4.3 | 4.3 |

Step 7 took 8.0 % with a moving cutoff. Going past 16 gains nearly nothing, because by then the audio-rate work dominates (**Amdahl's law**). It does cost accuracy: on a fast resonant pluck with vibrato, the output differs from the every-sample version by −42 dB at 16 samples and −30 dB at 64.

### 2.4 Steps and clicks

Control rate turns a smooth curve into a staircase. Does that click?
- **Pitch:** no. The phase accumulator keeps running, and only its speed changes.
- **Cutoff:** hardly. The filter's state carries on, and the steps are small.
- **Level:** yes. A step in gain is a step in the waveform (Lesson 03). And a *square* LFO jumps from −1 to 1 at any tick rate. So the level modulation goes through a 5 ms `LinearSmoother` at audio rate. The test "a square LFO on the level doesn't click" checks the largest jump.

## 3. CS mapping

| Audio idea | CS idea |
|---|---|
| Mod matrix | A **bipartite weighted graph** (sources → destinations), stored as an **edge list**: five slots instead of an 8 × 5 matrix that's nearly all zeros (a **sparse matrix**) |
| Evaluating it | A sparse matrix-vector product: `out = M · sources` |
| No "LFO 1 → LFO 1 Rate" | With edges only from sources to destinations there are no **cycles**, so no evaluation order to solve. Modulating modulators needs a **topological sort** (exercise 4) |
| `None` = index 0, always 0 | The **null object** pattern: no `if` in the loop |
| Control rate | **Multirate scheduling**: each job at the rate its data changes |
| `appliedNote_`, `appliedCutoffNote_` | **Memoization** of the last input: same input, skip the `exp2`/`tan` |
| `Lfo::value(samplesAhead) const` | A **pure function of time**: readable by any number of voices, in any order |
| Sample & hold by hashing the cycle number | **Random access** instead of a sequence: "random number n" without generating the n before it, as in procedural terrain |
| LFO 1 vs LFO 2 | **Instance state vs shared state** |
| A smoother clocked at 3000 Hz | **Dependency injection of time**: it only knows "steps per second" |

## 4. Code walkthrough

### 4.1 `Lfo.h`: reading the future

```cpp
void advance(int numSamples) noexcept;                              // moves time
[[nodiscard]] double value(int samplesAhead = 0) const noexcept;    // only looks
```

The engine renders voice by voice, a whole chunk each (Lesson 06). If voice 1 *advanced* LFO 2, voice 2 would see it one chunk late. So voices only ask "what will you be at sample i?", and the engine advances it once, after all voices are done.

That's easy for a sine, but sample & hold is random. A normal generator must step through its sequence. Instead we count cycles and **hash** the count:

```cpp
case LfoShape::SampleHold: return hashBipolar(seed_, cycle_ + whole);
```

The LFO uses no PolyBLEP: a 5 Hz square's harmonics near Nyquist are tiny, and nobody listens to it directly.

### 4.2 `ModMatrix.h`

```cpp
for (auto& slot : slots_)
{
    const double amount = slot.amount.getNextValue();
    out[slot.destination] += sources[slot.source] * amount * kModRanges[slot.destination];
}
```

- `EnumArray` is a small template: an array indexed by an `enum class`. Plain `std::array` won't accept one, because an `enum class` doesn't convert to a number by itself.
- Amounts are smoothed, so turning an amount knob doesn't zipper.
- Slot 0 is the built-in Filter Env → Cutoff route. The plugin's Mod 1-4 are slots 1-4. One mechanism, no special case.

### 4.3 The control tick in `Voice.h`

```cpp
if (samplesToTick_ == 0)
{
    controlTick(lfo2.value(i));
    samplesToTick_ = kControlInterval;
}
--samplesToTick_;
```

The countdown lives in the voice and counts **samples, not blocks**. So the result doesn't depend on the host's buffer size (test "modulation doesn't depend on the block size", with blocks of 1 to 512 samples). `start()` sets it to 0, so a note is modulated from its first sample.

`controlTick()` gathers the sources, runs the matrix, and applies the results. `updateFrequencies()` and the filter update return early if nothing changed, so a steady note calls neither `exp2` nor `tan`.

The cutoff, resonance, key-track and wheel smoothers now step once per tick: they're prepared with `sampleRate / kControlInterval`. The filter envelope still runs every sample. It costs one multiply-add, and it keeps its times exact.

### 4.4 Two details that would have been bugs

- **A voice ends when its *amplitude* envelope ends.** The filter envelope may still be halfway through a long release, and then it freezes. Without `filterEnv_.reset()` in `start()`, the next note would begin half open (test "the filter envelope starts from zero on a note from silence").
- **The "already applied" cache and `prepare()`.** The cutoff is clamped below Nyquist, which depends on the sample rate. If the rate changes but the requested cutoff doesn't, the cache would skip the update and keep the old clamp. So `prepare()` clears it. The first test written for this passed *with the fix removed*: it checked the tuning, which was never broken. **Check that a test fails without the code it protects.**

### 4.5 Velocity

`velocity_` now smooths the velocity *as played* (0-1), and `velocityToGain()` squares it when it's applied. The matrix needs the plain value: Velocity → Cutoff shouldn't inherit the loudness curve.

### 4.6 Plugin: parameters in a loop

```cpp
for (int i = 0; i < synth::SynthEngine::kNumUserModSlots; ++i)
    layout.add(std::make_unique<AudioParameterChoice>(
        ParameterID{ ParamIDs::modSlot(i, "source"), 6 }, name + "Source", sources, 0), ...);
```

`modSlot(0, "source")` builds `"mod1_source"`. Building strings allocates, so it happens only in the constructor, which keeps the atomic pointers in `modSlots_`. The cutoff's log mapping became a lambda, `logRange(low, high)`, shared with the LFO rates.

`parseMidi` now also recognizes controller 1, and `MidiEvent` gained a `value` field for it.

## 5. Build, hear

```bash
cmake --preset mac                     # new files: re-configure
cmake --build --preset mac-release
ctest --preset mac-release
for s in pluck wobble vibrato random; do build/render/Release/render_mod $s && afplay $s.wav; done
```

**In Live** (quit Live before building, [RUNNING.md](../RUNNING.md) §7). Start with Waveform Saw:

1. **Pluck:** Cutoff 150 Hz, Resonance 40 %, Filter Env Amount +80 %, Filter Attack 1 ms, Filter Decay 250 ms. Then change only Filter Decay: 50 ms, 1 s.
2. **Acid:** the same with Voices 1, Resonance 85 %, a little Glide and a fast line. Ride the Cutoff.
3. **Wobble:** Cutoff 400 Hz, Mod 1 = LFO 2 → Cutoff 40 %, LFO 2 Rate 3 Hz. Hold a low note, and turn the rate.
4. **Per-voice or global:** hold a chord, adding one note at a time. Switch Mod 1's source between LFO 1 and LFO 2 (same rate).
5. **Vibrato on the wheel:** Mod 2 = LFO 1 x Mod Wheel → Pitch 4 %, LFO 1 Rate 5.5 Hz. Push the wheel up while holding a note. No wheel? Draw a Modulation envelope in a MIDI clip.
6. **Dynamics:** Mod 3 = Velocity → Cutoff 30 %. Harder notes are brighter, as on a piano.
7. **Tremolo:** Mod 4 = LFO 2 → Level 50 %. Then set LFO 2 Shape to Square.

## 6. Tests

| File | Tag | Proves |
|---|---|---|
| [LfoTests.cpp](../../tests/LfoTests.cpp) | `[lfo]` | Shapes; looking ahead equals moving ahead; sample & hold holds one level per cycle, uses the full range and repeats after reset; a rate change keeps the phase |
| [ModMatrixTests.cpp](../../tests/ModMatrixTests.cpp) | `[mod]` | Empty matrix does nothing; source × amount × range; negative amounts; routes add up; amounts glide |
| [VoiceTests.cpp](../../tests/VoiceTests.cpp) | `[mod]` `[lfo]` | The filter envelope's peak and return, and its fresh start; vibrato depth and centring; LFO 1 restarts; the wheel scales vibrato; Velocity and Key as sources; no clicks from a square LFO; the Nyquist clamp follows the sample rate; no allocation |
| [SynthEngineTests.cpp](../../tests/SynthEngineTests.cpp) | `[mod]` | Same audio for any block size; LFO 2 shared, LFO 1 per note; the wheel reaches held and new notes; no allocation |
| [MidiTests.cpp](../../tests/MidiTests.cpp) | `[mod]` | Controller 1 is parsed as the mod wheel |

## 7. Exercises

1. **Hear control rate:** set `kControlInterval` to 256 and play the pluck with Filter Attack 1 ms and Resonance 90 %. What do you hear? Which tests fail, and should they?
2. **New source, Amp Env:** append it to `ModSource`, and to the plugin's menu. What does Amp Env → Pitch at a few percent sound like on a short, low sine? (A kick drum.)
3. **New destination, Noise Level:** which lines need to change? Should it be smoothed at audio rate?
4. **LFO 2 → LFO 1 Rate:** now a destination feeds a source. In what order must things be evaluated? What would "LFO 1 → LFO 1 Rate" mean? (Compare the one-sample delay in Lesson 07 §2.6.)
5. **LFO fade-in:** singers start a note straight and add vibrato later. Add an "LFO 1 Delay" that ramps LFO 1 from 0 to full after each note start.
6. **Pitch bend:** parse status `0xE0`. It carries 14 bits in two 7-bit bytes, with 8192 at the centre. Should it go through the matrix, or straight to pitch at ±2 semitones?
7. **Audio-rate modulation:** raise `kMaxRateHz` to 500 and send LFO 1 → Pitch. The vibrato becomes a *tone*: that's **frequency modulation** (FM). Why does it sound dirty here, and what would it need to sound clean?

**Next:** Lesson 09: **tempo sync and the arpeggiator**. LFO rates in notes instead of Hz, locked to Ableton's clock, and a chord that plays itself.
