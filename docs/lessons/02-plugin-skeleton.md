# Lesson 02: The Plugin Skeleton: Ableton Calls Us

**Goal:** turn the sine oscillator into a real plugin that Ableton loads and calls in real time, pass **pluginval**, and understand every line of:
- `dsp/include/synth/engine/SynthEngine.h`: the engine the plugin drives
- `plugin/PluginProcessor.h` / `.cpp`: the JUCE `AudioProcessor`
- `plugin/CMakeLists.txt`: how JUCE turns that into a `.vst3`, an AU `.component` and a standalone app
- `tests/support/AllocationCounter.*`: a test tool that catches allocation on the audio path

In Lesson 01 *our* loop called the oscillator and wrote a file. Now the loop belongs to Ableton.

---

## 1. Concept: the audio callback

A plugin is not a program. It has no `main()`. It is a **shared library** that a **host** (Ableton, Logic, pluginval) loads, and the host calls functions in it when it needs something:

```
              Ableton's audio thread, forever:
┌──────────────────────────────────────────────────────────────┐
│ 1. take the next N samples of MIDI and audio for each track  │
│ 2. for each plugin on the track: plugin.processBlock(buffer) │ ◄── our code
│ 3. mix all tracks, send the buffer to the sound card         │
│ 4. wait until the sound card wants the next N samples        │
└──────────────────────────────────────────────────────────────┘
```

This is exactly the loop in `render_sine.cpp`, except someone else owns it and the sound card sets the pace.

### Buffer size and latency

The sound card asks for audio in **blocks** (buffers) of N samples. You choose N in Ableton under *Settings → Audio → Buffer Size*. While the card plays one block, the host computes the next one. So:

- **Latency**: a sample you compute now is heard about one block later (more in practice, since driver and converters add their own). Press a key and the note starts that much later.
- **Deadline**: the next block must be ready in **N / fs seconds**. If it is late, the card has nothing to play: you hear a **click or dropout** (Ableton calls it an *xrun* or shows the CPU meter turning red).

| Buffer (samples) | at 48 kHz | Feels like |
|---|---|---|
| 32 | 0.67 ms | Instant; very little time per block |
| 128 | 2.67 ms | Typical for playing live |
| 512 | 10.7 ms | Noticeable delay when you play a key; fine for mixing |
| 2048 | 42.7 ms | Clearly late; safe for heavy projects |

Small buffers mean low latency but a tight deadline, and the fixed cost of each call (overhead) is paid more often. Large buffers are the reverse. **The total work per second is the same.** Only how it's chopped up and how much slack you have changes.

### Instruments, buses and channels

- An **instrument** (a synth) has no audio input. It takes **MIDI** and produces audio. In Ableton it goes on a MIDI track. An **effect** takes audio in and returns audio out.
- A **bus** is a group of channels the plugin exposes: we have one output bus, *stereo* (2 channels: left and right), and accept *mono* too. The host proposes layouts and we say yes or no (`isBusesLayoutSupported`).
- **Formats**: VST3 (Steinberg, cross-platform), **AU** (Audio Unit, Apple only) and AAX (Pro Tools). Ableton on macOS loads both VST3 and AU. JUCE writes the format-specific glue, so we write the processor once. The **Standalone** app wraps the same processor in a tiny host, which is handy for a quick listen.

## 2. Math: the CPU budget

The time you have for one block:

```
T_block = N / fs                         128 / 48000 = 2.67 ms
```

**DSP load** is the fraction of that you use:

```
load = (time spent in processBlock) / T_block
```

If our `processBlock` takes 0.1 ms for a 128-sample block, load = 0.1 / 2.67 ≈ 3.7%. But the budget is shared: every other track and plugin in the set comes out of the same 2.67 ms, and the OS can interrupt us at any moment. That's why audio code is written for the **worst case**, not the average. One block that takes 3 ms is a click, even if the average is 0.1 ms.

Per sample, the budget is tiny: 1 / 48000 s ≈ **20.8 µs per sample** for *everything* in the set. A modern core runs very roughly 50 000-100 000 simple instructions in that time, and we'll eventually spend them on 16 voices × several oscillators, filters, envelopes and effects (Step 12 measures this).

## 3. CS mapping

| Audio idea | CS idea |
|---|---|
| Host calls `processBlock` | **Inversion of control** ("don't call us, we'll call you"), the same as an event handler or a web framework calling your route function |
| Plugin binary | A **shared library** (`.dylib` inside a `.vst3`/`.component` bundle; a `.dll` on Windows). The host opens it at runtime (`dlopen` / `LoadLibrary`) and looks up one exported **factory function** by name |
| `createPluginFilter()` | **Factory pattern**: the host doesn't know our class; it gets a base-class pointer (`juce::AudioProcessor*`) and calls virtual functions on it |
| `override` | **Dynamic dispatch** through a vtable: an interface (`AudioProcessor`) implemented by our class |
| Audio thread | A **real-time thread** with a **deadline**. Being right but late is the same as being wrong |
| No `new`/locks/I/O | Only call code with **bounded worst-case time**. `malloc` may lock or ask the OS for memory; a mutex may be held by the (low-priority) GUI thread → **priority inversion** |
| Message thread vs audio thread | Two threads touching one object: `prepareToPlay`, the editor and state run on the message (GUI) thread; `processBlock` on the audio thread. Sharing data between them safely is Step 3's topic (atomics) |
| Non-interleaved buffer | `float* const*`: an **array of pointers to arrays**, one per channel, rather than `LRLRLR…` in one array |
| Denormals | IEEE 754 **subnormal** numbers: values below ~1.2·10⁻³⁸ that many CPUs handle in slow microcode. Flushing them to zero trades negligible accuracy for predictable speed |
| `FetchContent` | **Dependency management**: CMake downloads JUCE at a pinned tag, like a lockfile entry |
| `AllocationCounter` | **Link-time substitution**: C++ lets a program replace the global `operator new`, so a test can observe every allocation |

## 4. Code walkthrough

### 4.1 The engine: `SynthEngine.h`

The plugin doesn't talk to the oscillator directly. It talks to one `synth::SynthEngine`, in `dsp/`:

```cpp
void prepare(double sampleRate, int maxBlockSize) noexcept;
void reset() noexcept;
void processBlock(float* const* channels, int numChannels, int numSamples) noexcept;
```

Why the extra class? Everything the synth will grow into (voices, filters, effects) goes behind this one interface, and it stays **pure C++**: the tests drive it exactly as a host would, with no JUCE and no DAW. The plugin becomes a translator, which is the architecture of [ARCHITECTURE.md](../ARCHITECTURE.md) §1.

`processBlock` renders the mono sine into channel 0, multiplies it by `dbToGain(-18)`, then `std::copy`s it into every other channel. No temporary buffer is needed, so there is nothing to allocate.

Read the parameter type right to left: `float* const* channels` is "a pointer to (const pointer to float)". We may write samples (`float*`), but not swap a channel's pointer for another (`const`). That matches what the host gives us: it owns the memory, we fill it.

`numSamples` is **not** always `maxBlockSize`. Hosts send shorter blocks (at loop boundaries, at automation points, during offline bounce), and some send 0. The first test proves the output doesn't depend on how the host chops up time.

### 4.2 The processor: `PluginProcessor.h`

```cpp
class SynthLabProcessor final : public juce::AudioProcessor
{
public:
    void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;
    ...
private:
    synth::SynthEngine engine_;
};
```

New C++ here:
- **`: public juce::AudioProcessor`**: **inheritance**. `AudioProcessor` declares about 20 `virtual` functions. The host only ever holds an `AudioProcessor*` and calls through it. Our class supplies the implementations.
- **`override`**: tells the compiler "this must replace a virtual function of the base class". Misspell the name or get a parameter type wrong, and you get a compile error instead of a silent new function the host never calls. Always write it.
- **`final`**: nobody may inherit from `SynthLabProcessor`. It documents intent and lets the compiler skip some virtual dispatch.
- **`engine_` is a member, not a pointer**: it lives *inside* the processor object, so it's created and destroyed with it. No `new`, no `delete`, nothing to leak.
- **`JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR`**: a macro that `= delete`s the copy operations (as in Lesson 01's `WavWriter`) and, in Debug builds, counts live instances so JUCE can warn you at exit if one leaked.

The programs (`getNumPrograms`…) and state (`getStateInformation`…) functions are empty but required: they're pure virtual in the base class, so the class can't be instantiated without them. They come to life in Step 13.

### 4.3 The processor: `PluginProcessor.cpp`

**Constructor:**

```cpp
: AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true))
```

This is the base-class part of the **member initializer list**: before our constructor body runs, the `AudioProcessor` base is built with "no inputs, one stereo output, enabled by default". `BusesProperties().withOutput(...)` is the **builder pattern**: each call returns a modified copy, so calls chain.

**`prepareToPlay`** runs on the message thread before audio starts, and again if you change the sample rate or buffer size in Ableton. It's the only place we can allocate. Here it logs with `DBG` (compiled out in Release) and forwards to `engine_.prepare`.

**`processBlock`**, the real-time function:

```cpp
juce::ScopedNoDenormals noDenormals;
engine_.processBlock(buffer.getArrayOfWritePointers(),
                     buffer.getNumChannels(),
                     buffer.getNumSamples());
```

- `ScopedNoDenormals` is RAII again (Lesson 01): its constructor sets the CPU's flush-to-zero flags, and its destructor restores them when `processBlock` returns. A sine never produces denormals, but filters and reverbs decaying toward silence do (Steps 7, 10). It's in place from day one.
- `getArrayOfWritePointers()` gives the `float* const*` our engine expects. This is the whole "translation": JUCE type in, plain C++ out.
- The `MidiBuffer` parameter is unnamed (`/*midi*/`) because we ignore it. That's why the tone **plays constantly**; Step 3 makes it respond to notes.

**The factory function:**

```cpp
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SynthLabProcessor();
}
```

This is the one function the JUCE format wrappers call to create an instance. It returns a raw owning pointer, which modern C++ avoids, but this is a fixed C-style plugin boundary. The wrapper takes ownership immediately (into a `std::unique_ptr`). `JUCE_CALLTYPE` pins the calling convention, which matters on 32-bit Windows and is harmless elsewhere.

`createEditor` returns JUCE's `GenericAudioProcessorEditor`, which draws a control for each parameter. We have none yet, so it's an empty window until Step 3 adds parameters and Step 11 builds a real GUI.

### 4.4 The build: `plugin/CMakeLists.txt`

The top-level `CMakeLists.txt` now fetches JUCE (pinned to a tag) and adds `plugin/`. Two details:
- `project(... LANGUAGES C CXX)`: JUCE compiles a few C sources.
- `SYNTHLAB_BUILD_PLUGIN` is an option, so `-DSYNTHLAB_BUILD_PLUGIN=OFF` builds only the DSP library and tests without downloading JUCE.

`juce_add_plugin(synthLab ...)` creates a **shared-code** static library (`libsynthLab_SharedCode.a`, all our code plus JUCE) and one thin target per format that links it into the right bundle. The settings that matter:

| Setting | Meaning |
|---|---|
| `PLUGIN_MANUFACTURER_CODE Slab`, `PLUGIN_CODE Syl1` | Four-character IDs. Hosts use them (plus the name) to recognize the plugin in saved sets. **Never change them after you've saved a Live set that uses the plugin**, or Live won't find it |
| `IS_SYNTH TRUE`, `NEEDS_MIDI_INPUT TRUE` | An instrument on a MIDI track |
| `VST3_CATEGORIES Instrument Synth`, `AU_MAIN_TYPE kAudioUnitType_MusicDevice` | Where it appears in the browser: *Plug-Ins*, as an instrument |
| `COPY_PLUGIN_AFTER_BUILD` | On macOS, every build copies the plugin into `~/Library/Audio/Plug-Ins/VST3` and `.../Components`, where Ableton looks |

`juce_recommended_warning_flags` turns on JUCE's own warning set. With it, plus our `-Wall -Wextra -Wpedantic` from `synth::dsp`, the build is warning-free. (Xcode's `libtool` notes that two JUCE files "have no symbols". Those are JUCE modules we don't use, ARA and LV2, compiled empty. They're harmless and not compiler warnings.)

### 4.5 Proving "no allocation": `AllocationCounter`

The rule "no `new` on the audio thread" is easy to break without noticing: one `std::vector` copy or `std::string` hidden in a helper is enough. So we make the test suite check it.

C++ lets a program **replace** the global allocation functions. If any `.cpp` in the executable defines `void* operator new(std::size_t)`, the linker uses it instead of the standard library's, for every allocation in the program:

```cpp
void* operator new(std::size_t size)
{
    gAllocations.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(size == 0 ? 1 : size))
        return p;
    throw std::bad_alloc{};
}
```

- The counter is a `std::atomic<long>` because any thread may allocate. `memory_order_relaxed` is the cheapest atomic: we only need the count to be exact, not to order other memory operations (Step 3 goes deeper on atomics).
- `new` must never return `nullptr`, even for size 0, hence the `size == 0 ? 1 : size`.
- The matching `operator delete`s forward to `free`. Mixing them up (allocating with one allocator and freeing with another) would be undefined behavior.

The test uses it with RAII:

```cpp
synth::test::AllocationCounter allocations;    // snapshot the count
for (int block = 0; block < 100; ++block)
    engine.processBlock(buffer.channels.data(), 2, kMaxBlock);
CHECK(allocations.count() == 0);
```

A second test checks the counter itself counts. It calls `::operator new` explicitly, because the optimizer may legally delete a `new int` / `delete` pair it can see through. Without that check, a broken counter would make the first test pass for the wrong reason.

This is only in the **test** executable. The plugin uses the normal allocator.

## 5. Build, listen, validate

```bash
cmake --preset mac                 # once: downloads JUCE (a minute or two)
cmake --build --preset mac-debug   # builds tests + plugin, copies plugin into ~/Library/Audio/Plug-Ins
ctest --preset mac-debug
```

**Quick listen, no DAW:** `open build/plugin/synthLab_artefacts/Debug/Standalone/synthLab.app`. It plays a 440 Hz tone at −18 dBFS immediately. **Turn your volume down first.** In its *Options → Audio/MIDI Settings* you can change the buffer size and watch the latency number change.

**In Ableton Live:**
1. *Settings → Plug-Ins*: turn on **Use Audio Units v2** and/or **Use VST3 Plug-in System Folders**, then click **Rescan**.
2. In the browser: *Plug-Ins → synthLab* (under the VST3 or AU section, from the manufacturer "synthLab"). Drag it onto a MIDI track.
3. The tone starts as soon as the plugin is loaded. Mute the track or switch the device off with its power button to stop it.

Live keeps a plugin's binary loaded until it quits, so **quit Live before rebuilding** and start it again afterwards. Re-adding the device isn't enough. Step-by-step setup, the edit → build → listen loop and troubleshooting are in [docs/RUNNING.md](../RUNNING.md). Use Release builds for anything performance-related (`mac-release`); Debug builds are 5-20× slower.

**On Windows:** build, then copy `build\plugin\synthLab_artefacts\Debug\VST3\synthLab.vst3` (it's a folder) into `C:\Program Files\Common Files\VST3` (needs admin), and rescan in Live.

**pluginval** is an automated host from Tracktion that loads the plugin and stresses it: random sample rates and block sizes, many instances, state save/restore, calls from different threads. Download it from [github.com/Tracktion/pluginval/releases](https://github.com/Tracktion/pluginval/releases) and run:

```bash
pluginval.app/Contents/MacOS/pluginval --strictness-level 10 --validate-in-process \
    --validate build/plugin/synthLab_artefacts/Release/VST3/synthLab.vst3
```

Our VST3 and AU both pass at strictness 10, the maximum. (The AU run prints "Current program is −1": that's JUCE's AU wrapper reporting "no factory presets". It's a warning, not a failure.)

## 6. Tests

[tests/SynthEngineTests.cpp](../../tests/SynthEngineTests.cpp), run with `build/tests/Debug/synth_tests "[engine]"`:

| Test | Proves |
|---|---|
| output does not depend on the block size | Blocks of 1, 7, 128, **0**, 511… give the same samples as one big block |
| every channel gets the same signal | Left == right (a centered mono source) |
| output level is kLevelDb | Peak = `dbToGain(-18)` ≈ 0.126 |
| a zero-sample block is a no-op | Doesn't crash and doesn't advance the oscillator |
| mono output works | A 1-channel layout (which we accept) produces sound |
| processBlock never allocates | The real-time rule, enforced |
| the allocation counter actually counts | The guard itself works |
| reset restarts the tone | State handling |

The plugin layer itself is tested by pluginval rather than Catch2: it's thin, and what can go wrong there is host interaction, which is exactly what pluginval exercises.

## 7. Exercises

1. **Latency by ear:** in the Standalone app (Options), or in Ableton's *Settings → Audio*, set the buffer to 2048 and then to 64. Ableton shows the resulting input/output latency in ms. Compare with the table in §1.
2. **Break the rule:** in `SynthEngine::processBlock`, add `std::vector<float> temp(numSamples);` (add `#include <vector>`). Run `ctest --preset mac-debug -R allocates`. It fails, and the message shows how many allocations happened (one per block). Undo it.
3. **Miss the deadline:** in `PluginProcessor::processBlock`, add a busy wait of ~3 ms:
   ```cpp
   const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(3);
   while (std::chrono::steady_clock::now() < until) {}
   ```
   (`#include <chrono>`). Build Release, load it in Live at 128 samples (2.67 ms per block) and listen; then raise the buffer to 512. Why does the bigger buffer fix it? Undo it.
4. **See the host's choices:** build Debug, run the Standalone app from a terminal (`build/plugin/synthLab_artefacts/Debug/Standalone/synthLab.app/Contents/MacOS/synthLab`), change the buffer size and sample rate in its settings, and watch the `DBG` lines from `prepareToPlay`. Notice it's called again on every change.
5. **What `override` buys you:** in both `PluginProcessor.h` and `.cpp`, delete the trailing `const` from `isBusesLayoutSupported`. Rebuild: clang refuses (*"non-virtual member function marked 'override' hides virtual member function"*). The base class declares it `const`, so without it you'd be declaring a *different* function. Now also delete `override` from the header: it builds, with only a `-Woverloaded-virtual` warning, and the host would silently call `AudioProcessor`'s default instead of ours. That silent bug is what `override` turns into a compile error. Undo both changes.
6. **Think ahead:** the GUI will need to change the frequency while `processBlock` runs on another thread. What could go wrong if the GUI writes a `double` while the audio thread reads it? (Step 3: atomics and smoothing.)

**Next:** Lesson 03 reads the `MidiBuffer`: note-on and note-off, MIDI note number to Hz, velocity, splitting blocks at event positions for sample accuracy, and smoothing to avoid clicks.
