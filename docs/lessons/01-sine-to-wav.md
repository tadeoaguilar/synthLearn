# Lesson 01: A Sine Wave, Sample by Sample, into a WAV File

**Goal:** generate a 440 Hz sine wave, write it to `sine.wav`, listen to it, plot it, and understand every line of:
- `dsp/include/synth/oscillators/SineOscillator.h`: the oscillator
- `render/include/synth/render/WavWriter.h`: the file writer
- `render/render_sine.cpp`: the program that connects the two

---

## 1. Concept: digital audio is a list of numbers

Sound is air pressure changing over time. A microphone turns it into a voltage that changes over time. A computer can't store a continuous curve, so it **samples** it: it measures the value at regular instants and stores the numbers.

- **Sample rate** (`fs`): measurements per second. 48 000 Hz is standard for video and DAWs, and 44 100 Hz for CDs. At 48 kHz, one sample lasts 1/48000 s ≈ 20.8 µs.
- **Sample**: one number. Inside our engine it is a `float` in **[−1, +1]**, where ±1 is "full scale", the loudest value the output can represent. Anything beyond it **clips**: it is flattened and sounds harsh.

A sine wave is the simplest sound: one pure frequency with no harmonics. It sounds like a tuning fork or a test tone. It has three properties:

| Property | Meaning | Ear hears | Here |
|---|---|---|---|
| **Frequency** `f` | Cycles per second (Hz) | Pitch. 440 Hz = the note A4 | `setFrequency(440)` |
| **Amplitude** `A` | Peak height | Loudness (in dB, see Lesson 00) | `dbToGain(-6)` ≈ 0.5 |
| **Phase** `φ` | Where in the cycle we are | Nothing, for a single sine. It matters once waves are added together | `phase_` |

### Nyquist and aliasing

With `fs` samples per second, the highest frequency you can represent is **fs / 2**, the **Nyquist frequency** (24 kHz at 48 kHz). Above that you don't get an error. You get a *different, lower* frequency that produces exactly the same samples. This is called **aliasing**:

```
a frequency of  fs − f  produces the same samples as  −f  (same pitch, inverted)
a frequency of  fs + f  produces the same samples as  f   (identical)
```

You've seen this in films: a wagon wheel filmed at 24 frames/s seems to spin slowly backwards. Aliasing is the main enemy of digital synthesis. A sawtooth wave has harmonics far above Nyquist, and they fold back down as inharmonic garbage. Step 5 deals with that. Today a test simply *demonstrates* it.

Humans hear up to about 20 kHz, which is why 44.1 and 48 kHz were chosen: they put Nyquist just above the limit of hearing.

## 2. Math

The continuous sine wave is:

```
x(t) = A · sin(2π · f · t + φ)
```

Sampling means evaluating it only at `t = n / fs` for n = 0, 1, 2, …:

```
x[n] = A · sin(2π · (f / fs) · n)
```

`f / fs` has units "cycles per sample". We call it the **phase increment**. For 440 Hz at 48 kHz it is 0.0091666…, so one cycle takes about 109 samples.

### The phase accumulator

We could compute `sin(2π · f/fs · n)` directly from `n`. But `n` grows forever, and **f changes while the note plays** (pitch bend, vibrato). If you change `f` in that formula, the phase jumps and you hear a click.

Instead, the oscillator keeps a running **phase** in [0, 1), meaning "fraction of the current cycle completed", and every sample does:

```
output = sin(2π · phase)
phase  = phase + f / fs
if phase ≥ 1: phase = phase − 1      (wrap: start the next cycle)
```

Changing `f` now only changes the *step size*, so the waveform stays continuous. Every oscillator in this synth (saw, square, wavetable, LFO) will be built on this same accumulator.

## 3. CS mapping

| Audio idea | CS idea |
|---|---|
| Sampling | Discretizing a continuous function: `x[n] = x(n·T)` |
| Phase accumulator | A state variable plus an incremental update: an iterator over an infinite sequence |
| Wrapping phase | Modular arithmetic: phase is really in ℝ / ℤ, a circle |
| Aliasing | Information loss: many inputs map to the same output, so the mapping is not invertible |
| `double` phase | Floating-point error: every addition rounds. 2.88 million additions per minute let float error add up to audible drift |
| WAV file | A binary file format: a fixed header (struct) followed by a payload |
| 16-bit PCM | Quantization: mapping a real number in [−1, 1] onto 65 536 integer levels |
| Little-endian | Byte order: the least significant byte is stored first |
| `WavWriter` | RAII: the object's lifetime *is* the file's lifetime |

### Why `double` for phase but `float` for samples?

- A `float` has a 24-bit mantissa, about 7 significant decimal digits. A rounding error of ~6·10⁻⁸ per addition sounds negligible. But at 48 000 additions per second, the errors accumulate into a measurable pitch and phase drift within seconds or minutes.
- A `double` has a 53-bit mantissa, about 16 digits. Over a minute the drift is ~10⁻¹⁰ cycles, far below anything audible.
- Samples are not accumulated. They're computed fresh each time, and 24 bits of precision is far better than any speaker. `float` is also half the memory and twice as fast in SIMD (Step 12).

## 4. Code walkthrough

### 4.1 `SineOscillator.h`

```cpp
class SineOscillator
{
public:
    void prepare(double sampleRate, int /*maxBlockSize*/) noexcept;
    void reset() noexcept;
    void setFrequency(double hz) noexcept;
    [[nodiscard]] float process() noexcept;
    void processBlock(float* buffer, int numSamples) noexcept;
private:
    double sampleRate_ = 48000.0;
    double phase_      = 0.0;
    ...
};
```

New C++ here:
- **`class` with `public:` / `private:`**: the private members are the oscillator's *state*. Only its own methods can touch them. The trailing `_` is our naming convention for members.
- **Default member initializers** (`double phase_ = 0.0;`): every new oscillator starts in a valid state, even before `prepare()` is called. In C++, a local `double x;` without an initializer holds *garbage*. Unlike Java, there is no automatic zeroing.
- **`const` methods** (`double getPhase() const noexcept`): a promise that the method doesn't modify the object. You can only call `const` methods on a `const SineOscillator&`.
- **`int /*maxBlockSize*/`**: an unnamed parameter. The interface needs it (every module has the same `prepare` signature, see [ARCHITECTURE.md](../ARCHITECTURE.md) §2), but this module doesn't use it. Leaving the name out avoids an "unused parameter" warning.
- **`static constexpr double kTwoPi = 2.0 * std::numbers::pi;`**: `static` means one copy shared by all oscillators, not one per object. `constexpr` means it's computed at compile time. `std::numbers::pi` is new in C++20 (`<numbers>`).
- **`float* buffer`**: a raw pointer to the first float of an array the *caller* owns. The oscillator just writes into it. It doesn't allocate, doesn't free and doesn't keep the pointer. This is how audio buffers are passed in every plugin API.

The core:

```cpp
[[nodiscard]] float process() noexcept
{
    const auto out = static_cast<float>(std::sin(kTwoPi * phase_));
    phase_ += increment_;
    if (phase_ >= 1.0)
        phase_ -= 1.0;
    return out;
}
```

`std::sin` is computed in `double` and then converted to `float` explicitly. Without the cast, `-Wall` would warn about the implicit narrowing.

One subtle line, in `updateIncrement()`:

```cpp
increment_ = frequency_ / sampleRate_;
increment_ -= std::floor(increment_);   // keep only the fractional part
```

Why is this legal? Because of aliasing: `f` and `f + fs` give *identical* samples, so an increment of 1.3 is the same as 0.3. Keeping it in [0, 1) guarantees that one `if` is enough to wrap the phase, even for absurd or negative frequencies. A negative frequency like −0.1 becomes 0.9, which is the same samples as −0.1 (an inverted sine). The aliasing test checks exactly this.

### 4.2 `WavWriter.h`

**Where it lives:** `render/`, not `dsp/`. Writing a file is a system call that can take milliseconds, which is forbidden on the audio thread ([ARCHITECTURE.md](../ARCHITECTURE.md) §2). Keeping it out of `dsp/` makes that rule impossible to break by accident: `dsp/` code can't even see `WavWriter`.

**The format** is a 44-byte header followed by the samples. The full table is in the comment at the top of the file. Two size fields (offset 4 and 40) depend on how much audio we write, which we don't know in advance. So the constructor writes placeholders, and `close()` jumps back (`seekp`) and patches them.

**RAII (Resource Acquisition Is Initialization):**

```cpp
WavWriter(const std::filesystem::path& path, int sampleRate, int numChannels)
    : file_(path, std::ios::binary), ...       // acquire: open the file
~WavWriter() { close(); }                      // release: patch header, close file
```

- The **constructor** acquires the resource. The `: file_(...), ...` part is the **member initializer list**: it constructs members directly instead of default-constructing them and then assigning.
- The **destructor** `~WavWriter()` runs *automatically* when the object goes out of scope: at the closing `}`, on `return`, or if an exception is thrown. You can't forget to finalize the file. This is C++'s answer to Java's `try-with-resources` and Python's `with`. It is applied everywhere (files, locks, memory), and there is no garbage collector to do it for you.
- **`WavWriter(const WavWriter&) = delete;`**: copying is forbidden. If two objects owned the same file, both destructors would patch and close it. `= delete` turns that bug into a compile error.

**Float to 16-bit integer (quantization):**

```cpp
const float clamped = std::clamp(sample, -1.0f, 1.0f);
const auto pcm = static_cast<std::int16_t>(std::lround(clamped * kFullScale));   // kFullScale = 32767
```

- `std::int16_t` is exactly 16 bits on every platform (`<cstdint>`). Plain `int` or `short` have no guaranteed size.
- **Clamp first.** Without it, 1.5 × 32767 = 49150 doesn't fit in an int16, and converting it is undefined behavior; in practice it wraps to a large *negative* number. That gives a full-scale click, much worse than clipping.
- We scale by 32767, so the range is −32767…+32767, symmetric. The int16 range actually starts at −32768, and that one extra level is deliberately unused.
- 16 bits gives 65 536 levels, a dynamic range of about 20·log10(32767) ≈ **96 dB** (Lesson 00's formula). Rounding to the nearest level adds a tiny noise around −96 dBFS: **quantization noise**.

**Little-endian bytes:**

```cpp
void writeLE(std::uint32_t value, int numBytes)
{
    for (int i = 0; i < numBytes; ++i)
        file_.put(static_cast<char>((value >> (8 * i)) & 0xFF));
}
```

WAV stores multi-byte numbers least-significant byte first. 48000 = `0x0000BB80` is stored as `80 BB 00 00`. `>> (8*i)` shifts byte `i` down to the bottom, and `& 0xFF` keeps only that byte. Writing it this way, instead of dumping a `struct` from memory, produces the same file on any CPU and leaves no compiler padding to worry about.

**`std::span<const float>`** (C++20): a non-owning view of "a pointer plus a length". `write()` accepts a `std::array`, a `std::vector` or a slice of one, without copying. Think of a Go slice or a read-only TypeScript `ArrayLike`.

### 4.3 `render_sine.cpp`

```cpp
synth::WavWriter wav(path, sampleRate, 1);
std::vector<float> block(blockSize);          // allocated once, before the loop
while (remaining > 0)
{
    osc.processBlock(block.data(), n);         // generate 512 samples
    for (...) block[i] *= gain;                // apply -6 dB
    wav.write(std::span(block.data(), n));     // append them to the file
}
}   // <- wav's destructor runs here
```

This deliberately imitates a plugin host. Audio is produced in **blocks** (512 samples ≈ 10.7 ms here), the buffer is allocated *once* outside the loop, and the DSP code only fills memory it's given. In Step 2 the host (Ableton) takes over the loop and hands us the buffer.

`osc.prepare(sampleRate, blockSize)` passes an `int` where a `double` is expected. That's an implicit, lossless widening, so there's no warning. The reverse (`double` → `int`) needs a `static_cast`.

## 5. Run it

```bash
cmake --preset mac                                  # once: new render/ directory
cmake --build --preset mac-debug && ctest --preset mac-debug
build/render/Debug/render_sine                      # writes sine.wav (440 Hz, 2 s)
afplay sine.wav                                     # listen (macOS)
python3 tools/plot_wav.py sine.wav                  # writes sine.svg (first 10 ms)
open sine.svg
```

On Windows: `build\render\Debug\render_sine.exe`, then double-click the WAV.

Other renders: `render_sine 1000 1 tone.wav` (1 kHz, 1 second). `*.wav` and the SVGs you make are throwaway outputs; `*.wav` is already in `.gitignore`.

**What to look for in the plot:** 10 ms of 440 Hz is 4.4 cycles. The peak is at 0.5, not 1.0, because of the −6 dB gain. Plot `python3 tools/plot_wav.py sine.wav 0.5` to see the individual sample dots. That staircase of points is *all* the computer stores.

## 6. Tests

[tests/SineOscillatorTests.cpp](../../tests/SineOscillatorTests.cpp):

| Test | Proves |
|---|---|
| quarter-rate sine hits 0, 1, 0, −1 | The math: `f = fs/4` gives exactly 4 samples per cycle |
| amplitude stays within [−1, 1] | No overshoot; the peak is reached |
| 440 Hz has 440 cycles per second | Pitch is correct, counted by zero crossings |
| double phase does not drift over a minute | Accumulated phase matches the exact formula to 10⁻⁶ cycles |
| aliasing: f and f + fs are the same signal | Nyquist in action |
| processBlock matches process | The block API is just a loop |
| reset / prepare | State handling |

[tests/WavWriterTests.cpp](../../tests/WavWriterTests.cpp) writes small files to the temp directory, reads the bytes back, and checks every header field plus the float → int16 conversion, including clipping.

Run only this lesson's tests: `build/tests/Debug/synth_tests "[sine],[wav]"`.

## 7. Exercises

1. **Listen to the pitch:** render 220, 440 and 880 Hz and play them in order. Each doubling of frequency is one **octave**: the "same" note, higher. Pitch perception is logarithmic, just like loudness in Lesson 00.
2. **Listen to aliasing:** render `render_sine 47560 2 alias.wav`. What pitch do you hear? Compare with the aliasing test. Then try 30000: the formula predicts 48000 − 30000 = 18000 Hz. (You may not hear 18 kHz at all. Most adults can't.)
3. **Float drift:** in `SineOscillator.h`, change `phase_` and `increment_` from `double` to `float` (you'll need a few `static_cast`s). Rebuild and run `ctest --preset mac-debug -R drift`. How far off is the phase after one minute? Undo it.
4. **Clipping:** in `render_sine.cpp`, change the gain to `dbToGain(+6.0f)`. Render, plot, and listen. The tops of the wave are flattened, which adds harsh harmonics. Undo it.
5. **The click at the end:** 440 Hz × 2 s ends exactly on a zero crossing. Render `render_sine 441.3 2 click.wav` and listen to the very end. The wave stops mid-cycle, a sudden jump to 0, and you hear a click. Step 4 (ADSR envelopes) fixes this.
6. **Read the bytes:** `xxd sine.wav | head -3`. Find `RIFF`, `WAVE`, `fmt `, `data` and the sample rate (`xxd` groups bytes in pairs, so 48000 appears as `80bb 0000`).
7. **Think ahead:** `process()` calls `std::sin` 48 000 times per second per voice. With 16 voices × several oscillators, is that cheap? (Measured in Step 12; real synths often use wavetables instead.)

**Next:** Lesson 02 builds the JUCE plugin skeleton: the same oscillator, but called by Ableton in real time.
