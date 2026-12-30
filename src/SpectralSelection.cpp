// SpectroCraft - spectral selection model implementation.
#include "SpectralSelection.h"
#include <algorithm>
#include <array>
#include <cmath>

bool SpectralShape::contains (double tSecs, double fHz) const
{
    switch (kind)
    {
        case Kind::Rect:
            return tSecs >= std::min (t0, t1) && tSecs <= std::max (t0, t1)
                   && fHz >= std::min (f0, f1) && fHz <= std::max (f0, f1);

        case Kind::Line:
        {
            // The band between two neighbouring bars, any of them (issue
            // #199: a line crossing itself stays selected where it overlaps).
            bool inside = false;
            forEachLineSpanAt (tSecs, [&] (double lo, double hi)
            {
                if (fHz >= lo && fHz <= hi) inside = true;
            });
            return inside;
        }

        case Kind::Polygon:
        {
            // Even-odd ray casting in (time, frequency) space.
            bool inside = false;
            const size_t n = pts.size();
            for (size_t i = 0, j = n - 1; i < n; j = i++)
            {
                const double xi = pts[i].first, yi = pts[i].second;
                const double xj = pts[j].first, yj = pts[j].second;
                if ((yi > fHz) != (yj > fHz))
                {
                    const double xCross = xi + (fHz - yi) * (xj - xi) / (yj - yi);
                    if (tSecs < xCross)
                        inside = !inside;
                }
            }
            return inside;
        }

        case Kind::Stroke:
        {
            if (cols <= 0 || rows <= 0 || grid.empty()) return false;
            const double colSpan = std::max (1e-9, (t1 - t0) / cols);
            const double rowHz   = std::max (1e-9, (f1 - f0) / rows);
            const int c = (int) std::floor ((tSecs - t0) / colSpan);
            const int r = (int) std::floor ((fHz - f0) / rowHz);
            if (c < 0 || c >= cols || r < 0 || r >= rows) return false;
            const size_t bit = (size_t) c * rows + (size_t) r;
            return (grid[bit >> 3] & (1u << (bit & 7))) != 0;
        }
    }
    return false;
}

juce::Rectangle<double> SpectralShape::boundingBox() const
{
    switch (kind)
    {
        case Kind::Rect:
            return { std::min (t0, t1), std::min (f0, f1),
                     std::max (t0, t1) - std::min (t0, t1),
                     std::max (f0, f1) - std::min (f0, f1) };

        case Kind::Line:
            if (pts.size() < 3) return {};
            return lineBounds();

        case Kind::Polygon:
        {
            if (pts.size() < 3) return {};
            double loT = 1e30, hiT = -1e30, loF = 1e30, hiF = -1e30;
            for (const auto& p : pts)
            {
                loT = std::min (loT, p.first);  hiT = std::max (hiT, p.first);
                loF = std::min (loF, p.second); hiF = std::max (hiF, p.second);
            }
            return { loT, loF, hiT - loT, hiF - loF };
        }

        case Kind::Stroke:
            if (cols <= 0 || rows <= 0) return {};
            return { t0, f0, t1 - t0, f1 - f0 };
    }
    return {};
}

// --------------------------------------------------------------- Line (#179)

namespace
{
// A bar in order: lo <= f <= hi, nothing below 0 Hz, finite values only.
bool normaliseLineBar (SpectralShape::LineBar& b)
{
    if (!std::isfinite (b.t) || !std::isfinite (b.f) || !std::isfinite (b.lo) || !std::isfinite (b.hi))
        return false;
    b.f  = std::max (0.0, b.f);
    b.lo = std::max (0.0, std::min (b.lo, b.f));
    b.hi = std::max (b.hi, b.f);
    b.w  = std::isfinite (b.w) ? std::max (0.0, b.w) : 0.0;
    return true;
}

using TF = std::pair<double, double>;

double cross (const TF& o, const TF& a, const TF& b)
{
    return (a.first - o.first) * (b.second - o.second) - (a.second - o.second) * (b.first - o.first);
}

// Convex hull (Andrew's monotone chain), counter-clockwise, without
// collinear points. Fewer than 3 points back: no area.
std::vector<TF> convexHull (std::vector<TF> p)
{
    std::sort (p.begin(), p.end());
    p.erase (std::unique (p.begin(), p.end()), p.end());
    if (p.size() < 3) return p;
    std::vector<TF> h (2 * p.size());
    size_t k = 0;
    for (size_t i = 0; i < p.size(); ++i)
    {
        while (k >= 2 && cross (h[k - 2], h[k - 1], p[i]) <= 0.0) --k;
        h[k++] = p[i];
    }
    for (size_t i = p.size() - 1, t = k + 1; i-- > 0;)
    {
        while (k >= t && cross (h[k - 2], h[k - 1], p[i]) <= 0.0) --k;
        h[k++] = p[i];
    }
    h.resize (k - 1);
    return h;
}
} // namespace

std::vector<std::pair<double, double>> SpectralShape::lineBarOval (const LineBar& b, int n)
{
    n = std::clamp (n, 4, 256) & ~3;   // a multiple of 4: the bar's ends are points
    std::vector<TF> out;
    out.reserve ((size_t) n);
    const double up = b.hi - b.f, down = b.f - b.lo;
    for (int k = 0; k < n; ++k)
    {
        // Exact at the four quarters (the bar's ends, the widest points).
        double c = 0.0, sn = 0.0;
        if (k == 0)                 c = 1.0;
        else if (4 * k == n)        sn = 1.0;
        else if (2 * k == n)        c = -1.0;
        else if (4 * k == 3 * n)    sn = -1.0;
        else
        {
            const double a = juce::MathConstants<double>::twoPi * (double) k / (double) n;
            c = std::cos (a);
            sn = std::sin (a);
        }
        out.emplace_back (b.t + b.w * c, b.f + (sn >= 0.0 ? up : down) * sn);
    }
    return out;
}

juce::Rectangle<double> SpectralShape::lineBounds() const
{
    double loT = 1e300, hiT = -1e300, loF = 1e300, hiF = -1e300;
    auto add = [&] (double tl, double th, double fl, double fh)
    {
        loT = std::min (loT, tl); hiT = std::max (hiT, th);
        loF = std::min (loF, fl); hiF = std::max (hiF, fh);
    };
    for (const auto& pc : linePieces)
        add (pc.tLo, pc.tHi, pc.fLo, pc.fHi);
    if (linePieces.empty())
        for (const auto& p : pts)
            add (p.first, p.first, p.second, p.second);
    if (loT > hiT) return {};
    return { loT, loF, hiT - loT, hiF - loF };
}

std::vector<std::pair<std::pair<double, double>, std::pair<double, double>>>
SpectralShape::lineOutlineSegments() const
{
    std::vector<std::pair<TF, TF>> out;
    if (linePieces.empty()) return out;
    // Inside tests in coordinates scaled to the area (seconds and Hz differ
    // by orders of magnitude).
    const auto bb = lineBounds();
    const double sT = bb.getWidth() > 0.0 ? 1.0 / bb.getWidth() : 1.0;
    const double sF = bb.getHeight() > 0.0 ? 1.0 / bb.getHeight() : 1.0;
    auto norm = [&] (const TF& p) { return TF { (p.first - bb.getX()) * sT, (p.second - bb.getY()) * sF }; };
    constexpr double eps = 1e-9;

    for (size_t i = 0; i < linePieces.size(); ++i)
    {
        const auto& pc = linePieces[i];
        const size_t n = pc.pts.size();
        for (size_t e = 0; e < n; ++e)
        {
            const TF& a = pc.pts[e];
            const TF& b = pc.pts[(e + 1) % n];
            const TF na = norm (a), nb = norm (b);
            // The parts of edge ab strictly inside another piece: [u0, u1].
            std::vector<std::pair<double, double>> inside;
            const double eTl = std::min (a.first, b.first), eTh = std::max (a.first, b.first);
            const double eFl = std::min (a.second, b.second), eFh = std::max (a.second, b.second);
            for (size_t j = 0; j < linePieces.size(); ++j)
            {
                if (j == i) continue;
                const auto& q = linePieces[j];
                if (q.tHi < eTl || q.tLo > eTh || q.fHi < eFl || q.fLo > eFh) continue;
                double u0 = 0.0, u1 = 1.0;
                const size_t m = q.pts.size();
                for (size_t k = 0; k < m && u0 < u1; ++k)
                {
                    const TF p0 = norm (q.pts[k]), p1 = norm (q.pts[(k + 1) % m]);
                    // Counter-clockwise: inside is on the left of each edge.
                    const double g0 = cross (p0, p1, na) - eps, g1 = cross (p0, p1, nb) - eps;
                    if (g0 <= 0.0 && g1 <= 0.0) { u1 = u0; break; }
                    if (g0 > 0.0 && g1 > 0.0) continue;
                    const double u = g0 / (g0 - g1);
                    if (g0 <= 0.0) u0 = std::max (u0, u);
                    else           u1 = std::min (u1, u);
                }
                if (u1 - u0 > 1e-12) inside.emplace_back (u0, u1);
            }
            std::sort (inside.begin(), inside.end());
            double u = 0.0;
            auto emit = [&] (double from, double to)
            {
                if (to - from <= 1e-9) return;
                auto at = [&] (double v) { return TF { a.first + (b.first - a.first) * v, a.second + (b.second - a.second) * v }; };
                out.emplace_back (at (from), at (to));
            };
            for (const auto& [lo, hi] : inside)
            {
                if (lo > u) emit (u, lo);
                u = std::max (u, hi);
            }
            if (u < 1.0) emit (u, 1.0);
        }
    }
    return out;
}

std::vector<SpectralShape> SpectralShape::lineAsPolygons() const
{
    std::vector<SpectralShape> out;
    for (const auto& pc : linePieces)
    {
        SpectralShape p;
        p.kind = Kind::Polygon;
        p.subtract = subtract;
        p.pts = pc.pts;
        out.push_back (std::move (p));
    }
    return out;
}

double SpectralShape::brushHalfHeight (double radiusPct, double radiusHz, double f)
{
    if (std::isfinite (radiusHz) && radiusHz > 0.0)
        return std::max (1.0, radiusHz);   // PR #203: a fixed size in Hz
    const double r = std::abs (radiusPct) * std::abs (f);
    return std::isfinite (r) ? std::max (1.0, r) : 1.0;
}

SpectralShape::LineBar SpectralShape::lineBarFor (double t, double f, double radiusPct, double radiusHz)
{
    const double r = brushHalfHeight (radiusPct, radiusHz, f);
    LineBar b { t, std::max (0.0, f), std::max (0.0, f - r), std::max (0.0, f) + r };
    return b;
}

SpectralShape::LineBar SpectralShape::lineBarWithHalfHeight (LineBar b, double halfHeight)
{
    const double h = std::isfinite (halfHeight) ? std::max (0.0, halfHeight) : 0.0;
    b.f = std::max (0.0, b.f);
    b.lo = std::max (0.0, b.f - h);
    b.hi = b.f + h;
    return b;
}

SpectralShape::LineBar SpectralShape::lineBarAlong (const LineBar& a, const LineBar& b, double u)
{
    const double k = std::isfinite (u) ? std::clamp (u, 0.0, 1.0) : 0.0;
    auto mix = [k] (double x, double y) { return x + (y - x) * k; };
    return { mix (a.t, b.t), mix (a.f, b.f), mix (a.lo, b.lo), mix (a.hi, b.hi), mix (a.w, b.w) };
}

namespace
{
// Issue #226: a bar as a point of the spline: its time, frequency, upper and
// lower half-heights and half-width.
using LineVec = std::array<double, 5>;

LineVec lineVec (const SpectralShape::LineBar& b) { return { b.t, b.f, b.hi - b.f, b.f - b.lo, b.w }; }

LineVec lineVecReflect (const LineVec& p, const LineVec& q)   // p mirrored about q's other side: 2p - q
{
    LineVec r;
    for (size_t k = 0; k < r.size(); ++k) r[k] = 2.0 * p[k] - q[k];
    return r;
}
} // namespace

int SpectralShape::lineSmoothSteps (int segments)
{
    // About 240 pieces at most: a short line bends smoothly (24 steps turn
    // a sharp arch by under 10 degrees each), a long one stays quick to draw.
    return segments <= 10 ? 24 : std::max (4, 240 / std::max (1, segments));
}

namespace
{
// Issue #226: 1 / the line's extent in time and frequency (a flat or short
// line: its bars' height / its points' width), so distances along a smooth
// line scale with either axis (Scale Selection, a time stretch).
std::pair<double, double> lineSplineScales (const std::vector<SpectralShape::LineBar>& bars)
{
    double tLo = 1e300, tHi = -1e300, fLo = 1e300, fHi = -1e300, h = 0.0, w = 0.0;
    for (const auto& x : bars)
    {
        tLo = std::min (tLo, x.t); tHi = std::max (tHi, x.t);
        fLo = std::min (fLo, x.f); fHi = std::max (fHi, x.f);
        h = std::max (h, x.hi - x.lo);
        w = std::max (w, 2.0 * x.w);
    }
    return { 1.0 / std::max ({ tHi - tLo, w, 1e-9 }), 1.0 / std::max ({ fHi - fLo, h, 1e-9 }) };
}

// The point at fraction k (0 < k < 1) of segment seg of a smooth line of
// three bars or more (see SpectralShape::lineBarOnPath).
SpectralShape::LineBar lineSplineAt (const std::vector<SpectralShape::LineBar>& bars, int seg, double k,
                                     double sT, double sF)
{
    const int n = (int) bars.size();
    const auto& a = bars[(size_t) seg];
    const auto& b = bars[(size_t) seg + 1];
    // Centripetal parameterisation: the knots step by the square root of the
    // distance (no cusp nor loop inside a segment).
    auto gap = [&] (const LineVec& p, const LineVec& q)
    {
        return std::sqrt (std::hypot ((q[0] - p[0]) * sT, (q[1] - p[1]) * sF));
    };

    const LineVec p1 = lineVec (a), p2 = lineVec (b);
    const double d12 = gap (p1, p2);
    if (!(d12 > 1e-6)) return SpectralShape::lineBarAlong (a, b, k);   // two points in one place
    // The ends (or a neighbour on the same spot) mirror the segment, so the
    // curve leaves the first point and reaches the last one smoothly.
    LineVec p0 = seg > 0 ? lineVec (bars[(size_t) seg - 1]) : lineVecReflect (p1, p2);
    LineVec p3 = seg + 2 < n ? lineVec (bars[(size_t) seg + 2]) : lineVecReflect (p2, p1);
    double d01 = gap (p0, p1), d23 = gap (p2, p3);
    if (!(d01 > 1e-6)) { p0 = lineVecReflect (p1, p2); d01 = d12; }
    if (!(d23 > 1e-6)) { p3 = lineVecReflect (p2, p1); d23 = d12; }

    // Barry and Goldman's pyramid.
    const double k0 = 0.0, k1 = d01, k2 = k1 + d12, k3 = k2 + d23;
    const double s = k1 + (k2 - k1) * k;
    LineVec c;
    for (size_t i = 0; i < c.size(); ++i)
    {
        const double a1 = ((k1 - s) * p0[i] + (s - k0) * p1[i]) / (k1 - k0);
        const double a2 = ((k2 - s) * p1[i] + (s - k1) * p2[i]) / (k2 - k1);
        const double a3 = ((k3 - s) * p2[i] + (s - k2) * p3[i]) / (k3 - k2);
        const double b1 = ((k2 - s) * a1 + (s - k0) * a2) / (k2 - k0);
        const double b2 = ((k3 - s) * a2 + (s - k1) * a3) / (k3 - k1);
        c[i] = ((k2 - s) * b1 + (s - k1) * b2) / (k2 - k1);
    }
    // The sizes stay between the segment's two bars' (no bulge).
    auto between = [] (double v, double x, double y) { return std::clamp (v, std::min (x, y), std::max (x, y)); };
    SpectralShape::LineBar r;
    r.t = c[0];
    r.f = std::max (0.0, c[1]);
    const double up = between (c[2], p1[2], p2[2]), down = between (c[3], p1[3], p2[3]);
    r.lo = std::max (0.0, r.f - std::max (0.0, down));
    r.hi = r.f + std::max (0.0, up);
    r.w = std::max (0.0, between (c[4], p1[4], p2[4]));
    if (!std::isfinite (r.t) || !std::isfinite (r.f) || !std::isfinite (r.lo) || !std::isfinite (r.hi) || !std::isfinite (r.w))
        return SpectralShape::lineBarAlong (a, b, k);
    return r;
}
} // namespace

SpectralShape::LineBar SpectralShape::lineBarOnPath (const std::vector<LineBar>& bars, int seg, double u, bool smooth)
{
    const int n = (int) bars.size();
    if (seg < 0 || seg + 1 >= n) return {};
    const auto& a = bars[(size_t) seg];
    const auto& b = bars[(size_t) seg + 1];
    const double k = std::isfinite (u) ? std::clamp (u, 0.0, 1.0) : 0.0;
    if (!smooth || n < 3) return lineBarAlong (a, b, k);
    if (k <= 0.0) return a;
    if (k >= 1.0) return b;
    const auto [sT, sF] = lineSplineScales (bars);
    return lineSplineAt (bars, seg, k, sT, sF);
}

std::vector<SpectralShape::LineBar> SpectralShape::lineSegmentSamples (const std::vector<LineBar>& bars, int seg,
                                                                      int steps, bool smooth)
{
    std::vector<LineBar> out;
    if (seg < 0 || seg + 1 >= (int) bars.size()) return out;
    steps = std::max (1, steps);
    out.reserve ((size_t) steps + 1);
    const bool curved = smooth && bars.size() >= 3;
    const auto [sT, sF] = curved ? lineSplineScales (bars) : std::pair<double, double> { 1.0, 1.0 };
    out.push_back (bars[(size_t) seg]);
    for (int k = 1; k < steps; ++k)
    {
        const double u = (double) k / steps;
        out.push_back (curved ? lineSplineAt (bars, seg, u, sT, sF)
                              : lineBarAlong (bars[(size_t) seg], bars[(size_t) seg + 1], u));
    }
    out.push_back (bars[(size_t) seg + 1]);
    return out;
}

std::vector<SpectralShape::LineBar> SpectralShape::linePathBars (const std::vector<LineBar>& bars, bool smooth)
{
    if (!smooth || bars.size() < 3) return bars;
    const int segs = (int) bars.size() - 1;
    const int steps = lineSmoothSteps (segs);
    const auto [sT, sF] = lineSplineScales (bars);
    std::vector<LineBar> out;
    out.reserve ((size_t) segs * (size_t) steps + 1);
    for (int i = 0; i < segs; ++i)
    {
        out.push_back (bars[(size_t) i]);
        for (int k = 1; k < steps; ++k)
            out.push_back (lineSplineAt (bars, i, (double) k / steps, sT, sF));
    }
    out.push_back (bars.back());
    return out;
}

SpectralShape::LineBar SpectralShape::lineBarScaled (LineBar b, double k)
{
    if (!std::isfinite (k) || k < 0.0) return b;
    b.lo = std::max (0.0, b.f - k * (b.f - b.lo));
    b.hi = b.f + k * (b.hi - b.f);
    b.w *= k;   // issue #201: the point stays round
    return b;
}

std::vector<std::pair<double, double>> ellipsePoints (double t0, double t1, double f0, double f1, int n)
{
    std::vector<std::pair<double, double>> pts;
    if (!std::isfinite (t0) || !std::isfinite (t1) || !std::isfinite (f0) || !std::isfinite (f1)) return pts;
    n = std::clamp (n, 8, 4096);
    const double tc = 0.5 * (t0 + t1), fc = 0.5 * (f0 + f1);
    const double rt = 0.5 * std::abs (t1 - t0), rf = 0.5 * std::abs (f1 - f0);
    pts.reserve ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        const double a = 2.0 * juce::MathConstants<double>::pi * (double) i / (double) n;
        pts.emplace_back (tc + rt * std::cos (a), std::max (0.0, fc + rf * std::sin (a)));
    }
    return pts;
}

void SpectralShape::rebuildLineOutline()
{
    pts.clear();
    linePieces.clear();
    if (kind != Kind::Line || bars.size() < 2) return;
    // Issue #226: a smooth line's area follows the curve, through bars
    // placed along it (the user's bars among them).
    const auto path = linePathBars (bars, smooth);
    const size_t steps = path.size() > bars.size() ? (size_t) lineSmoothSteps ((int) bars.size() - 1) : 1;
    pts.reserve (path.size() * 2);
    for (const auto& b : path)
        pts.emplace_back (b.t, b.hi);
    for (auto it = path.rbegin(); it != path.rend(); ++it)
        pts.emplace_back (it->t, it->lo);

    // Issue #201: one convex piece per pair of neighbouring bars, the hull
    // of their ovals (bars with no width: the band between them, #179). The
    // bars a smooth line adds between the user's take coarser ovals: only
    // their sides, across the curve, reach the border.
    auto ovalOf = [&] (size_t i) { return lineBarOval (path[i], i % steps == 0 ? 32 : 16); };
    auto ovalNext = ovalOf (0);
    for (size_t i = 0; i + 1 < path.size(); ++i)
    {
        auto both = std::move (ovalNext);
        ovalNext = ovalOf (i + 1);
        both.insert (both.end(), ovalNext.begin(), ovalNext.end());
        LinePiece pc;
        pc.pts = convexHull (std::move (both));
        if (pc.pts.size() < 3) continue;   // two points at one time with no width
        pc.tLo = pc.fLo = 1e300;
        pc.tHi = pc.fHi = -1e300;
        for (const auto& p : pc.pts)
        {
            pc.tLo = std::min (pc.tLo, p.first);  pc.tHi = std::max (pc.tHi, p.first);
            pc.fLo = std::min (pc.fLo, p.second); pc.fHi = std::max (pc.fHi, p.second);
        }
        linePieces.push_back (std::move (pc));
    }
}

void SpectralSelection::addLine (std::vector<SpectralShape::LineBar> barsIn,
                                 bool subtract, bool replace, bool smooth)
{
    std::vector<SpectralShape::LineBar> bars;
    for (auto b : barsIn)
        if (normaliseLineBar (b))
            bars.push_back (b);
    if (bars.size() < 2) return;   // one point is no area: nothing to add

    if (replace && !subtract)
        shapeList.clear();

    SpectralShape s;
    s.kind = SpectralShape::Kind::Line;
    s.subtract = subtract;
    s.smooth = smooth;
    s.bars = std::move (bars);
    s.rebuildLineOutline();
    shapeList.push_back (std::move (s));
}

int SpectralSelection::setLinesSmooth (bool smooth)
{
    int changed = 0;
    for (auto& s : shapeList)
        if (s.kind == SpectralShape::Kind::Line && s.smooth != smooth)
        {
            s.smooth = smooth;
            s.rebuildLineOutline();
            ++changed;
        }
    return changed;
}

bool SpectralSelection::setLineBar (int shape, int bar, SpectralShape::LineBar b)
{
    if (shape < 0 || shape >= (int) shapeList.size()) return false;
    auto& s = shapeList[(size_t) shape];
    if (s.kind != SpectralShape::Kind::Line || bar < 0 || bar >= (int) s.bars.size()) return false;
    if (!normaliseLineBar (b)) return false;
    s.bars[(size_t) bar] = b;
    s.rebuildLineOutline();
    return true;
}

bool SpectralSelection::setLineBars (int shape, std::vector<SpectralShape::LineBar> bars)
{
    if (shape < 0 || shape >= (int) shapeList.size()) return false;
    auto& s = shapeList[(size_t) shape];
    if (s.kind != SpectralShape::Kind::Line || bars.size() != s.bars.size()) return false;
    for (auto& b : bars)
        if (!normaliseLineBar (b)) return false;
    s.bars = std::move (bars);
    s.rebuildLineOutline();
    return true;
}

bool SpectralSelection::insertLineBar (int shape, int index, SpectralShape::LineBar b)
{
    if (shape < 0 || shape >= (int) shapeList.size()) return false;
    auto& s = shapeList[(size_t) shape];
    if (s.kind != SpectralShape::Kind::Line || index < 0 || index > (int) s.bars.size()) return false;
    if (!normaliseLineBar (b)) return false;
    s.bars.insert (s.bars.begin() + index, b);
    s.rebuildLineOutline();
    return true;
}

bool SpectralSelection::removeLineBar (int shape, int bar)
{
    if (shape < 0 || shape >= (int) shapeList.size()) return false;
    auto& s = shapeList[(size_t) shape];
    if (s.kind != SpectralShape::Kind::Line || bar < 0 || bar >= (int) s.bars.size()) return false;
    s.bars.erase (s.bars.begin() + bar);
    if (s.bars.size() < 2)
        shapeList.erase (shapeList.begin() + shape);   // one point is no area
    else
        s.rebuildLineOutline();
    return true;
}

void SpectralSelection::addEllipse (double t0, double t1, double f0, double f1,
                                    bool subtract, bool replace)
{
    if (!(std::abs (t1 - t0) > 0.0) || !(std::abs (f1 - f0) > 0.0)) return;
    addPolygon (ellipsePoints (t0, t1, f0, f1), subtract, replace);
}

void SpectralSelection::clear()
{
    shapeList.clear();
}

bool SpectralSelection::hasAdditiveShape() const
{
    for (const auto& s : shapeList)
        if (!s.subtract) return true;
    return false;
}

static void normaliseRect (double& t0, double& t1, double& f0, double& f1)
{
    if (t0 > t1) std::swap (t0, t1);
    if (f0 > f1) std::swap (f0, f1);
}

void SpectralSelection::addRect (double a0, double a1, double b0, double b1,
                                 bool subtract, bool replace)
{
    normaliseRect (a0, a1, b0, b1);
    if (replace && !subtract)
        shapeList.clear();

    SpectralShape s;
    s.kind = SpectralShape::Kind::Rect;
    s.subtract = subtract;
    s.t0 = a0; s.t1 = a1; s.f0 = b0; s.f1 = b1;
    shapeList.push_back (std::move (s));
}

void SpectralSelection::addPolygon (std::vector<std::pair<double, double>> ptsIn,
                                    bool subtract, bool replace)
{
    // Drop consecutive duplicates and close the loop.
    std::vector<std::pair<double, double>> pts;
    for (auto& p : ptsIn)
        if (pts.empty() || p != pts.back())
            pts.push_back (p);
    if (pts.size() >= 2 && pts.front() == pts.back())
        pts.pop_back();
    if (pts.size() < 3) return;   // degenerate lasso: nothing to add

    if (replace && !subtract)
        shapeList.clear();

    SpectralShape s;
    s.kind = SpectralShape::Kind::Polygon;
    s.subtract = subtract;
    s.pts = std::move (pts);
    shapeList.push_back (std::move (s));
}

void SpectralSelection::addStroke (std::vector<std::pair<double, double>> ptsIn,
                                   double radiusPct, bool subtract, bool replace,
                                   std::vector<double> timeRadiiIn, double radiusHz)
{
    // PR #203: a fixed half-height in Hz, or 0 (a percentage of each point's frequency).
    radiusHz = (std::isfinite (radiusHz) && radiusHz > 0.0) ? radiusHz : 0.0;
    // Issue #201: a half-width per point, or none (a vertical band each).
    const bool round = timeRadiiIn.size() == ptsIn.size();
    // Thin the path: keep a point only when it moved at least ~1 ms or by one
    // brush width in frequency. The first and last points are ALWAYS kept -
    // they mark where the stroke really starts and ends (a densely sampled
    // straight line would otherwise lose its exact endpoint if it falls within
    // the threshold of the previous kept point).
    std::vector<std::pair<double, double>> pts;
    std::vector<double> timeRadii;
    for (size_t i = 0; i < ptsIn.size (); ++i)
    {
        const auto& p = ptsIn[i];
        if (pts.empty () || i == ptsIn.size () - 1
            || std::abs (p.first - pts.back().first) >= 1e-3
            || std::abs (p.second - pts.back().second)
               >= SpectralShape::brushHalfHeight (radiusPct, radiusHz, p.second))
        {
            pts.push_back (p);
            if (round)
                timeRadii.push_back (std::isfinite (timeRadiiIn[i]) ? std::max (0.0, timeRadiiIn[i]) : 0.0);
        }
    }
    if (pts.empty()) return;

    if (replace && !subtract)
        shapeList.clear();

    SpectralShape s;
    s.kind = SpectralShape::Kind::Stroke;
    s.subtract = subtract;
    s.pts = pts;   // kept for rendering (the grid is only used by contains())
    s.strokeTimeRadii = std::move (timeRadii);
    s.strokeRadiusPct = std::max (1e-6, radiusPct);
    s.strokeRadiusHz = radiusHz;
    if (radiusHz > 0.0)
    {
        // PR #203: the percentage that gives this size at the stroke's median
        // frequency, for readers that know only "pct" (older versions).
        std::vector<double> fs;
        fs.reserve (pts.size());
        for (const auto& p : pts) fs.push_back (std::abs (p.second));
        std::nth_element (fs.begin(), fs.begin() + (std::ptrdiff_t) (fs.size() / 2), fs.end());
        const double med = fs[fs.size() / 2];
        if (med > 1e-9) s.strokeRadiusPct = std::max (1e-6, radiusHz / med);
    }
    s.rasteriseStroke (s.strokeRadiusPct);
    shapeList.push_back (std::move (s));
}

// Rasterises the stored pts into cols/rows/grid. Each point stamps a disc
// whose half-width is radiusPct * its own frequency (floored at 1 Hz), so a
// stroke painted across an octave tapers naturally instead of keeping one
// absolute width; or strokeRadiusHz everywhere when it is set (PR #203). Time resolution is ~512 columns/second (finer for a round
// brush, issue #201, so its narrowest disc spans ~8 columns); frequency rows
// adapt to the smallest brush disc along the path (~4 cells per radius).
// Capped at 4096x4096 cells so even hour-long strokes stay small (<= 2 MB of
// bits).
void SpectralShape::rasteriseStroke (double radiusPct)
{
    if (kind != Kind::Stroke || pts.empty()) return;

    auto radiusAt = [radiusPct, this] (double f) {
        return brushHalfHeight (radiusPct, strokeRadiusHz, f);
    };
    // Issue #201: the brush's half-width in seconds at point i (0: a band).
    const bool round = strokeTimeRadii.size() == pts.size();
    auto timeRadiusAt = [&] (size_t i) { return round ? strokeTimeRadii[i] : 0.0; };

    double tMin = 1e30, tMax = -1e30, fMin = 1e30, fMax = -1e30;
    double rMin = 1e30, rMax = 0.0, rtMin = 1e30, rtMax = 0.0;
    for (size_t i = 0; i < pts.size(); ++i)
    {
        const auto& p = pts[i];
        const double rt = timeRadiusAt (i);
        tMin = std::min (tMin, p.first - rt);  tMax = std::max (tMax, p.first + rt);
        fMin = std::min (fMin, p.second); fMax = std::max (fMax, p.second);
        const double r = radiusAt (p.second);
        rMin = std::min (rMin, r);
        rMax = std::max (rMax, r);
        rtMin = std::min (rtMin, rt);
        rtMax = std::max (rtMax, rt);
    }
    const double tSpan = std::max (1e-3, tMax - tMin);
    // Margin so the outermost brush disc is fully inside the grid.
    const double fSpan = std::max (8.0, fMax - fMin + 2.0 * rMax);

    double colSpan = 1.0 / 512.0;
    if (rtMax > 0.0)
        colSpan = std::min (colSpan, std::max (rtMin, rtMax * 0.05) * 0.25);
    colSpan = std::max (colSpan, tSpan / 4096.0);
    // Resolve the smallest brush disc to ~4 rows without spending more than
    // 4096 rows on the whole span.
    double rowHz = std::min (fSpan / 4096.0, rMin * 0.25);
    cols = (int) std::min <double> (4096.0, std::ceil ((tSpan + colSpan) / colSpan));
    rows = (int) std::ceil ((fSpan + rowHz) / rowHz);
    if (rows > 4096) { rows = 4096; rowHz = fSpan / 4096.0; }   // re-cover the span
    if (cols <= 0 || rows <= 0) return;

    // The grid covers the path plus one brush radius of margin on every side.
    t0 = tMin - colSpan * 0.5;
    t1 = t0 + cols * colSpan;
    f0 = fMin - rMax - rowHz * 0.5;
    f1 = f0 + rows * rowHz;

    const size_t nBits = (size_t) cols * (size_t) rows;
    grid.assign ((nBits + 7) >> 3, 0);

    // Rows r0..r1 of column c (bits in a column are consecutive).
    auto setRun = [&] (int c, int r0, int r1) {
        if (c < 0 || c >= cols) return;
        r0 = std::max (r0, 0);
        r1 = std::min (r1, rows - 1);
        if (r1 < r0) return;
        size_t b = (size_t) c * (size_t) rows + (size_t) r0;
        const size_t e = (size_t) c * (size_t) rows + (size_t) r1 + 1;
        for (; b < e && (b & 7) != 0; ++b) grid[b >> 3] |= (uint8_t) (1u << (b & 7));
        for (; b + 8 <= e; b += 8) grid[b >> 3] = 0xff;
        for (; b < e; ++b) grid[b >> 3] |= (uint8_t) (1u << (b & 7));
    };

    // The rows whose centre lies within h of f; at least the nearest row
    // when `always` (the column through the brush's centre).
    auto band = [&] (int c, double f, double h, bool always) {
        const double rLo = (f - h - 0.5 * rowHz - f0) / rowHz;
        const double rHi = (f + h - 0.5 * rowHz - f0) / rowHz;
        int r0 = (int) std::floor (rLo);
        int r1 = (int) std::ceil (rHi) - 1;
        if (r1 < r0)
        {
            if (!always) return;
            r0 = r1 = (int) std::lround ((f - f0) / rowHz);
        }
        setRun (c, r0, r1);
    };

    // Stamp one brush disc centred on (t, f): the column containing t with
    // every row within radiusAt(f) of f; a round brush (rt > 0, issue #201)
    // adds the columns within rt of t, each as tall as the ellipse there.
    auto stamp = [&] (double t, double f, double rt) {
        const int c = (int) std::floor ((t - t0) / colSpan);
        const double r = radiusAt (f);
        band (c, f, r, true);
        if (! (rt > 0.5 * colSpan)) return;
        const int cLo = (int) std::floor ((t - rt - t0) / colSpan);
        const int cHi = (int) std::floor ((t + rt - t0) / colSpan);
        for (int cc = std::max (cLo, 0); cc <= std::min (cHi, cols - 1); ++cc)
        {
            if (cc == c) continue;
            const double u = (t0 + (cc + 0.5) * colSpan - t) / rt;
            if (std::abs (u) > 1.0) continue;
            band (cc, f, r * std::sqrt (1.0 - u * u), false);
        }
    };

    // Walk each segment between consecutive points so fast drags leave no
    // gaps: mouse events can jump several ms/Hz apart, and stamping only the
    // sampled points would leave empty cells in between. Step finely enough
    // that adjacent stamps are at most half a cell apart in time AND freq; a
    // round brush steps a quarter of its smaller radius (the discs overlap).
    for (size_t i = 0; i < pts.size (); ++i)
    {
        const double rtI = timeRadiusAt (i);
        stamp (pts[i].first, pts[i].second, rtI);
        if (i + 1 >= pts.size ()) break;

        const double dt = pts[i + 1].first - pts[i].first;
        const double df = pts[i + 1].second - pts[i].second;
        const double rtJ = timeRadiusAt (i + 1);
        int steps = 0;
        const double rtSeg = std::min (rtI, rtJ);
        if (rtSeg > colSpan)
        {
            const double rSeg = std::min (radiusAt (pts[i].second), radiusAt (pts[i + 1].second));
            steps = (int) std::ceil (4.0 * std::hypot (dt / rtSeg, df / std::max (rSeg, rowHz)));
        }
        else
            steps = std::max ((int) std::ceil (std::abs (dt) / (colSpan * 0.5)),
                              (int) std::ceil (std::abs (df) / (rowHz * 0.5)));
        steps = std::clamp (steps, 0, 1 << 20);
        for (int s = 1; s <= steps; ++s)
        {
            const double u = (double) s / (double) steps;
            stamp (pts[i].first + dt * u, pts[i].second + df * u, rtI + (rtJ - rtI) * u);
        }
    }
}

// Appends a copy of one shape with all frequencies multiplied by m. Time
// coordinates are untouched; stroke radii are percentages of local frequency,
// so the clone's thickness stretches proportionally, not just shifts.
void SpectralSelection::appendScaledShape (const SpectralShape& sIn, double m)
{
    if (!(m > 0.0) || !std::isfinite (m)) return;
    SpectralShape c = sIn;   // deep copy
    switch (c.kind)
    {
        case SpectralShape::Kind::Rect:
            c.f0 *= m;
            c.f1 *= m;
            break;
        case SpectralShape::Kind::Polygon:
            for (auto& p : c.pts) p.second *= m;
            break;
        case SpectralShape::Kind::Line:   // the bars' heights scale by m too
            c.mapLineBars ([] (double t) { return t; }, [m] (double f) { return f * m; });
            break;
        default:   // Stroke: re-stamp the scaled path; the percentage radius
                  // scales with the frequencies by construction, a size in
                  // Hz (PR #203) by m.
            for (auto& p : c.pts) p.second *= m;
            c.strokeRadiusHz *= m;
            c.cols = 0; c.rows = 0; c.grid.clear ();
            c.rasteriseStroke (c.strokeRadiusPct);
            break;
    }
    shapeList.push_back (std::move (c));
}

SpectralSelection SpectralSelection::scaledCopy (double m) const
{
    SpectralSelection out;
    for (const auto& s : shapeList)
        out.appendScaledShape (s, m);
    return out;
}

void SpectralSelection::appendScaledShapesFrom (const SpectralSelection& src, double m)
{
    for (const auto& s : src.shapeList)
        appendScaledShape (s, m);
}

void SpectralSelection::appendShapesFrom (const SpectralSelection& src)
{
    for (const auto& s : src.shapeList)
        shapeList.push_back (s);   // deep copy of each shape
}

void SpectralSelection::removeShapesAt (int start, int count)
{
    if (start < 0 || count <= 0 || start >= (int) shapeList.size ()) return;
    const int end = std::min ((int) shapeList.size (), start + count);
    shapeList.erase (shapeList.begin () + start, shapeList.begin () + end);
}

SpectralSelection SpectralSelection::translatedCopy (double dt, double df) const
{
    if (!std::isfinite (dt) || !std::isfinite (df)) return *this;

    SpectralSelection out;
    for (const auto& s : shapeList)
    {
        SpectralShape c = s;   // deep copy
        switch (c.kind)
        {
            case SpectralShape::Kind::Rect:
                c.t0 += dt;  c.t1 += dt;
                c.f0 += df;  c.f1 += df;
                break;
            case SpectralShape::Kind::Polygon:
                for (auto& p : c.pts) { p.first += dt; p.second += df; }
                break;
            case SpectralShape::Kind::Line:
                c.mapLineBars ([dt] (double t) { return t + dt; }, [df] (double f) { return f + df; });
                break;
            default:   // Stroke: the grid is relative to t0/f0, so shifting the
                      // origin keeps every cell aligned with its content.
                for (auto& p : c.pts) { p.first += dt; p.second += df; }
                c.t0 += dt;  c.t1 += dt;
                c.f0 += df;  c.f1 += df;
                break;
        }
        out.shapeList.push_back (std::move (c));
    }
    return out;
}

SpectralSelection SpectralSelection::scaledAboutCopy (double anchorT, double anchorF,
                                                     double st, double sf) const
{
    if (!(st > 0.0) || !(sf > 0.0) || !std::isfinite (st) || !std::isfinite (sf))
        return *this;

    SpectralSelection out;
    for (const auto& s : shapeList)
    {
        SpectralShape c = s;   // deep copy
        switch (c.kind)
        {
            case SpectralShape::Kind::Rect:
                c.t0 = anchorT + (c.t0 - anchorT) * st;
                c.t1 = anchorT + (c.t1 - anchorT) * st;
                c.f0 = anchorF + (c.f0 - anchorF) * sf;
                c.f1 = anchorF + (c.f1 - anchorF) * sf;
                break;
            case SpectralShape::Kind::Polygon:
                for (auto& p : c.pts)
                {
                    p.first  = anchorT + (p.first  - anchorT) * st;
                    p.second = anchorF + (p.second - anchorF) * sf;
                }
                break;
            case SpectralShape::Kind::Line:
                // Issue #179: the bars' heights scale by sf like the rest.
                c.mapLineBars ([anchorT, st] (double t) { return anchorT + (t - anchorT) * st; },
                               [anchorF, sf] (double f) { return anchorF + (f - anchorF) * sf; });
                break;
            default:   // Stroke: re-stamp the scaled path; the percentage
                      // radius scales with the frequencies by construction,
                      // the round brush's half-widths with time (#201).
                for (auto& p : c.pts)
                {
                    p.first  = anchorT + (p.first  - anchorT) * st;
                    p.second = anchorF + (p.second - anchorF) * sf;
                }
                for (auto& r : c.strokeTimeRadii) r *= st;
                c.strokeRadiusHz *= std::abs (sf);   // a size in Hz (PR #203)
                c.cols = 0; c.rows = 0; c.grid.clear ();
                c.rasteriseStroke (c.strokeRadiusPct);
                break;
        }
        out.shapeList.push_back (std::move (c));
    }
    return out;
}

juce::Rectangle<double> SpectralSelection::boundingBox() const
{
    if (shapeList.empty()) return {};
    double loT = 1e30, hiT = -1e30, loF = 1e30, hiF = -1e30;
    for (const auto& s : shapeList)
    {
        switch (s.kind)
        {
            case SpectralShape::Kind::Rect:
                loT = std::min (loT, std::min (s.t0, s.t1));
                hiT = std::max (hiT, std::max (s.t0, s.t1));
                loF = std::min (loF, std::min (s.f0, s.f1));
                hiF = std::max (hiF, std::max (s.f0, s.f1));
                break;
            case SpectralShape::Kind::Line:   // the points' ovals too (#201)
                if (const auto bb = s.lineBounds(); bb.getWidth() >= 0.0 && !s.pts.empty())
                {
                    loT = std::min (loT, bb.getX());  hiT = std::max (hiT, bb.getRight());
                    loF = std::min (loF, bb.getY());  hiF = std::max (hiF, bb.getBottom());
                }
                break;
            case SpectralShape::Kind::Polygon:
                for (const auto& p : s.pts)
                {
                    loT = std::min (loT, p.first);  hiT = std::max (hiT, p.first);
                    loF = std::min (loF, p.second); hiF = std::max (hiF, p.second);
                }
                break;
            case SpectralShape::Kind::Stroke:
                loT = std::min (loT, s.t0);  hiT = std::max (hiT, s.t1);
                loF = std::min (loF, s.f0);  hiF = std::max (hiF, s.f1);
                break;
        }
    }
    return { loT, loF, hiT - loT, hiF - loF };
}

void SpectralSelection::addScaledClones (const std::vector<double>& multipliers)
{
    if (shapeList.empty () || multipliers.empty ()) return;
    const SpectralSelection snapshot = *this;   // clones must not clone themselves
    for (double m : multipliers)
        appendScaledShapesFrom (snapshot, m);
}

juce::Range<double> SpectralSelection::timeExtent() const
{
    if (shapeList.empty()) return { 0.0, 0.0 };
    double lo = 1e30, hi = -1e30;
    for (const auto& s : shapeList)
    {
        switch (s.kind)
        {
            case SpectralShape::Kind::Rect:
                lo = std::min (lo, std::min (s.t0, s.t1));
                hi = std::max (hi, std::max (s.t0, s.t1));
                break;
            case SpectralShape::Kind::Line:   // the points' ovals too (#201)
                if (!s.pts.empty())
                {
                    const auto bb = s.lineBounds();
                    lo = std::min (lo, bb.getX());
                    hi = std::max (hi, bb.getRight());
                }
                break;
            case SpectralShape::Kind::Polygon:
                for (auto& p : s.pts)
                {
                    lo = std::min (lo, p.first);
                    hi = std::max (hi, p.first);
                }
                break;
            case SpectralShape::Kind::Stroke:
                lo = std::min (lo, s.t0);
                hi = std::max (hi, s.t1);
                break;
        }
    }
    return { lo, hi };
}

bool SpectralSelection::contains (double tSecs, double fHz) const
{
    bool sel = false;
    for (const auto& s : shapeList)
    {
        if (!s.subtract)
            sel |= s.contains (tSecs, fHz);
        else
            sel &= !s.contains (tSecs, fHz);
    }
    return sel;
}

// ---------------------------------------------------------------------------
// Time-range deletion adjustment (markers/snapshots are handled elsewhere;
// this keeps spectral selections consistent when samples are cut out).
// ---------------------------------------------------------------------------

namespace {

// Sutherland-Hodgman clip of a polygon against the half-plane t <= c.
std::vector<std::pair<double, double>> clipPolyToTimeAtMost (const std::vector<std::pair<double, double>>& poly, double c)
{
    std::vector<std::pair<double, double>> out;
    const size_t n = poly.size();
    if (n < 3) return out;

    for (size_t i = 0; i < n; ++i)
    {
        const auto& S = poly[i];
        const auto& E = poly[(i + 1) % n];
        const bool sIn = S.first <= c, eIn = E.first <= c;
        if (sIn && eIn)
            out.push_back (E);
        else if (sIn != eIn)
        {
            double f;
            if (std::abs (E.first - S.first) < 1e-12)
                f = 0.5 * (S.second + E.second);
            else
                f = S.second + (E.second - S.second) * (c - S.first) / (E.first - S.first);
            out.emplace_back (c, f);
            if (!sIn && eIn)
                out.push_back (E);
        }
    }
    return out;
}

// Mirror of the above: keep t >= c.
std::vector<std::pair<double, double>> clipPolyToTimeAtLeast (const std::vector<std::pair<double, double>>& poly, double c)
{
    std::vector<std::pair<double, double>> out;
    const size_t n = poly.size();
    if (n < 3) return out;

    for (size_t i = 0; i < n; ++i)
    {
        const auto& S = poly[i];
        const auto& E = poly[(i + 1) % n];
        const bool sIn = S.first >= c, eIn = E.first >= c;
        if (sIn && eIn)
            out.push_back (E);
        else if (sIn != eIn)
        {
            double f;
            if (std::abs (E.first - S.first) < 1e-12)
                f = 0.5 * (S.second + E.second);
            else
                f = S.second + (E.second - S.second) * (c - S.first) / (E.first - S.first);
            out.emplace_back (c, f);
            if (!sIn && eIn)
                out.push_back (E);
        }
    }
    return out;
}

// Extract columns [c0, c1) of a stroke grid (column-major bit layout:
// bit index = col * rows + row).
std::vector<uint8_t> cropStrokeColumns (const SpectralShape& s, int c0, int c1)
{
    const int colsNew = c1 - c0;
    std::vector<uint8_t> g ((size_t) (colsNew * s.rows + 7) / 8, 0);
    for (int c = c0; c < c1; ++c)
        for (int r = 0; r < s.rows; ++r)
        {
            const size_t srcBit = (size_t) c * s.rows + (size_t) r;
            if ((s.grid[srcBit >> 3] & (1u << (srcBit & 7))) != 0)
            {
                const size_t dstBit = (size_t) (c - c0) * s.rows + (size_t) r;
                g[dstBit >> 3] |= (uint8_t) (1u << (dstBit & 7));
            }
        }
    return g;
}

// Apply the deletion of [a, b] seconds to one shape. Returns replacement
// shapes: one for unchanged/shifted/trimmed shapes, up to two pieces when a
// polygon or stroke straddles the deleted range, empty when dropped.
std::vector<SpectralShape> adjustShapeForDeletion (const SpectralShape& sIn, double a, double b)
{
    const double len = b - a;
    std::vector<SpectralShape> out;

    switch (sIn.kind)
    {
        case SpectralShape::Kind::Line:
        {
            const auto bb = sIn.lineBounds();   // the points' ovals too (#201)
            const double minT = bb.getX(), maxT = bb.getRight();
            if (sIn.bars.size() < 2 || maxT <= a)  // degenerate or entirely before: unchanged
            { out.push_back (sIn); break; }
            if (minT >= b)                         // entirely after: shift left, still editable
            {
                SpectralShape r = sIn;
                r.mapLineBars ([len] (double t) { return t - len; }, [] (double f) { return f; });
                out.push_back (std::move (r));
                break;
            }
            // Cut by the deletion: the pieces are plain polygons (no bars),
            // one per convex piece of the area (issue #201).
            for (const auto& poly : sIn.lineAsPolygons())
                for (auto& r : adjustShapeForDeletion (poly, a, b))
                    out.push_back (std::move (r));
            return out;
        }

        case SpectralShape::Kind::Rect:
        {
            SpectralShape r = sIn;
            if (r.t1 <= a)
                ;                                   // entirely before: unchanged
            else if (r.t0 >= b)
            { r.t0 -= len; r.t1 -= len; }          // entirely after: shift left
            else if (r.t0 < a && r.t1 > b)
                r.t1 -= len;                       // straddles the whole deletion:
                                                   // both halves stay contiguous -> [t0, t1-len]
            else if (r.t0 < a)
                r.t1 = a;                          // right part deleted -> [t0, a]
            else if (r.t1 <= b)
                return out;                        // fully contained: dropped
            else
            { r.t0 = a; r.t1 -= len; }             // left part deleted: old [b,t1] -> new [a, t1-len]

            if (r.t1 - r.t0 > 1e-9)
                out.push_back (std::move (r));
            break;
        }

        case SpectralShape::Kind::Polygon:
        {
            double minT = 1e300, maxT = -1e300;
            for (const auto& p : sIn.pts)
            {
                if (p.first < minT) minT = p.first;
                if (p.first > maxT) maxT = p.first;
            }

            if (sIn.pts.size() < 3 || maxT <= a)   // degenerate or entirely before: unchanged
            { out.push_back (sIn); break; }

            if (minT >= b)                         // entirely after: shift left
            {
                SpectralShape r = sIn;
                for (auto& p : r.pts) p.first -= len;
                out.push_back (std::move (r));
                break;
            }

            // Straddles the deleted range: keep the part before a and the part
            // after b (shifted left by len); each piece keeps the subtract flag.
            const auto left = clipPolyToTimeAtMost (sIn.pts, a);
            if (left.size() >= 3)
            {
                SpectralShape r = sIn;
                r.pts = std::move (left);
                out.push_back (std::move (r));
            }

            const auto right = clipPolyToTimeAtLeast (sIn.pts, b);
            if (right.size() >= 3)
            {
                SpectralShape r = sIn;
                r.pts = std::move (right);
                for (auto& p : r.pts) p.first -= len;
                out.push_back (std::move (r));
            }
            break;
        }

        case SpectralShape::Kind::Stroke:
        {
            if (sIn.cols <= 0 || sIn.rows <= 0)    // degenerate grid: unchanged
            { out.push_back (sIn); break; }

            const double dt = std::max (1e-9, (sIn.t1 - sIn.t0) / (double) sIn.cols);

            if (sIn.t1 <= a)                       // entirely before: unchanged
            { out.push_back (sIn); break; }

            if (sIn.t0 >= b)                       // entirely after: shift left
            {
                SpectralShape r = sIn;
                r.t0 -= len; r.t1 -= len;
                out.push_back (std::move (r));
                break;
            }

            if (sIn.t0 >= a && sIn.t1 <= b)        // fully contained: dropped
                return out;

            // Left piece [t0, a] when the stroke starts before the deletion.
            if (sIn.t0 < a)
            {
                int cA = (int) std::lround ((a - sIn.t0) / dt);
                cA = std::clamp (cA, 1, sIn.cols);
                SpectralShape r = sIn;
                r.grid = cropStrokeColumns (sIn, 0, cA);
                r.cols = cA;
                r.t1 = a;
                out.push_back (std::move (r));
            }

            // Right piece: old [b, t1] -> new [a, t1 - len].
            if (sIn.t1 > b)
            {
                int cB = (int) std::lround ((b - sIn.t0) / dt);
                cB = std::clamp (cB, 0, sIn.cols - 1);
                SpectralShape r = sIn;
                r.grid = cropStrokeColumns (sIn, cB, sIn.cols);
                r.cols = sIn.cols - cB;
                r.t0 = a;
                r.t1 -= len;
                if (r.t1 - r.t0 > 1e-9)
                    out.push_back (std::move (r));
            }
            break;
        }
    }
    return out;
}

bool shapesEqualForDeletionCheck (const SpectralShape& s, const SpectralShape& r)
{
    if (r.kind != s.kind) return false;   // a Line cut into polygons
    switch (s.kind)
    {
        case SpectralShape::Kind::Line:
            return r.pts == s.pts && r.bars == s.bars;
        case SpectralShape::Kind::Rect:
            return r.t0 == s.t0 && r.t1 == s.t1;
        case SpectralShape::Kind::Polygon:
            return r.pts == s.pts;
        default:
            return r.t0 == s.t0 && r.t1 == s.t1 && r.cols == s.cols && r.grid == s.grid;
    }
}

// Time-range insertion adjustment: content before `a` is unchanged and from
// `a` on it shifts right by `len`; shapes straddling the insertion point are
// split into up to two pieces.
std::vector<SpectralShape> adjustShapeForInsertion (const SpectralShape& sIn, double a, double len)
{
    std::vector<SpectralShape> out;

    switch (sIn.kind)
    {
        case SpectralShape::Kind::Line:
        {
            const auto bb = sIn.lineBounds();   // the points' ovals too (#201)
            const double minT = bb.getX(), maxT = bb.getRight();
            if (sIn.bars.size() < 2 || maxT <= a)  // degenerate or entirely before: unchanged
            { out.push_back (sIn); break; }
            if (minT >= a)                         // entirely after: shift right, still editable
            {
                SpectralShape r = sIn;
                r.mapLineBars ([len] (double t) { return t + len; }, [] (double f) { return f; });
                out.push_back (std::move (r));
                break;
            }
            // Split by the insertion: the pieces are plain polygons (no bars),
            // one per convex piece of the area (issue #201).
            for (const auto& poly : sIn.lineAsPolygons())
                for (auto& r : adjustShapeForInsertion (poly, a, len))
                    out.push_back (std::move (r));
            return out;
        }

        case SpectralShape::Kind::Rect:
        {
            if (sIn.t1 <= a)
                out.push_back (sIn);                 // entirely before: unchanged
            else if (sIn.t0 >= a)
            {
                SpectralShape r = sIn;
                r.t0 += len; r.t1 += len;            // entirely after: shift right
                out.push_back (std::move (r));
            }
            else                                    // straddles the insertion point:
                                                   // split into two rects
            {
                SpectralShape left = sIn, right = sIn;
                left.t1 = a;                 // left piece:  [t0, a]
                right.t0 = a + len;          // right piece: [a, t1] -> [a+len, t1+len]
                right.t1 += len;
                if (a - left.t0 > 1e-9)
                    out.push_back (std::move (left));
                if (right.t1 - right.t0 > 1e-9)
                    out.push_back (std::move (right));
            }
            break;
        }

        case SpectralShape::Kind::Polygon:
        {
            double minT = 1e300, maxT = -1e300;
            for (const auto& p : sIn.pts)
            {
                if (p.first < minT) minT = p.first;
                if (p.first > maxT) maxT = p.first;
            }

            if (sIn.pts.size() < 3 || maxT <= a)   // degenerate or entirely before: unchanged
            { out.push_back (sIn); break; }

            if (minT >= a)                         // entirely after: shift right
            {
                SpectralShape r = sIn;
                for (auto& p : r.pts) p.first += len;
                out.push_back (std::move (r));
                break;
            }

            // Straddles the insertion point: keep the part before `a` as-is and
            // shift the rest right by len.
            const auto left = clipPolyToTimeAtMost (sIn.pts, a);
            if (left.size() >= 3)
            {
                SpectralShape r = sIn;
                r.pts = std::move (left);
                out.push_back (std::move (r));
            }

            const auto right = clipPolyToTimeAtLeast (sIn.pts, a);
            if (right.size() >= 3)
            {
                SpectralShape r = sIn;
                r.pts = std::move (right);
                for (auto& p : r.pts) p.first += len;
                out.push_back (std::move (r));
            }
            break;
        }

        case SpectralShape::Kind::Stroke:
        {
            if (sIn.cols <= 0 || sIn.rows <= 0)    // degenerate grid: unchanged
            { out.push_back (sIn); break; }

            const double dt = std::max (1e-9, (sIn.t1 - sIn.t0) / (double) sIn.cols);

            if (sIn.t1 <= a)                       // entirely before: unchanged
            { out.push_back (sIn); break; }

            if (sIn.t0 >= a)                       // entirely after: shift right
            {
                SpectralShape r = sIn;
                r.t0 += len; r.t1 += len;
                out.push_back (std::move (r));
                break;
            }

            // Left piece [t0, a].
            {
                int cA = (int) std::lround ((a - sIn.t0) / dt);
                cA = std::clamp (cA, 1, sIn.cols);
                SpectralShape r = sIn;
                r.grid = cropStrokeColumns (sIn, 0, cA);
                r.cols = cA;
                r.t1 = a;
                out.push_back (std::move (r));
            }

            // Right piece: old [a, t1] -> new [a+len, t1+len].
            {
                int cB = (int) std::lround ((a - sIn.t0) / dt);
                cB = std::clamp (cB, 0, sIn.cols - 1);
                SpectralShape r = sIn;
                r.grid = cropStrokeColumns (sIn, cB, sIn.cols);
                r.cols = sIn.cols - cB;
                r.t0 = a + len;
                r.t1 += len;
                if (r.t1 - r.t0 > 1e-9)
                    out.push_back (std::move (r));
            }
            break;
        }
    }
    return out;
}

} // anonymous namespace

bool SpectralSelection::adjustForDeletion (double a, double b)
{
    if (!(b > a))
        return false;

    std::vector<SpectralShape> newList;
    bool changed = false;

    for (const auto& s : shapeList)
    {
        const std::vector<SpectralShape> repl = adjustShapeForDeletion (s, a, b);
        if (repl.empty())
        { changed = true; continue; }             // dropped entirely

        bool same = false;
        if (repl.size() == 1)
            same = shapesEqualForDeletionCheck (s, repl[0]);
        if (!same)
            changed = true;

        for (auto& r : repl)
            newList.push_back (std::move (r));
    }

    if (changed)
        shapeList = std::move (newList);
    return changed;
}

bool SpectralSelection::adjustForStretch (double a, double bOld, double bNew)
{
    return bOld > a && adjustForWarp (sc::TimeWarp::stretch (a, bOld, bNew));
}

bool SpectralSelection::adjustForWarp (const sc::TimeWarp& warp)
{
    const auto& W = warp.forward;
    const auto width = [] (const SpectralShape& s)
    {
        double lo = std::min (s.t0, s.t1), hi = std::max (s.t0, s.t1);
        if (s.kind == SpectralShape::Kind::Polygon && ! s.pts.empty())
        {
            const auto [x, y] = std::minmax_element (s.pts.begin(), s.pts.end(), [] (const auto& p, const auto& q) { return p.first < q.first; });
            lo = x->first; hi = y->first;
        }
        else if (s.kind == SpectralShape::Kind::Line && ! s.bars.empty())
        {
            lo = 1e300; hi = -1e300;
            for (const auto& bar : s.bars) { lo = std::min (lo, bar.t - bar.w); hi = std::max (hi, bar.t + bar.w); }
        }
        return hi - lo;
    };
    std::vector<char> hadWidth;
    for (const auto& s : shapeList) hadWidth.push_back (width (s) > 0.0);

    bool changed = false;
    for (auto& s : shapeList)
    {
        switch (s.kind)
        {
            case SpectralShape::Kind::Rect:
            {
                const double lo = std::min (s.t0, s.t1);
                const double hi = std::max (s.t0, s.t1);
                const double nlo = W (lo), nhi = W (hi);
                if (nlo != lo || nhi != hi)
                {
                    s.t0 = nlo;
                    s.t1 = nhi;
                    changed = true;
                }
                break;   // frequency axis is untouched
            }

            case SpectralShape::Kind::Polygon:
                for (auto& p : s.pts)
                    if (p.first != W (p.first))
                    {
                        p.first = W (p.first);
                        changed = true;
                    }
                break;

            case SpectralShape::Kind::Line:
            {
                bool moved = false;
                for (const auto& bar : s.bars)
                    moved = moved || W (bar.t) != bar.t || W (bar.t - bar.w) != bar.t - bar.w
                                  || W (bar.t + bar.w) != bar.t + bar.w;
                if (moved)
                {
                    s.mapLineBars (W, [] (double f) { return f; });
                    changed = true;
                }
                break;
            }

            case SpectralShape::Kind::Stroke:
            {
                const double nt0 = W (s.t0), nt1 = W (s.t1);
                if (nt0 == s.t0 && nt1 == s.t1)
                    break;   // entirely outside the stretched range: unchanged
                if (s.cols <= 0 || s.rows <= 0 || s.grid.empty())
                {
                    s.t0 = nt0;
                    s.t1 = nt1;
                    changed = true;
                    break;
                }

                // Nearest-neighbour column resampling: each output column maps
                // back through the inverse warp to a source column. Rows are
                // unchanged (the frequency axis is unaffected).
                const double oldSpan = std::max (1e-9, s.t1 - s.t0);
                const double newSpan = std::max (1e-9, nt1 - nt0);
                std::vector<uint8_t> g ((size_t) (s.cols * s.rows + 7) / 8, 0);
                for (int c = 0; c < s.cols; ++c)
                {
                    const double tc = nt0 + ((double) c + 0.5) * newSpan / (double) s.cols;
                    int cs = (int) std::floor (((warp.inverse (tc) - s.t0) / oldSpan) * (double) s.cols);
                    cs = jlimit (0, s.cols - 1, cs);
                    for (int r = 0; r < s.rows; ++r)
                    {
                        const size_t srcBit = (size_t) cs * s.rows + (size_t) r;
                        if ((s.grid[srcBit >> 3] & (1u << (srcBit & 7))) != 0)
                        {
                            const size_t dstBit = (size_t) c * s.rows + (size_t) r;
                            g[dstBit >> 3] |= (uint8_t) (1u << (dstBit & 7));
                        }
                    }
                }

                s.t0 = nt0;
                s.t1 = nt1;
                s.grid = std::move (g);
                changed = true;
                break;
            }
        }
    }
    std::vector<SpectralShape> kept;
    for (size_t i = 0; i < shapeList.size(); ++i)
        if (! hadWidth[i] || width (shapeList[i]) > 0.0)
            kept.push_back (std::move (shapeList[i]));
    shapeList = std::move (kept);
    return changed;
}

bool SpectralSelection::adjustForInsertion (double a, double len)
{
    if (!(len > 0.0))
        return false;

    std::vector<SpectralShape> newList;
    bool changed = false;

    for (const auto& s : shapeList)
    {
        const std::vector<SpectralShape> repl = adjustShapeForInsertion (s, a, len);
        if (repl.size () != 1 || !shapesEqualForDeletionCheck (s, repl[0]))
            changed = true;

        for (auto& r : repl)
            newList.push_back (std::move (r));
    }

    if (changed)
        shapeList = std::move (newList);
    return changed;
}

bool SpectralSelection::clampToTimeRange (double lo, double hi)
{
    if (!(hi > lo))
        return false;   // empty range: nothing can survive - leave as-is

    auto timeExtentOf = [] (const SpectralShape& s) -> std::pair<double, double>
    {
        double mn = 1e300, mx = -1e300;
        switch (s.kind)
        {
            case SpectralShape::Kind::Rect:
                mn = std::min (s.t0, s.t1);
                mx = std::max (s.t0, s.t1);
                break;
            case SpectralShape::Kind::Line:   // the points' ovals too (#201)
                if (!s.pts.empty())
                {
                    const auto bb = s.lineBounds();
                    mn = bb.getX();
                    mx = bb.getRight();
                }
                break;
            case SpectralShape::Kind::Polygon:
                for (const auto& p : s.pts)
                {
                    if (p.first < mn) mn = p.first;
                    if (p.first > mx) mx = p.first;
                }
                break;
            default:   // Stroke
                mn = std::min (s.t0, s.t1);
                mx = std::max (s.t0, s.t1);
                break;
        }
        return { mn, mx };
    };

    std::vector<SpectralShape> newList;
    bool changed = false;

    for (const auto& s : shapeList)
    {
        const auto [mnT, mxT] = timeExtentOf (s);
        if (mxT <= lo || mnT >= hi)
        { changed = true; continue; }             // entirely outside: dropped

        SpectralShape r = s;
        switch (r.kind)
        {
            case SpectralShape::Kind::Rect:
                r.t0 = std::clamp (std::min (s.t0, s.t1), lo, hi);
                r.t1 = std::clamp (std::max (s.t0, s.t1), lo, hi);
                if (r.t1 - r.t0 <= 1e-9)
                    { changed = true; continue; } // degenerate after the trim
                break;

            case SpectralShape::Kind::Line:
            {
                if (mnT >= lo && mxT <= hi)
                    break;                                // inside: unchanged, still editable
                // Trimmed: plain polygons, one per convex piece (issue #201).
                changed = true;
                for (auto poly : s.lineAsPolygons())
                {
                    auto pts = clipPolyToTimeAtMost (poly.pts, hi);
                    if (pts.size() >= 3)
                        pts = clipPolyToTimeAtLeast (pts, lo);
                    if (pts.size() < 3) continue;
                    poly.pts = std::move (pts);
                    newList.push_back (std::move (poly));
                }
                continue;
            }
            case SpectralShape::Kind::Polygon:
            {
                auto pts = clipPolyToTimeAtMost (s.pts, hi);
                if (pts.size() >= 3)
                    pts = clipPolyToTimeAtLeast (pts, lo);
                if (pts.size() < 3)
                    { changed = true; continue; }
                r.pts = std::move (pts);
                break;
            }

            case SpectralShape::Kind::Stroke:
            {
                const double dt = std::max (1e-9, (s.t1 - s.t0) / (double) s.cols);
                int cLo = (int) std::lround ((lo - s.t0) / dt);
                int cHi = (int) std::lround ((hi - s.t0) / dt);
                cLo = std::clamp (cLo, 0, s.cols);
                cHi = std::clamp (cHi, cLo, s.cols);
                if (cHi <= cLo)
                    { changed = true; continue; }
                r.grid = cropStrokeColumns (s, cLo, cHi);
                r.cols = cHi - cLo;
                r.t0 = std::max (std::min (s.t0, s.t1), lo);
                r.t1 = std::min (std::max (s.t0, s.t1), hi);
                break;
            }
        }

        if (!shapesEqualForDeletionCheck (s, r))
            changed = true;
        newList.push_back (std::move (r));
    }

    if (changed)
        shapeList = std::move (newList);
    return changed;
}
