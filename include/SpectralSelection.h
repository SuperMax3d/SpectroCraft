#pragma once
// SpectroCraft - spectral (time x frequency) selection model.
//
// A spectral selection is an ordered list of shapes in ABSOLUTE coordinates:
// time in seconds, frequency in Hz. Shapes are evaluated in draw order with
// Photoshop-style boolean semantics:
//   - a plain drag REPLACES the whole selection (clears first),
//   - SHIFT+drag ADDS to it,
//   - CTRL+drag SUBTRACTS from everything drawn before it.
// The waveform view mirrors the selection's bounding time range; effects and
// "Play Spectral Selection" use contains() to decide which (t,f) bins are in.

#include <JuceHeader.h>
#include <algorithm>
#include <cmath>
#include <vector>
#include <utility>
#include <memory>
#include "TimeWarp.h"

// Line (issue #179): clicked points joined by a line, each with a vertical
// bar; the selection is the shape through the bars' ends.
enum class SpectralSelMode { TimeRange, Marquee, Lasso, Paintbrush, Line };

inline const char* spectralSelModeName (SpectralSelMode m)
{
    switch (m)
    {
        case SpectralSelMode::Marquee:   return "Marquee";
        case SpectralSelMode::Lasso:     return "Lasso";
        case SpectralSelMode::Paintbrush:return "Paintbrush";
        case SpectralSelMode::Line:      return "Line";
        default:                         return "Time Range";
    }
}

// One region of the selection.
struct SpectralShape
{
    enum class Kind { Rect, Polygon, Stroke, Line };
    Kind kind = Kind::Rect;
    bool subtract = false;   // drawn while holding Ctrl (removes from earlier shapes)

    // Line (issue #179): one point the user clicked and its vertical bar,
    // from lo to hi Hz (lo <= f <= hi). The bars stay editable; the area is
    // the band between each pair of neighbouring bars (straight lines in
    // linear frequency between their ends, like the lasso's edges), so a
    // line that crosses itself keeps its overlap (issue #199). pts keeps
    // the outline through the tops of the bars, then back through their
    // bottoms (drawing, bounds, the saved form older versions read).
    //
    // Issue #201: each point is also as wide as its bar is tall: w is its
    // half-width in seconds (set by the spectrogram from its zoom when the
    // point is placed or its bar resized, so the point is round on screen).
    // The area is then the oval of each point plus, between two neighbouring
    // points, the hull of their ovals (a stroke of the point's size), so a
    // vertical line is as wide as its bars are tall. w = 0 (lines saved
    // before #201) leaves the band between the bars of issue #179.
    struct LineBar
    {
        double t = 0.0, f = 0.0, lo = 0.0, hi = 0.0;
        double w = 0.0;   // half-width in seconds (issue #201)
        bool operator== (const LineBar& o) const
        { return t == o.t && f == o.f && lo == o.lo && hi == o.hi && w == o.w; }
    };
    std::vector<LineBar> bars;

    // Line only (issue #226, Selection > Smooth Line): the path through the
    // points is a smooth curve (a centripetal Catmull-Rom spline through
    // every point; the bars' heights and widths follow it smoothly) instead
    // of straight segments. The area is built along the curve: the bars of
    // linePathBars(), lineSmoothSteps() per segment. Lines of two points are
    // straight either way.
    bool smooth = false;

    // Line only (issue #201): the area as convex pieces, one per pair of
    // neighbouring bars (the hull of their two ovals), with their bounds.
    // Smooth lines (issue #226): one per pair of neighbouring bars along the
    // curve (linePathBars()).
    // Rebuilt from the bars by rebuildLineOutline(); never edited directly.
    struct LinePiece
    {
        std::vector<std::pair<double, double>> pts;   // convex, counter-clockwise
        double tLo = 0.0, tHi = 0.0, fLo = 0.0, fHi = 0.0;
    };
    std::vector<LinePiece> linePieces;

    // Rect: axis-aligned box in (t,f) space.
    double t0 = 0.0, t1 = 0.0, f0 = 0.0, f1 = 0.0;

    // Polygon: closed loop of (timeSecs, freqHz) points (lasso, polygon,
    // ellipse). Line: the outline, built from the bars by rebuildLineOutline().
    std::vector<std::pair<double, double>> pts;

    // Stroke: rasterised paint path. The grid covers [t0,t1] x [f0,f1] with
    // cols x rows cells; a set bit means the brush painted that cell.
    int cols = 0, rows = 0;
    std::vector<uint8_t> grid;
    // Stroke only: brush half-width as a fraction of each point's own
    // frequency (e.g. 0.04 = ±4 %). The radius tapers along the path, so fine
    // work stays possible at low frequencies where an absolute Hz width was
    // blocky.
    double strokeRadiusPct = 0.04;
    // Stroke only (issue #201): the brush's half-width in seconds at each
    // point of pts (same size), so the brush is round on screen: as many
    // pixels wide as the brush is tall where it was painted. Empty for
    // strokes painted before #201: each point paints a vertical band.
    std::vector<double> strokeTimeRadii;
    // Stroke only (PR #203): the brush's half-height in Hz, the same at
    // every point (Selection > Size in Percentage off). 0: each point's
    // half-height is strokeRadiusPct of its frequency, as before.
    double strokeRadiusHz = 0.0;

    /** The brush's half-height in Hz at frequency f: radiusHz when it is
        above 0 (a fixed size, PR #203), else radiusPct of f; never below
        1 Hz. */
    static double brushHalfHeight (double radiusPct, double radiusHz, double f);

    bool contains (double tSecs, double fHz) const;
    // Tight bounding box in (timeSecs, freqHz) space: x/y = lower corner,
    // width/height = spans. Empty for degenerate shapes.
    juce::Rectangle<double> boundingBox() const;

    // Stroke only: rasterises the stored pts into cols/rows/grid. Each point
    // stamps a disc whose half-width is radiusPct * its own frequency (floored
    // at 1 Hz), or strokeRadiusHz when it is set (PR #203). Needed before
    // contains() can answer for a stroke.
    void rasteriseStroke (double radiusPct);

    /** Polygon or Line: an area bounded by the closed loop pts. */
    bool isPolygonal() const noexcept { return kind == Kind::Polygon || kind == Kind::Line; }

    /** Line only: rebuilds pts from the bars (tops in order, then the
        bottoms in reverse: the polygon older versions read) and the area's
        convex pieces (linePieces). */
    void rebuildLineOutline();

    /** Line only: maps every bar's time through ft and its three
        frequencies through ff, then rebuilds the outline. A frequency
        scaling therefore scales the bars' heights by the same factor; a time
        scaling scales the points' widths (issue #201). */
    template <typename FT, typename FF>
    void mapLineBars (FT ft, FF ff)
    {
        for (auto& b : bars)
        {
            if (b.w > 0.0)
                b.w = 0.5 * std::abs (ft (b.t + b.w) - ft (b.t - b.w));
            b.t = ft (b.t);
            b.f = ff (b.f);
            b.lo = ff (b.lo);
            b.hi = ff (b.hi);
        }
        rebuildLineOutline();
    }

    /** Line only (issue #201): the oval of bar b as n points (its bar's ends
        among them), counter-clockwise; a bar with no width gives its bar. */
    static std::vector<std::pair<double, double>> lineBarOval (const LineBar& b, int n = 32);

    /** Line only (issue #201): the area's outline as (t, f) segments: each
        piece's edges less their parts inside another piece. Straight in
        linear frequency. */
    std::vector<std::pair<std::pair<double, double>, std::pair<double, double>>> lineOutlineSegments() const;

    /** Line only (issue #201): the area as plain polygons, one per convex
        piece (what a cut through the line leaves). */
    std::vector<SpectralShape> lineAsPolygons() const;

    /** Line only: the bar for a point at (t, f) whose half-height is
        radiusPct of f (floored at 1 Hz, as the paintbrush), or radiusHz when
        it is above 0 (PR #203); never below 0 Hz. */
    static LineBar lineBarFor (double t, double f, double radiusPct, double radiusHz = 0.0);

    /** Line only: bar b made symmetric about its point with the given
        half-height (issue #179: dragging one end moves the other end the
        same way); the bottom stops at 0 Hz. */
    static LineBar lineBarWithHalfHeight (LineBar b, double halfHeight);

    /** Line only (issue #199): the bar at fraction u (0..1) of the way from
        bar a to bar b - its point on the line, its ends on the outline - so
        inserting it there leaves the selected area as it was. */
    static LineBar lineBarAlong (const LineBar& a, const LineBar& b, double u);

    /** Line only (issue #226): the bar at fraction u (0..1) of segment seg
        (from bars[seg] to bars[seg + 1]) of the line's path: lineBarAlong()
        when straight; when smooth (three bars or more), the point on the
        curve through every point (centripetal Catmull-Rom, its distances
        measured in the line's own extent so a scaling of either axis scales
        the curve) with the bar's half-heights and half-width following it
        smoothly, never beyond those of the segment's two bars. u = 0 and 1
        give the segment's bars exactly. A bad seg gives a default bar. */
    static LineBar lineBarOnPath (const std::vector<LineBar>& bars, int seg, double u, bool smooth);

    /** Line only (issue #226): lineBarOnPath() at u = 0, 1/steps, ..., 1 on
        segment seg (steps + 1 bars; the line's extent measured once). */
    static std::vector<LineBar> lineSegmentSamples (const std::vector<LineBar>& bars, int seg, int steps, bool smooth);

    /** Line only (issue #226): the number of steps a smooth line takes per
        segment (24, fewer on lines of more than 10 segments: 240 in all,
        never fewer than 4). */
    static int lineSmoothSteps (int segments);

    /** Line only (issue #226): the bars along the line's path: the bars
        themselves when straight (or with fewer than three bars); when
        smooth, lineSmoothSteps() bars per segment on the curve
        (lineBarOnPath()), each user's bar among them, the last one last. */
    static std::vector<LineBar> linePathBars (const std::vector<LineBar>& bars, bool smooth);

    /** Line only (issue #199): bar b made k times as tall about its point
        (each end's distance to the point times k; issue #201: its width
        too); the bottom stops at 0 Hz. A non-finite or negative k leaves the
        bar unchanged. */
    static LineBar lineBarScaled (LineBar b, double k);

    /** Line only (issue #199): calls fn (lo, hi) for each frequency span the
        line covers at time t, one per convex piece around t (issue #201: the
        hull of two neighbouring points' ovals). The area is the union of
        these spans, so a line that crosses itself stays selected where it
        overlaps (an even-odd outline test would cut a hole there). */
    template <typename Fn>
    void forEachLineSpanAt (double t, Fn fn) const
    {
        for (const auto& pc : linePieces)
        {
            if (t < pc.tLo || t > pc.tHi) continue;
            double lo = 1e300, hi = -1e300;
            const size_t n = pc.pts.size();
            for (size_t i = 0, j = n - 1; i < n; j = i++)
            {
                const auto& a = pc.pts[j];
                const auto& b = pc.pts[i];
                if (std::min (a.first, b.first) > t || std::max (a.first, b.first) < t) continue;
                if (a.first == b.first)
                {
                    lo = std::min ({ lo, a.second, b.second });
                    hi = std::max ({ hi, a.second, b.second });
                }
                else
                {
                    const double f = a.second + (b.second - a.second) * (t - a.first) / (b.first - a.first);
                    lo = std::min (lo, f);
                    hi = std::max (hi, f);
                }
            }
            if (lo <= hi) fn (lo, hi);
        }
    }

    /** Line only (issue #201): the bounds of the area (the pieces), or of
        pts when the line has no area. */
    juce::Rectangle<double> lineBounds() const;
};

/** Issue #199 (Alt with the Rectangle tool): n points around the ellipse
    inscribed in the box [t0, t1] x [f0, f1], in linear frequency (so on a
    logarithmic axis its top half looks wider, as the Line and polygon
    edges are straight in linear frequency). */
std::vector<std::pair<double, double>> ellipsePoints (double t0, double t1, double f0, double f1,
                                                      int n = 96);

// Sample points along a straight line between two (timeSecs, freqHz) positions.
// Both time and frequency are interpolated LINEARLY, so the result is a true
// straight line in linear-frequency space. On screen it may therefore appear
// slightly curved when the view uses a logarithmic frequency axis - that
// curvature is correct: the stroke stays perfectly straight if the view is
// switched to a linear frequency scale.
inline std::vector<std::pair<double, double>> straightLinePoints (double t0, double f0,
                                                                 double t1, double f1)
{
    // Stroke rasterisation uses ~512 cols/sec and 32 Hz/row; sample at least
    // twice as fine so the stamped brush disks merge into a solid line.
    double need = 8.0;
    const double dtSpan = std::abs (t1 - t0) * 1024.0;
    if (dtSpan > need) need = dtSpan;
    const double dfSpan = std::abs (f1 - f0) / 8.0;
    if (dfSpan > need) need = dfSpan;
    int n = (int) std::ceil (need);
    if (n > 8192) n = 8192;

    std::vector<std::pair<double, double>> pts;
    pts.reserve ((size_t) n + 1);
    for (int i = 0; i <= n; ++i)
    {
        const double u = (double) i / (double) n;
        pts.emplace_back (t0 + (t1 - t0) * u, f0 + (f1 - f0) * u);
    }
    return pts;
}

class SpectralSelection
{
public:
    void clear();
    bool empty() const { return shapeList.empty(); }

    // A subtractive shape only removes area from the shapes drawn before it,
    // so a list holding only subtractive shapes is non-empty yet selects
    // nothing. Callers that act on the selected area (gain edits, playback
    // masks) should test this rather than !empty().
    bool hasAdditiveShape() const;
    int count() const { return (int) shapeList.size(); }
    const std::vector<SpectralShape>& shapes() const { return shapeList; }

    // Add a rectangular region. replace = true clears the existing selection
    // first (plain drag); pass false to add on top of it (SHIFT+drag).
    void addRect (double t0, double t1, double f0, double f1,
                  bool subtract, bool replace = true);

    // Add a closed polygon (lasso). Same replace/subtract semantics.
    void addPolygon (std::vector<std::pair<double, double>> pts,
                     bool subtract, bool replace = true);

    // Add a paintbrush stroke: the path is rasterised into a grid at commit
    // time. radiusPct is the brush half-width as a fraction of each point's
    // own frequency (0.04 = ±4 %); each point paints a vertical band whose
    // width tapers with local frequency.
    // timeRadii (issue #201), one per point when given: the brush's
    // half-width in seconds there (see SpectralShape::strokeTimeRadii).
    // radiusHz above 0 (PR #203): a fixed half-height in Hz at every point
    // instead of radiusPct (see SpectralShape::strokeRadiusHz).
    void addStroke (std::vector<std::pair<double, double>> pts,
                    double radiusPct, bool subtract, bool replace = true,
                    std::vector<double> timeRadii = {}, double radiusHz = 0.0);

    /** Adds a Line shape (issue #179) from its bars, in the order they were
        placed. Each bar is put in order (lo <= f <= hi, lo >= 0). Fewer than
        two bars select nothing: nothing is added. Same replace/subtract
        semantics as the other shapes. smooth (issue #226): a curve through
        the points (SpectralShape::smooth). */
    void addLine (std::vector<SpectralShape::LineBar> bars,
                  bool subtract, bool replace = true, bool smooth = false);

    /** Issue #226 (Selection > Smooth Line): makes every Line shape smooth
        (or straight) and rebuilds its area. Returns how many changed. */
    int setLinesSmooth (bool smooth);

    /** Replaces bar `bar` of the Line shape `shape` (the bars' handles in the
        spectrogram) and rebuilds its outline. The bar is put in order as in
        addLine(). Returns false when the indices do not name a Line bar. */
    bool setLineBar (int shape, int bar, SpectralShape::LineBar b);

    /** Replaces every bar of the Line shape `shape` (Shift while dragging a
        bar's end scales them all, issue #199). The bars are put in order as
        in addLine(). False when `shape` is not a Line or the count differs. */
    bool setLineBars (int shape, std::vector<SpectralShape::LineBar> bars);

    /** Inserts bar b before bar `index` of the Line shape `shape` (Shift+click
        on the line, issue #199). False when the indices do not fit. */
    bool insertLineBar (int shape, int index, SpectralShape::LineBar b);

    /** Removes bar `bar` of the Line shape `shape` (Ctrl+click on its point,
        issue #199). A line left with one point selects nothing: the whole
        shape goes. False when the indices do not name a Line bar. */
    bool removeLineBar (int shape, int bar);

    /** Adds an ellipse (issue #199: Alt with the Rectangle tool) inscribed in
        the box, as a polygon (see ellipsePoints()). A box with no width or
        height adds nothing. Same replace/subtract semantics. */
    void addEllipse (double t0, double t1, double f0, double f1,
                     bool subtract, bool replace = true);

    /** Returns a copy of this selection with every frequency multiplied by m
        (time coordinates unchanged). Stroke brush radii are percentages of
        local frequency, so they scale with the clone's frequencies by
        construction - the thickness stretches proportionally, not just the
        offset. Each shape keeps its additive/subtractive flag. */
    SpectralSelection scaledCopy (double m) const;

    /** Returns a copy translated by dt seconds and df Hz (every shape).
        Stroke grids are untouched: they are relative to the shape's own
        t0/f0 origin, which moves with them. Non-finite deltas leave the
        selection unchanged. */
    SpectralSelection translatedCopy (double dt, double df) const;

    /** Returns a copy scaled about the anchor point (anchorT, anchorF): time
        coordinates by st, frequency coordinates by sf. Stroke brush radii
        scale with sf so thickness stretches proportionally. Non-positive or
        non-finite factors leave the selection unchanged. */
    SpectralSelection scaledAboutCopy (double anchorT, double anchorF,
                                       double st, double sf) const;

    // Bounding box of all shapes in (timeSecs, freqHz) space: x/y = lower
    // corner, width/height = spans. Empty when the selection is empty.
    juce::Rectangle<double> boundingBox() const;

    /** Appends clones of every CURRENT shape at each given frequency
        multiplier (the original shapes stay in place, so the result contains
        the original pattern plus one scaled copy per multiplier). Clones are
        built from a snapshot, so they never clone themselves. */
    void addScaledClones (const std::vector<double>& multipliers);

    /** Appends frequency-scaled copies of every shape in `src` at multiplier m.
        Used by the interactive pick mode, which always clones the selection
        as it was when picking started - never its own previous clones. */
    void appendScaledShapesFrom (const SpectralSelection& src, double m);

    /** Appends deep copies of every shape in `src` after this selection's own
        shapes, preserving each shape's additive/subtractive flag and order.
        Used to merge several stored selections into one live selection. */
    void appendShapesFrom (const SpectralSelection& src);

    // Remove the shapes [start, start+count) from the list (no-op when out of
    // range). Used to undo a Clone & Multiply pick point's appended clones.
    void removeShapesAt (int start, int count);

    // Bounding time range of all shapes (a safe superset for subtractive
    // shapes). Empty when the selection is empty.
    juce::Range<double> timeExtent() const;

    // Adjust this selection after [a, b] seconds have been removed from the
    // file: shapes entirely before are unchanged; those entirely after shift
    // left by the deleted length; shapes straddling an edge of the deletion
    // are trimmed (rects) or split into up to two pieces (polygons/strokes);
    // fully contained shapes are dropped. Returns true when anything changed.
    bool adjustForDeletion (double a, double b);

    /** Adjust this selection after [a, bOld] seconds has been stretched to
        [a, bNew]: every time coordinate is warped through W(t) = t for
        t < a, a + (t-a)*(bNew-a)/(bOld-a) inside the range, and
        t + (bNew-bOld) after it. Stroke grids are resampled column-wise.
        The frequency axis is untouched. Returns true when anything changed. */
    bool adjustForStretch (double a, double bOld, double bNew);
    /** The same for any change of the timeline (issue #316); a shape left
        without any width (all of it cut away) is dropped. */
    bool adjustForWarp (const sc::TimeWarp& warp);

    /** Adjust this selection after len seconds have been inserted at time a:
        shapes entirely before are unchanged; those entirely after shift right
        by len; shapes straddling the insertion point are split into up to two
        pieces (rects) or clipped and shifted (polygons/strokes). The frequency
        axis is untouched. Returns true when anything changed. */
    bool adjustForInsertion (double a, double len);

    /** Drops every shape entirely outside [lo, hi] and trims the remaining
        shapes to that range (the frequency axis is untouched). Used after a
        whole-file replacement keeps only part of the old timeline. Returns
        true when anything changed. */
    bool clampToTimeRange (double lo, double hi);

    // True if the point (tSecs, fHz) lies inside the final boolean result.
    bool contains (double tSecs, double fHz) const;

private:
    // Appends a frequency-scaled copy of one shape to this selection.
    void appendScaledShape (const SpectralShape& sIn, double m);

    std::vector<SpectralShape> shapeList;
};
