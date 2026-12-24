# Beat Rearranger

An instrument plugin (AU and VST3) that rearranges a drum loop, locked to the host transport.

Load a loop, press play, turn up Mash. The results are unpredictable but repeatable: the same seed
and knob positions always give the same beat, wherever playback starts. It's meant for making odd top
loops and percussion to cut up and use elsewhere.

Developed on macOS with Ableton Live. Other hosts and platforms are untested.

## Using it

Put the plugin on a MIDI track and drop a loop on its window (WAV, AIFF, FLAC or MP3). Loop Bars is
guessed from the file's length; correct it if it's wrong. The loop is stretched to the host tempo by
changing its speed, so its pitch follows.

At Mash 0 with the other knobs at their defaults, you hear the loop as it is.

**Slice** picks how the loop is cut:

- **Sections:** equal slices on the grid (1/4, 1/8 or 1/16).
- **Hits:** one slice per detected drum hit.

| Knob | Does |
| --- | --- |
| Mash | How many slices change, and how far they move |
| Seed / Reroll | Picks a different arrangement |
| Repeat | Makes later bars play the first bar's moves, so the result settles into a pattern |
| Smooth | Lets slices ring on under the ones that follow |
| Room | Short reverb |
| Fade | Crossfade at slice edges |

Hits mode only:

| Knob | Does |
| --- | --- |
| Density | Below half removes hits, above half adds them |
| Phase | Moves slices off the attack and into the tail |
| Length | How much of each hit plays |
| Spread | Random variation in where slices start |
| Snap | Gives slices that Phase has moved a sharp attack and a decay |
| Seek | Moves those slices onto small transients nearby |
| Auto-gain | Lifts quiet slices |

Render writes the result as a WAV to `Beat Rearranger` in your Music folder.

## Building

See the [main README](../../README.md). Once JUCE is in place, this builds and installs it on macOS:

```bash
scripts/install.sh beat-rearranger
```

Commands here and below run from the top of the repository.

## Command line

`beat-rearranger-cli` renders loops to WAV without a host. It doesn't need JUCE: configure with
`-DWITH_JUCE=OFF` to build only this.

```bash
./build/plugins/beat-rearranger/cli/beat-rearranger-cli loop.wav --mode hits --seeds 1-4 --mash 0.5,1 -o renders
```

Run it with `--help` for all the options.

## Tests

The build also makes two test programs. One checks the engine, for example that Mash 0 leaves the
loop untouched, that the output doesn't depend on where playback starts, and that slices don't
click. The other runs the plugin without a host.

```bash
ctest --test-dir build -R beat_rearranger
```

## Layout

- `engine/`: analysis, arrangement and rendering, in plain C++
- `plugin/`: the JUCE plugin
- `cli/`: the command line renderer
- `tests/`: engine and plugin tests
