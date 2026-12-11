# Lesson 07: Filters, from One-Pole to Zero-Delay-Feedback SVF

**Goal:** turn the synth into a **subtractive** synthesizer. Start with harmonically rich waveforms (Lesson 05), then *remove* frequencies with a filter whose cutoff and resonance you can play. Understand where a digital filter comes from (a difference equation), how to predict what it does (its frequency response), why a naive design blows up and a **zero-delay-feedback** one doesn't, and every line of:
- `dsp/include/synth/filters/Bilinear.h`: the shared formula `g = tan(π·fc/fs)`
- `dsp/include/synth/filters/OnePole.h`: a 6 dB/octave low-pass and high-pass
- `dsp/include/synth/filters/Svf.h`: the state-variable filter: low-pass, band-pass, high-pass and notch at once
- `dsp/include/synth/filters/Filter.h`: the voice's multimode filter, the resonance knob, the theoretical response
- `dsp/include/synth/voice/Voice.h`: the filter between the mixer and the amplifier, key tracking, cutoff smoothing in semitones
- `plugin/PluginProcessor.*`: Filter Type, Cutoff (on a logarithmic knob), Resonance, Key Track
- `render/render_filter.cpp` and `tools/plot_response.py`: hear a sweep, see a response

---

## 1. Concept

### 1.1 Subtractive synthesis

Lesson 05 showed that a saw contains every harmonic, a square only the odd ones, each at a known level. **Subtractive synthesis** starts from such a bright, buzzy waveform and *carves* it: a filter removes some frequencies and keeps others. It's the architecture of the Minimoog, the Prophet-5, the Juno and most synths since:

```
oscillators ─► mixer ─► FILTER ─► amplifier (VCA, driven by the envelope) ─► out
  (rich)                (tone)     (loudness)
```

The filter shapes the **tone** (dark, bright, nasal, thin), and the envelope shapes the **loudness**. In Step 8 a second envelope and LFOs will move the filter over time, and that movement is most of what makes synths sound alive.

### 1.2 Frequency response

A filter (of the kind we build, a *linear time-invariant* one) never creates new frequencies. Feed it a sine and a sine at the same frequency comes out, only **louder or quieter** and **shifted in time** (phase). Both depend on the frequency. The **frequency response** H(f) is that pair of numbers for every frequency:

- **magnitude** |H(f)|, the gain, usually in dB. This is what you hear as tone.
- **phase** arg H(f), the shift. Mostly inaudible on its own, but it matters when signals are mixed (exercise 5).

A saw is a sum of sines (its harmonics), so the filtered saw is the same sum with harmonic h scaled by |H(h·f₀)|. The test "the filter shapes a saw's harmonics exactly as its response says" checks precisely that.

### 1.3 Filter types

| Type | Keeps | Removes | Sound |
|---|---|---|---|
| **Low-pass** (LP) | below the cutoff | above | darker, warmer, "muffled" when low: *the* synth filter |
| **High-pass** (HP) | above | below | thinner, brighter; cleans up mud |
| **Band-pass** (BP) | a band around the cutoff | both sides | nasal, telephone, "wah" |
| **Notch** (band-reject) | both sides | a band around the cutoff | hollow, phaser-like when moved |

The **cutoff** frequency fc marks the edge. By convention it's where the gain has dropped to −3 dB (half the power).

### 1.4 Slope and order

Past the cutoff, the gain falls by a fixed number of dB per **octave**:

- A **one-pole** (first-order) filter falls **6 dB/octave**: gentle; the harmonics fade slowly.
- A **two-pole** (second-order) filter falls **12 dB/octave**: the Oberheim SEM's state-variable filter, and ours.
- Four poles give 24 dB/octave: the Moog ladder (a later idea in the roadmap; exercise 1 gets close).

Each "pole" (§2.2) adds 6 dB/octave. Steeper sounds more "synthy" and decisive; gentler sounds more natural.

### 1.5 Resonance

A two-pole filter can do something a one-pole can't: **boost** a narrow band around the cutoff before rolling off. That boost is **resonance**, measured by **Q** (quality factor). At Q = 0.707 there's no boost (the flattest possible response, called *Butterworth*). At Q = 12 the cutoff frequency is boosted by +21.6 dB.

Resonance is what makes a filter sweep "talk": the boosted band sweeps through the harmonics, emphasizing each one as it passes (listen to `render_filter sweep`). High resonance on a low-pass gives the squelchy acid bass of the TB-303 and the whistling sweeps of trance.

### 1.6 Key tracking

With a fixed cutoff, say 1 kHz, a low note (65 Hz) keeps about 15 harmonics while a high note (1 kHz) keeps only its fundamental: low notes sound bright and high ones dull. **Key tracking** moves the cutoff with the note: at 100 %, one octave up the keyboard means one octave up the cutoff, so every note keeps the same number of harmonics, and the tone stays even across the keyboard. Acoustic instruments behave somewhere in between, so values of 30-70 % often sound most natural.

### 1.7 One filter per voice

The filter sits **inside each voice**, between the mixer and the amplifier. That costs 16 filters instead of one, but it's essential: in Step 8, each note's filter will follow its own envelope, opening on every new note. A single filter after the voices would open for all of them at once.

### 1.8 Parameters

| Parameter | Range | Default | Notes |
|---|---|---|---|
| Filter Type | LP 12 dB, LP 6 dB, HP 12 dB, Band-pass, Notch | LP 12 dB | |
| Cutoff | 20 Hz - 20 kHz, logarithmic knob | 20 kHz (open) | smoothed in semitones over 20 ms |
| Resonance | 0-100 % → Q 0.707-12 | 0 % | LP 6 dB has none |
| Key Track | 0-100 % | 0 % | centred on C4 (note 60) |

The defaults leave the sound (almost) as it was before Step 7, so older Live sets play the same.

## 2. Math

### 2.1 Difference equations: FIR and IIR

A digital filter is a **difference equation**: each output sample is a weighted sum of recent inputs and, possibly, recent *outputs*. Two examples:

```
FIR (finite impulse response):    y[n] = ½·x[n] + ½·x[n−1]              a moving average
IIR (infinite impulse response):  y[n] = y[n−1] + a·(x[n] − y[n−1])      a one-pole low-pass
```

The moving average only looks at inputs. Feed it a single 1 (an **impulse**: 1, 0, 0, ...) and the output is ½, ½, then zeros forever: a *finite* response. The one-pole feeds its own output back. Its impulse response is a, a(1−a), a(1−a)², ...: it decays geometrically but never quite reaches zero, hence *infinite*.

That second equation should look familiar: it's the ADSR's exponential segment from Lesson 04, `level += coeff * (target − level)`. There the input was a constant target, and here it's the audio signal. **The envelope was a one-pole low-pass filter all along.**

### 2.2 Frequency response of a difference equation

Feed in a complex sinusoid x[n] = e^(jωn), where ω = 2π·f/fs is the frequency in radians per sample (π is Nyquist). A linear filter returns the same sinusoid times a complex number: that number is H(ω). Substituting:

```
moving average:  H(ω) = ½(1 + e^(−jω)) = cos(ω/2) · e^(−jω/2)
                 |H| = cos(ω/2): 1 at DC, 0.707 at fs/4, 0 at Nyquist.

one-pole:        y = a·x + (1−a)·y·e^(−jω)    ⇒    H(ω) = a / (1 − (1−a)·e^(−jω))
```

Writing z = e^(jω) (so that z⁻¹ means "one sample earlier") gives the **transfer function** H(z) = a / (1 − (1−a)z⁻¹). The value of z where the denominator is zero, z = 1 − a, is the filter's **pole**. A pole inside the unit circle (|z| < 1) means each echo is smaller than the last: the filter is **stable**. Outside, every echo is bigger and the output explodes. For the one-pole that means 0 < a < 2.

### 2.3 The impulse response *is* the filter

Because the filter is linear, any input is a sum of scaled, delayed impulses, so the output is the same sum of scaled, delayed impulse responses (**convolution**). The impulse response h[n] therefore says everything about the filter, and its Fourier transform is the frequency response:

```
H(ω) = Σ h[n] · e^(−jωn)     (the FFT of h, Lesson 05)
```

`render_filter response` does exactly this (impulse in, FFT out), and the test "the frequency response is the FFT of the impulse response" checks it against the formula in §2.5 to within 10⁻⁴.

### 2.4 The analog prototypes

Synth filters come from analog circuits, which are described with the Laplace variable s (s = jΩ on the frequency axis). With frequencies normalized so the cutoff is Ω = 1:

```
one-pole (an RC circuit):   LP = 1 / (s + 1)              HP = s / (s + 1)

two-pole (the SVF):         D = s² + k·s + 1,   k = 1/Q

    LP = 1 / D      HP = s² / D      BP = k·s / D      notch = (s² + 1) / D
```

Read them off at a few frequencies:
- **At the cutoff** (s = j): one-pole LP = 1/(1 + j), |H| = 1/√2 = −3 dB. Two-pole LP = 1/(jk), |H| = Q. At Q = 0.707 that's −3 dB; at Q = 12, +21.6 dB: **resonance is the gain at the cutoff**. BP = 1 (0 dB) whatever Q, and notch = 0.
- **Far above** (|s| ≫ 1): LP ≈ 1/s or 1/s², so each doubling of frequency divides the gain by 2 or 4: **−6 or −12 dB/octave**. The test "12 dB per octave beyond the cutoff, 6 for the one-pole" measures this.
- **Butterworth**: with Q = 1/√2, |LP|² = 1/(1 + Ω⁴), the flattest response with no bump. That's resonance 0 %.

Our BP is the *normalized* band-pass k·s/D, with a 0 dB peak. The raw one, s/D, peaks at Q: as loud as the low-pass's resonance. Normalized is kinder to ears and speakers, and the Resonance knob then makes the band *narrower* instead of louder.

### 2.5 The bilinear transform and prewarping

An analog filter is a set of **integrators** (capacitors) in a loop. A digital version must approximate integration in discrete steps. The **trapezoidal rule** (average of this and the previous input, times the step) is the classic choice:

```
y[n] = y[n−1] + (T/2)·(x[n] + x[n−1])     ⇒     1/s  ≈  (T/2)·(1 + z⁻¹)/(1 − z⁻¹)
```

Replacing every s in an analog design by its inverse, s = (2/T)·(1 − z⁻¹)/(1 + z⁻¹), is the **bilinear transform** (BLT). It keeps stability: every stable analog filter becomes a stable digital one. On the unit circle it gives

```
Ω_analog = (2/T) · tan(ω/2)
```

The whole analog frequency axis, 0 to ∞, is squeezed into 0 to Nyquist. Low frequencies map almost 1:1, and high ones are increasingly compressed (**frequency warping**). To land the cutoff in exactly the right place, we choose the integrator gain to undo the warp there. That's **prewarping**, and it gives the one formula all our filters share:

```
g = tan(π · fc / fs)
```

The digital response at frequency f is then *exactly* the analog response at Ω = tan(πf/fs) / tan(πfc/fs). That's `filterResponse()` in `Filter.h`, which the tests compare against. The squeeze shows on the plots: at Nyquist, Ω = ∞, so the low-pass and band-pass reach exactly zero gain there, which is steeper than the analog filter. At low cutoffs, digital and analog are indistinguishable.

### 2.6 Zero-delay feedback

Here's the subtle part. Inside the filter, the output feeds back into the input of the *same sample*. For the one-pole:

```
lp = v + s,    v = g·(x − lp)          ← lp appears on both sides
```

The older way to code this (Chamberlin's SVF, 1985) used the *previous* sample's output in the feedback path. That adds a hidden one-sample delay inside the loop, which doesn't exist in the analog circuit. At low cutoffs it hardly matters. At high cutoffs, a sample is a big fraction of a cycle, so the cutoff and Q drift from their settings, and eventually **the filter goes unstable**. For Q = 0.707, the Chamberlin SVF is stable only below about 0.17·fs (8.3 kHz at 48 kHz). The test "the classic Chamberlin SVF blows up at high cutoffs" runs one at 12 kHz: it passes 10⁶ after 17 samples, then reaches infinity.

**Zero-delay feedback (ZDF)**, also called the **topology-preserving transform (TPT)** (Zavalishin, Simper), keeps the loop instantaneous and simply *solves* the equation. For the one-pole:

```
lp = g·(x − lp) + s   ⇒   lp·(1 + g) = g·x + s   ⇒   lp = (g·x + s) / (1 + g)
```

In the code: `v = (x − s)·G` with G = g/(1 + g), `lp = v + s`, then the trapezoidal integrator's state update `s = lp + v`.

For the SVF, three equations hold at once:

```
hp = x − k·bp − lp          (the input stage: subtract the feedback)
bp = g·hp + s1              (first integrator)
lp = g·bp + s2              (second integrator)
```

Substitute the last two into the first and solve for hp:

```
hp = (x − (k + g)·s1 − s2) / (1 + k·g + g²)
```

Then bp and lp follow, and the integrator states update (`s1 = bp + v1`, `s2 = lp + v2`). The division `1/(1 + kg + g²)` is precomputed when the cutoff or resonance changes, so per sample it's a handful of multiply-adds. The result matches the analog response exactly (after prewarping) at **every** cutoff up to Nyquist, and stays stable even when the cutoff jumps every sample (test "stable at every cutoff, even under wild modulation").

### 2.7 Resonance knob, key tracking, smoothing

```
Q          = 0.707 · (12 / 0.707)^resonance          (exponential knob: even steps in dB)
cutoffNote = hzToMidiNote(Cutoff) + keyTrack · (note − 60)
fc         = midiNoteToHz(cutoffNote)               (then clamped to 10 Hz … 0.49·fs)
```

Cutoff is handled as a **note number**, like pitch in Lesson 03: key tracking becomes an addition, and smoothing becomes linear in semitones. A move from 100 to 400 Hz passes 200 Hz halfway (one octave of two), not 250 Hz. The ear hears that as an even sweep (test "cutoff changes glide evenly in octaves, not Hz").

## 3. CS mapping

| Audio idea | CS idea |
|---|---|
| Difference equation | A **recurrence relation**, like Fibonacci: each term from the previous ones |
| IIR filter state (`s`, `s1`, `s2`) | A tiny **state machine** whose state is a couple of numbers |
| Pole inside the unit circle = stable | A recurrence converging: a **geometric series** with ratio < 1 |
| Analog filter → digital filter | **Numerical ODE integration**. A filter circuit is an ODE, and a digital filter is a solver stepping through it |
| Chamberlin (explicit, delayed feedback) vs TPT (implicit, solved) | **Explicit vs implicit integration**. Explicit methods (forward Euler) go unstable when the step is large relative to the dynamics. The trapezoidal rule is *A-stable*: stable for any step size, here any cutoff |
| Solving the zero-delay loop | Solving an **implicit equation**. For a linear loop it's one division; for nonlinear ones (a saturating ladder, later) it needs an iterative solver like Newton's method |
| Frequency response = FFT of impulse response | A linear system is **fully characterized by one probe** (its impulse response); output = **convolution** |
| `filterDirty_` + recompute on change | A **dirty flag**: cache an expensive derived value (`tan`, `pow`), and recompute only when an input changed |
| Coefficients shared, state per channel | Separating **configuration** (computed once, read by both channels) from **mutable state** (one per channel) |
| `switch` with every case and no `default:` | **Exhaustiveness checking**: add an enum value and `-Wswitch-enum` points at every switch that forgot it |
| `std::complex<double>` in `filterResponse()` | A value type with operator overloading: complex maths reads like the formula |
| Cutoff knob mapping (three lambdas) | **Strategy functions** passed as values, as in Lesson 06's `forEachVoice` |

### What it costs

Measured in Release on this Intel Mac, 16 voices playing:

| Case | % of one core |
|---|---|
| Unison 1 (Step 6: 1.3 %) | 2.1 % |
| Unison 7 + sub + noise (Step 6: 4.0 %) | 4.3 % |
| ...with the Cutoff knob moving every block | 8.0 % |

The filter itself is cheap: about a dozen multiply-adds per channel per sample. **Recomputing coefficients** (`exp2`, `tan`, `pow`) every sample while the cutoff glides costs nearly as much as everything else combined. Step 8 brings envelopes and LFOs that move the cutoff *constantly*, so this is where **control rate** (recompute every N samples) and cheaper `tan` approximations start to matter (exercise 3).

## 4. Code walkthrough

### 4.1 `Bilinear.h`: one formula, clamped

```cpp
inline constexpr double kMinCutoffHz = 10.0;
inline constexpr double kMaxCutoffFraction = 0.49;

[[nodiscard]] inline double tptGain(double cutoffHz, double sampleRate) noexcept
{
    return std::tan(std::numbers::pi * clampCutoffHz(cutoffHz, sampleRate) / sampleRate);
}
```

`tan` reaches infinity at π/2, which is fc = Nyquist, so the cutoff is clamped just below. Key tracking can easily push a 20 kHz cutoff to 80 kHz, so this clamp is reached in normal use.

### 4.2 `OnePole.h`: four lines per sample

```cpp
Outputs process(float input, int channel = 0) noexcept
{
    double& s = state_[static_cast<std::size_t>(channel)];
    const double x = input;
    const double v = (x - s) * G_;
    const double lp = v + s;
    s = lp + v;
    return { static_cast<float>(lp), static_cast<float>(x - lp) };
}
```

- `double& s` is a **reference**: an alias for the array element, so `s = ...` updates the stored state.
- The state is `double` (CLAUDE.md: accumulating state in double). At a 20 Hz cutoff, g ≈ 0.0013, and each step adds a tiny correction to s. In `float`, those corrections would round away.
- The high-pass is free: `x − lp`. The test "low-pass plus high-pass gives back the input" checks it.
- `channel` selects one of two states. A voice is stereo, and both channels share one coefficient.

### 4.3 `Svf.h`: §2.6 in code

```cpp
void setCoefficients(double g, double q) noexcept
{
    q_ = std::max(q, kMinQ);
    g_ = g;
    k_ = 1.0 / q_;
    d_ = 1.0 / (1.0 + k_ * g_ + g_ * g_);
}

Outputs process(float input, int channel = 0) noexcept
{
    ...
    const double hp = (x - (k_ + g_) * s1 - s2) * d_;
    const double v1 = g_ * hp;   const double bp = v1 + s1;   s1 = bp + v1;
    const double v2 = g_ * bp;   const double lp = v2 + s2;   s2 = lp + v2;
    const double bpNorm = k_ * bp;
    return { lp, bpNorm, hp, x - bpNorm };   // (cast to float)
}
```

The division happens in `setCoefficients`, never per sample. All four outputs come out of one pass: that's the "state-variable" idea (the integrator states *are* the band-pass and low-pass signals). The notch is `x − k·bp`, which equals `lp + hp`, as a test checks.

### 4.4 `Filter.h`: modes, the knob, the theory

```cpp
void setCutoffAndResonance(double cutoffHz, double resonance) noexcept
{
    cutoffHz_ = clampCutoffHz(cutoffHz, sampleRate_);
    q_ = resonanceToQ(resonance);
    const double g = tptGain(cutoffHz_, sampleRate_);   // one tan() for both filters
    svf_.setCoefficients(g, q_);
    onePole_.setGain(g);
}
```

`process()` switches on the mode. It lists every enum value and has no `default:`, because the plugin build's `-Wswitch-enum` flagged the first version that had one. Switching between SVF outputs (LP → HP) keeps the state: it's still one filter, only a different tap. Switching between the SVF and the one-pole resets the filter that wakes up, since its state is stale.

`filterResponse()` is the formula from §2.5, written with `std::complex<double>`:

```cpp
const double w = std::tan(pi * hz / sampleRate) / std::tan(pi * cutoff / sampleRate);
const std::complex<double> s{ 0.0, w };
const std::complex<double> den = s * s + k * s + 1.0;
case FilterMode::LowPass12: return 1.0 / den;
```

It lives in `dsp/`, not in the tests, because Step 11's GUI will draw the filter curve with it.

### 4.5 `Voice.h`: where the filter goes and when it updates

```cpp
if (pitch_.isSmoothing())
    setFrequencies(midiNoteToHz(pitch_.getNextValue()));   // sets filterDirty_
if (filterDirty_ || cutoffNote_.isSmoothing() || resonance_.isSmoothing()
    || keyTrack_.isSmoothing())
    updateFilter();
...
const float filteredL = filter_.process(l * osc + centre, 0);
const float filteredR = filter_.process(r * osc + centre, 1);
const float amp = velocity_.getNextValue() * env_.process();
left[i] += filteredL * amp;
```

- **Order:** mixer → filter → amplifier, like the analog signal chain. The envelope comes *after* the filter, so when the release ends at zero, the output is exactly zero even if the filter still "rings".
- **Dirty flag:** coefficients are recomputed only while something moves: a glide (because of key tracking), or a smoothed cutoff, resonance or key-track change. A held note at a fixed cutoff never calls `tan`.
- **Fresh notes:** `start()` from silence resets the filter (no leftover ringing from the voice's previous note) and snaps the smoothers to their targets (`snapFilterSettings`, the same reason as `snapMixLevels` in Lesson 06). A retrigger or steal keeps the filter state, so nothing jumps.
- `startingAt` became a **function template** (`template <std::floating_point T>`), because the cutoff smoother is `LinearSmoother<double>` while the others are `float`.

### 4.6 Plugin: a truly logarithmic knob

```cpp
NormalisableRange<float> cutoffRange(
    20.0f, 20000.0f,
    [](float start, float end, float x) { return start * std::pow(end / start, x); },
    [](float start, float end, float hz) { return std::log(hz / start) / std::log(end / start); },
    [](float start, float end, float hz) { return std::clamp(hz, start, end); });
```

The host stores and automates every parameter as a 0-1 value. These lambdas define the mapping: 20 Hz × 1000^x, so each of the ~10 octaves gets a tenth of the knob. (The glide and envelope knobs use `setSkewForCentre`, a power curve that's right only at its centre point.) Version hint 5 marks the Step 7 parameters.

### 4.7 `render_filter` and `plot_response.py`

```bash
render_filter sweep    lp12 70          # a C2 saw while the cutoff sweeps 60 Hz → 12 kHz → 60 Hz
render_filter response lp12 1000 50     # impulse → FFT → CSV (measured and theory)
python3 tools/plot_response.py response.csv
```

The sweep sets a new cutoff once per 512-sample block, as a host automating the knob would. The voice's 20 ms smoother turns those steps into a smooth glide. The response plot draws the measured curve (blue) over the theory (dashed orange) on a log-frequency axis. They coincide, which is the point.

### 4.8 A test that changed

"Voice: noise is centred and different in each voice" expected white noise at RMS 1/√3. With the filter in place it measured about 10 % low. White noise has energy all the way to Nyquist, and even a low-pass at 20 kHz removes some of it (−0.9 dB, nearly all above 15 kHz). The test now uses a 10 Hz high-pass, which leaves the noise almost untouched, so it still tests the noise generator. A sine at 440 Hz through the default filter loses less than 0.001 dB (test "the default filter leaves a sine untouched").

## 5. Build, hear, see

```bash
cmake --preset mac                     # new files: re-configure
cmake --build --preset mac-release
ctest --preset mac-release

build/render/Release/render_filter sweep lp12 70 sweep.wav && afplay sweep.wav
build/render/Release/render_filter sweep bp 90 bp.wav && afplay bp.wav
build/render/Release/render_filter response lp12 1000 50 lp.csv
python3 tools/plot_response.py lp.csv && open lp.svg
```

Try `response` with `lp6`, `hp12`, `notch`, at resonance 0 and 100, at cutoff 100 and 15000. Watch the curve squeeze towards Nyquist at high cutoffs (§2.5).

**In Live** (quit Live before building, [RUNNING.md](../RUNNING.md) §7):

1. **The classic sweep:** Saw, Unison 1, Cutoff 20 kHz. Hold a low note and turn Cutoff slowly down to 100 Hz. Then raise Resonance to 70 % and do it again.
2. **6 vs 12 dB:** Cutoff 500 Hz, switch between LP 12 dB and LP 6 dB. The 6 dB one keeps more "fizz".
3. **Key tracking:** Cutoff 400 Hz, Key Track 0 %. Play a low and a high note: the high one is dull. Key Track 100 %: even.
4. **Band-pass + noise = wind:** Osc Level 0, Noise 100 %, Band-pass, Resonance 80 %, long Attack/Release. Sweep the cutoff slowly (or automate it).
5. **Hi-hat, improved:** Noise only, High-pass 12 dB at 7 kHz, Attack 1 ms, Decay 60 ms, Sustain 0.
6. **Notch:** a bright saw chord, Notch, Resonance 0 %. Sweep: a hollow, phaser-like movement.
7. **Acid:** Voices 1, Saw or Square, Cutoff ~300 Hz, Resonance 85 %, a little Glide, a fast 16th-note line. Ride the Cutoff knob. (It gets much better in Step 8 with a filter envelope.)

## 6. Tests

| File | Tag | Proves |
|---|---|---|
| [FilterTests.cpp](../../tests/FilterTests.cpp) | `[filter]` `[svf]` `[onepole]` `[response]` | The cutoff clamps below Nyquist; the resonance knob is exponential (halfway = geometric mean); LP + HP = input (one-pole); notch = LP + HP (SVF); stereo channels independent; **measured gain and phase match the theory** for all 5 modes × 2 cutoffs × 3 resonances × 10 frequencies; −3 dB at the cutoff; peak = Q at the cutoff, band-pass 0 dB, notch < −60 dB; 12 and 6 dB/octave slopes; FFT of the impulse response = theory; stable with a random cutoff every sample; the Chamberlin SVF blows up where the TPT SVF doesn't; reset forgets; LP 6 ignores resonance; no allocation |
| [VoiceTests.cpp](../../tests/VoiceTests.cpp) | `[filter]` | A filtered saw's harmonics drop by exactly |H| (FFT, within 0.2 dB); key tracking at 0/50/100 % and around C4; key tracking follows a glide; cutoff smoothing is even in octaves; a note from silence uses the current settings without a ramp; no allocation with filter settings changing |
| [SynthEngineTests.cpp](../../tests/SynthEngineTests.cpp) | `[filter]` | A low cutoff keeps the pitch but rounds off the saw's edge; the default filter leaves a sine untouched (< 0.001 dB); no allocation with filter changes in every block |

## 7. Exercises

1. **24 dB/octave:** run two SVF low-passes in series (a new `FilterMode::LowPass24`; remember: append it at the *end* of the enum and the plugin's menu). Should both stages resonate, or only one? Measure the slope and the peak with `render_filter response`, and listen to the difference.
2. **Resonance gain compensation:** a Moog ladder gets *quieter* in the passband as resonance rises, while our SVF keeps the passband at 0 dB and the peak grows. Scale the low-pass output by something like 1/√Q, or by a mix, and compare a resonant sweep by ear.
3. **Cheaper coefficients:** (a) Update the coefficients only every 16 samples while smoothing (control rate). Measure the CPU (§3: 8 %) and listen for zipper noise at high resonance. (b) Replace `std::tan` with a polynomial or rational approximation that's accurate below 0.49·fs. How accurate must it be? (Hint: an error in g is an error in the cutoff, in cents.)
4. **Chamberlin's limit:** derive the stability condition from §2.6. Write the two-step update as a 2×2 matrix and require both eigenvalues inside the unit circle. You should get f² + 2fq < 4, with f = 2·sin(π·fc/fs) and q = 1/Q. Then check it with the test's `ChamberlinSvf` at a few cutoffs.
5. **All-pass:** add the output `x − 2·bpNorm` (that is, x − 2·k·bp; in the analog prototype (s² − k·s + 1)/D). Its gain is 0 dB at *every* frequency (check with `render_filter response`), and only its phase changes. Mix it 50/50 with the dry signal and sweep the cutoff: you've built one stage of a **phaser**.
6. **Velocity → cutoff:** add a "Velocity → Cutoff" amount (in semitones) so harder notes are brighter, as in an acoustic instrument. Where in `Voice` does it go? (Step 8 generalizes this into the mod matrix.)
7. **Self-oscillation:** put `std::tanh` around the input to the first integrator and allow k slightly below 0. The filter now rings on its own at the cutoff, a sine you can "play" with key tracking 100 %. Why does the `tanh` keep it from exploding? What happens to the zero-delay solution (§2.6) once the loop contains a nonlinearity?

**Next:** Lesson 08: **modulation**. A filter envelope, LFOs and a modulation matrix make the cutoff (and pitch, and levels) move by themselves. We'll also face the cost in §3 head-on with control-rate updates.
