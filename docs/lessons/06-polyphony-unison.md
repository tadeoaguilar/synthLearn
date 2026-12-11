# Lesson 06: Polyphony, Unison, Sub Oscillator and Noise

**Goal:** play chords. Turn the one-voice synth into a pool of 16 voices, decide which voice plays which note (and which one to *steal* when they run out), then make each voice bigger: a stack of detuned oscillators spread across the stereo field (**unison**, the "supersaw"), a **sub oscillator** an octave down, and **white noise**. Understand every line of:
- `dsp/include/synth/voice/Voice.h`: one note, now with unison, sub, noise and stereo output
- `dsp/include/synth/engine/SynthEngine.h`: the voice pool, allocation, stealing, mono mode, stereo mixing
- `dsp/include/synth/util/Random.h`, `oscillators/Noise.h`, `util/Pan.h`: a PRNG, white noise, a pan law
- `plugin/PluginProcessor.*`: integer parameters (Voices, Unison) and the mixer
- `render/render_chord.cpp`: a stereo supersaw chord to a WAV file

---

## 1. Concept

### 1.1 Polyphony

A **monophonic** synth plays one note at a time; a **polyphonic** one plays several. Each simultaneous note needs its own complete sound generator (oscillators, envelope, later filter and LFO), called a **voice**. The number of voices is the synth's **polyphony**.

In analog synths every voice was real hardware, so polyphony was expensive: the Minimoog had 1 voice, the Prophet-5 (1978) had 5. In software a voice is an object, and the limit is CPU time.

### 1.2 The voice pool and allocation

We create all 16 voices up front, in a fixed array, and reuse them. A note on asks: **which voice should play this note?** That's **voice allocation**. Our rules, in order:

1. If a voice is **already playing this note** (held, or still releasing), restart *that* voice. Two voices on exactly the same pitch would sound like one louder note with odd phasing, and would waste a voice.
2. Otherwise, take a **free** (idle) voice.
3. Otherwise, all voices are busy: **steal** one.

The **Voices** parameter (1-16) limits how many of the 16 are used. Fewer voices use less CPU, and on old synths a small voice count was part of the sound.

### 1.3 Voice stealing

When all voices are busy, a new note must take one over. Which one hurts least?

- A voice whose key is already **up** (releasing) is better than a held one, because the player already let it go. Among those, the **quietest** has the least sound left to cut.
- If every voice is held, take the **oldest** note. The newest notes are probably the melody; the oldest is the one the ear has had longest to get used to.

Stealing must not click. Here it's the same situation as a retrigger in Lesson 04: the stolen voice **keeps its oscillator phases and its envelope level**, and only its pitch changes. The waveform bends but never jumps. (Some synths instead fade the stolen voice out over a few ms and then start the new note. That's cleaner still, but it delays the note.)

### 1.4 Mono mode stays

With **Voices = 1**, the engine behaves exactly like the Step 3 mono synth: last-note priority, fallback to held keys, legato without retrigger, and **glide**. Glide only works in mono mode, which is where it's used musically (basses, leads). Poly glide exists on some synths; see exercise 6.

### 1.5 Detune and beating

Play two oscillators at *almost* the same frequency, say 440 and 444 Hz. You don't hear two notes. You hear one note whose loudness **swells and fades 4 times per second**. That's **beating**: the two waves drift in and out of phase, adding up (loud) and cancelling (quiet) in turn. Piano tuners listen for beats; at a few beats per second the effect sounds lively and "analog", and faster it sounds thick or sour.

Musicians measure small pitch differences in **cents**: 100 cents = 1 semitone, 1200 = 1 octave.

### 1.6 Unison: the supersaw

**Unison** stacks several copies of the oscillator inside *one* voice, each detuned a little. With N oscillators there are many pairs, each beating at its own rate, and the result is a dense, shimmering chorus. Seven detuned saws is the famous **supersaw** of trance and modern pop.

Two details make or break it:
- **Random start phases.** If all copies started at phase 0 they'd add up into one big spike at the note start, then audibly "unfold" in a flanging sweep on every note. Analog oscillators run freely, so their phases are effectively random. We do the same.
- **Level.** Seven oscillators shouldn't be seven times louder (§2.2).

### 1.7 Stereo spread

So far the synth was mono: the same signal in both speakers. Unison is the natural place to add width: pan the oscillators across the stereo field, the flattest hard left and the sharpest hard right. Each ear hears a different mix, which sounds wide and enveloping (try headphones). **Stereo Spread** 0 % puts them all in the centre.

Placing a signal between the speakers is **panning**, and a **pan law** sets the left and right gains (§2.3).

### 1.8 Sub oscillator and noise

- The **sub oscillator** plays one octave below the note: a square at half the frequency. It adds weight to basses without making the main oscillators muddier. It's a classic feature of synths like the Juno-106 and SH-101.
- **White noise** has equal energy at every frequency and no pitch. Mixed in a little, it adds breath or air; alone, through a short envelope, it makes hi-hats and snare-like sounds. After the filter (Step 7) it becomes wind and surf.

Both are mono and centred, so only the unison stack is spread.

### 1.9 Parameters

| Parameter | Range | Default |
|---|---|---|
| Voices | 1-16 (1 = mono) | 8 |
| Unison | 1-7 oscillators | 1 |
| Detune | 0-100 cents (the outermost two are at ± this) | 20 |
| Stereo Spread | 0-100 % | 100 % |
| Osc Level | 0-100 % | 100 % |
| Sub Level | 0-100 % | 0 % |
| Noise Level | 0-100 % | 0 % |

## 2. Math

### 2.1 Beating

The sum of two sines (a trigonometric identity):

```
sin(2π f₁ t) + sin(2π f₂ t) = 2 · cos(2π · (f₁ − f₂)/2 · t) · sin(2π · (f₁ + f₂)/2 · t)
                              └──── slow "envelope" ────┘    └─── the tone, at the average ───┘
```

The envelope `|cos(...)|` reaches zero twice per cycle of the cosine, so the loudness dips **|f₁ − f₂|** times per second. The test "two detuned oscillators beat at their frequency difference" counts those dips.

Cents to a frequency ratio:

```
ratio = 2^(cents / 1200)        440 Hz ± 20 cents → 435.0 Hz and 445.1 Hz: 10.1 Hz apart
```

The beat rate scales with pitch: the same 20 cents beats at 2.5 Hz on A2 (110 Hz) but 40 Hz on A6. That's why unison sounds slow and lush on low notes and buzzy on high ones.

Our N unison oscillators sit evenly between −detune and +detune: for N = 3 at 20 cents, −20, 0 and +20. (Real supersaws use uneven spacing, for a reason exercise 3 explores.)

### 2.2 How signals add up

The level of a sum depends on whether the signals are **correlated**:

| Signals | They add as | 7 copies at amplitude 1 | dB |
|---|---|---|---|
| Identical, in phase | amplitudes | 7 | +16.9 dB |
| Unrelated (different frequencies, random phases) | powers: amplitude √N | √7 = 2.65 | +8.5 dB |

Detuned oscillators are effectively unrelated, so the stack is about √N times louder. Scaling each oscillator by **1/√N** keeps the level steady when you change the Unison count. The test "unison keeps the level about the same" checks that 7 saws and 1 saw are within 2 dB in RMS.

The same rule explains **headroom**: a chord of four notes is about +6 dB louder than one note (√4 = 2), and occasionally its peaks line up and reach +12 dB. The default Level of −12 dB leaves room for that.

### 2.3 Equal-power panning

To place a signal at position p ∈ [−1, +1], use an angle θ = (p + 1)·π/4 from 0 to 90°:

```
L = √2 · cos θ        R = √2 · sin θ        L² + R² = 2 (constant)
```

- **Equal power**: L² + R² is the same everywhere, so a sound doesn't get quieter as it moves through the centre. (A linear law, L = (1 − p)/2, dips 3 dB in the middle.)
- **The √2** makes the centre exactly 1 in both channels (cos 45° = 1/√2). Without it, the classic law puts −3 dB in each channel at the centre. With it, a single centred voice sounds exactly as before Step 6, and the Step 3-5 tests still pass unchanged. The price: a hard-panned signal is +3 dB in its channel.

Each unison oscillator's gain is its pan gain times 1/√N, precomputed whenever Unison, Detune or Spread change.

### 2.4 White noise

Each sample is uniform in [−1, 1), independent of all others. Its power (mean square) is

```
E[x²] = ∫₋₁¹ x² · ½ dx = 1/3        RMS = 1/√3 ≈ 0.577  (−4.8 dB)
```

about the same as a saw. "Independent of all others" means no frequency is favoured, which gives a **flat spectrum**. The test averages 64 spectra and checks the upper and lower halves of the band are within 0.5 dB.

### 2.5 xorshift32

```
x ^= x << 13;    x ^= x >> 17;    x ^= x << 5;
```

Each line is an invertible linear operation on the 32 bits (over GF(2), the field of bits with XOR as addition). Marsaglia chose the shifts 13, 17, 5 so that their combination cycles through **all 2³² − 1 non-zero states** before repeating: about 4.3 billion numbers, or 25 hours of noise at 48 kHz. Zero maps to zero, so the seed must never be 0.

## 3. CS mapping

| Audio idea | CS idea |
|---|---|
| 16 voices in a `std::array` | An **object pool**: allocate all objects once, then reuse them. No `new` on note on, no fragmentation, predictable timing |
| Voice allocation | **Resource scheduling**: assign a limited set of workers to incoming jobs |
| Voice stealing | A **cache eviction policy**: quietest-releasing first, then **LRU** (least recently used, via the `age` counter) |
| `age` from a global counter | A **logical clock** (Lamport-style timestamps): only the order matters, not the time |
| Same note → same voice | **Idempotence**: pressing a key that's already sounding doesn't create a second copy |
| Voices = 1 → mono logic | **Strategy pattern** chosen by a setting, here just an `if` |
| Seeded PRNG per voice | **Determinism**: same seed, same output. Renders, tests and bug reports become repeatable |
| `renderAdd` voice by voice | **Loop order and locality**: iterate over the data in the order that keeps it in cache (§4.3) |
| Scratch buffers sized in `prepare()` | **Pre-allocated workspace**, as with `events_.reserve()` in Lesson 03 |
| Chunked rendering | **Defensive bounds**: never trust the host's block size to stay within what it promised |
| `forEachVoice([=](Voice& v) { ... })` | **Higher-order function**: pass behavior (a lambda) to a loop |

### Data-oriented design: a first look

Our voices are an **array of structures** (AoS): `voices_[i]` holds everything for voice i: oscillators, envelope, smoothers. The engine loops over voices and renders a whole chunk per voice, so the inner loop works with one voice's data, which stays in the CPU cache and registers.

The alternative is a **structure of arrays** (SoA): one array of the 16 phases, one of the 16 increments, and so on. Then the CPU can process 4 or 8 voices *in one instruction* (SIMD). That's Step 12. For now, the measured cost is small (§5): 16 voices × 7 unison saws + sub + noise use **about 4 % of one core** of this Intel Mac in Release.

## 4. Code walkthrough

### 4.1 `Voice::setUnison`: precompute, don't recompute

```cpp
const double norm = 1.0 / std::sqrt(static_cast<double>(count));
for (int i = 0; i < count; ++i)
{
    const double pos = count == 1 ? 0.0 : 2.0 * i / (count - 1) - 1.0;   // -1 .. +1
    ratios_[i] = centsToRatio(pos * detuneCents);
    const StereoGain g = equalPowerPan(pos * spread);
    gainLeft_[i] = static_cast<float>(g.left * norm);
    gainRight_[i] = static_cast<float>(g.right * norm);
}
```

`exp2`, `cos` and `sin` run only when a setting changes (the early `return` with `exactlyEqual`, as in Lesson 04), never per sample. Per sample, each oscillator costs one multiply-add per channel.

`std::array<double, kMaxUnison> ratios_{ 1.0 }` uses **aggregate initialization**: the first element is 1.0 and the rest are zero-initialized. That's correct for Unison = 1 before `setUnison` is ever called.

### 4.2 `start` vs `legato`

```cpp
void start(int note, float velocity, std::uint64_t age) noexcept
{
    if (env_.isActive())
        velocity_.setTarget(gain);            // retrigger or steal: keep phase and level
    else
    {
        randomizePhases();                    // from silence: fresh phases
        sub_.reset();
        velocity_.setCurrentAndTarget(gain);
        snapMixLevels();
    }
    pitch_.setCurrentAndTarget(note);         // no glide
    updateFrequencies();
    env_.noteOn();
    note_ = note;
    age_ = age;
}
```

This merges two of Lesson 04's three cases ("releasing" and "idle") and adds stealing, which looks exactly like a retrigger from the voice's point of view. The third case, legato, became its own method, because only the mono engine uses it.

`snapMixLevels()` deals with a subtle problem: an idle voice doesn't run, so its mixer smoothers don't advance. A voice idle since you moved the Sub knob would otherwise start its next note with a 20 ms ramp from the old sub level.

### 4.3 `renderAdd`: add, don't overwrite

```cpp
void renderAdd(float* left, float* right, int numSamples) noexcept
{
    for (int i = 0; i < numSamples; ++i)
    {
        if (!env_.isActive())
            return;
        ...
        left[i] += (l * osc + centre) * amp;
        right[i] += (r * osc + centre) * amp;
    }
}
```

The engine zeroes two buffers, then every active voice *adds* into them: a **mixing bus**. The voice stops early when its release finishes mid-chunk.

Why voice-by-voice instead of sample-by-sample ("for each sample, for each voice")? Both give the same numbers. But voice-by-voice keeps one voice's 752 bytes of state (`sizeof(Voice)`) hot for 512 samples, while sample-by-sample would cycle through all 16 voices' state 512 times per block. That's the **loop order and locality** row of §3.

### 4.4 `SynthEngine::chooseVoice`

```cpp
for (i < limit) if (voices_[i].isActive() && voices_[i].getNote() == note) return i;   // 1. same note
for (i < limit) if (!voices_[i].isActive()) return i;                                    // 2. free
// 3. quietest releasing voice
// 4. oldest held voice (smallest age)
```

Linear scans over 16 elements: with this few, simple loops beat any clever data structure. It's a `const` member function: it only *chooses*, and `handleEvent` acts on the choice. Keeping the decision separate from the action makes the policy easy to read and test.

`setPolyphony()` **releases** any voice above a lowered limit. Otherwise a held voice outside the limit could never be reached by the allocator, and when switching to mono it would be stuck forever.

### 4.5 `forEachVoice` and lambdas

```cpp
template <typename F>
void forEachVoice(F&& f) noexcept
{
    for (auto& v : voices_)
        f(v);
}

void setAttackMs(float ms) noexcept { forEachVoice([=](Voice& v) { v.setAttackMs(ms); }); }
```

- **A lambda** `[=](Voice& v) { ... }` is an unnamed function object. `[=]` **captures** the variables it uses (`ms`) by copy. `[this]` (in `updateUnison`) captures the object, so the lambda can read members.
- **`template <typename F>`** makes `forEachVoice` accept any callable. Each lambda has its own unique type, so the compiler generates a version of `forEachVoice` for each one and can inline the lambda completely: zero overhead compared with writing the loop by hand. (A `std::function` parameter would work too, but may allocate and can't be inlined as easily.)
- `F&&` here is a **forwarding reference**: it binds to anything, temporary or not.

### 4.6 Stereo rendering and the scratch buffers

```cpp
void prepare(double sampleRate, int maxBlockSize)      // no longer noexcept
{
    ...
    scratchLeft_.assign(size, 0.0f);
    scratchRight_.assign(size, 0.0f);
}
```

The engine now mixes into its own two buffers, then copies them to the host's channels (or averages them for a mono output). `prepare()` lost its `noexcept`, because `assign` can throw `std::bad_alloc`. An honest signature matters: a `noexcept` function that throws calls `std::terminate`. Allocation and possible exceptions are fine in `prepare()`, which isn't on the audio thread.

`render()` works in chunks of at most the prepared size. Hosts aren't supposed to send bigger blocks than they announced, but if one does, we render in pieces instead of writing past the end of a buffer.

### 4.7 `Random.h` and `Noise.h`

`XorShift32` is 4 bytes and a few instructions. `nextUnipolar()` takes the top 24 bits (`next() >> 8`): a float has a 24-bit mantissa, so every value is exact and evenly spaced, and the result is strictly below 1. Each voice gets its own seed (`0x5EED0000 + index`), so their noise differs. Identical noise in every voice would just add up to louder mono noise.

### 4.8 Plugin: integer parameters

```cpp
std::make_unique<AudioParameterInt>(
    ParameterID{ ParamIDs::polyphony, 4 }, "Voices",
    1, synth::SynthEngine::kMaxVoices, synth::SynthEngine::kDefaultPolyphony),
```

`AudioParameterInt` shows as a stepped control. Like choices, its raw value is still a `float`, so we `lround` it. Version hint 4 marks the Step 6 parameters.

The constructor now checks all 15 parameter pointers in one loop. `jassert` disappears in Release builds, so `juce::ignoreUnused(p)` stops the "unused variable" warning there.

### 4.9 A build-system gotcha found along the way

A test was first named `"Random: unipolar values are in [0, 1) and evenly spread"`. Every test after it vanished into one broken CTest entry. `catch_discover_tests` builds a CMake *list* of test names, and in CMake lists **square brackets group text**, so semicolons inside an unclosed `[` stop separating items. The lesson for any tool: **names that cross a boundary into another language** (CMake, shell, SQL) need to be safe in *that* language. The rule is now in CLAUDE.md.

## 5. Build, hear, measure

```bash
cmake --preset mac                     # new files: re-configure
cmake --build --preset mac-release
ctest --preset mac-release
build/render/Release/render_chord 7 25 chord.wav && afplay chord.wav    # supersaw Cmaj7
build/render/Release/render_chord 1 0 plain.wav && afplay plain.wav     # one saw per note
```

**In Live** (quit Live before building, [RUNNING.md](../RUNNING.md) §7; headphones help with stereo):

1. **Chords**: play chords. Voices = 8 (default).
2. **Stealing**: Voices = 2, Release 2000 ms. Play a 3-note chord, then single notes over released chords. Which notes survive? Listen for clicks (there shouldn't be any).
3. **Beating**: Waveform Sine, Unison 2, Spread 0 %. Raise Detune slowly from 0: hear the beats speed up. Then play low and high notes at the same detune.
4. **Supersaw**: Saw, Unison 7, Detune 25 ct, Spread 100 %. Play chords. Then set Spread to 0 % and back: hear the width collapse.
5. **Sub**: on a bass note, raise Sub Level: more weight, same pitch.
6. **Noise**: Osc Level 0, Noise 100 %, Attack 1 ms, Decay 80 ms, Sustain 0: a crude hi-hat. Step 7's filter will make it much better.
7. **Mono**: Voices = 1 brings back legato and glide.

**Note:** Live sets saved before this step load with Voices = 8 (the new parameter's default), so they're polyphonic now. Set Voices to 1 for the old behavior.

## 6. Tests

| File | Tag | Proves |
|---|---|---|
| [VoiceTests.cpp](../../tests/VoiceTests.cpp) | `[voice]` `[unison]` `[sub]` `[noise]` | Start doesn't glide, legato does (evenly in semitones) without retriggering; start during the release retriggers; release ends the note; `renderAdd` adds; unison detune ratios exact; full spread sends the flat oscillator left and the sharp one right (by zero crossings); 7-saw unison within 2 dB of one saw; two oscillators beat at Δf; a single oscillator starts at phase 0, a stack doesn't spike; sub is an octave down; noise is centred, at 1/√3 RMS, different per voice; no allocation |
| [SynthEngineTests.cpp](../../tests/SynthEngineTests.cpp) | `[poly]` `[steal]` `[mono]` `[unison]` | One voice per chord note; note off releases only its note; same note reuses its voice; a chord's two pitches at equal level (FFT); oldest held note stolen at the limit; releasing voice stolen before a held one; stealing doesn't click; lowering Voices releases extra voices; spread makes L ≠ R; a mono output is (L + R)/2; mono mode keeps Step 3's priority rules; no allocation in a block with steals, unison 7, sub and noise |
| [NoiseTests.cpp](../../tests/NoiseTests.cpp) | `[random]` `[noise]` | Same seed → same sequence; seed 0 doesn't get stuck; uniform histogram; zero mean and RMS 1/√3; reset repeats; flat spectrum within 0.5 dB |
| [PanTests.cpp](../../tests/PanTests.cpp) | `[pan]` | Centre is 1/1, hard left/right, L² + R² constant, clamping; cents → ratio |

## 7. Exercises

1. **Round robin:** change rule 2 of `chooseVoice` to cycle through the free voices (start searching after the last voice used). Why might that matter later, when voices have slightly different analog-style "drift"? Write a test.
2. **Steal the quietest held voice:** in rule 4, steal the held voice with the lowest envelope level instead of the oldest. Play a long pad chord and staccato notes over it with few voices. Which policy sounds better? What would a *fade-out* steal (§1.3) need in `Voice`?
3. **Supersaw detune curve:** real supersaws don't space the oscillators evenly: the inner ones sit closer to the centre. Try `pos³` or `pos · |pos|` instead of `pos` in `setUnison`, and compare by ear (`render_chord`). Why might clustering near the centre sound more "in tune"?
4. **Stereo noise:** give the noise a second generator for the right channel (another seed). Listen in headphones: what happens to the noise's width? What happens when you sum to mono (check with the mono output test idea)?
5. **Sub options:** add a Sub Waveform (square/sine) and Sub Octave (−1/−2) parameters. Which sounds better on a club system, and which on laptop speakers? (Think about how much of a 40 Hz sine a small speaker can play.)
6. **Poly glide:** make each new poly note glide from the pitch of the previously started note. Where does that state live, the voice or the engine?
7. **Measure:** time `processBlock` for 1, 4, 8, 16 voices × unison 1, 3, 7 (Release build, `std::chrono::steady_clock`). Is the cost linear in voices × unison? What else costs per voice?

**Next:** Lesson 07: **filters**. Difference equations, IIR filters, frequency response, resonance, and a zero-delay-feedback state-variable filter. With it, the saw and the noise finally become subtractive synthesis.
