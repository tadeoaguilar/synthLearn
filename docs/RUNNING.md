# Running synthLab: Build, Test, Play in Ableton

A practical guide to building, testing and hearing synthLab: from the command line, as a standalone app, and inside Ableton Live 12 on macOS (Windows notes at the end). The lessons explain *why*; this page is the *how*, kept up to date as the project grows.

- [1. What the build produces](#1-what-the-build-produces)
- [2. Build](#2-build)
- [3. Run the tests and offline renders](#3-run-the-tests-and-offline-renders)
- [4. The Standalone app](#4-the-standalone-app)
- [5. Ableton Live: first-time setup](#5-ableton-live-first-time-setup)
- [6. Ableton Live: playing and using parameters](#6-ableton-live-playing-and-using-parameters)
- [7. The edit → build → listen loop](#7-the-edit--build--listen-loop)
- [8. Validating the plugin (pluginval, auval)](#8-validating-the-plugin-pluginval-auval)
- [9. Debugging](#9-debugging)
- [10. Troubleshooting](#10-troubleshooting)
- [11. Uninstall](#11-uninstall)
- [12. Windows](#12-windows)

---

## 1. What the build produces

| Output | Where | What it's for |
|---|---|---|
| `synth_tests` | `build/tests/<Config>/` | Unit tests (Catch2) |
| `render_sine` | `build/render/<Config>/` | Writes a sine WAV offline (Lesson 01) |
| `render_adsr` | `build/render/<Config>/` | Renders one note through the engine to show its envelope (Lesson 04) |
| `render_osc` | `build/render/<Config>/` | Writes one oscillator waveform, with or without PolyBLEP (Lesson 05) |
| `render_chord` | `build/render/<Config>/` | Renders a stereo (supersaw) chord through the polyphonic engine (Lesson 06) |
| `render_filter` | `build/render/<Config>/` | A filter sweep as a WAV, or a filter's frequency response as CSV (Lesson 07) |
| `render_mod` | `build/render/<Config>/` | Modulation demos: pluck, wobble, vibrato, random (Lesson 08) |
| `synthLab.vst3` | `build/plugin/synthLab_artefacts/<Config>/VST3/`, **copied to** `~/Library/Audio/Plug-Ins/VST3/` | The plugin, VST3 format: loads in Ableton (and most DAWs) |
| `synthLab.component` | `.../<Config>/AU/`, **copied to** `~/Library/Audio/Plug-Ins/Components/` | The same plugin as an Audio Unit (Ableton, Logic, GarageBand) |
| `synthLab.app` | `.../<Config>/Standalone/` | The same plugin wrapped in its own small app |

`<Config>` is `Debug` or `Release`. The copy into `~/Library/Audio/Plug-Ins` happens automatically after each build (`COPY_PLUGIN_AFTER_BUILD` in `plugin/CMakeLists.txt`). Ableton finds plugins in those folders.

**Debug or Release?** Debug builds have assertions and `DBG` logging and are easy to step through in a debugger, but they run 5-20× slower. **Use Release in Ableton**, and Debug for the tests and debugging. Whichever you built *last* is the one in `~/Library/Audio/Plug-Ins`.

## 2. Build

Once per terminal (or put it in `~/.zshrc`):

```bash
export PATH="/Applications/CMake.app/Contents/bin:$PATH"
```

From the repository root:

```bash
cmake --preset mac                    # configure; needed once, and after adding new files
cmake --build --preset mac-release    # build everything (tests, renders, all plugin formats)
```

The first configure downloads JUCE and Catch2 (a minute or two). The first build compiles JUCE (a few minutes). Later builds only recompile what changed.

**Faster builds: build one target.** Each format has its own target:

```bash
cmake --build --preset mac-release --target synthLab_VST3         # just the VST3 (+ copy)
cmake --build --preset mac-release --target synthLab_AU           # just the AU (+ copy)
cmake --build --preset mac-release --target synthLab_Standalone   # just the app
cmake --build --preset mac-debug   --target synth_tests           # just the tests
```

**Without JUCE:** `cmake --preset mac -DSYNTHLAB_BUILD_PLUGIN=OFF` builds only the DSP library, renders and tests.

**In Xcode:** `open build/synthLab.xcodeproj`, pick a scheme (e.g. `synthLab_VST3` or `synth_tests`) in the toolbar, and press ⌘B.

## 3. Run the tests and offline renders

```bash
ctest --preset mac-debug                          # all tests
ctest --preset mac-debug -R "Engine"              # tests whose name matches a regex
build/tests/Debug/synth_tests "[timing]"          # by Catch2 tag
build/tests/Debug/synth_tests --list-tests        # see every test name and tag

build/render/Debug/render_sine 440 2 sine.wav     # 440 Hz, 2 s (Lesson 01)
afplay sine.wav
python3 tools/plot_wav.py sine.wav && open sine.svg

build/render/Debug/render_adsr 50 200 0.4 400 adsr.wav   # A D S R (Lesson 04)
python3 tools/plot_wav.py adsr.wav 1200 && open adsr.svg

build/render/Debug/render_osc saw 1760 naive naive.wav    # waveform, Hz, blep|naive (Lesson 05)
python3 tools/plot_spectrum.py naive.wav 1760 && open naive-spectrum.svg

build/render/Debug/render_chord 7 25 chord.wav          # unison, detune cents (Lesson 06)
afplay chord.wav

build/render/Debug/render_filter sweep lp12 70 sweep.wav        # type, resonance % (Lesson 07)
afplay sweep.wav
build/render/Debug/render_filter response lp12 1000 50 lp.csv   # type, cutoff Hz, resonance %
python3 tools/plot_response.py lp.csv && open lp.svg

build/render/Debug/render_mod wobble wobble.wav         # pluck|wobble|vibrato|random (Lesson 08)
afplay wobble.wav
```

## 4. The Standalone app

```bash
open build/plugin/synthLab_artefacts/Release/Standalone/synthLab.app
```

**Since Step 3 the synth is silent until it receives MIDI notes.** The Standalone app has no on-screen keyboard, so it needs a MIDI source:

1. Click **Options → Audio/MIDI Settings…** in the app window.
2. **Output**: your speakers or headphones. **Audio buffer size**: try 256 to start.
3. **Active MIDI inputs**: tick your MIDI keyboard (USB keyboards appear automatically).

**No hardware keyboard?** Use Ableton as the keyboard, through macOS's built-in virtual MIDI cable:
1. Open **Audio MIDI Setup** (in /Applications/Utilities) → *Window → Show MIDI Studio* → double-click **IAC Driver** → tick **Device is online**.
2. In the Standalone app's MIDI settings, tick **IAC Driver Bus 1**.
3. In Ableton, on a MIDI track with no instrument: set **MIDI To** to *IAC Driver (Bus 1)*, arm the track, and play.

For playing, Ableton directly (next section) is simpler. The Standalone app is most useful for **debugging** (section 9) and quick checks of audio settings.

## 5. Ableton Live: first-time setup

You only need to do this once.

### 5.1 Make sure the plugin is installed

After a build:

```bash
ls ~/Library/Audio/Plug-Ins/VST3/ ~/Library/Audio/Plug-Ins/Components/ | grep synthLab
```

You should see `synthLab.vst3` and `synthLab.component`.

### 5.2 Tell Live where to look

1. Open **Live → Settings…** (⌘,) and go to the **Plug-Ins** tab.
2. Under *Plug-In Sources*, turn on **Use VST3 Plug-In System Folders**. This makes Live look in `~/Library/Audio/Plug-Ins/VST3`.
3. Optionally, also turn on **Use Audio Units v2** for the AU version.
4. Click **Rescan**. Option-click it (⌥) to force a *full* rescan when Live seems to remember stale information.

**VST3 or AU?** They run the same code. Pick **one** and stick with it: a Live set remembers which format it used, so if you switch later, old sets won't find "the same" plugin. VST3 is the recommended choice here because it's the same format as on Windows. If both are enabled you'll see synthLab twice in the browser; that's normal.

### 5.3 Find it in the browser

In Live's browser (left side; ⌥⌘B shows/hides it), click **Plug-Ins** under *Places*/*Categories*, then open **VST3** (or **Audio Units**) → **synthLab** (the manufacturer folder) → **synthLab**. Or click in the browser and type `synthLab` into the search field (⌘F).

### 5.4 Put it on a track

1. Create a **MIDI track**: *Create → Insert MIDI Track* (⇧⌘T). An instrument needs a MIDI track; it can't go on an audio track.
2. **Drag synthLab** from the browser onto the track (or double-click it with the track selected).
3. The device appears at the bottom, in the Device View. Its **wrench icon** opens the plugin window. For now that's JUCE's auto-generated editor: one slider per parameter. A real GUI comes in Step 11.

Save this as a test set (*File → Save Live Set As…*) so next time you just open it.

## 6. Ableton Live: playing and using parameters

### 6.1 Play notes

- **Arm the track** (the record-arm button in the track's mixer section) so it receives MIDI. Live usually arms the selected MIDI track automatically. With **Monitor** on *Auto*, the armed track plays what you send it.
- **MIDI keyboard**: plug it in, and in *Settings → Link, Tempo & MIDI*, enable **Track** for its input port.
- **Computer keyboard**: press **M** (or click the keyboard icon at the top right) to turn on the *Computer MIDI Keyboard*. Then:

| Keys | Do |
|---|---|
| `A S D F G H J K` | White keys, starting at C |
| `W E` `T Y U` | Black keys |
| `Z` / `X` | Octave down / up |
| `C` / `V` | Velocity down / up (in steps of 20) |

  Things to try from Lesson 03: hold `A`, press and release `D` (mono fallback); raise Glide and play overlapping notes; play with different velocities. From Lesson 04: set Sustain to 0 % and hold a key (pluck); set a long Attack and Release (pad); play a new note during a long release (retrigger, no click). From Lesson 05: step through the Waveform menu on a low note; turn Anti-aliasing off and play high notes to hear aliasing. From Lesson 06: play chords; set Voices to 1 for the mono synth (legato, glide); try Unison 7, Detune 25 ct with headphones. From Lesson 07: on a low saw, turn Cutoff down slowly, then again with Resonance 70 %; compare Key Track 0 % and 100 % on low and high notes; noise through Band-pass for wind. From Lesson 08: Cutoff 150 Hz with Filter Env Amount 80 % for a pluck; Mod 1 = LFO 2 → Cutoff 40 % for a wobble; LFO 1 x Mod Wheel → Pitch 4 % for vibrato on the wheel.
- **A clip**: double-click an empty clip slot in Session view to create a MIDI clip, then draw notes in the piano roll (`B` toggles draw mode) and launch it. This makes repeatable tests, e.g. fast notes to check timing.

### 6.2 See the parameters

Our parameters (`juce::AudioParameterFloat` in `PluginProcessor.cpp`: currently **Level**, **Glide**, **Attack**, **Decay**, **Sustain**, **Release**, the choice **Waveform**, the switch **Anti-aliasing**, from Step 6 **Voices**, **Unison**, **Detune**, **Stereo Spread**, **Osc/Sub/Noise Level**, from Step 7 **Filter Type**, **Cutoff**, **Resonance**, **Key Track**, and from Step 8 **Filter Env Amount**, **Filter Attack/Decay/Sustain/Release**, **LFO 1/2 Rate** and **Shape**, and **Mod 1-4 Source/Destination/Amount**) are published to the host, which shows them in three places:

- **The plugin window** (wrench icon): the sliders, labeled with the name and unit from the code (`"Level"`, `"dB"`).
- **The device in Live's Device View**: click the **unfold triangle** in the device's title bar to see the parameters as Live's own sliders. Live lists a plugin's parameters automatically when it has only a few. For plugins with many, you choose which to show with the **Configure** button. synthLab has 40 since Step 8: if one is missing from the list, click **Configure**, then move its slider in the plugin window to add it.
- **The automation chooser** (next section).

The range (−60 to 0 dB), default (−12 dB) and unit come straight from the `AudioParameterFloat` constructor. **The ID string** (`"level"`) is what Live stores in your set: renaming it breaks saved sets and automation, while renaming the display name (`"Level"`) is harmless.

### 6.3 Automate a parameter

1. Switch to **Arrangement View** (Tab).
2. Press **A** to show automation lanes.
3. In the track header, pick **synthLab** in the device chooser and **Level** in the parameter chooser.
4. Draw a curve or steps (`B` for draw mode). Play: the Level slider moves by itself, and thanks to the smoother (Lesson 03), even sharp steps don't zipper or click.

In Session view, a clip can carry its own automation too: open the clip, then use the **Envelopes** box.

### 6.4 Map a hardware knob

Press **⌘M** (MIDI Map Mode), click the Level or Glide slider in the device, turn a knob on your controller, then press ⌘M again.

### 6.5 Save and reopen

Save the set and reopen it: every parameter comes back at their saved values. Live asks the plugin for its state (`getStateInformation`) when saving and hands it back (`setStateInformation`) when loading.

### 6.6 Latency and buffer size

*Settings → Audio → Buffer Size*. Live shows the resulting input/output latency in ms below it. 128 or 256 samples feels immediate for playing. Raise it if you hear crackles (Lesson 02).

## 7. The edit → build → listen loop

**Live loads a plugin's binary once and keeps it in memory until Live quits.** Removing the device and adding it again does *not* load a new build. So:

1. **Quit Live** (save your test set first).
2. Edit the code. Run the tests: `cmake --build --preset mac-debug --target synth_tests && ctest --preset mac-debug`.
3. Build the plugin: `cmake --build --preset mac-release --target synthLab_VST3`.
4. Start Live and open your test set. It loads the new binary.

**Why quit *before* building?** The build overwrites `~/Library/Audio/Plug-Ins/VST3/synthLab.vst3`. On macOS, replacing the file of a plugin that a running app has loaded can make macOS kill that app (code-signing checks fail on the changed file), or simply crash it. Quitting first avoids that, and you'd need to restart Live anyway to hear the change.

**Rescan needed?** Usually not: Live notices a changed plugin when it starts. If a *new parameter* doesn't show up, or the plugin looks stale, Option-click **Rescan** in *Settings → Plug-Ins*.

**Did my build get picked up?** `ls -l ~/Library/Audio/Plug-Ins/VST3/synthLab.vst3/Contents/MacOS/` shows the binary's modification time.

## 8. Validating the plugin (pluginval, auval)

**pluginval** (from Tracktion) is an automated host that stress-tests a plugin: many sample rates and block sizes, parameter fuzzing, state save/restore, multiple instances. Run it after every step; it's one of our quality gates ([ARCHITECTURE.md](ARCHITECTURE.md) §5).

1. Download `pluginval_macOS.zip` from [github.com/Tracktion/pluginval/releases](https://github.com/Tracktion/pluginval/releases) and unzip it, for example into `~/Applications`.
2. Run, from the repo root:

```bash
PV=~/Applications/pluginval.app/Contents/MacOS/pluginval
$PV --strictness-level 10 --validate-in-process --validate build/plugin/synthLab_artefacts/Release/VST3/synthLab.vst3
$PV --strictness-level 10 --validate-in-process --validate build/plugin/synthLab_artefacts/Release/AU/synthLab.component
```

It ends with `SUCCESS` or lists failures. Add `--skip-gui-tests` to stop it opening plugin windows. You can also open `pluginval.app` normally and drag the plugin onto its window.

**auval** is Apple's built-in Audio Unit validator. Logic refuses AUs that fail it, and macOS uses it to register AUs. Our AU is type `aumu` (instrument), subtype `Syl1`, manufacturer `Slab` (the codes from `plugin/CMakeLists.txt`):

```bash
auval -v aumu Syl1 Slab      # ends with "AU VALIDATION SUCCEEDED."
auval -a | grep -i synthlab  # is it registered at all?
```

## 9. Debugging

**Logging.** `DBG("...")` in the plugin code prints in Debug builds only, and only from non-real-time code (never on the audio thread: Lesson 02). To see it, run the host from a terminal so its output lands there:

```bash
build/plugin/synthLab_artefacts/Debug/Standalone/synthLab.app/Contents/MacOS/synthLab
```

**A debugger (breakpoints, stepping).** Use the Standalone app, not Live: macOS protects signed apps like Live, and attaching a debugger to them may be refused.
1. `open build/synthLab.xcodeproj`.
2. Choose the `synthLab_Standalone` scheme, **Debug** configuration, and press ⌘R.
3. Set breakpoints by clicking in the gutter, e.g. in `SynthLabProcessor::prepareToPlay`.

A breakpoint in `processBlock` stops the audio thread, so you'll hear a dropout. That's expected.

**JUCE's AudioPluginHost** is a small DAW-like host from JUCE's source, convenient for debugging the real VST3/AU inside a host. Build it once (takes a few minutes):

```bash
cmake -S build/_deps/juce-src -B build-juce -G Xcode -DJUCE_BUILD_EXTRAS=ON
cmake --build build-juce --target AudioPluginHost --config Debug
```

The app ends up under `build-juce/extras/AudioPluginHost/AudioPluginHost_artefacts/Debug/`. In Xcode, you can set it as the executable of the `synthLab_VST3` scheme (*Edit Scheme → Run → Executable*) to debug the plugin itself inside it.

## 10. Troubleshooting

| Symptom | Check |
|---|---|
| synthLab doesn't appear in Live's browser | Section 5.1: are the files in `~/Library/Audio/Plug-Ins`? Section 5.2: is *Use VST3 Plug-In System Folders* (or AU) on? Option-click **Rescan**. |
| Only the AU is missing | `auval -a \| grep -i synthlab`. If it's not listed, reset the AU cache with `killall -9 AudioComponentRegistrar`, then restart Live. |
| It loads but there's no sound | The synth only plays while you play notes (Step 3+). Is the track **armed**, with Monitor *Auto*? Is the Computer MIDI Keyboard on (**M**), or is the MIDI keyboard's *Track* input enabled? Is Level at −60? Is the device switched on (its power button)? Watch the track meter and the MIDI indicator at the top right of Live. |
| My change isn't audible | Live still has the old binary loaded: quit and restart Live (section 7). Did you build **Release**, and did that build succeed? |
| Crackles or dropouts | Raise the buffer size (section 6.6). Make sure you built Release, not Debug. |
| Live crashed when I rebuilt | Quit Live before building (section 7). |
| A saved set says the plugin is missing | Was it saved with the other format (VST3 vs AU)? Did a plugin code or parameter ID change? (Never change `PLUGIN_CODE`, `PLUGIN_MANUFACTURER_CODE` or parameter IDs once you have sets you care about.) |
| Notes hang (keep sounding) | Stop the transport (Live sends *all notes off*), or switch the device off and on. Then report it: it's a bug, and it deserves a test. |

## 11. Uninstall

```bash
rm -rf ~/Library/Audio/Plug-Ins/VST3/synthLab.vst3 ~/Library/Audio/Plug-Ins/Components/synthLab.component
killall -9 AudioComponentRegistrar   # forget the AU
```

Then Option-click **Rescan** in Live.

## 12. Windows

```bash
cmake --preset windows
cmake --build --preset windows-release
ctest --preset windows-release
```

The plugin is **not** copied automatically on Windows, because the standard folder `C:\Program Files\Common Files\VST3` needs administrator rights. Two options:
- **Easiest:** in Live, *Options → Preferences → Plug-Ins*, turn on **Use VST3 Custom Folder** and point it at `<repo>\build\plugin\synthLab_artefacts\Release\VST3`. Then click **Rescan**. Every build is picked up there directly.
- Or copy `synthLab.vst3` (it's a folder) into `C:\Program Files\Common Files\VST3` from an administrator prompt.

Everything else (browser, arming, the computer keyboard, automation, the restart-Live-after-a-build rule) works as on macOS. pluginval for Windows comes from the same releases page (`pluginval_Windows.zip`). AU doesn't exist on Windows.
