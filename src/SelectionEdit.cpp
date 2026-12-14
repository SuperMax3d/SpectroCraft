// SpectroCraft - the Move tool's drags on a spectral selection (issue #245); see include/SelectionEdit.h
#include "SelectionEdit.h"
#include <algorithm>
#include <cmath>

namespace sc::seledit
{
namespace
{
constexpr double kMinFactor = 0.01;   // never inside out, never a line

// The first offset (1..reach) at which insideAt changes along (sx, sy); 0 = none.
int firstChange (const std::function<bool (int, int)>& insideAt, bool here, int sx, int sy, int reach)
{
    for (int d = 1; d <= reach; ++d)
        if (insideAt (sx * d, sy * d) != here)
            return d;
    return 0;
}

int nearer (int a, int b)
{
    if (a == 0) return b;
    if (b == 0) return a;
    return std::min (a, b);
}
} // namespace

Hit hitAt (const std::function<bool (int dx, int dy)>& insideAt, Margins m)
{
    if (! insideAt)
        return {};
    const int inner = std::max (1, m.inner), outer = std::max (1, m.outer);
    const bool in = insideAt (0, 0);
    const int reach = in ? 3 * inner + 1 : outer;
    const int up = firstChange (insideAt, in, 0, -1, reach), down = firstChange (insideAt, in, 0, 1, reach);
    const int left = firstChange (insideAt, in, -1, 0, reach), right = firstChange (insideAt, in, 1, 0, reach);

    // The distance to the edge along one axis, 0 when it does not count.
    auto edgeDistance = [&] (int a, int b) -> int
    {
        const int d = nearer (a, b);
        if (d == 0) return 0;
        if (! in) return d;   // outside: within `outer` (the reach)
        if (d > inner) return 0;
        // Inside: only where the selection is thick enough to keep a middle.
        const int across = (a != 0 ? a : reach + 1) + (b != 0 ? b : reach + 1);
        return across > 3 * inner ? d : 0;
    };
    const int dv = edgeDistance (up, down), dh = edgeDistance (left, right);
    if (dv == 0 && dh == 0)
        return in ? Hit { Part::inside, 0 } : Hit {};

    // Inside, the outside is where it changes; outside, it is the other way.
    if (dv != 0 && (dh == 0 || dv <= dh))
    {
        const bool changeAbove = up != 0 && (down == 0 || up <= down);
        return { Part::freqEdge, (in ? changeAbove : ! changeAbove) ? 1 : -1 };
    }
    const bool changeRight = right != 0 && (left == 0 || right <= left);
    return { Part::timeEdge, (in ? changeRight : ! changeRight) ? 1 : -1 };
}

Drag begin (const SpectralSelection& sel, Hit hit, double t, double f)
{
    Drag d;
    d.hit = hit;
    d.base = sel;
    d.box = sel.boundingBox();
    d.grabT = t;
    d.grabF = f;
    return d;
}

std::pair<double, double> stretchOf (const Drag& d, double t, double f, bool proportional, Limits lim)
{
    const bool time = d.hit.part == Part::timeEdge;
    if (! time && d.hit.part != Part::freqEdge)
        return { 1.0, 0.0 };
    const double lo = time ? d.box.getX() : d.box.getY();
    const double hi = time ? d.box.getRight() : d.box.getBottom();
    const double grab = time ? d.grabT : d.grabF;
    const double to = time ? t : f;
    const double limit = time ? lim.duration : lim.nyquist;

    // The fixed value: the opposite side (no Shift); with Shift, 0 Hz for the
    // frequencies, the middle for the times.
    double anchor = d.hit.side > 0 ? lo : hi;
    if (proportional)
        anchor = time ? 0.5 * (lo + hi) : 0.0;
    const double span = grab - anchor;
    if (! std::isfinite (to) || std::abs (span) < 1e-12 || hi - lo < 0.0)
        return { 1.0, anchor };
    double k = (to - anchor) / span;
    if (! std::isfinite (k))
        k = 1.0;

    // Stop short of the limits: the scaled box [anchor + (lo - anchor) k,
    // anchor + (hi - anchor) k] stays within [0, limit].
    double kMax = 1e6;
    if (lo < anchor - 1e-12) kMax = std::min (kMax, anchor / (anchor - lo));            // lo side >= 0
    if (limit > 0.0 && hi > anchor + 1e-12) kMax = std::min (kMax, (limit - anchor) / (hi - anchor));
    kMax = std::max (kMax, kMinFactor);
    return { std::clamp (k, kMinFactor, kMax), anchor };
}

SpectralSelection dragged (const Drag& d, double t, double f, Lock lock, bool proportional, Limits lim)
{
    if (d.base.empty() || ! std::isfinite (t) || ! std::isfinite (f))
        return d.base;
    if (d.hit.part == Part::inside)
    {
        double dt = lock == Lock::freqOnly ? 0.0 : t - d.grabT;
        double df = lock == Lock::timeOnly ? 0.0 : f - d.grabF;
        // A move stops at the file's ends and at 0 Hz / Nyquist (when the
        // selection fits between them).
        dt = std::max (dt, -d.box.getX());
        if (lim.duration > 0.0 && d.box.getRight() <= lim.duration)
            dt = std::min (dt, lim.duration - d.box.getRight());
        df = std::max (df, -d.box.getY());
        if (lim.nyquist > 0.0 && d.box.getBottom() <= lim.nyquist)
            df = std::min (df, lim.nyquist - d.box.getBottom());
        if (dt == 0.0 && df == 0.0)
            return d.base;
        return d.base.translatedCopy (dt, df);
    }
    if (d.hit.part != Part::timeEdge && d.hit.part != Part::freqEdge)
        return d.base;
    const auto [k, anchor] = stretchOf (d, t, f, proportional, lim);
    if (std::abs (k - 1.0) < 1e-12)
        return d.base;
    if (d.hit.part == Part::timeEdge)
        return d.base.scaledAboutCopy (anchor, 0.0, k, 1.0);
    return d.base.scaledAboutCopy (0.0, anchor, 1.0, k);
}

} // namespace sc::seledit
