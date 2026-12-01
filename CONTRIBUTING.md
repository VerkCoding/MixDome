# Contributing to MixDome

Thank you for helping. This page is for people who change the code; to use MixDome, see the [README](README.md).

## Sign your commits (DCO)

Every commit must carry a `Signed-off-by:` line with your real name and e-mail. By adding it you state that you wrote the change, or have the right to submit it, under the project's licence: the [Developer Certificate of Origin 1.1](https://developercertificate.org/). Git adds the line for you:

```
git commit -s
```

Contributions are licensed under the GNU Affero General Public License v3.0 only, like the rest of the code.

## How the code is laid out

- `core/measure`: what a Node measures (sums, FFT, bands, hop and frame records). Plain C++20, no host types.
- `core/link`: the shared memory that connects the Nodes and the Stage of one DAW session (slots, records, labels, the scene). `os_win.cpp` is the only file that knows the operating system.
- `core/stage`: the Stage's analysis (alignment, the Own and Estimated layers, Hearing and masking, the scene) and the estimator with its NNLS solver and Gram kernels.
- `core/hearing`: the loudness model behind Hearing (the ear, excitation, specific and partial loudness, the heard centre). Plain C++20.
- `adapters/vst3`: the two VST3 plug-ins (processor, controller, the Stage's editor view, saved state).
- `ui/web`: the Stage's page (`index.html`, `stage.js`, `stage_map.js`, three.js), bundled into the binary at build time by `cmake/embed_page.cmake`.
- `ui/host`: the window that holds the page, using choc's WebView (WebView2 on Windows).
- `tests`: the core's tests (doctest) and two stress tests of the link; `tests/stage_map_test.mjs` tests the page's maths with Node.js.
- `bench`: benchmarks of the measuring, the estimator and the whole analysis.
- `tools`: build, packaging and inspection tools (below).
- `installer`: the Inno Setup script.
- `external`: choc and doctest, with their licences.
- [DESIGN.md](DESIGN.md): how it works and what was measured. [ROADMAP.md](ROADMAP.md): what comes next. [CHANGELOG.md](CHANGELOG.md): what changed in each release.

## Building on Windows

You need:

- Visual Studio Build Tools 2026, with the C++ tools and CMake.
- Steinberg's VST3 SDK 3.8.1, in a folder `VST_SDK\vst3sdk` beside this repository, or anywhere else with `MIXDOME_VST3SDK` set to it.
- Python 3 for the tools, and Node.js if you want the page's test to run.

Then:

```
tools\build.cmd Release
python tools\dev_link.py
```

The first command configures and builds everything in `build\Release` and runs the tests. Steinberg's validator runs as part of the build. Close every DAW that has MixDome loaded first, because Windows locks a loaded plug-in.

The second command makes the build visible to DAWs without copying it: it creates a directory junction `MixDome.vst3` in `%LOCALAPPDATA%\Programs\Common\VST3` that points to the build. `--remove` takes it away again.

The measuring core, its tests and the benchmarks build without the VST3 SDK:

```
tools\build.cmd Release core
```

## Tests

`tools\build.cmd` runs them all through `ctest`:

- `mixdome_tests`: the core's tests (measuring, FFT, link, estimator, Hearing, analysis). They need no DAW.
- `link_stress_short` and `labels_stress_short`: writers and readers on one link at full speed for a few seconds, checking that no record is torn. Run `link_stress` and `labels_stress` by hand for longer runs or across processes.
- `stage_map`: the page's placement maths (needs Node.js).
- `activation`: `tools/activation_test` loads the built plug-in as a host does and calls it in the orders seen in real hosts, including Fender Studio Pro's doubled loads. It needs no DAW.

[pluginval](https://github.com/Tracktion/pluginval) (GPL-3.0, a separate download) can also be run on the built bundle, for example at strictness level 10.

## Tools

- `tools/link_dump`: opens a running DAW session's link from outside and prints its slots, the scene (`--scene`) or what the window did (`--viewer`). It can also write test settings into a slot.
- `tools/link_record`: copies every record of a session's link into a file while the DAW plays.
- `tools/measure_dump` and `tools/est_replay`: run the measurer and the estimator on files, for comparison with a reference implementation.
- `tools/hearing_dump`: runs the Hearing model on spectra from a text file and prints its excitation, loudness and centre, for comparison with another implementation of the model.
- `tools/stage_window_test`: the Stage's window outside any DAW, fed with made-up scenes.
- `tools/threads_in.py`: the CPU time of the threads a module started in a running process.
- `tools/package.py`: builds Release from clean and makes the release files in `dist\`: the installer, a zip and their SHA-256 sums. It needs Inno Setup 7 (`--iscc`, `MIXDOME_ISCC`, or `InnoSetup7\ISCC.exe` beside this repository).

## Writing

Text in the repository is in English. Keep comments and documents plain and factual, and describe the code as it is now. Every source file starts with an `SPDX-License-Identifier: AGPL-3.0-only` line and the line `Copyright (C) 2026 VerkCoding`.

## Reporting a problem

Open an issue on [GitHub](https://github.com/VerkCoding/MixDome/issues) with your DAW and its version, your Windows version, and what you did and saw. For a crash or a wrong position on the stage, a short description of the session (how many tracks, where the Nodes and the Stage sit, any buses) helps.
