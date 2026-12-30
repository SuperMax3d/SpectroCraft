#pragma once
// SpectroCraft - collapsible sections on the time axis (issue #283).
//
// A section is a time range of the file, marked on the time ruler, that can be
// collapsed: the views then skip its time (the ruler jumps from its start to
// its end) and an icon stays where it was, to expand it again. The audio is
// still there: a selection made across a collapsed section takes its data, and
// every edit, play or analysis works on the real timeline. The list belongs to
// the file and is saved with its metadata (key "collapsibleSections", each
// section's collapsed state included); the sections follow the edits that move
// time, like the markers.
//
// Fold is the mapping between the file's time ("real") and the time shown on
// the axis, where every collapsed range takes no room. Header-only and free of
// any UI or Application: FileDoc (also built by the mobile app) keeps the list.
#include <JuceHeader.h>
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace sc::csec
{
struct Section
{
    double start = 0.0, end = 0.0;   // seconds, start < end
    bool collapsed = false;

    double length() const { return end - start; }
    bool operator== (const Section& o) const
    { return start == o.start && end == o.end && collapsed == o.collapsed; }
    bool operator!= (const Section& o) const { return ! (*this == o); }
};

/** The shortest section that can be made (a click without a drag is no range). */
inline constexpr double kMinSectionSecs = 1e-4;

/** The time shown on the axis with the collapsed ranges taken out. */
struct Fold
{
    /** The collapsed ranges, sorted, merged where they touch or overlap. */
    std::vector<std::pair<double, double>> gaps;
    /** The time hidden before each gap (as many as gaps; of() fills it): a
        file can have hundreds of sections (issue #316). */
    std::vector<double> hidden;

    bool empty() const { return gaps.empty(); }

    static Fold of (const std::vector<Section>& sections)
    {
        std::vector<std::pair<double, double>> g;
        for (const auto& s : sections)
            if (s.collapsed && s.end > s.start)
                g.push_back ({ s.start, s.end });
        std::sort (g.begin(), g.end());
        Fold f;
        for (const auto& r : g)
        {
            if (! f.gaps.empty() && r.first <= f.gaps.back().second)
                f.gaps.back().second = std::max (f.gaps.back().second, r.second);
            else
                f.gaps.push_back (r);
        }
        double h = 0.0;
        for (const auto& r : f.gaps)
        {
            f.hidden.push_back (h);
            h += r.second - r.first;
        }
        return f;
    }

    /** The real time hidden before t (inside a collapsed range: up to t). */
    double hiddenBefore (double t) const
    {
        const size_t n = gapsBefore (t);   // the gaps that start before t
        return n == 0 ? 0.0 : hidden[n - 1] + (std::min (t, gaps[n - 1].second) - gaps[n - 1].first);
    }
    /** Real time -> shown time. A time inside a collapsed range shows where
        the range was (its start's shown time). */
    double toShown (double t) const { return t - hiddenBefore (t); }

    /** Shown time -> real time. Where a collapsed range was, the range's start,
        or its end with `afterGap` (a window that starts there). */
    double toReal (double s, bool afterGap = false) const
    {
        // The first gap that shows at s or later (a gap shows at a - hidden).
        size_t lo = 0, hi = gaps.size();
        while (lo < hi)
        {
            const size_t mid = (lo + hi) / 2;
            if (gaps[mid].first - hidden[mid] < s) lo = mid + 1; else hi = mid;
        }
        if (lo < gaps.size() && gaps[lo].first - hidden[lo] == s)
            return afterGap ? gaps[lo].second : gaps[lo].first;
        return lo == 0 ? s : s + hidden[lo - 1] + (gaps[lo - 1].second - gaps[lo - 1].first);
    }

    /** True strictly inside a collapsed range. */
    bool hides (double t) const
    {
        const size_t n = gapsBefore (t);
        return n > 0 && t < gaps[n - 1].second;
    }

    /** The shown length of [t0, t1]. */
    double shownSpan (double t0, double t1) const { return toShown (t1) - toShown (t0); }

    /** The visible parts of [t0, t1] in real time, in order (none when all of
        it is collapsed). */
    std::vector<std::pair<double, double>> pieces (double t0, double t1) const
    {
        std::vector<std::pair<double, double>> out;
        double cur = t0;
        for (const auto& [a, b] : gaps)
        {
            if (b <= cur) continue;
            if (a >= t1) break;
            if (a > cur) out.push_back ({ cur, a });
            cur = std::max (cur, b);
        }
        if (cur < t1) out.push_back ({ cur, t1 });
        return out;
    }

private:
    size_t gapsBefore (double t) const
    {
        return (size_t) (std::lower_bound (gaps.begin(), gaps.end(), t,
                                           [] (const std::pair<double, double>& g, double v) { return g.first < v; })
                         - gaps.begin());
    }
};

/** The window [t0, t1] (real time) moved by `shownDt` seconds of shown time,
    its shown length kept, within the file [0, dur]. Without a collapsed
    section: plain t0 + dt, t1 + dt clamped to the file. */
inline std::pair<double, double> panWindow (const Fold& f, double t0, double t1, double shownDt, double dur)
{
    const double s0 = f.toShown (t0), span = f.toShown (t1) - s0, sDur = f.toShown (dur);
    const double ns = std::clamp (s0 + shownDt, 0.0, std::max (0.0, sDur - span));
    return { f.toReal (ns, true), f.toReal (ns + span) };
}

/** The window zoomed by `factor` (> 1: in) about the point at `ratio` (0..1)
    of its shown length, within [0, dur]; unchanged when that would leave
    nothing. Without a collapsed section: the views' plain zoom. */
inline std::pair<double, double> zoomWindow (const Fold& f, double t0, double t1, double ratio, double factor,
                                             double dur)
{
    const double s0 = f.toShown (t0), span = f.toShown (t1) - s0, sDur = f.toShown (dur);
    const double c = s0 + ratio * span;
    const double newHalf = span * 0.5 / factor;
    double ns = c - newHalf * (2.0 * ratio);
    double ne = c + newHalf * (2.0 - 2.0 * ratio);
    const double w = ne - ns;
    if (ns < 0.0) { ns = 0.0; ne = std::min (w, sDur); }
    if (ne > sDur) { ne = sDur; ns = std::max (0.0, ne - w); }
    if (ne <= ns) return { t0, t1 };
    return { f.toReal (ns, true), f.toReal (ne) };
}

struct SectionList
{
    std::vector<Section> items;   // sorted by start, never overlapping

    bool empty() const { return items.empty(); }
    bool operator== (const SectionList& o) const { return items == o.items; }
    bool operator!= (const SectionList& o) const { return items != o.items; }

    Fold fold() const { return Fold::of (items); }

    /** A new (expanded) section on [a, b]; the sections it overlaps or touches
        are merged into it. Returns its index, -1 when the range is too short. */
    int add (double a, double b)
    {
        if (b < a) std::swap (a, b);
        a = std::max (0.0, a);
        if (! (b - a >= kMinSectionSecs)) return -1;
        Section s { a, b, false };
        std::vector<Section> kept;
        for (const auto& o : items)
        {
            if (o.end < s.start || o.start > s.end) { kept.push_back (o); continue; }
            s.start = std::min (s.start, o.start);
            s.end = std::max (s.end, o.end);
        }
        kept.push_back (s);
        std::sort (kept.begin(), kept.end(), [] (const Section& x, const Section& y) { return x.start < y.start; });
        items = std::move (kept);
        for (int i = 0; i < (int) items.size(); ++i)
            if (items[(size_t) i] == s) return i;
        return -1;
    }

    bool remove (int i)
    {
        if (i < 0 || i >= (int) items.size()) return false;
        items.erase (items.begin() + i);
        return true;
    }

    bool setCollapsed (int i, bool c)
    {
        if (i < 0 || i >= (int) items.size() || items[(size_t) i].collapsed == c) return false;
        items[(size_t) i].collapsed = c;
        return true;
    }

    bool setAllCollapsed (bool c)
    {
        bool changed = false;
        for (auto& s : items)
            if (s.collapsed != c) { s.collapsed = c; changed = true; }
        return changed;
    }

    /** The sections follow an edit of the timeline through W (real time before
        -> after): a section reduced to nothing (all of it deleted) goes. */
    template <typename WarpFn>
    void warp (WarpFn&& W)
    {
        std::vector<Section> kept;
        for (auto s : items)
        {
            s.start = W (s.start);
            s.end = W (s.end);
            if (s.end - s.start >= kMinSectionSecs) kept.push_back (s);
        }
        std::sort (kept.begin(), kept.end(), [] (const Section& x, const Section& y) { return x.start < y.start; });
        items = std::move (kept);
    }

    /** {"items": [{"start": s, "end": s, "collapsed": bool}, ...]} */
    juce::var toVar() const
    {
        juce::Array<juce::var> arr;
        for (const auto& s : items)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("start", s.start);
            o->setProperty ("end", s.end);
            o->setProperty ("collapsed", s.collapsed);
            arr.add (juce::var (o));
        }
        auto* root = new juce::DynamicObject();
        root->setProperty ("items", arr);
        return juce::var (root);
    }

    static void fromVar (const juce::var& v, SectionList& out)
    {
        out.items.clear();
        if (const auto* arr = v.getProperty ("items", {}).getArray())
            for (const auto& e : *arr)
            {
                Section s;
                s.start = (double) e.getProperty ("start", 0.0);
                s.end = (double) e.getProperty ("end", 0.0);
                s.collapsed = (bool) e.getProperty ("collapsed", false);
                if (std::isfinite (s.start) && std::isfinite (s.end) && s.end - s.start >= kMinSectionSecs)
                    out.items.push_back (s);
            }
        std::sort (out.items.begin(), out.items.end(),
                   [] (const Section& x, const Section& y) { return x.start < y.start; });
        // An overlapping list (written by hand) is merged as add() would.
        std::vector<Section> merged;
        for (const auto& s : out.items)
        {
            if (! merged.empty() && s.start <= merged.back().end)
            {
                merged.back().end = std::max (merged.back().end, s.end);
                merged.back().collapsed = merged.back().collapsed || s.collapsed;
            }
            else
                merged.push_back (s);
        }
        out.items = std::move (merged);
    }
};
} // namespace sc::csec
