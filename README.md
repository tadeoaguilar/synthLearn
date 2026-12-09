# synthLab

A polyphonic synthesizer plugin (VST3, for Ableton Live) built from scratch in C++20 + JUCE, step by step, as a way to learn sound engineering and how it maps to computer science.

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): how the synth is designed and why
- [docs/ROADMAP.md](docs/ROADMAP.md): the step-by-step plan and progress
- [docs/RUNNING.md](docs/RUNNING.md): build, test, and play the plugin in Ableton (setup, dev loop, debugging, troubleshooting)
- [docs/lessons/](docs/lessons/): one lesson per step (start with 00)

## Quick start (macOS)
Requires Xcode (with command-line tools) and CMake ≥ 3.25. See [Lesson 00](docs/lessons/00-toolchain-and-cpp.md).

```bash
cmake --preset mac               # generates an Xcode project in build/
cmake --build --preset mac-debug
ctest --preset mac-debug
```
The build also produces the plugin (VST3, AU, Standalone) and copies it into `~/Library/Audio/Plug-Ins`. See [docs/RUNNING.md](docs/RUNNING.md) for using it in Ableton.

## Quick start (Windows)
Requires Visual Studio 2022 ("Desktop development with C++") and CMake ≥ 3.25. See [Lesson 00](docs/lessons/00-toolchain-and-cpp.md).

```bash
cmake -B build -G "Visual Studio 17 2022"
cmake --build build --config Debug
ctest --test-dir build -C Debug
```
