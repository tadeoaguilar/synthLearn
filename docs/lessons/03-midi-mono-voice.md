# Lesson 03: MIDI, a Playable Mono Voice, and Smoothing

**Goal:** play the synth from a keyboard in Ableton: notes at the right pitch, louder when you hit harder, starting on the exact sample, gliding between keys, and never clicking. Understand every line of:
- `dsp/include/synth/midi/Midi.h`: MIDI bytes → events, note → Hz, velocity → gain
- `dsp/include/synth/util/LinearSmoother.h`: ramps instead of jumps
- `dsp/include/synth/voice/NoteStack.h` and `MonoVoice.h`: which note plays, and how
- `dsp/include/synth/engine/SynthEngine.h`: sample-accurate block splitting
- `plugin/PluginProcessor.*`: parameters, atomics, and MIDI from the host

---

## 1. Concept

### 1.1 MIDI: notes as tiny messages

MIDI (1983) describes *what a player did*, not sound. Each event is 1-3 bytes:

```
 status byte      data 1          data 2
 1001 cccc        0nnn nnnn       0vvv vvvv        note on:  channel c, note n, velocity v
 1000 cccc        0nnn nnnn       0vvv vvvv        note off
 1011 cccc        0kkk kkkk       0xxx xxxx        control change: controller k, value x
```

- The **status byte** always has its top bit set (≥ 0x80). Its high nibble is the message type, and its low nibble is the **channel** (0-15, shown to users as 1-16). Data bytes always have the top bit clear, so they're 7-bit: 0-127.
- **Note number**: 60 is middle C (C4), 69 is A4. Each step of 1 is one piano key (a **semitone**).
- **Velocity**: how fast the key went down, 1-127. Musically, how hard you played.
- **Note on with velocity 0 means note off.** Keyboards do this so they can keep sending the same status byte ("running status"). Every MIDI parser has to handle it, and forgetting it causes stuck notes.
- **Controllers 120/123** (*all sound off* / *all notes off*) are the panic button. Ableton sends them when you stop the transport.

In a plugin, the host gives you the MIDI for this block with a **sample position** for each event: "note on at sample 300 of these 512".

### 1.2 Pitch: 12-tone equal temperament

Pitch perception is logarithmic (Lesson 01, exercise 1): each **octave** doubles the frequency. Western tuning divides the octave into 12 equal *ratios*, not 12 equal steps in Hz. So each semitone multiplies the frequency by the same factor, 2^(1/12) ≈ 1.0595.

### 1.3 Monophonic playing: priority, legato, glide

A **mono** synth (a classic bass or lead synth) plays one note at a time, so it needs rules for overlapping keys:
- **Last-note priority**: the newest key wins. Hold C, press E: you hear E. Release E while C is still held, and it **falls back** to C. (Other synths use lowest-note or highest-note priority.)
- **Legato**: when a new note takes over a sounding one, the sound isn't restarted, only the pitch changes. That lets you play smooth, connected lines.
- **Glide** (portamento): instead of jumping, the pitch *slides* to the new note over a set time. It's the signature sound of TB-303 lines and lead synths. It only happens legato; a note from silence starts at its own pitch.

### 1.4 Clicks and zipper noise

Our ears are very sensitive to **discontinuities**. When a waveform jumps instantly (a note cut off mid-cycle, or a gain that steps from 1.0 to 0.5), the jump contains energy at *all* frequencies, and you hear a **click**. You heard one in Lesson 01, exercise 5.

Parameters change in steps too. The host updates a knob value once per block, so turning a knob slowly makes a staircase of small jumps a few ms apart. That's heard as a buzzy **zipper noise**.

The fix for both is the same: **never jump, ramp**. Spread every change over a few milliseconds. Over 5 ms a ramp is too short to hear as a fade, but long enough to remove the click.

### 1.5 Timing: sample-accurate events

A block is 512 samples (10.7 ms at 48 kHz). If the synth handled all of a block's MIDI at the start of the block, a note scheduled for sample 300 would start 300 samples (6 ms) early. The error would also be *different* for every note and change when you change the buffer size. Drums would flam, arpeggios would sound sloppy, and a bounce would differ from what you heard while playing.

Instead the engine **splits the block** at each event: render samples 0-299, apply the note-on, render 300-511. Every note starts on its exact sample, whatever the buffer size.

### 1.6 Parameters and automation

A **parameter** is a value the host knows about: it can draw it as a knob, **automate** it (draw a curve in Ableton's arrangement), map it to a MIDI controller, and save it with the Live set. We add two:

| Parameter | Range | What it does |
|---|---|---|
| Level | −60 to 0 dB (default −12) | Output volume, smoothed over 20 ms |
| Glide | 0 to 2000 ms (default 0) | Time to slide between legato notes |

## 2. Math

### Note number → frequency

```
f(n) = 440 · 2^((n − 69) / 12)

n = 69 (A4) → 440 Hz        n = 81 (A5) → 880 Hz        n = 60 (C4) → 261.63 Hz
```

`n` doesn't have to be an integer. Musicians divide the semitone into 100 **cents**, so `n = 69.05` is A4 + 5 cents. Glide passes through fractional notes; pitch bend and vibrato (later) produce them too.

### Velocity → gain

We use a square law, `gain = (v / 127)²`. In dB (Lesson 00):

| Velocity | v/127 | gain | dB |
|---|---|---|---|
| 127 | 1.0 | 1.0 | 0 |
| 64 | 0.50 | 0.25 | −12 |
| 32 | 0.25 | 0.063 | −24 |
| 1 | 0.008 | 0.00006 | −84 |

Each halving of velocity is −12 dB, so the full range of the keyboard spans a usable range of loudness. With a linear curve (gain = v/127), velocity 64 would only be −6 dB, and soft playing would barely sound softer.

### The linear ramp

To go from `current` to `target` in `N` samples:

```
step = (target − current) / N           N = rampMs · fs / 1000
each sample: current += step            (after N samples, current = target)
```

5 ms at 48 kHz is N = 240. If a new target arrives mid-ramp, we compute a new `step` from wherever `current` is, so the output never jumps.

### Glide in semitones, not Hz

Glide from C3 (130.8 Hz) to C5 (523.3 Hz) over 1 s:
- **Linear in Hz**: reaching C4 (261.6 Hz) takes (261.6 − 130.8) / (523.3 − 130.8) = **⅓ s**, and the second octave takes ⅔ s. The slide sounds like it starts fast and then drags.
- **Linear in note number**: 48 → 72, so each octave takes **½ s**. It sounds even.

So we smooth the note number and convert to Hz every sample while gliding. This is a general rule: **smooth in the domain the ear perceives**.

### Timing error without splitting

Handling events at block start is off by up to `(N − 1) / fs`: 10.6 ms at N = 512, 42.6 ms at N = 2048. A drummer notices about 10 ms.

## 3. CS mapping

| Audio idea | CS idea |
|---|---|
| MIDI message | A **binary protocol**: bit fields packed into bytes, decoded with masks (`& 0xF0`, `& 0x7F`) |
| `parseMidi` returning nothing for unknown messages | **`std::optional<T>`**: "a T or nothing" without a pointer, exception or magic value. Like `Option`/`Maybe`, or a nullable type in Kotlin/TypeScript |
| Event with a sample offset | A **timestamped event queue**: sort by time, process in order |
| Block splitting | **Discrete-event simulation**: advance the clock to the next event, apply it, repeat |
| Held keys | A **stack with arbitrary removal**, fixed capacity (an **array-backed list**, bounded at 128) |
| Smoother | **Linear interpolation** over time; also a tiny **state machine** (idle / ramping) |
| Parameter shared GUI ↔ audio | A **data race** to prevent: `std::atomic<float>` gives tear-free, visible, lock-free reads |
| `events_.reserve()` | **Pre-allocation**: `push_back` within capacity never reallocates, so the audio thread never calls the allocator |
| Clamp event offsets | **Never trust input across a boundary**: the host is external code, so validate before indexing memory |
| `exactlyEqual` | **Make intent explicit**: the code says "I mean bit-exact" instead of silencing a warning |

## 4. Code walkthrough

### 4.1 `Midi.h`

```cpp
struct MidiEvent
{
    enum class Type : std::uint8_t { NoteOn, NoteOff, AllNotesOff };
    Type type = Type::NoteOn;
    int note = 0;
    float velocity = 0.0f;
    int sampleOffset = 0;
};
```

- **`struct`** is a `class` whose members are public by default. By convention it's used for plain data with no invariants to protect.
- **`enum class`** is a *scoped*, strongly typed enum. You write `MidiEvent::Type::NoteOn`, it doesn't convert to `int` silently, and its names don't leak into the surrounding scope. Prefer it over the old C `enum`. `: std::uint8_t` sets the storage size to 1 byte.
- **Default member initializers** again: a default-constructed `MidiEvent` is fully defined.
- Note that the struct doesn't depend on JUCE. The plugin converts JUCE's MIDI into these, and the engine and tests only ever see `synth::MidiEvent`.

The decoder:

```cpp
[[nodiscard]] inline std::optional<MidiEvent> parseMidi(const std::uint8_t* data, int size,
                                                        int sampleOffset) noexcept
{
    if (data == nullptr || size < 3)
        return std::nullopt;
    const int kind = data[0] & 0xF0;   // high nibble: type; low nibble: channel
    ...
    switch (kind)
    {
    case 0x90:
        ev.type = d2 > 0 ? MidiEvent::Type::NoteOn : MidiEvent::Type::NoteOff;
        return ev;
```

- `& 0xF0` is a **bit mask**: it keeps the high 4 bits and zeroes the channel bits, so every channel looks the same ("omni" mode). `& 0x7F` keeps 7 bits, which defends against a malformed data byte.
- **`std::optional`** holds its value *inside* itself, with no heap allocation, so it's safe on the audio thread. `return ev;` wraps the value automatically; `return std::nullopt;` means "nothing". The caller tests it with `if (const auto ev = parseMidi(...))` and reads it with `*ev`.
- **`inline`** on a function defined in a header: every `.cpp` that includes the header gets a copy of the definition, and `inline` tells the linker they're all the same function rather than a "duplicate symbol" error.
- `midiNoteToHz` uses `std::exp2(x)` (2 to the power x), which is clearer and a little faster than `std::pow(2.0, x)`. `a4Hz = 440.0` is a **default argument**, so `midiNoteToHz(69, 432.0)` tunes the whole synth down.

### 4.2 `LinearSmoother.h`: a class template

```cpp
template <std::floating_point T>
class LinearSmoother
{
    ...
    T current_ = 0;
    T target_ = 0;
    T step_ = 0;
};
```

Lesson 00 used `template <std::floating_point T>` on a *function*. Here it's on a *class*: `LinearSmoother<float>` and `LinearSmoother<double>` are two separate classes generated from one source. We use both. Gain is `float` (it multiplies audio), and pitch is `double` (it feeds the phase increment, see Lesson 01).

The core:

```cpp
void setTarget(T value) noexcept
{
    if (exactlyEqual(value, target_))
        return;   // already heading there: don't restart the ramp
    target_ = value;
    if (rampSamples_ == 0) { setCurrentAndTarget(value); return; }
    remaining_ = rampSamples_;
    step_ = (target_ - current_) / static_cast<T>(remaining_);
}

T getNextValue() noexcept
{
    if (remaining_ > 0)
    {
        current_ += step_;
        if (--remaining_ == 0)
            current_ = target_;   // land exactly, despite rounding in step_
    }
    return current_;
}
```

- The early `return` matters: the host sends every parameter **every block**, mostly unchanged. Restarting the ramp each time would mean it never finished.
- `current_ = target_` at the end snaps away rounding error. After 240 additions of an inexact `step_`, `current_` could be 0.9999999 instead of 1. That's harmless for a gain, but `isActive()` later asks "is the gain exactly 0?", so it must land exactly.
- Why `exactlyEqual` and not `==`? JUCE's warning flags include `-Wfloat-equal`, because `==` on floats is usually a bug (`0.1f + 0.2f != 0.3f`). Here, though, we really mean "the exact same bits as last time", so [`ExactlyEqual.h`](../../dsp/include/synth/util/ExactlyEqual.h) states that intent in its name (JUCE has `juce::exactlyEqual` for the same reason). Tests still compare with matchers.

### 4.3 `NoteStack.h`: fixed capacity, no allocation

```cpp
std::array<std::uint8_t, kCapacity> notes_{};   // 128 bytes, inside the object
int size_ = 0;

bool remove(int note) noexcept
{
    const auto end = notes_.begin() + size_;
    const auto it = std::find(notes_.begin(), end, static_cast<std::uint8_t>(note));
    if (it == end)
        return false;
    std::copy(it + 1, end, it);   // shift the newer notes down one slot
    --size_;
    return true;
}
```

- `std::array<T, N>` is a fixed-size array that lives inside the object, unlike `std::vector`, whose elements live on the heap. 128 notes × 1 byte = 128 bytes. Since a note can be held at most once, 128 slots can never overflow. That's a bound **proved by the domain**, not guessed.
- **Iterators**: `begin()`, `end` and `it` are pointer-like positions in the array. `std::find` returns `end` for "not found", the C++ equivalent of `indexOf` returning −1.
- `std::copy(it + 1, end, it)` shifts the tail left by one. That's O(n), but n is the number of keys held, rarely more than 10, which is fast.

### 4.4 `MonoVoice.h`: oscillator plus two smoothers

```cpp
void noteOn(int note, float velocity) noexcept
{
    if (isActive())
        pitch_.setTarget(static_cast<double>(note));            // legato: glide
    else
    {
        osc_.reset();                                            // from silence: phase 0
        pitch_.setCurrentAndTarget(static_cast<double>(note));   // no glide
    }
    updateFrequencyIfSettled();
    amp_.setTarget(velocityToGain(velocity));
}

float process() noexcept
{
    if (!isActive())
        return 0.0f;   // silent: skip the oscillator entirely
    if (pitch_.isSmoothing())
        osc_.setFrequency(midiNoteToHz(pitch_.getNextValue()));
    return osc_.process() * amp_.getNextValue();
}
```

- `amp_` is the only "envelope": it ramps to the velocity gain on note on and to 0 on note off, over `kDeclickMs` = 5 ms. That's enough to remove clicks, but it makes every note an abrupt organ-like on/off. Step 4 replaces it with an ADSR.
- `exp2` costs a bit, so the frequency is recomputed only **while gliding**. When the glide time is 0, or the smoother has already arrived, `updateFrequencyIfSettled()` sets it once.
- `isActive()` is true while there's sound or while fading out. When it's false, `process()` doesn't even run the oscillator, which saves CPU. That matters in Step 6 with 16 voices.

### 4.5 `SynthEngine.h`: block splitting

```cpp
void processBlock(float* const* channels, int numChannels, int numSamples,
                  std::span<const MidiEvent> events = {}) noexcept
{
    float* out = channels[0];
    int pos = 0;
    for (const MidiEvent& ev : events)
    {
        const int eventPos = std::clamp(ev.sampleOffset, pos, numSamples);
        render(out + pos, eventPos - pos);   // audio *before* the event
        handleEvent(ev);                     // the event, exactly here
        pos = eventPos;
    }
    render(out + pos, numSamples - pos);     // the rest of the block
    ...
}
```

This is the heart of the lesson. Read it as "discrete-event simulation": `pos` is the clock, and each event advances the clock to its time, then changes the state.

- **`std::span<const MidiEvent> events = {}`**: a non-owning view (Lesson 01). It accepts a `std::vector`, a `std::array` or nothing at all (`= {}` is an empty span), and it copies nothing.
- **`out + pos`**: pointer arithmetic. It's the address of sample `pos`, so `render` writes into the middle of the buffer.
- **`std::clamp(ev.sampleOffset, pos, numSamples)`**: the offset comes from the host, which is outside our control. If it were negative, beyond the block, or out of order, `render` would write outside the buffer: **memory corruption on the audio thread**. Clamping costs nothing and makes that impossible. One test sends offsets of −50 and 100000 on purpose.
- There's no early return for `numSamples == 0`: a note-on delivered in an empty block is still applied.

`handleEvent` implements last-note priority with the `NoteStack`:

```cpp
case MidiEvent::Type::NoteOff:
{
    const bool wasTop = !heldNotes_.empty() && heldNotes_.top() == ev.note;
    if (!heldNotes_.remove(ev.note))
        break;                            // wasn't held: ignore
    if (heldNotes_.empty())
        voice_.noteOff();                 // last key up: fade out
    else if (wasTop)
        voice_.glideTo(heldNotes_.top()); // fall back to the previous key
    break;
}
```

The braces `{ }` around the `case` are needed because it declares a variable (`wasTop`). Without them, the variable's scope would leak into the following `case` labels, and C++ refuses to compile a jump over its initialization.

### 4.6 `PluginProcessor`: parameters and atomics

**Declaring parameters.** `juce::AudioProcessorValueTreeState` (APVTS) owns the parameters, tells the host about them, and stores them for save/restore:

```cpp
std::make_unique<AudioParameterFloat>(
    ParameterID{ ParamIDs::level, 1 }, "Level",
    NormalisableRange<float>(-60.0f, 0.0f, 0.1f),
    synth::SynthEngine::kDefaultLevelDb,
    AudioParameterFloatAttributes().withLabel("dB")),
```

- The **ID** (`"level"`) is what the host saves in your Live set and attaches automation to. Never rename it; the display name ("Level") can change freely. The `1` is a version hint that VST3 and AU use.
- `std::make_unique<T>(...)` creates a heap object owned by a `std::unique_ptr`, a pointer that deletes its object automatically and can't be copied, only moved. Ownership passes to the APVTS here. This allocation happens in the constructor, not on the audio thread.
- `NormalisableRange` maps the knob's 0-1 travel to the real range. `setSkewForCentre(200)` on glide puts 200 ms at the middle of the knob, so the short times you use most get more of its travel.

**Reading parameters on the audio thread:**

```cpp
std::atomic<float>* levelDb_ = parameters_.getRawParameterValue(ParamIDs::level);   // constructor
...
engine_.setLevelDb(levelDb_->load(std::memory_order_relaxed));                      // processBlock
```

Here's the problem. The host or GUI thread writes a parameter whenever the user turns a knob or automation plays, and the audio thread reads it at the same moment. If the value were a plain `float`:

1. It's a **data race**, which the C++ standard says is *undefined behavior*: the compiler may assume no other thread changes the value.
2. In practice, the optimizer can **keep the value in a register** and never re-read memory, so the audio thread never sees the knob move. On some CPUs a read could also be **torn**: half old bytes, half new.

`std::atomic<float>` fixes this. Every `load()` really reads memory and sees a complete value written by some `store()`. On x86-64 and ARM64 a 4-byte atomic is just an ordinary aligned load or store, so it's **lock-free**, which the test `STATIC_REQUIRE(std::atomic<float>::is_always_lock_free)` checks at compile time. With a lock-free atomic there's no mutex, no priority inversion (Lesson 02), and essentially zero cost.

`std::memory_order_relaxed` means "I need this one value to be atomic, but no ordering relative to other memory". That's correct for independent knobs. It wouldn't be enough to *publish* a larger structure (write data, then set a "ready" flag): that needs `release`/`acquire` ordering, which we'll meet when the GUI starts sending more than single numbers.

**Atomics fix *safety*, the smoother fixes *sound*.** The engine sees each new value once per block, as a step, and the 20 ms `level_` smoother turns the step into a ramp, which removes the zipper noise.

**MIDI from JUCE to our events:**

```cpp
events_.clear();
for (const auto metadata : midi)
{
    if (events_.size() == events_.capacity())
        break;
    if (const auto ev = synth::parseMidi(metadata.data, metadata.numBytes,
                                         metadata.samplePosition))
        events_.push_back(*ev);
}
```

`events_` is a `std::vector` member whose capacity was set once, in the constructor (`reserve(1024)`). `clear()` sets size to 0 but **keeps the capacity**, and `push_back` while `size() < capacity()` is guaranteed not to reallocate. We check that before every push. So on the audio thread the vector never touches the allocator. If a block somehow carried more than 1024 events, the extra ones would be dropped instead of allocating.

**State.** With parameters present, the host expects `getStateInformation` to save them (Ableton calls it when you save a set), and pluginval checks this: it sets random values, saves, changes them, restores, and compares. `parameters_.copyState()` → XML → binary covers it in a few lines. Step 13 adds presets and versioning.

The editor is still `GenericAudioProcessorEditor`, and it now shows two sliders.

## 5. Build, play, listen

```bash
cmake --preset mac                  # new files: re-configure
cmake --build --preset mac-release  # Release is what you want in Live
ctest --preset mac-release
```

Quit Live before building, then start it again to load the new build (Live keeps the old binary in memory until it quits). For setup, the computer keyboard, automation and troubleshooting, see [docs/RUNNING.md](../RUNNING.md). Then:

1. **Play** with a MIDI keyboard, or Live's computer keyboard (press `M`, then use the A-K row). The synth is now silent until you play.
2. **Velocity**: play softly and hard (with the computer keyboard, `C`/`V` change the velocity).
3. **Mono priority**: hold one key, press another, release the second. Pitch falls back.
4. **Glide**: open the device's parameters (the triangle in its title bar, or the plugin window), set Glide to ~150 ms and play overlapping notes. Then play detached (non-overlapping) notes: no glide, as designed.
5. **Automation**: in Arrangement view, draw a Level automation curve with sharp steps. Listen for zipper noise (there shouldn't be any).

## 6. Tests

| File | Tag | Proves |
|---|---|---|
| [MidiTests.cpp](../../tests/MidiTests.cpp) | `[midi]` | Note → Hz (A4, octaves, middle C, semitone ratio, quarter tones, A = 432); velocity curve; note on/off; velocity-0 note off; omni channel; all notes off; unknown messages ignored |
| [LinearSmootherTests.cpp](../../tests/LinearSmootherTests.cpp) | `[smooth]` | Linear ramp that lands exactly; turning around mid-ramp without a jump; repeated target doesn't restart; zero ramp; ramp length scales with sample rate |
| [NoteStackTests.cpp](../../tests/NoteStackTests.cpp) | `[notestack]` | Last-note priority, fall-back, releasing older keys, re-pressing, all 128 notes |
| [MonoVoiceTests.cpp](../../tests/MonoVoiceTests.cpp) | `[voice]` | First note doesn't glide; legato glide is linear in semitones (halfway = F#); glide 0; fade-out in 5 ms; silent by default |
| [SynthEngineTests.cpp](../../tests/SynthEngineTests.cpp) | `[engine]` `[timing]` | Pitch by zero crossings (A5 = 880 Hz); note starts on its exact sample; **identical output for any block sizes**; note-on in a zero-sample block; hostile offsets clamped; mono priority by measured frequency; note off has no click (max sample-to-sample step); level smoothing; no allocation with MIDI; atomics are lock-free |

`render()` in the engine tests acts as a tiny host: it chops time into blocks and gives each block the events that fall inside it, with block-relative offsets. Run one area with e.g. `build/tests/Debug/synth_tests "[timing]"`.

## 7. Exercises

1. **Hear the click:** set `MonoVoice::kDeclickMs` to `0.0`. Run `ctest --preset mac-debug -R click`: both the voice's "fades out within the declick time" and the engine's "fades out instead of clicking" tests fail. Run `build/tests/Debug/synth_tests "[smooth]"` to see the size of the jump. Build Release, play short notes in Live, and listen. Undo it.
2. **Break the timing:** in `SynthEngine::processBlock`, replace `std::clamp(ev.sampleOffset, pos, numSamples)` with `pos` (every event at the start of the remaining block). Which tests fail, and why does "output does not depend on the block size" catch it? In Live, program a fast 1/32-note pattern, set the buffer to 2048, and compare with the correct version. Undo it.
3. **Glide in Hz:** change `MonoVoice` so the smoother works in Hz instead of semitones (smooth `midiNoteToHz(note)` and call `osc_.setFrequency` with the smoothed value). Glide two octaves over 1 s and compare by ear. The test "legato glides evenly in semitones" fails: by how much? Undo it.
4. **Velocity feel:** try `return velocity;` (linear) and `return velocity * velocity * velocity;` (cubic) in `velocityToGain`. Which feels most natural on your keyboard? Many synths make this curve a user setting.
5. **Low-note priority:** add a `lowest()` method to `NoteStack` and use it in `SynthEngine` instead of `top()` (in both note on and note off). Write a test for it. Classic Moog synths worked this way.
6. **Pitch bend (stretch):** pitch bend is `0xEn lsb msb`, a 14-bit value `(msb << 7) | lsb` from 0 to 16383, where 8192 is the center. Add a `PitchBend` event type, parse it (test it!), and add ±2 semitones × bend to the note in `MonoVoice`. Should the bend itself be smoothed? Why?
7. **Think ahead:** the voice turns on and off over 5 ms. Real instruments have a shape: a piano's attack is instant but its sound decays, and a violin swells. How would you describe that shape with four numbers? (Step 4: ADSR.)

**Next:** Lesson 04 replaces the on/off gate with an ADSR envelope: attack, decay, sustain, release, with exponential curves, built as a finite state machine.
