#pragma once
// SpectroCraft - how an edit moved the time of a file: the old time -> new
// time function of a change of duration, and its inverse. Everything tied to
// the timeline follows it (FileDoc::remapForWarp): a uniform stretch, or the
// cuts and repeats of Content Aware Time Scale (issue #316).
#include <algorithm>
#include <functional>

namespace sc
{
struct TimeWarp
{
    std::function<double (double)> forward;   // old time -> new time, never decreasing
    std::function<double (double)> inverse;   // new time -> the old time found there

    /** [a, bOld] stretched to [a, bNew]; what comes after shifts. */
    static TimeWarp stretch (double a, double bOld, double bNew)
    {
        const double k = bOld > a ? (bNew - a) / (bOld - a) : 1.0;
        TimeWarp w;
        w.forward = [=] (double t)
        {
            if (t <= a) return t;
            if (t >= bOld) return t + (bNew - bOld);
            return a + (t - a) * k;
        };
        w.inverse = [=] (double t)
        {
            if (t <= a) return t;
            if (t < bNew) return a + (t - a) / std::max (1e-30, k);
            return t - (bNew - bOld);
        };
        return w;
    }
};
} // namespace sc
