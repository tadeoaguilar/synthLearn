# Lesson 00: Toolchain and Just-Enough C++

**Goal:** build the project, run the tests, and understand every line of `dsp/include/synth/util/Decibels.h` and `tests/DecibelsTests.cpp`.

---

## 1a. Install the toolchain (macOS)

1. **Xcode** from the App Store. Then activate its tools and accept the license:
   `sudo xcode-select -s /Applications/Xcode.app/Contents/Developer && sudo xcodebuild -license accept`.
   This gives you Apple **clang** (the compiler) and the macOS SDK.
2. **CMake ≥ 3.25**: install CMake.app from cmake.org (or `brew install cmake` / `sudo port install cmake`). If you use CMake.app, put it on your PATH by adding this line to `~/.zshrc`:
   `export PATH="/Applications/CMake.app/Contents/bin:$PATH"`
3. Optional: **Ninja** (`brew install ninja` / `sudo port install ninja`) for fast command-line builds. Also optional: VS Code with the *C/C++* and *CMake Tools* extensions.

Build and test:
```bash
cmake --preset mac                     # configure: generate an Xcode project in build/
cmake --build --preset mac-debug       # compile (mac-release for optimized)
ctest --preset mac-debug               # run all tests
ctest --preset mac-debug -R round      # run tests whose name matches "round"
build/tests/Debug/synth_tests "[decibels]"   # run Catch2 directly (no .exe on macOS)
open build/synthLab.xcodeproj          # optional: debug in Xcode
```
The presets are defined in `CMakePresets.json`. The CS mapping in section 2 applies here too: on macOS the object files are `.o` instead of `.obj`, and the compiler is clang instead of MSVC.

## 1b. Install the toolchain (Windows)

1. **Visual Studio 2022 Community** (or "Build Tools for Visual Studio 2022") with the workload **"Desktop development with C++"**. This gives you the MSVC compiler (`cl.exe`) and the Windows SDK.
   `winget install Microsoft.VisualStudio.2022.Community`, then add the workload in the Visual Studio Installer.
2. **CMake ≥ 3.25**: `winget install Kitware.CMake` (or use the one bundled with VS).
3. Optional for later: **pluginval** (Step 2), from the Tracktion GitHub releases.

Open a *new* terminal afterwards so `cmake` is on your PATH.

## 2. Build and test

```bash
cmake -B build -G "Visual Studio 17 2022"   # configure: generate the VS solution in build/
cmake --build build --config Debug          # compile
ctest --test-dir build -C Debug             # run all tests
ctest --test-dir build -C Debug -R round    # run tests whose name matches "round"
build/tests/Debug/synth_tests.exe "[decibels]"   # run the Catch2 executable directly, filtered by tag
```

**What just happened? (CS mapping)**
- **Configure** (`cmake -B build`): CMake reads `CMakeLists.txt` files, which are a *description* of targets (libraries and executables) and their dependencies, and generates a real build system (a Visual Studio solution). It also downloads Catch2 (`FetchContent`).
- **Compile**: each `.cpp` file is turned into an object file (`.obj`) independently. `#include` literally pastes a header's text in. This is why headers hold *declarations and small inline code*.
- **Link**: object files plus libraries are combined into `synth_tests.exe`.
- **Debug vs Release**: Debug has no optimization and is easy to step through. Release is optimized and **10-50× faster** for DSP. We always judge performance in Release.

## 3. Why dB? (sound engineering)

Hearing is roughly logarithmic: a signal at twice the amplitude does not sound twice as loud. Engineers therefore measure level in **decibels**:

```
dB   = 20 · log10(gain)
gain = 10^(dB / 20)
```

| dB | linear gain | meaning |
|---|---|---|
| 0 | 1.0 | unchanged |
| −6 | ≈ 0.5 | half amplitude |
| −20 | 0.1 | |
| −60 | 0.001 | quiet, a common "noise floor" target |
| −∞ | 0 | silence |

The audio code multiplies samples by *linear* gain. The user sees *dB*. So `dbToGain` will be called whenever a volume knob moves.

> `20·log10` is for amplitudes. `10·log10` is for *power* (power ∝ amplitude²). You will see both.

## 4. C++ concepts in `Decibels.h`

```cpp
#pragma once
```
Include guard: if two files include this header, the compiler only pastes it once.

```cpp
namespace synth { ... }
```
A **namespace** prevents name clashes (JUCE also has decibel functions). Call it as `synth::dbToGain(...)`.

```cpp
inline constexpr float kMinusInfinityDb = -100.0f;
```
- `constexpr`: known at compile time, so it costs nothing at runtime.
- `inline` on a variable in a header: "one shared definition, even if this header is included in many .cpp files".
- `-100.0f`: the `f` suffix makes it a `float` (32-bit). Without it, `-100.0` is a `double` (64-bit).

```cpp
template <std::floating_point T>
[[nodiscard]] inline T dbToGain(T db) noexcept
```
- **Template**: the compiler stamps out a separate version for each type you use (`float`, `double`). This is like generics in Java or TypeScript, but resolved entirely at compile time, so there is zero runtime cost.
- **Concept** `std::floating_point`: restricts `T`. `dbToGain(3)` (an `int`) is a *compile error*, not a silent bug.
- `[[nodiscard]]`: the compiler warns if you call it and ignore the result.
- `noexcept`: promises not to throw. This is required on the audio thread (see [ARCHITECTURE.md](../ARCHITECTURE.md) §2).
- `static_cast<T>(10)`: an explicit, checked type conversion. Prefer it over C-style `(T)10`.

## 5. C++ concepts you will need soon (preview)

| Concept | One-line idea | Used in |
|---|---|---|
| **Stack vs heap** | Local variables live on the stack (free and fast). `new`/`std::vector` growth uses the heap (slow and may lock). | Every step: audio-thread rules |
| **RAII** | An object's destructor releases its resources automatically when it goes out of scope. | Step 1 (WAV file writer) |
| **References** `T&` / `const T&` | Pass without copying. `const` means "I won't modify it". | Everywhere |
| **`std::array<float, N>`** | A fixed-size array on the stack, with no allocation. | Voices, buffers |
| **`std::atomic<float>`** | Safely share a value between the GUI and audio threads without locks. | Step 3 |
| **Classes with state** | A DSP module = state (phase, filter memory) + `process()`. | Step 1+ |

## 6. Unit tests (Catch2)

```cpp
TEST_CASE("Decibels: known reference points", "[util][decibels]")
{
    CHECK_THAT(synth::dbToGain(-20.0f), WithinAbs(0.1, 1e-6));
}
```
- `TEST_CASE(name, tags)`: one test. Tags let you run subsets.
- `CHECK` keeps going after a failure. `REQUIRE` stops the test.
- **Never compare floats with `==`** unless the value is exact by construction. Floating point is approximate: `0.1f` is really `0.100000001490116...`. Use `WithinAbs(expected, tolerance)`.

## 7. Exercises
1. Build and run the tests. Then break `dbToGain` on purpose (use `/ 10` instead of `/ 20`) and watch the tests fail. Undo it.
2. Add a test: `dbToGain(+6.0206f)` ≈ `2.0`.
3. Try `synth::dbToGain(3)` in a test. Read the compiler error: that is the concept at work.
4. Build in Release (`--config Release`) and find the produced `.exe` in `build/`.
5. Think ahead: why is it fine to call `std::pow` on the audio thread, but not `std::vector::push_back`?

**Next:** Lesson 01 makes our first sound: a sine wave written to a `.wav` file, sample by sample.
