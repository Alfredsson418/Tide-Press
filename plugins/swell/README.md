# Tide Swell

Volume and filter shapes you draw over a beat to four bars (Audio Unit, AUv2 + AUv3, for macOS), part of the **Tide** plug-in suite. The shape repeats in time with the song, for pumping without a kick on the side chain, gated rhythms, swells and filter builds. All code is original.

![Tide Swell: a pump drawn over one cycle, with the volume dip in amber and the playhead, and the Rhythm, Volume, Filter and Output panels](docs/screenshot.png)

## Features

- **Two lanes:** *Volume* and *Filter*, up to eight points each. Drag a point to move it (it snaps to sixteenths; hold Command to move it freely), drag a line to bend it, click to add a point, double-click to remove one, Option-click to reset. Behind the filter shape, the input's spectrum over the cycle shows what the filter lets through, with what it takes away dimmed.
- **Rhythm:** one cycle lasts 1/16 to 4 bars; *Offset* moves the shape later in the cycle. While the song plays, the shape follows the song position, so it lands on the beat wherever you start; when it stops, it keeps running at the last tempo.
- **Filter display:** the input's and the output's spectrum, with the filter's response where its shape is now.
- **Volume:** *Depth* sets how far the shape turns the level down, from none to silence; drag its dotted line on the display to set it there.
- **Filter:** low-pass or high-pass with *Resonance*; the shape sweeps the cutoff between *Low* and *High*.
- **Glass interface:** lit from behind by the shapes as they play, amber as the volume dips and moonlight white as the filter opens. With *Reduce Transparency* on, the panels turn solid.
- Mono and stereo tracks. Factory presets, full automation of every point, click-free changes even on hard gates, no latency, real-time safe, about 0.1 % of one core.

## Building

Part of the [Tide suite](../../README.md); run the scripts from the repository root.

```sh
scripts/build.sh swell                  # Xcode: AUv2, AUv3 (inside the Standalone app), tests
scripts/check.sh swell                  # Command Line Tools only: tests + AUv2 and Standalone build
scripts/snapshot.sh swell out.png       # render the editor to a PNG and time a UI frame
scripts/validate.sh swell               # install the AU and run auval
```

Outputs are in `build/plugins/swell/TideSwell_artefacts/Release/`. Never change the AU codes (`Tide` / `TdSw`): hosts store them in sessions.

## Code

- `Source/dsp/`: the audio engine, plain C++ with no JUCE, tested by `tests/DspTests.cpp`.
- `Source/`: JUCE processor, parameters, presets; `Source/ui/`: the shape editor.
- Shared look: [`shared/tide_style`](../../shared/tide_style), with Swell's accent, moonlight white; amber and violet mean the same everywhere.

## Licence

GPL-3.0 (see [LICENSE](../../LICENSE)). JUCE is used under its AGPLv3 option. SF Pro is used only if installed, never bundled.
