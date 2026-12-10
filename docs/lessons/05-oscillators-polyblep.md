# Lesson 05: Oscillators, Harmonics, Aliasing and PolyBLEP

**Goal:** go beyond the sine: the classic analog waveforms (saw, square, triangle), what makes them sound different (**harmonics**), why the obvious way to generate them on a computer sounds bad (**aliasing**), and how to fix that cheaply (**PolyBLEP**). Along the way, build an **FFT** so the tests can *measure* aliasing in dB. Understand every line of:
- `dsp/include/synth/oscillators/Oscillator.h`: four waveforms, PolyBLEP and PolyBLAMP
- `dsp/include/synth/analysis/Fft.h`: the Fast Fourier Transform
- `tests/support/Spectrum.h`: turning an FFT into an aliasing measurement
- `plugin/PluginProcessor.*`: a *choice* parameter (Waveform) and a *bool* parameter (Anti-aliasing)
- `render/render_osc.cpp` and `tools/plot_spectrum.py`: see aliasing with your own eyes

---

## 1. Concept

### 1.1 Timbre is harmonics

Play A4 (440 Hz) on a flute, a violin and a trumpet. Same pitch, very different sound. The difference is the **timbre** (tone color), and for steady tones it comes mostly from **harmonics**.

Fourier's discovery (1807): **any periodic signal is a sum of sines** at the fundamental frequency f and its integer multiples 2f, 3f, 4f... (the harmonics), each with its own amplitude and phase. The *recipe* of amplitudes is what the ear hears as timbre:

| Waveform | Harmonics present | Amplitude of harmonic h | Falls per octave | Sounds |
|---|---|---|---|---|
| Sine | only the fundamental | – | – | pure, flute-like, "boring" |
| Saw | all | 1/h | 6 dB | bright, buzzy: strings, brass |
| Square | odd only (1, 3, 5...) | 1/h | 6 dB | hollow, woody: clarinet |
| Triangle | odd only | 1/h² | 12 dB | soft, between sine and square |

So the shape you see in the time domain and the recipe you see in the frequency domain are two views of the same thing. Sharp features in time (jumps, corners) mean lots of high harmonics.

### 1.2 Why these four: subtractive synthesis

Analog synths make these waveforms because the circuits are simple: a capacitor charging and suddenly discharging *is* a saw. Then a **filter** (Step 7) removes harmonics to sculpt the sound. Start bright, carve away: that's **subtractive synthesis**, and it's why a saw (all harmonics) is the default waveform of this synth.

### 1.3 Aliasing: harmonics that come back as wrong notes

Lesson 01: a digital signal at sample rate fs can only represent frequencies up to **Nyquist**, fs/2 (24 kHz at 48 kHz). A frequency above Nyquist doesn't disappear. It **folds back** and appears at a frequency mirrored around Nyquist (or around multiples of fs).

A saw's harmonics go on forever, so a naive digital saw always has harmonics above Nyquist, and they all fold back as **aliases**:
- They are **inharmonic**: not multiples of the fundamental, so they don't blend in. They sound like a metallic, out-of-tune haze, and on a glide or vibrato you hear "birdies": whistles that move in the *opposite* direction from the pitch.
- They get **worse as the note goes up**: fewer harmonics fit below Nyquist, so the first ones to fold back are louder.
- They can land **below the fundamental**, where nothing would mask them.

Aliasing is the number one quality difference between cheap and good virtual analog synths.

### 1.4 Where aliasing comes from: discontinuities

A sine is perfectly smooth and has one harmonic, so it can't alias (below Nyquist). The trouble is **sharp features**:
- A **jump** (saw, square) has harmonics falling only as 1/h: −6 dB per octave, slowly. There's a lot of energy above Nyquist.
- A **corner** (triangle) has harmonics falling as 1/h²: −12 dB per octave. Much less energy above Nyquist, but still some.

The naive saw `2t − 1` jumps instantly between two samples. "Instantly" means infinitely many harmonics.

### 1.5 Ways to band-limit

A **band-limited** oscillator contains (nearly) no energy above Nyquist. There are several ways to build one:

| Method | Idea | Cost | Quality |
|---|---|---|---|
| Additive | sum the harmonics below Nyquist directly | one `sin` per harmonic (hundreds for a low saw) | perfect |
| Wavetables (mipmapped) | precompute band-limited cycles per octave, read them back | memory + interpolation | very good (a later idea in the roadmap) |
| Oversampling | run the naive oscillator at 4-8× fs, filter, downsample | 4-8× the work + filter | good |
| BLIT / minBLEP | add a precomputed band-limited step at each jump | tables, more bookkeeping | very good |
| **PolyBLEP** | fix the two samples around each jump with a tiny polynomial | a few multiply-adds per sample | good where it matters most |

### 1.6 The PolyBLEP idea

Look at the naive saw as "**ideal band-limited saw + error**". The error only exists around the jumps, and every jump's error has the *same shape*, just scaled by the jump's height. So:

1. Generate the naive waveform (cheap).
2. At each jump, add a correction: the difference between a smooth, band-limited step and the instant one. That's the **BLEP** (band-limited step) residual.
3. "Poly": approximate that residual with a small polynomial that is non-zero only on the sample just before and the sample just after the jump.

For corners (the triangle), the same idea one level up is the **BLAMP** (band-limited ramp): a correction for a sudden change of *slope*.

## 2. Math

### 2.1 Fourier series

With phase `t` in [0, 1) and harmonic number `h`:

```
saw(t)      = (2/π)  · Σ_h            sin(2π h t) / h        · (±1)
square(t)   = (4/π)  · Σ_h odd        sin(2π h t) / h
triangle(t) = (8/π²) · Σ_h odd        sin(2π h t) / h²      · (±1)
```

(The ±1 signs depend on where the waveform starts; they don't change amplitudes.) The fundamentals are therefore 2/π = 0.637 (−3.92 dB), 4/π = 1.273 (+2.10 dB) and 8/π² = 0.811 (−1.82 dB). Yes: a square that only reaches ±1 has a fundamental *bigger* than 1. The test "harmonics follow the Fourier series" checks the first harmonics of each waveform against these formulas, to within 0.05 dB.

In dB, a 1/h series loses `20·log10(2) = 6.02 dB` each time h doubles (one octave up). A 1/h² series loses 12.04 dB per octave.

### 2.2 Folding

A component at frequency f > fs/2 appears at

```
f_alias = | f − m·fs |      for the integer m that brings it into [0, fs/2]
```

Example: a naive saw at 1760 Hz (A6), fs = 48 kHz. Harmonics 1 to 13 (up to 22880 Hz) are fine. Harmonic 14 = 24640 Hz folds to 23360 Hz. Harmonic 27 = 47520 Hz folds to **480 Hz**: *below* the fundamental, at amplitude 1/27 of the fundamental's = **−28.6 dB**. That's clearly audible, and it's the loudest alias below 8 kHz that the tests measure (−27 dB).

How many harmonics fit below Nyquist: `H = floor(fs / 2 / f)`. At 110 Hz, 218 harmonics fit, and the first alias (harmonic 219) is at −46.8 dB. At 1760 Hz only 13 fit. That's why aliasing gets worse with pitch.

### 2.3 Phase in samples

PolyBLEP works in **samples**, but the oscillator thinks in **phase**. One sample is `dt = f / fs` of a cycle (the phase increment). So if the jump is at phase 0 and the current phase is `t`:

```
just after the jump:   t ∈ [0, dt)        τ = t / dt          ∈ [0, 1)   samples since the jump
just before it:        t ∈ (1 − dt, 1)    τ = (t − 1) / dt    ∈ (−1, 0)  samples until the jump
```

### 2.4 Deriving PolyBLEP

An ideal band-limited step is the integral of an ideal low-pass impulse (a sinc function, infinitely long). PolyBLEP approximates that impulse with the simplest possible "smooth impulse": a **triangle** two samples wide, `1 − |τ|` for τ in [−1, 1]. Integrate it to get a smooth step:

```
step(τ) = (1 + τ)² / 2          τ ∈ [−1, 0]
step(τ) = 1 − (1 − τ)² / 2      τ ∈ [0, 1]
```

The **residual** is that minus the naive step (0 before the jump, 1 after):

```
residual(τ) =  (1 + τ)² / 2     before the jump
residual(τ) = −(1 − τ)² / 2     after it
```

Our saw and square jump by 2 (from −1 to +1 or back), so `polyBlep()` returns twice that: `(1 + τ)²` and `−(1 − τ)²`, which the code writes as `x*x + x + x + 1` and `x + x − x*x − 1`. Add it for a jump up, subtract it for a jump down.

Check the saw: just before its jump down, naive ≈ +1 and the correction ≈ +1, so the output is ≈ 0. Just after, naive ≈ −1 and the correction ≈ −1, so the output is ≈ 0 again. The instant jump from +1 to −1 has become a smooth pass through 0 over two samples.

### 2.5 PolyBLAMP: one integral further

A corner is a jump in the **slope**. The correction is the integral of the BLEP residual (per sample):

```
blamp(τ) = (1 − |τ|)³ / 6           τ ∈ [−1, 1]
```

Multiply it by the size of the slope change. The triangle rises by 4 per cycle, which is `4·dt` per sample. At the bottom corner the slope goes from −4·dt to +4·dt, a change of **+8·dt**; at the top, −8·dt. That `8.0 * dt` factor is in the code. It shrinks at low notes, where the corners are gentle and need little help.

### 2.6 What PolyBLEP doesn't fix

The 2-sample triangle is a crude low-pass, so:
- It **dulls the top harmonics** slightly. At a 5.9 kHz fundamental, the measured fundamental is 0.4 dB low.
- Aliases **close to Nyquist** stay fairly loud: it removes ~30 dB of aliasing below 8 kHz but only ~10 dB near 20 kHz.

Measured with the tests' method (loudest alias relative to the fundamental):

| Saw at | Naive, < 8 kHz | PolyBLEP, < 8 kHz | Naive, whole band | PolyBLEP, whole band |
|---|---|---|---|---|
| 217 Hz | −45.6 dB | −74.4 dB | −41.0 dB | −48.8 dB |
| 1764 Hz | −27.2 dB | −57.4 dB | −22.9 dB | −31.2 dB |
| 5865 Hz | −16.9 dB | −47.9 dB | −14.0 dB | −26.0 dB |

The remaining aliases sit at high frequencies, where the ear is less sensitive and the real harmonics mask them. So PolyBLEP is a great *cost/benefit* trade, which is why it's everywhere in virtual analog synths. When even better is needed: oversampling, minBLEP or wavetables.

### 2.7 The DFT and the FFT

To measure aliasing we need the spectrum. The **Discrete Fourier Transform** of N samples gives N complex numbers:

```
X[k] = Σ_{n=0}^{N−1} x[n] · e^(−2πi·k·n/N)
```

Bin k measures the frequency `k · fs / N`. Its magnitude is "how much", and its angle is the phase. With N = 8192 at 48 kHz, bins are **5.86 Hz** apart (the resolution).

Three practical details:
- **Leakage.** The DFT assumes the N samples repeat forever. If a tone's cycle doesn't fit an exact number of times, the cut at the edges smears energy into every bin. A **Hann window** (`0.5 − 0.5·cos(2πn/N)`) fades both ends to zero and confines a tone to a few bins (exactly 3 when it sits on a bin). The tests also place frequencies *exactly* on bins.
- **Scaling.** A real sine of amplitude A shows up at bins k and N−k (positive and negative frequency), each with magnitude `A·N/2`. Hann averages 0.5, so it's `A·N/4`: divide by N/4 to read amplitude directly (0 dB = full scale).
- **Speed.** Directly, the formula is N² complex multiply-adds: 67 million for N = 8192. **Cooley-Tukey** splits the sum into even and odd samples:

```
X[k]       = E[k] + w^k · O[k]
X[k + N/2] = E[k] − w^k · O[k]        w = e^(−2πi/N),  E, O = DFTs of the even/odd samples
```

Two half-size DFTs plus N/2 "butterflies". Recursing down to size 1 gives log₂N levels of N/2 butterflies each: **O(N log N)**, about 53 thousand butterflies for N = 8192. A 1000× speed-up, and one of the most important algorithms of the 20th century.

## 3. CS mapping

| Audio idea | CS idea |
|---|---|
| Waveform as a function of phase | A **pure function** `t → value`. The oscillator's only state is the phase |
| `enum class Waveform` + `switch` | **Closed set of variants**, dispatched per sample. With a `switch` on an enum, the compiler warns about a forgotten case; a virtual class hierarchy wouldn't (and would cost an indirect call per sample) |
| Fourier series | **Change of basis**: the same vector (signal) described in a different basis (sines) |
| DFT | A **matrix-vector product** with a special (unitary up to scale) matrix |
| FFT | **Divide and conquer**: T(N) = 2T(N/2) + O(N), so O(N log N), like merge sort |
| Bit-reversal permutation | Turning the **recursion into iteration**: reorder the input once so the recursive splits become contiguous ranges |
| Aliasing | **Information loss through sampling**: many inputs map to the same output (a non-injective function) |
| PolyBLEP | **Local error correction**: the error of a cheap approximation is known and localized, so patch it where it happens instead of computing the exact answer everywhere |
| Bin-exact test frequencies, odd bins | **Designing the experiment** so the measurement is exact: no leakage, no aliases hidden under harmonics |
| Parameter "Anti-aliasing" | A **feature flag** for A/B comparison |
| Choice parameter stored as an index | **Serialization stability**: the saved value is an integer, so the list order is part of the file format. Append, never reorder |

## 4. Code walkthrough

### 4.1 `Oscillator.h`: one phase, four shapes

The class keeps `SineOscillator`'s phase accumulator (Lesson 01) and adds a `Waveform` and a switch:

```cpp
[[nodiscard]] float process() noexcept
{
    const double out = render(phase_);
    phase_ += increment_;
    if (phase_ >= 1.0)
        phase_ -= 1.0;
    return static_cast<float>(out);
}
```

`render(t)` is a `const` member function: it only reads state. All the waveform math happens in `double` and is converted to `float` once at the end.

**Phase alignment.** The saw and triangle are shifted so they start at 0 and rise, like the sine:

```cpp
case Waveform::Saw:
{
    const double u = wrap(t + 0.5);       // shift half a cycle
    double out = 2.0 * u - 1.0;           // naive: -1 .. +1, jumps where u wraps
    if (antiAliasing_)
        out -= polyBlep(u, dt);           // jump DOWN by 2: subtract
    return out;
}
```

That matters because a note from silence restarts the phase at 0. If the saw started at −1, every note would begin with a jump from 0 to −1, which the attack would mostly hide but a fast attack would not. The square has nowhere to start but a jump: it begins with its rising edge at t = 0. The naive square's first sample is +1. With PolyBLEP it's 0, because the correction smooths that edge too. Either way, the envelope's ≥ 1 ms attack covers it.

Note that the BLEP is evaluated at `u`, the *shifted* phase, because that's where the jump is (u = 0). The square has two jumps per cycle, so it gets two corrections, the second one evaluated half a cycle away:

```cpp
out += polyBlep(t, dt) - polyBlep(wrap(t + 0.5), dt);   // up at t = 0, down at t = 0.5
```

**Braces around `case` bodies** again (Lesson 03, §4.5): each case declares variables (`u`, `out`).

**`return 0.0;` after the switch** is never reached (every enumerator returns), but without it some compilers warn "control reaches end of non-void function". An `enum class` variable *could* hold a value outside the enumerators if someone casts an integer into it, so the compiler can't assume the switch is exhaustive.

### 4.2 `polyBlep` and `polyBlamp`: free functions

```cpp
[[nodiscard]] inline double polyBlep(double t, double dt) noexcept
{
    if (t < dt)            { const double x = t / dt;         return x + x - x * x - 1.0; }
    if (t > 1.0 - dt)      { const double x = (t - 1.0) / dt; return x * x + x + x + 1.0; }
    return 0.0;
}
```

They're **free functions**, not members: they have no state, so they don't belong to an object. That also makes them easy to test directly (`PolyBLEP: the corrected step is continuous`). Most samples take the `return 0.0` path after two comparisons, so the cost is tiny.

**Limit:** the two windows `[0, dt)` and `(1 − dt, 1)` must not overlap, which requires `dt < 0.5`, i.e. a frequency below Nyquist. MIDI note 127 is 12.5 kHz, well below Nyquist at 44.1 kHz and up.

### 4.3 `Fft.h`

```cpp
inline bool fft(std::span<std::complex<double>> x) noexcept
```

- **`std::complex<double>`** is the standard complex number type: `std::polar(r, θ)` builds one from magnitude and angle, and `std::abs`, `std::norm` (|z|²) and `std::arg` take it apart.
- **`std::has_single_bit(n)`** (C++20, `<bit>`) is true when n is a power of two. The old trick is `(n & (n − 1)) == 0`.
- **The bit-reversal loop** builds `j`, the bit-reversed `i`, incrementally: adding 1 to a bit-reversed number means propagating the carry from the *top* bit downward. That's what `for (; j & bit; bit >>= 1) j ^= bit; j ^= bit;` does.
- **The butterflies**: three nested loops for the size of the sub-transforms (2, 4, 8 ... N), the start of each sub-transform, and the position k inside it. `std::polar` recomputes the twiddle factor `w^k` each time; that's clear rather than fast, which is the right trade for a test tool. Exercise 7 times it.

It lives in `dsp/` (pure C++, no I/O, no allocation), so later steps can use it too, for example to build wavetables.

### 4.4 `Spectrum.h`: the measurement

`magnitudeDb()` windows, transforms and scales to dB as in §2.7. `worstAliasDb()` marks the harmonics' bins (±2 for the window's width), then returns the loudest *unmarked* bin relative to the fundamental.

The trick is in the test frequencies:

```cpp
constexpr std::size_t kHighBin = 301;    // 1763.7 Hz = 301 * 48000 / 8192
```

- The fundamental sits **exactly on a bin**, so the signal repeats exactly 301 times in 8192 samples. Then every harmonic and every alias is also exactly on a bin: no leakage at all.
- 301 is **odd** (coprime with 8192). With an even bin such as 256, aliases would fold back exactly onto harmonic bins and be invisible to the measurement.

### 4.5 Plugin: choice and bool parameters

```cpp
std::make_unique<AudioParameterChoice>(
    ParameterID{ ParamIDs::waveform, 3 }, "Waveform",
    StringArray{ "Sine", "Saw", "Square", "Triangle" },
    static_cast<int>(synth::Oscillator::kDefaultWaveform)),
std::make_unique<AudioParameterBool>(
    ParameterID{ ParamIDs::antiAliasing, 3 }, "Anti-aliasing", true),
```

- The host shows a choice as a menu and a bool as a switch. `getRawParameterValue` still hands us a `std::atomic<float>`: the index (0-3) or 0/1. We `lround` and `clamp` the index before casting to the enum, because **a value from outside crosses a boundary** (Lesson 03).
- The list order must match `synth::Waveform`, and **the index is what Live saves**. Add a waveform later by appending it, never by inserting it in the middle.
- Version hint 3: added in Step 5 (Lesson 04, §4.7).
- The default waveform is now **Saw**, from `Oscillator::kDefaultWaveform`. The engine tests explicitly choose Sine in `makeEngine()`, because zero crossings and maximum slope are easy to measure on a sine.

### 4.6 `MonoVoice` and `SynthEngine`

`SineOscillator` becomes `Oscillator`, and two pass-through setters appear. `SineOscillator` itself stays: Lesson 01's `render_sine` still uses it.

## 5. Build, see, listen

```bash
cmake --preset mac                     # new files: re-configure
cmake --build --preset mac-release
ctest --preset mac-release
```

**See aliasing:**

```bash
build/render/Release/render_osc saw 1760 naive naive.wav
build/render/Release/render_osc saw 1760 blep  blep.wav
python3 tools/plot_spectrum.py naive.wav 1760     # -> naive-spectrum.svg
python3 tools/plot_spectrum.py blep.wav 1760      # -> blep-spectrum.svg
afplay naive.wav; afplay blep.wav
```

The dashed lines mark where 1760 Hz's harmonics belong. In the naive plot, the space between them is filled with a forest of aliases at −40 to −50 dB. With PolyBLEP, the low and middle part of the forest drops to −90 dB or below, and only near Nyquist do aliases remain. Try `square` and `triangle` too, and a low note like 110 Hz. (The floor around −100 dB is the 16-bit WAV's quantization noise.)

**Listen in Live** (quit Live before building, [RUNNING.md](../RUNNING.md) §7). The device has two new controls, Waveform and Anti-aliasing:

1. **Timbre**: hold a low note (C2) and step through the waveforms: sine, saw, square, triangle.
2. **Aliasing**: Saw, Anti-aliasing **off**, play high notes (C6 and up). Hear the inharmonic, metallic haze? Turn Anti-aliasing on: the tone becomes clean.
3. **Birdies**: Anti-aliasing off, Glide 1000 ms, slide between C5 and C7. Listen for whistles moving *down* while the pitch goes up. Turn it on and repeat.
4. **Low notes**: on C2, switch Anti-aliasing on and off. Hard to hear a difference: aliasing is mostly a high-note problem (§2.2).

## 6. Tests

| File | Tag | Proves |
|---|---|---|
| [FftTests.cpp](../../tests/FftTests.cpp) | `[fft]` | Rejects non-power-of-two sizes; impulse → flat spectrum; a cosine lands in its two bins; matches the direct O(N²) DFT; Parseval (energy equal in both domains); the dB scaling reads 0 dB for a full-scale sine |
| [OscillatorTests.cpp](../../tests/OscillatorTests.cpp) | `[osc]` `[polyblep]` `[fourier]` `[alias]` | Every waveform at the right frequency; sine/saw/triangle start at 0 rising; no DC; within ±1; PolyBLEP only changes samples next to a jump; the corrections are continuous and local; harmonics match the Fourier series to 0.05 dB (odd-only for square and triangle); a sine has no aliases; PolyBLEP lowers audible aliasing by > 25 dB; PolyBLAMP de-aliases the triangle; aliasing grows with pitch; no allocation |
| [SynthEngineTests.cpp](../../tests/SynthEngineTests.cpp) | `[engine]` `[osc]` | The Waveform setting reaches the sound (2nd harmonic absent for sine, present for saw) |

`GENERATE(...)` (from `catch2/generators`) runs a test once per value, so one test case checks all four waveforms. `CAPTURE(name(w))` prints which one failed.

## 7. Exercises

1. **Count the aliases:** with `render_osc saw 1760 naive`, find the 480 Hz alias in the spectrum plot (§2.2). Predict where harmonics 26 and 28 fold to, then check.
2. **Additive reference:** write `render_additive` that sums `sin(2πht)/h` for every h below Nyquist. Plot it next to the PolyBLEP saw. How close is PolyBLEP below 8 kHz? Above? How many `sin` calls per sample does a 55 Hz additive saw need?
3. **Pulse width:** add a `pulseWidth` (0.05-0.95) to the square: the falling edge moves from t = 0.5 to t = pw, and so does the second BLEP. What happens to the even harmonics when pw ≠ 0.5? (Look at the spectrum.) Width modulation (PWM) comes back in Step 8.
4. **Sample rate:** in `OscillatorTests`, measure the naive saw's aliasing at 44.1, 48 and 96 kHz. How much does doubling the sample rate buy? (That's what oversampling exploits.)
5. **Waveform click:** switching the waveform while a note plays can jump the output. Write a test that shows the jump (`maxStep`), then fix it with a short crossfade (two oscillators sharing the phase, mixed over ~5 ms). Is it worth the cost?
6. **Triangle another way:** integrate the PolyBLEP square with a leaky integrator (`y = 0.999·y + 4·dt·square`). Compare its spectrum and amplitude across notes with the PolyBLAMP triangle. Why does the integrated one's level depend on the note?
7. **FFT speed:** time `synth::fft` against `directDft` (from `FftTests.cpp`) for N = 256 ... 8192 with `std::chrono::steady_clock`. Plot the times: does the ratio grow like N / log N? Then precompute the twiddle factors once per stage instead of calling `std::polar`. How much faster?

**Next:** Lesson 06 makes the synth **polyphonic**: a pool of voices, voice stealing, a sub oscillator, noise and unison detune for the classic supersaw.
