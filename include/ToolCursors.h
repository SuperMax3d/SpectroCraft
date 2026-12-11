#pragma once
// SpectroCraft - the mouse pointers of the spectrogram's tools (issue #205).
//
//   Time Range         a vertical bar with a short bar at each end ("I")
//   Rectangle, Ellipse,
//   Lasso, Polygon     a cross "+"
//   Paintbrush, Line   a hollow outline of the brush's size (the shape a
//                      click selects there), drawn by SpectralView
//   Move               four arrows, as the toolbar's Move icon
//   Text (drawing)     the system's text cursor (I-beam)
//
// Every picture is white with a dark edge, so it shows on any colour map; the
// hot spot is the glyph's centre (the outline's centre for the brush). With
// Shift or Ctrl a selection tool's pointer carries a "+" or "-" badge (issue
// #199). No Application here: SpectralView picks the pointer, this draws it.

#include <JuceHeader.h>

namespace sc::cursors
{
enum class Glyph { cross, timeBar, move };

/** +1: a "+" badge (the next shape adds), -1: "-" (it subtracts), 0: none. */
using Badge = int;

/** The picture of a glyph at `scale` (2 for sharp edges on high-density
    screens): kGlyphSize logical pixels square, the hot spot at kGlyphHot. */
juce::Image glyphImage (Glyph g, Badge badge, float scale = 2.0f);
constexpr int kGlyphSize = 28;
constexpr int kGlyphHot = 12;

/** The pointer for a glyph (made once, then cached). */
juce::MouseCursor glyph (Glyph g, Badge badge);

/** The largest outline a pointer shows (logical pixels, either way): a
    larger brush is drawn by the view instead. */
constexpr float kMaxOutline = 400.0f;
/** True when `outline` (around the hot spot at 0, 0) fits in a pointer. */
bool outlineFits (const juce::Path& outline);

/** The picture of a hollow outline around the hot spot (0, 0): `hotspot`
    receives the hot spot's place in the picture (logical pixels). */
juce::Image outlineImage (const juce::Path& outline, Badge badge, juce::Point<int>& hotspot, float scale = 2.0f);

/** The pointer for an outline (cached on its size, rounded to a pixel). */
juce::MouseCursor outline (const juce::Path& outline, Badge badge);

/** How many outline pointers the cache holds (tests). */
int cachedOutlines();
} // namespace sc::cursors
