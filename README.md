# beatmash

Audio plugins (AU and VST3) I've made for my own use. Each one is self-contained in its own folder.

| Plugin | Type | Does |
| --- | --- | --- |
| [Beat Rearranger](plugins/beat-rearranger) | Instrument | Rearranges a drum loop, locked to the host transport |

Developed on macOS with Ableton Live. Other hosts and platforms are untested.

## Building

You need CMake 3.22 or later, Ninja and a C++20 compiler (Xcode's command line tools on macOS).
All the plugins share one copy of JUCE:

```bash
git clone --depth 1 --branch 8.0.15 https://github.com/juce-framework/JUCE third_party/JUCE
```

Build one plugin and install it (macOS):

```bash
scripts/install.sh beat-rearranger
```

Or build everything and run the tests:

```bash
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build
```

## Starting a new plugin

```bash
scripts/new-plugin.sh "Grain Thing" effect
```

The type is `effect` or `instrument`. This makes `plugins/grain-thing`, a working plugin in a single
source file. Its window shows a control for every parameter, so it needs no interface code to begin
with. Every folder in `plugins/` is built automatically.

## Licence

Copyright (C) 2026 David Martin. Released under the [GNU AGPLv3](LICENSE).

The plugins are built with [JUCE](https://juce.com), which has its own licence and isn't included here.
