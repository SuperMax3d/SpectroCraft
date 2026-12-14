#pragma once
// SpectroCraft - the Move tool's drags on a spectral selection (issue #245).
// With Move (V), a drag from inside the selection moves it (Shift: along the
// axis the mouse went furthest only); a drag from its edge stretches it along
// that axis:
//   - without Shift, the dragged side follows the mouse and the opposite
//     extremity of the selection stays where it is (a fine adjustment);
//   - with Shift, every point of the selection is scaled on that axis: the
//     frequencies are multiplied by one factor (0 Hz fixed, so a selection on
//     one harmonic goes to another one, its width in proportion), the times
//     about the selection's middle.
// Headless (no component, no Application): SpectralView finds the part under
// the mouse with hitAt and applies the drag with dragged().
#include "SpectralSelection.h"
#include <functional>

namespace sc::seledit
{

enum class Part
{
    none,       // not on the selection
    inside,     // a drag moves it
    timeEdge,   // a drag stretches its times
    freqEdge    // a drag stretches its frequencies
};

struct Hit
{
    Part part = Part::none;
    // timeEdge: +1 the end side (right), -1 the start side (left);
    // freqEdge: +1 the top side (higher frequencies), -1 the bottom side.
    int side = 0;
};

/** The pixel distances that make an edge. Outside the selection, within
    `outer` pixels of it; inside, within `inner` pixels of where it ends,
    where the selection is more than 3 x `inner` across (a thin band, such as
    a Line on a harmonic, is moved from inside and stretched from just
    outside). */
struct Margins
{
    int outer = 6;
    int inner = 3;
};

/** The part of the selection at a screen point. insideAt (dx, dy) says whether
    the point offset by (dx, dy) pixels (y pointing down, towards lower
    frequencies) is selected. Horizontally the selection ends at a time edge,
    vertically at a frequency edge; the nearer one wins, a tie goes to the
    frequency. */
Hit hitAt (const std::function<bool (int dx, int dy)>& insideAt, Margins m = {});

/** A drag in progress. */
struct Drag
{
    Hit hit;
    SpectralSelection base;            // the selection when the drag started
    juce::Rectangle<double> box;       // its bounding box: x / width in seconds, y / height in Hz
    double grabT = 0.0, grabF = 0.0;   // the point grabbed
};

Drag begin (const SpectralSelection& sel, Hit hit, double t, double f);

/** For a move with Shift: which axis the mouse went furthest on. */
enum class Lock { none, timeOnly, freqOnly };

/** Where a selection may go: [0, duration] seconds, [0, nyquist] Hz (0 = no
    limit). */
struct Limits
{
    double duration = 0.0;
    double nyquist = 0.0;
};

/** The selection for the mouse at (t, f), from the drag's start:
    - inside: moved by (t - grabT, f - grabF), only on one axis with `lock`;
    - an edge, proportional false (no Shift): stretched along the edge's axis,
      the box's opposite side fixed, the grabbed point on the mouse;
    - an edge, proportional true (Shift): scaled along the edge's axis for
      every point - the frequencies by f / grabF, the times about the box's
      middle - so the grabbed point is on the mouse.
    The result stays inside `lim` (a move stops at a limit, a stretch stops
    short of it) and is never turned inside out (factor 0.01 at least). */
SpectralSelection dragged (const Drag& d, double t, double f, Lock lock, bool proportional, Limits lim);

/** The factor and the fixed value dragged() uses on the edge's axis (tests,
    the view's hint). {1, 0} when the drag is not on an edge. */
std::pair<double, double> stretchOf (const Drag& d, double t, double f, bool proportional, Limits lim);

} // namespace sc::seledit
