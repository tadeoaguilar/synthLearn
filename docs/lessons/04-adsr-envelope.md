# Lesson 04: The ADSR Envelope

**Goal:** give every note a shape: a pluck that dies away, a pad that swells, an organ that is simply on and off. Build it as an explicit **finite state machine** whose segments are **exponential curves**, and understand every line of:
- `dsp/include/synth/envelopes/Adsr.h`: the envelope, its states and its curve math
- `dsp/include/synth/voice/MonoVoice.h`: the envelope replaces Step 3's on/off ramp; legato vs retrigger
- `plugin/PluginProcessor.*`: four new parameters (Attack, Decay, Sustain, Release)
- `render/render_adsr.cpp`: render one note to a WAV file so you can *see* the shape

---

## 1. Concept

### 1.1 Sound has a shape in time

Play the same pitch on a piano, an organ and a violin. Beyond their tone color, they differ in how loudness **changes over time**:

```
 piano / pluck           organ                   violin / pad
 │╲                      │┌──────────┐           │    ╭────────╮
 │ ╲                     ││          │           │  ╱          ╲
 │  ╲___                 ││          │           │╱              ╲
 └──────▔▔▔▔──           └┘──────────└─          └────────────────╲──
  key down   key up       key down   key up       key down        key up
```

This loudness contour is the **amplitude envelope**. It's at least as important to how we recognize an instrument as the waveform. Cut the first 50 ms off a piano recording and many people can no longer tell it's a piano.

Step 3's voice had only an on/off ramp of 5 ms: every note was an organ. Now we add the classic envelope of almost every synthesizer since the Moog modular in the 1960s.

### 1.2 ADSR: four numbers

```
 level
 1 ┤   ╭╮
   │  ╱  ╲___
 S ┤ │       ‾‾‾‾‾‾‾‾‾‾‾╲
   │╱                    ╲
 0 ┼──────────────────────╲___
   │◄A►│◄─D─►│◄── S ───►│◄─R─►│
   note on            note off
```

| | Name | Kind | Happens |
|---|---|---|---|
| **A** | Attack | time | after note on: rise from the current level to full (1) |
| **D** | Decay | time | right after the attack: fall to the sustain level |
| **S** | Sustain | **level** (0-1) | for as long as the key stays down |
| **R** | Release | time | after note off: fall to silence |

Three are *times* and one is a *level*, which surprises everyone at first. Sustain doesn't last for a set time: it lasts as long as you hold the key, which the synth can't know in advance.

Some classic patches:

| Sound | A | D | S | R |
|---|---|---|---|---|
| Organ | ~1 ms | any | 100 % | ~5 ms |
| Pluck / bass | 1-5 ms | 100-400 ms | 0-30 % | 50-200 ms |
| Piano-ish | 1-5 ms | 1-3 s | 0 % | 200 ms |
| Brass | 30-80 ms | 200 ms | 70 % | 150 ms |
| Pad | 0.5-2 s | 1 s | 80 % | 1-3 s |

### 1.3 Why exponential curves

You could draw each segment as a straight line, and some digital synths do. It sounds wrong in two ways:

1. **The ear hears loudness in dB** (Lesson 00). A *linear* fall from 1 to 0 spends most of its time in the loud part. It's −6 dB at the halfway point, then plunges through −20, −40, −60 dB in the last few percent. You hear "nothing happens, then it suddenly stops". An *exponential* fall drops the same number of dB in every slice of time, so you hear an even fade-out. Natural sounds decay this way too: a plucked string loses a fixed *fraction* of its energy every cycle.
2. **Analog synths** made envelopes by charging and discharging a capacitor through a resistor, and that voltage follows an exponential curve. The attack of a classic analog envelope is the convex "charging" curve: fast at first, slowing as it nears the top. This sound is in every classic synth record.

### 1.4 Gate, legato, retrigger

In analog terms, the keyboard sends a **gate**: high while a key is down, low when released. The envelope runs Attack → Decay → Sustain while the gate is high and Release when it goes low.

A mono synth has to decide what a new note does to an envelope that is already running (Lesson 03's legato idea, extended):

| When the new note arrives | Pitch | Envelope |
|---|---|---|
| Another key is still held (**legato**) | glides (if Glide > 0) | keeps going: no new attack |
| All keys are up, but the sound is still releasing | jumps | **retriggers**: new attack, *from the current level* |
| Silence | jumps | starts from 0 |

"From the current level" is the important part. If the release is at 0.4 and the new attack restarted at 0, the output would jump from 0.4 to 0 in one sample: a click.

### 1.5 Parameters

| Parameter | Range | Default | Knob centre |
|---|---|---|---|
| Attack | 0-5000 ms | 5 ms | 200 ms |
| Decay | 0-5000 ms | 300 ms | 200 ms |
| Sustain | 0-100 % | 100 % | 50 % |
| Release | 0-10000 ms | 100 ms | 400 ms |

Times below 1 ms are clamped to 1 ms, so "0" means "as fast as possible without clicking". The default patch (sustain 100 %) sounds like Step 3 with a longer release. Turn Sustain down to hear Decay.

## 2. Math

### 2.1 One update rule for every segment

Every segment uses the same **one-pole** recurrence. Each sample, move a fixed fraction of the remaining distance toward a target `T`:

```
x[n+1] = T + (x[n] − T) · c            0 < c < 1
```

The distance to the target, `x − T`, is multiplied by `c` every sample, so after `n` samples:

```
x[n] − T = (x[0] − T) · cⁿ             (a geometric sequence: exponential decay)
```

That's the discrete-time version of the capacitor equation `v(t) = T + (v₀ − T)·e^(−t/RC)`, with `c = e^(−1/(RC·fs))`.

### 2.2 The problem: an exponential never arrives

`cⁿ` never reaches 0, so `x` never quite reaches `T`. If the attack aimed at 1.0, it would creep toward it forever and never move on to the decay.

The fix, as in analog synths: **aim past the end point** and switch stage when you cross it. The attack aims at `1 + r` and stops at 1. The decay aims at `S − r` and stops at `S`. The release aims at `−r` and stops at 0. `r` is the **target ratio**.

### 2.3 Solving for the coefficient

We want a full-scale segment (0 → 1 for attack, 1 → 0 for release) to take exactly `N = time · fs` samples. The distance to the aim point starts at `1 + r` and must shrink to `r` (the moment we cross the end point):

```
(1 + r) · cᴺ = r      ⟹      c = exp( −ln((1 + r) / r) / N )
```

That's `segmentCoefficient()`. Examples at 48 kHz:

| Segment | r | N | c |
|---|---|---|---|
| Attack 10 ms | 0.3 | 480 | exp(−ln(4.33)/480) = 0.99695 |
| Release 100 ms | 0.0001 | 4800 | exp(−ln(10001)/4800) = 0.99808 |

The coefficient involves `exp` and `log`, which are slow-ish, so it's computed **only when the time parameter changes**, not every sample.

### 2.4 What `r` does to the shape

**Attack, r = 0.3.** The curve is `x[n] = (1 + r)(1 − cⁿ)`. Halfway through the attack time:

```
x = 1.3 · (1 − √(0.3 / 1.3)) ≈ 0.675
```

That's above the straight line's 0.5, so the curve is **convex**: it rises quickly, then eases into the top. A smaller `r` bends the curve more (it aims closer to 1, so it slows down more near the top). A large `r` (say 100) makes it nearly a straight line. 0.3 is a common choice that sounds like an analog synth.

**Decay and release, r = 0.0001 (−80 dB).** Almost a pure exponential, so the level in dB falls almost linearly. From 1, after a quarter, half and three quarters of the release time:

```
x(N/4) ≈ 0.1   (−20 dB)      x(N/2) ≈ 0.0099  (−40 dB)      x(3N/4) ≈ 0.0009  (−61 dB)
```

Each quarter of the time takes away the same ~20 dB. The test "release falls evenly in dB" checks exactly these numbers.

### 2.5 Times are rates

The coefficient is fixed for a *full-scale* move. A segment that covers less distance finishes sooner. Releasing from a sustain level of 0.5, the distance shrinks from `0.5 + r` to `r`:

```
n = N · ln((0.5 + r) / r) / ln((1 + r) / r) = 0.925 · N
```

The same goes for a decay to a high sustain level, or a retriggered attack starting from 0.6. This is how analog envelopes behave (the capacitor discharges at the same *rate*, whatever voltage it starts from), and it keeps the curve's *slope* continuous when a stage is interrupted.

### 2.6 Sustain changes and the snap

When the Sustain knob moves while a key is held, the level glides to the new value through a one-pole with a 5 ms **time constant** τ: `c = e^(−1/(τ·fs))`. After τ it has covered 63 % of the distance, after 5τ 99.3 %.

A one-pole never *arrives*, though, and that matters at sustain 0: `x · cⁿ` eventually shrinks into the **denormal** range (Lesson 02) and the CPU slows to a crawl. So once the level is within 10⁻⁶ (−120 dB) of the target, it **snaps** to the target exactly. Subnormal values never appear.

## 3. CS mapping

| Audio idea | CS idea |
|---|---|
| Envelope stages | A **finite state machine**: a finite set of states, events that cause transitions, and an output that depends on the state |
| Attack → Decay when the level reaches 1 | A transition triggered by **internal state** (a condition), not an external event |
| `noteOn()` / `noteOff()` | **External events**: transitions caused by the outside world, at any time, in any state |
| `enum class Stage` + `switch` | The usual C++ FSM encoding: one enum value per state, one `case` per state's behavior |
| One-pole update `x = T + (x − T)·c` | A first-order **IIR filter** (infinite impulse response): the output feeds back into itself. In Step 7 the same idea becomes the filter |
| Coefficient computed in the setter | **Caching** a derived value: pay for `exp`/`log` when the input changes, not on every read |
| Aim past the end point | Making an **asymptotic** process **terminate**: a guaranteed, computable end condition |
| Snap below 10⁻⁶ | **Numerical hygiene**: avoid a slow path (denormals) by clamping values that no longer matter |
| `double level_` | **Recursive state accumulates error**: every sample's rounding feeds into the next, so it gets the wider type (CLAUDE.md rule) |
| Retrigger from current level | **Continuity invariant**: the output may change slope, but must never jump |

### Why an explicit state machine?

You could compute the envelope from "time since note on" and "time since note off" with formulas and `if`s. It falls apart as soon as the events interleave: note off in the middle of the attack, note on during the release, the sustain knob moving during the decay. With an explicit FSM, each question has one place to answer it: "in state X, when event Y happens, go to state Z". You can draw the whole behavior as a diagram (it's at the top of `Adsr.h`) and test it transition by transition.

## 4. Code walkthrough

### 4.1 `Adsr.h`: the states

```cpp
enum class Stage : std::uint8_t { Idle, Attack, Decay, Sustain, Release };
```

One byte, scoped names (`Stage::Attack`), no silent conversion to `int` (Lesson 03, §4.1). `Idle` matters: it's how the voice knows the note has finished and can stop computing (and, in Step 6, give itself back to the voice pool).

### 4.2 The transitions, all in one `switch`

```cpp
float process() noexcept
{
    switch (stage_)
    {
    case Stage::Idle:
        break;
    case Stage::Attack:
        level_ = approach(1.0 + kAttackTargetRatio, attackCoef_);
        if (level_ >= 1.0) { level_ = 1.0; stage_ = Stage::Decay; }
        break;
    case Stage::Decay:
        level_ = approach(sustain_ - kDecayReleaseTargetRatio, decayCoef_);
        if (level_ <= sustain_)
            stage_ = Stage::Sustain;
        break;
    case Stage::Sustain:
        level_ = approach(sustain_, sustainCoef_);
        if (std::abs(level_ - sustain_) < kSnapDistance)
            level_ = sustain_;
        break;
    case Stage::Release:
        level_ = approach(-kDecayReleaseTargetRatio, releaseCoef_);
        if (level_ <= 0.0) { level_ = 0.0; stage_ = Stage::Idle; }
        break;
    }
    return static_cast<float>(level_);
}
```

- Each `case` is one state's behavior: update with that state's target and coefficient, then check its **exit condition**.
- `>=` and `<=`, not `==`: the level *crosses* the end point between two samples, and it never lands on it exactly.
- Attack snaps to 1.0 when it crosses (an overshoot of less than one step, inaudible). Decay does *not* snap to `sustain_`. If the Sustain knob were raised above the current level mid-decay, snapping would jump up. Instead the Sustain state's smoothing covers the last tiny distance.
- Clang warns when a `switch` over an `enum class` misses a value (`-Wswitch`, part of `-Wall`). Add a sixth stage and forget to handle it, and the build tells you. That's one advantage of `switch` over a chain of `if`s.

### 4.3 The events

```cpp
void noteOn() noexcept { stage_ = Stage::Attack; }

void noteOff() noexcept
{
    if (stage_ != Stage::Idle)
        stage_ = Stage::Release;
}
```

That's all. Neither one touches `level_`, which is what makes every transition click-free: the next segment always starts where the last one left off. Interrupting the attack with `noteOff()` simply releases from (say) 0.6.

### 4.4 Parameters: work only on change

```cpp
void setAttackMs(double ms) noexcept
{
    if (exactlyEqual(ms, attackMs_))
        return;
    attackMs_ = ms;
    attackCoef_ = segmentCoefficient(ms, kAttackTargetRatio);
}
```

The plugin calls every setter every block (Lesson 03). Without the early return, that's an `exp` and a `log` per parameter per block. That's cheap, but in Step 6 it becomes 16 voices × 4 parameters for nothing. `exactlyEqual` (Lesson 03, §4.2) is right here, because we're asking "same bits as last time?".

Changing a time mid-segment just changes the coefficient: the curve bends from the current level, with no jump.

There's also a small **constructor**:

```cpp
Adsr() noexcept { updateAllCoefficients(); }
```

The coefficients depend on the sample rate, so `prepare()` recomputes them, but the constructor fills them in for the default 48 kHz. That way an `Adsr` is never in a broken state (coefficient 0 would make every segment finish in one sample) even if someone forgets `prepare()`. It's a small example of the C++ habit "a constructed object is always valid", known as a **class invariant**.

### 4.5 `MonoVoice`: three kinds of note on

```cpp
if (env_.isGateOn())          // legato: a key is already down
{
    pitch_.setTarget(n);      // glide
    velocity_.setTarget(gain);
}
else if (env_.isActive())     // releasing: a new, detached note
{
    pitch_.setCurrentAndTarget(n);   // jump, no glide
    velocity_.setTarget(gain);       // ramp: the old note is still audible
    env_.noteOn();                   // new attack from the current level
}
else                          // idle: silence
{
    osc_.reset();                    // phase 0: every note starts the same
    pitch_.setCurrentAndTarget(n);
    velocity_.setCurrentAndTarget(gain);
    env_.noteOn();
}
```

This is §1.4's table in code. Two details:

- **Only legato notes glide now.** In Step 3 the release lasted 5 ms, so "still fading" and "silent" were practically the same thing. With a 2-second release, a voice that glided whenever it was still audible would glide on almost every note, even detached ones. Lesson 03 promised that detached notes don't glide, so we now check the *gate*, not "making sound".
- **The oscillator phase is reset only from silence.** Resetting the phase during a release would make the waveform jump mid-cycle: a click, just like resetting the envelope level.

`amp_` from Step 3 is gone. Its two jobs are now split: the envelope does the on/off shape, and `velocity_` (a 5 ms `LinearSmoother`) only smooths velocity changes between legato notes. The output is the product:

```cpp
return osc_.process() * velocity_.getNextValue() * env_.process();
```

`isActive()` now simply asks the envelope, so the voice stops computing exactly when the release finishes.

### 4.6 `SynthEngine`

Four pass-through setters, and a decision about **All Notes Off** (CC 123): it now *releases* the notes instead of cutting them, which is what the MIDI spec means by it ("as if a note off were received for each note"). So when Live stops the transport, pads fade out instead of being cut. `reset()` is still the hard stop.

Strictly, CC 120 (**All Sound Off**) is the one meant to cut sound at once, but `parseMidi` (Lesson 03) decodes both into the same `AllNotesOff` event, so both release. Exercise 9 separates them.

### 4.7 `PluginProcessor`: four parameters

```cpp
NormalisableRange<float> attackDecayRange(0.0f, 5000.0f);
attackDecayRange.setSkewForCentre(200.0f);
...
std::make_unique<AudioParameterFloat>(
    ParameterID{ ParamIDs::attack, 2 }, "Attack",
    attackDecayRange, static_cast<float>(Adsr::kDefaultAttackMs), ms),
```

- **Skew**: envelope times are perceived logarithmically. 1 ms vs 10 ms is as big a difference as 100 ms vs 1 s, so the knob's middle sits at 200 ms (400 ms for release). Without the skew, everything musically useful would be crammed into the first few degrees of the knob.
- **Version hint `2`**: `level` and `glide` were version 1. Parameters added later get a higher hint, which is how JUCE's AU wrapper keeps the existing parameters' order and indices stable for saved sets. Bump it again for parameters added in later steps.
- **Sustain is 0-100 % for the user, 0-1 for the engine.** The conversion (`* 0.01f`) happens at the boundary, in the plugin. The DSP keeps its natural unit.
- Defaults come from `synth::Adsr`'s constants, so the plugin and the DSP can't disagree.

Reading all six parameters moved into `pushParametersToEngine()`, which both `prepareToPlay()` and `processBlock()` call. One list, so a parameter can't be added in one place and forgotten in the other.

### 4.8 `render_adsr.cpp`

A tiny "host" that plays one note for 600 ms through the whole engine (MIDI → voice → envelope → level) and writes 1.2 s to a WAV file. It hands MIDI to the engine per block, with block-relative offsets, exactly like `processBlock` in the plugin. It's offline code, so it builds a `std::vector` of events per block freely.

## 5. Build, see, listen

```bash
cmake --preset mac                     # new files: re-configure
cmake --build --preset mac-release
ctest --preset mac-release
```

**See it:**

```bash
build/render/Release/render_adsr                    # A 50, D 200, S 0.4, R 400 -> adsr.wav
python3 tools/plot_wav.py adsr.wav 1200             # -> adsr.svg, open in a browser
build/render/Release/render_adsr 1 400 0 100 pluck.wav
python3 tools/plot_wav.py pluck.wav 1200
```

The sine at 220 Hz is drawn too dense to see individual cycles, so its outline *is* the envelope: the convex attack, the decay settling onto the sustain line, and the release fading out after the note off at 600 ms.

**Listen in Live** (quit Live before building; see [RUNNING.md](../RUNNING.md) §7). The four new parameters show in the device (unfold triangle) and the plugin window. Then:

1. **Pluck**: Attack 1 ms, Decay 300 ms, Sustain 0 %, Release 100 ms. Hold a key: the sound dies away even though you're holding it.
2. **Pad**: Attack 1500 ms, Decay 1000 ms, Sustain 80 %, Release 2000 ms. Play slow chords... and hear only one note at a time, because the synth is still mono. Step 6 fixes that.
3. **Retrigger**: with the pad patch, play a note, release it, and play another during the release. The new attack starts from the fading level: no dip, no click.
4. **Legato**: Sustain 30 %, Decay 500 ms. Hold one key, then play other keys over it. The envelope does not restart: legato notes stay at the sustain level. Now play detached notes: each one gets its own attack and decay.
5. **Transport stop**: with a long release, play a clip and stop the transport. The note releases instead of cutting off.

## 6. Tests

| File | Tag | Proves |
|---|---|---|
| [AdsrTests.cpp](../../tests/AdsrTests.cpp) | `[adsr]` | States in order; note off in Idle ignored; attack, decay and release take their set times (±1 sample) and scale with sample rate; rates, so a shorter fall is shorter (closed form); 0 ms clamps to 1 ms; attack is convex (halfway ≈ 0.675); release falls 20 dB per quarter; decay lands on sustain; no jumps on note off mid-attack, retrigger during release, or a sustain change; sustain 0 never produces a subnormal; no allocation |
| [MonoVoiceTests.cpp](../../tests/MonoVoiceTests.cpp) | `[voice]` `[adsr]` | Release time ends the note; legato doesn't retrigger; a note during the release retriggers without gliding |
| [SynthEngineTests.cpp](../../tests/SynthEngineTests.cpp) | `[engine]` `[adsr]` | Decay to the sustain level measured in the audio; the release continues after key up, then silence; a fast retrigger doesn't click; no allocation while the envelope parameters change every block |

The engine tests from Step 3 now set a "gate" envelope (5 ms attack, 100 % sustain, 5 ms release) in `makeEngine()`, which reproduces Step 3's on/off sound, so those tests still measure what they measured before.

A detail in "sustain at zero stays exactly zero": it checks `std::fpclassify(v) == FP_ZERO` / `FP_SUBNORMAL` rather than comparing with a tolerance, because the point is exact zero and *no* denormals, which `WithinAbs` can't express.

## 7. Exercises

1. **Linear vs exponential, by ear:** in `Adsr`, set `kDecayReleaseTargetRatio` to `100.0`. The release becomes almost a straight line (aiming at −100 and stopping at 0). Render with `render_adsr 1 1 1 2000` and plot it, then compare a 2 s release in Live. Which tests fail, and why? Undo it.
2. **Attack shape:** try `kAttackTargetRatio` = 0.01, 0.3 and 5. Plot each with `render_adsr 300 100 1 100`. Which sounds most "analog" on a slow attack, and which most "punchy" on a fast one?
3. **Make the click:** in `noteOn()`, add `level_ = 0.0;` (restart every attack from silence). Run `ctest --preset mac-debug -R retrigger`. Which tests catch it? In Live, use a long release and play repeated notes: hear the dip and click. Undo it.
4. **Draw the FSM as a table:** write the full transition table: rows = states, columns = events (`noteOn`, `noteOff`, level reached end). Every cell must name a next state. Is there any cell the code doesn't handle on purpose? (Hint: what does `noteOn` in `Attack` do?)
5. **Legato retrigger mode:** many mono synths have a "retrigger" switch: legato notes *do* restart the attack. Add a `setLegatoRetrigger(bool)` option to `MonoVoice` and a test for it. Should it be a plugin parameter? (A `juce::AudioParameterBool`.)
6. **Velocity to attack:** make harder notes attack faster, e.g. `attackMs × (1 − 0.7 · velocity)`. Where should this live: `Adsr`, `MonoVoice` or `SynthEngine`? Why? (Think about which class knows about velocity.)
7. **Tail length:** `getTailLengthSeconds()` still returns 0. Look up what hosts use it for. Should an instrument with a 10 s release report something? Try it and run pluginval.
8. **Stretch: AHDSR or DAHDSR.** Add a *Hold* stage (stay at 1 for a set time after the attack) or a *Delay* stage (wait before the attack). How many lines did the FSM need? That's the payoff of the explicit state machine.
9. **All Sound Off:** add an `AllSoundOff` event type for CC 120, parse it (test it!), and make the engine silence the voice immediately. Can "immediately" be done without a click? (Hint: Step 3's 5 ms ramp.)

**Next:** Lesson 05 replaces the sine with richer waveforms (saw, square, triangle), meets **aliasing** for real, and removes it with **PolyBLEP**.
