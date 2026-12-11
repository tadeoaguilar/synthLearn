# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this repo is
A polyphonic synth plugin (VST3 for Ableton Live on Windows), C++20 + JUCE 8, built **step by step as a learning vehicle**. The user is an experienced developer but **new to C++ and new to DSP**. When writing code, explain the sound-engineering concept and its CS mapping; don't drop in large unexplained code.

- Design: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md). Plan and progress: [docs/ROADMAP.md](docs/ROADMAP.md).
- Work one roadmap step at a time. Each step delivers: code + Catch2 tests + `docs/lessons/NN-topic.md` (Concept → Math → CS mapping → Code walkthrough → Exercises) + a checked box in ROADMAP.md. Don't implement features from later steps early.

## Commands (Windows, Visual Studio 2022 generator)
```bash
cmake -B build -G "Visual Studio 17 2022"
cmake --build build --config Debug            # use Release for any performance judgement
ctest --test-dir build -C Debug               # all tests
ctest --test-dir build -C Debug -R <regex>    # single test by name
build/tests/Debug/synth_tests.exe "[tag]"     # Catch2 tag filter
```
## Commands (macOS, Xcode generator via CMakePresets.json)
The user develops on an Intel Mac (x86_64). CMake comes from CMake.app (`/Applications/CMake.app/Contents/bin`), Ninja from MacPorts.
```bash
cmake --preset mac                            # Xcode project in build/
cmake --build --preset mac-debug              # or mac-release
ctest --preset mac-debug                      # all tests
ctest --preset mac-debug -R <regex>           # single test by name
build/tests/Debug/synth_tests "[tag]"         # Catch2 tag filter
```
The Mac build also makes the plugin (VST3/AU/Standalone under `build/plugin/synthLab_artefacts/<Config>/`) and copies VST3/AU into `~/Library/Audio/Plug-Ins`. Pass `-DSYNTHLAB_BUILD_PLUGIN=OFF` to skip JUCE. How-to for running/Ableton lives in `docs/RUNNING.md`; keep it current when build outputs, parameters or targets change. Validate with pluginval: `pluginval --strictness-level 10 --validate-in-process --validate <plugin>`.

Warnings on clang are `-Wall -Wextra -Wpedantic`. Keep both MSVC and clang builds warning-free.

New test files must be added to `tests/CMakeLists.txt`. The test binary replaces global `operator new` (`tests/support/AllocationCounter.cpp`); use `synth::test::AllocationCounter` to assert real-time code does not allocate. Tests are auto-registered with CTest via `catch_discover_tests`. Keep `[` and `]` balanced in test names (e.g. not "[0, 1)"): CMake's list parsing treats brackets specially, and one unbalanced name merges every later test into a single broken CTest entry.

## Architecture rules
- `dsp/` is a pure C++20 library (`synth::dsp`, namespace `synth`, headers under `dsp/include/synth/<area>/`). **It must never include JUCE** and does no file I/O. Offline file I/O (WAV writing, render programs like `render_sine`) lives in `render/` (`synth::render`); plotting helpers are stdlib-only Python in `tools/`. `plugin/` (from Step 2) is a thin JUCE wrapper that depends on `dsp/`, never the reverse.
- DSP modules follow `prepare(sampleRate, maxBlockSize)` / `reset()` / `process()` / `processBlock()`. Only `prepare()` may allocate.
- Real-time audio thread: no allocation, locks, I/O, or exceptions; `noexcept` process functions; share GUI ↔ audio state via `std::atomic` or lock-free FIFOs.
- Use `float` for audio samples and `double` for accumulating state (phase, tempo/PPQ).
- Compare floats in tests with Catch2 matchers (`WithinAbs`/`WithinRel`), never `==`. In code, the plugin build has `-Wfloat-equal` (JUCE warning flags); when bit-exact comparison is intended (e.g. "parameter unchanged since last block") use `synth::exactlyEqual` (`synth/util/ExactlyEqual.h`).
- Warnings are on (`/W4 /permissive-`). Keep the build warning-free.
