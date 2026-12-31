# Compressor / Limiter

**Effects > Compressor / Limiter...** turns loud sound down (compressor), keeps it under a level (limiter), or
remaps amplitudes along any curve you draw, with or without a time response. It works on the spectral selection if
there is one, else on the time selection, else on the whole file, on the visible channels, as one undo step.

The window stays open beside the editor while you change the selection: it always shows the range that **Apply** will
edit.

## The two graphs

- **The curve** (left): the output level against the input level, in dB. The grey bars behind it show at which levels
  the sound of the range is. While the sound plays, a dot shows where it is on the curve.
- **The levels over time** (right): the range before (grey) and after (green), on the same scale of levels, and under
  it the gain that the effect applies.

Everything can be set on the graphs:

| Drag | What it sets |
|---|---|
| the threshold line, on either graph | Threshold |
| the diamond beside the bend | Knee |
| the handle at the right edge of the curve | Ratio (all the way down: inf:1) |
| the handle at the left edge of the curve | Make-up gain |
| the ceiling line, on either graph | The limiter's ceiling |

A double-click on a handle puts its default back. A click on the levels moves the playhead.

Levels are in dBFS, or in the file's own unit when it is calibrated.

## Curve

- **Shape: Threshold and Ratio**: the usual compressor. Above the **Threshold**, a **Ratio** of 4:1 lets 1 dB more
  out for 4 dB more in; `inf:1` lets nothing above the threshold. The **Knee** rounds the bend.
- **Shape: Custom Points**: any curve. A click adds a point, a drag moves it, a double-click types its two levels, a
  right-click removes it. This makes gates, expanders, and curves that lift the quiet parts. It starts from the curve
  that was shown. Before the first point the gain stays the same; after the last one the last line goes on (at 1:1 at
  most).
- **Make-up**: gain added after the curve. **Auto make-up gain** sets it so that a full-scale sound stays at full scale.
- **Mix** (in the last column): under 100 %, the untouched sound is added back (parallel compression).

## Time response

**Remap amplitude only** (no attack, no release) takes every time setting away: each sample's amplitude goes through the
curve by itself, whatever comes before or after it, its sign kept. Attack, hold, release, look-ahead and the whole
detector are then off, each channel is by itself, and the limiter clips at its ceiling. This is a waveshaper: it adds
harmonics, which is what a remapping without any time response does.

Otherwise:

- **Attack** and **Release**: how fast the gain follows a rising and a falling level (time to 63 % of the change).
  **Auto release** lets short peaks recover fast and long loud passages slowly.
- **Hold**: how long the gain stays before the release starts.
- **Look-ahead**: the gain starts to move this long before the sound that calls for it. Nothing is delayed.

A range in the middle of a file starts with the gain that the sound before it calls for.

## Detector

- **Level**: Peak or RMS (with its window).
- **Listen to**: the loudest channel sets one gain for all of them (the stereo image stays), each channel sets its
  own, or one channel sets the gain of the others (side chain); that channel can be hidden, and then stays as it is.
- **Low cut** / **High cut**: filter what the detector hears, not the sound.

## Limiter

**Limit the output**: after everything else, nothing comes out above the **Ceiling**: the gain comes down over the 5 ms before a peak and
goes back up with the limiter's own **Release**. **True peak** also holds the peaks between the samples (4 x
oversampled). For a limiter alone, choose the *Peak Limiter* preset, or a ratio of 1:1.

## Listen, presets, Apply

- **Listen** plays the part shown in a loop through the effect and follows every change; **Original** plays it without,
  to compare. Nothing is edited. For a long range the preview is the 30 s around the playhead; Apply always does the
  whole range.
- **Presets**: built-in ones, and your own (**Save...**, **Delete**). The last settings come back the next time.
- **Apply** edits the range and closes the window.

## Actions and AI control

An applied compressor is recorded by the Actions panel as a `compressor` step. The same edit is the typed command
`effect.compressor` for AI control; its parameters are in [commands.md](commands.md). A setting that is left out has
the window's default:

```json
{"cmd": "effect.compressor", "params": {"threshold": -24, "ratio": 3, "attack": 5, "release": 80, "select": "all"}}
{"cmd": "effect.compressor", "params": {"instant": true, "curve": "points",
                                        "points": [{"in": -60, "out": -60}, {"in": -20, "out": -20}, {"in": 0, "out": -10}]}}
```
