// SpectroCraft - AI control (issue #207): the spectral selection's shapes
// (read them; add a rectangle, an ellipse, a polygon or a Line with its
// points and their sizes; clone at frequency multipliers) and the stored
// selections of the Selection panel (list, read, store - from the current
// selection or from given lines / rectangles -, rename, comment, delete,
// group, ungroup, recall).
#include "control/CommandRegistry.h"
#include "control/ControlState.h"
#include "Application.h"
#include <algorithm>
#include <cmath>

namespace sc::control {

namespace {

Outcome invalid (const juce::String& path, const juce::String& expected, const juce::String& msg)
{
    return Outcome::failure (err::invalidParams, msg, obj ({ { "path", path }, { "expected", expected } }));
}

double r6 (double v) { return std::isfinite (v) ? std::round (v * 1.0e6) / 1.0e6 : 0.0; }

const char* kindName (SpectralShape::Kind k)
{
    switch (k)
    {
        case SpectralShape::Kind::Rect:    return "rect";
        case SpectralShape::Kind::Polygon: return "polygon";
        case SpectralShape::Kind::Stroke:  return "stroke";
        case SpectralShape::Kind::Line:    return "line";
    }
    return "rect";
}

juce::var pointsVar (const std::vector<std::pair<double, double>>& pts, size_t maxPoints = 4000)
{
    juce::Array<juce::var> a;
    const size_t step = pts.size() > maxPoints ? (pts.size() + maxPoints - 1) / maxPoints : 1;
    for (size_t i = 0; i < pts.size(); i += step)
        a.add (arr ({ r6 (pts[i].first), r6 (pts[i].second) }));
    return a;
}

/** One shape as the API shows it: its kind, whether it subtracts, its bounds
    and what defines it (the box, the polygon's points, the Line's points
    with their sizes, the brush stroke's path and size). */
juce::var shapeVar (const SpectralShape& s, int index)
{
    const auto b = s.boundingBox();
    auto v = obj ({ { "index", index }, { "kind", kindName (s.kind) }, { "subtract", s.subtract },
                    { "bounds", obj ({ { "start", r6 (b.getX()) }, { "end", r6 (b.getRight()) },
                                       { "lowHz", r6 (b.getY()) }, { "highHz", r6 (b.getBottom()) } }) } });
    switch (s.kind)
    {
        case SpectralShape::Kind::Rect:
            set (v, "start", r6 (s.t0)); set (v, "end", r6 (s.t1));
            set (v, "lowHz", r6 (s.f0)); set (v, "highHz", r6 (s.f1));
            break;
        case SpectralShape::Kind::Polygon:
            set (v, "points", pointsVar (s.pts));
            break;
        case SpectralShape::Kind::Line:
        {
            // Each point: where it was clicked and its size (issue #207).
            juce::Array<juce::var> a;
            for (const auto& bar : s.bars)
                a.add (obj ({ { "t", r6 (bar.t) }, { "f", r6 (bar.f) }, { "lowHz", r6 (bar.lo) }, { "highHz", r6 (bar.hi) },
                              { "halfHeightHz", r6 (0.5 * (bar.hi - bar.lo)) }, { "halfWidthSec", r6 (bar.w) } }));
            set (v, "points", a);
            set (v, "smooth", s.smooth);   // issue #226: a curve through the points
            break;
        }
        case SpectralShape::Kind::Stroke:
            set (v, "points", pointsVar (s.pts));
            set (v, "radiusPct", r6 (s.strokeRadiusPct * 100.0));
            if (s.strokeRadiusHz > 0.0) set (v, "radiusHz", r6 (s.strokeRadiusHz));
            break;
    }
    return v;
}

juce::var selectionVar (const SpectralSelection& sel)
{
    juce::Array<juce::var> shapes;
    for (int i = 0; i < sel.count(); ++i)
        shapes.add (shapeVar (sel.shapes()[(size_t) i], i));
    return obj ({ { "count", sel.count() }, { "shapes", shapes } });
}

/** "replace" (the default, as a plain drag), "add" (Shift) or "subtract" (Ctrl). */
struct Mode { bool subtract = false, replace = true; };
Mode modeOf (Context& ctx)
{
    const auto m = ctx.str ("mode", "replace");
    return { m == "subtract", m == "replace" };
}

bool inRange (double v, double lo, double hi) { return std::isfinite (v) && v >= lo && v <= hi; }

/** A time / frequency pair: [t, f] or {"t": .., "f": ..}. */
bool pointOf (const juce::var& p, double& t, double& f)
{
    if (p.isArray() && p.size() >= 2)
    {
        if (!(p[0].isDouble() || p[0].isInt() || p[0].isInt64()) || !(p[1].isDouble() || p[1].isInt() || p[1].isInt64()))
            return false;
        t = (double) p[0]; f = (double) p[1];
        return true;
    }
    if (isObj (p) && p.hasProperty ("t") && p.hasProperty ("f"))
    {
        t = (double) p.getProperty ("t", 0.0); f = (double) p.getProperty ("f", 0.0);
        return true;
    }
    return false;
}

/** The points of a Line: [t, f], [t, f, halfHeightHz] or {t, f, halfHeightHz
    | lowHz + highHz, halfWidthSec}. A point without a size takes the brush's
    (Selection > brush size, selection.brush). */
bool lineBarsOf (Application& app, const juce::var& pts, const juce::String& path,
                 std::vector<SpectralShape::LineBar>& out, Outcome& bad, double defaultHalfHz = -1.0)
{
    out.clear();
    const double dur = app.audioEngine().duration();
    const double nyq = 0.5 * app.audioEngine().sampleRate();
    if (!pts.isArray() || pts.size() < 2)
    {
        bad = invalid (path, "an array of 2 or more points", "a line needs two points at least");
        return false;
    }
    if (pts.size() > 10000)
    {
        bad = invalid (path, "at most 10000 points", "too many points");
        return false;
    }
    for (int i = 0; i < pts.size(); ++i)
    {
        const auto& p = pts[i];
        const juce::String pp = path + "[" + juce::String (i) + "]";
        double t = 0.0, f = 0.0;
        if (!pointOf (p, t, f))
        {
            bad = invalid (pp, "[t, f, halfHeightHz?] or {t, f, halfHeightHz?, lowHz?, highHz?, halfWidthSec?}", "not a point");
            return false;
        }
        if (!inRange (t, 0.0, dur) || !inRange (f, 0.0, nyq))
        {
            bad = invalid (pp, "t in 0.." + juce::String (dur) + " s, f in 0.." + juce::String (nyq) + " Hz",
                           "the point is outside the file");
            return false;
        }
        auto bar = SpectralShape::lineBarFor (t, f, app.brushRadiusPct(), app.brushRadiusHz());
        double half = -1.0;
        if (p.isArray() && p.size() >= 3) half = (double) p[2];
        if (isObj (p))
        {
            if (p.hasProperty ("halfHeightHz")) half = (double) p.getProperty ("halfHeightHz", -1.0);
            if (p.hasProperty ("lowHz") || p.hasProperty ("highHz"))
            {
                const double lo = (double) p.getProperty ("lowHz", bar.lo), hi = (double) p.getProperty ("highHz", bar.hi);
                if (!inRange (lo, 0.0, f) || !inRange (hi, f, nyq))
                {
                    bad = invalid (pp, "0 <= lowHz <= f <= highHz <= " + juce::String (nyq), "the point's bar is not around it");
                    return false;
                }
                bar.lo = lo; bar.hi = hi;
            }
            if (p.hasProperty ("halfWidthSec"))
            {
                const double w = (double) p.getProperty ("halfWidthSec", 0.0);
                if (!inRange (w, 0.0, std::max (dur, 1.0)))
                {
                    bad = invalid (pp + ".halfWidthSec", ">= 0", "the point's half-width is out of range");
                    return false;
                }
                bar.w = w;
            }
        }
        // Issue #266: a line's own half-height for its points given without
        // a size (instead of the brush's, which may follow the frequency).
        const bool sized = half >= 0.0 || (p.isArray() && p.size() >= 3)
                           || (isObj (p) && (p.hasProperty ("lowHz") || p.hasProperty ("highHz")));
        if (! sized && defaultHalfHz >= 0.0) half = defaultHalfHz;
        if (half >= 0.0 || (p.isArray() && p.size() >= 3))
        {
            if (!inRange (half, 0.0, nyq))
            {
                bad = invalid (pp, "halfHeightHz in 0.." + juce::String (nyq), "the point's size is out of range");
                return false;
            }
            bar = SpectralShape::lineBarWithHalfHeight (bar, half);
            bar.hi = std::min (bar.hi, nyq);
        }
        out.push_back (bar);
    }
    return true;
}

bool rectOf (Application& app, const juce::var& r, const juce::String& path, double& t0, double& t1, double& f0, double& f1,
             Outcome& bad)
{
    const double dur = app.audioEngine().duration();
    const double nyq = 0.5 * app.audioEngine().sampleRate();
    auto num = [&] (const char* k, double def) { const auto v = r.getProperty (k, def); return (double) v; };
    if (!isObj (r))
    {
        bad = invalid (path, "{start, end, lowHz, highHz}", "not a rectangle");
        return false;
    }
    t0 = num ("start", 0.0); t1 = num ("end", dur); f0 = num ("lowHz", 0.0); f1 = num ("highHz", nyq);
    if (!inRange (t0, 0.0, dur) || !inRange (t1, t0, dur) || t1 <= t0)
    {
        bad = invalid (path + ".end", "0 <= start < end <= " + juce::String (dur), "the time range is empty or outside the file");
        return false;
    }
    if (!inRange (f0, 0.0, nyq) || !inRange (f1, f0, nyq) || f1 <= f0)
    {
        bad = invalid (path + ".highHz", "0 <= lowHz < highHz <= " + juce::String (nyq), "the frequency range is empty or outside the file");
        return false;
    }
    return true;
}

void selectionChanged (Context& ctx)
{
    ctx.app.refreshSpectralSelectionUI();   // the time selection mirrors it, the views repaint
}

Outcome spectralResult (Context& ctx)
{
    auto v = selectionVar (ctx.doc->spectralSel);
    set (v, "time", obj ({ { "start", r6 (ctx.app.selection.getStart()) }, { "end", r6 (ctx.app.selection.getEnd()) } }));
    return Outcome::success (v);
}

// ---------------------------------------------------------------- the spectral selection

Outcome getSpectralCmd (Context& ctx) { return spectralResult (ctx); }

Outcome addRectCmd (Context& ctx)
{
    double t0, t1, f0, f1;
    Outcome bad;
    if (!rectOf (ctx.app, ctx.params, "", t0, t1, f0, f1, bad)) return bad;
    const auto m = modeOf (ctx);
    if (ctx.str ("shape", "rect") == "ellipse")
        ctx.doc->spectralSel.addEllipse (t0, t1, f0, f1, m.subtract, m.replace);
    else
        ctx.doc->spectralSel.addRect (t0, t1, f0, f1, m.subtract, m.replace);
    selectionChanged (ctx);
    return spectralResult (ctx);
}

Outcome addPolygonCmd (Context& ctx)
{
    const auto pts = ctx.get ("points");
    const double dur = ctx.app.audioEngine().duration(), nyq = 0.5 * ctx.app.audioEngine().sampleRate();
    std::vector<std::pair<double, double>> v;
    for (int i = 0; i < pts.size() && i < 10000; ++i)
    {
        double t = 0, f = 0;
        if (!pointOf (pts[i], t, f) || !inRange (t, 0.0, dur) || !inRange (f, 0.0, nyq))
            return invalid ("points[" + juce::String (i) + "]", "[t, f] inside the file", "not a point of the file");
        v.emplace_back (t, f);
    }
    if (v.size() < 3) return invalid ("points", "3 or more points", "a polygon needs three points at least");
    const auto m = modeOf (ctx);
    ctx.doc->spectralSel.addPolygon (std::move (v), m.subtract, m.replace);
    selectionChanged (ctx);
    return spectralResult (ctx);
}

Outcome addLineCmd (Context& ctx)
{
    std::vector<SpectralShape::LineBar> bars;
    Outcome bad;
    if (!lineBarsOf (ctx.app, ctx.get ("points"), "points", bars, bad)) return bad;
    const auto m = modeOf (ctx);
    // Issue #226: smooth as Selection > Smooth Line unless given.
    ctx.doc->spectralSel.addLine (std::move (bars), m.subtract, m.replace, ctx.flag ("smooth", ctx.app.smoothLine()));
    selectionChanged (ctx);
    return spectralResult (ctx);
}

Outcome cloneCmd (Context& ctx)
{
    std::vector<double> mult;
    const auto a = ctx.get ("multipliers");
    for (int i = 0; i < a.size(); ++i) mult.push_back ((double) a[i]);
    if (mult.size() > 64) return invalid ("multipliers", "at most 64 multipliers", "too many multipliers");
    for (size_t i = 0; i < mult.size(); ++i)
        if (!(mult[i] > 0.0 && mult[i] <= 1000.0))
            return invalid ("multipliers[" + juce::String ((int) i) + "]", "> 0 and <= 1000", "a multiplier is out of range");
    // Each call copies every shape once per multiplier: keep the selection
    // to a size the views can still draw.
    if ((double) ctx.doc->spectralSel.count() * (double) (1 + mult.size()) > 10000.0)
        return Outcome::failure (err::failed, "the selection would have more than 10000 shapes",
                                 obj ({ { "hint", "fewer multipliers, or a simpler selection" } }));
    std::string e;
    if (!ctx.app.cloneAndMultiplySelection (mult, &e))
        return Outcome::failure (err::failed, juce::String (e).isNotEmpty() ? juce::String (e) : juce::String ("could not clone"),
                                 obj ({ { "hint", "needs a spectral selection; multipliers > 0" } }));
    return spectralResult (ctx);
}

// ---------------------------------------------------------------- stored selections

int storedIndexOf (Context& ctx, Outcome& bad)
{
    auto& list = ctx.doc->savedSelections;
    if (ctx.has ("name") && !ctx.has ("index"))
    {
        const auto n = ctx.str ("name");
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i].name == n) return (int) i;
        bad = invalid ("name", "a stored selection's name (selections.list)", "no stored selection named \"" + n + "\"");
        return -1;
    }
    const int i = ctx.integer ("index", -1);
    if (i < 0 || i >= (int) list.size())
    {
        bad = invalid ("index", "0.." + juce::String ((int) list.size() - 1), list.empty() ? "there are no stored selections"
                                                                                                : "no stored selection at that index");
        return -1;
    }
    return i;
}

juce::var storedVar (const FileDoc& d, int i, bool withShapes)
{
    const auto& s = d.savedSelections[(size_t) i];
    juce::Rectangle<double> b;
    for (const auto& sh : s.data.shapes())
        b = b.isEmpty() ? sh.boundingBox() : b.getUnion (sh.boundingBox());
    auto v = obj ({ { "index", i }, { "name", s.name }, { "comment", s.comment }, { "group", s.group },
                    { "groupName", s.group != 0 ? juce::var (d.selectionGroups.nameOf (s.group)) : juce::var() },
                    { "shapes", s.data.count() },
                    { "bounds", obj ({ { "start", r6 (b.getX()) }, { "end", r6 (b.getRight()) },
                                       { "lowHz", r6 (b.getY()) }, { "highHz", r6 (b.getBottom()) } }) } });
    if (withShapes)
        set (v, "selection", selectionVar (s.data));
    return v;
}

void storedChanged (Context& ctx)
{
    ctx.doc->metaDirty = true;   // saved with the file's metadata
    if (ctx.app.onSavedSelectionsChanged) ctx.app.onSavedSelectionsChanged();
    if (ctx.app.onStateChange) ctx.app.onStateChange();
}

Outcome storedListCmd (Context& ctx)
{
    juce::Array<juce::var> a, groups;
    for (int i = 0; i < (int) ctx.doc->savedSelections.size(); ++i)
        a.add (storedVar (*ctx.doc, i, false));
    std::vector<int> seen;
    for (const auto& s : ctx.doc->savedSelections)
        if (s.group != 0 && std::find (seen.begin(), seen.end(), s.group) == seen.end())
        {
            seen.push_back (s.group);
            groups.add (obj ({ { "group", s.group }, { "name", ctx.doc->selectionGroups.nameOf (s.group) } }));
        }
    return Outcome::success (obj ({ { "doc", ctx.doc->id }, { "selections", a }, { "groups", groups } }));
}

Outcome storedGetCmd (Context& ctx)
{
    Outcome bad;
    const int i = storedIndexOf (ctx, bad);
    if (i < 0) return bad;
    return Outcome::success (storedVar (*ctx.doc, i, true));
}

juce::String nextStoredName (const FileDoc& d)
{
    for (int i = 1;; ++i)
    {
        const juce::String cand = "Selection " + juce::String (i).paddedLeft ('0', 2);
        bool used = false;
        for (const auto& e : d.savedSelections)
            if (e.name == cand) { used = true; break; }
        if (!used) return cand;
    }
}

Outcome storeCmd (Context& ctx)
{
    // From given lines / rectangles (issue #207), else the current selection
    // (as the Selection panel's Store: a time range alone becomes a full
    // height band).
    SpectralSelection data;
    const auto lines = ctx.get ("lines"), rects = ctx.get ("rects");
    if (lines.isArray() || rects.isArray())
    {
        for (int i = 0; i < rects.size(); ++i)
        {
            double t0, t1, f0, f1;
            Outcome bad;
            if (!rectOf (ctx.app, rects[i], "rects[" + juce::String (i) + "]", t0, t1, f0, f1, bad)) return bad;
            data.addRect (t0, t1, f0, f1, false, false);
        }
        for (int i = 0; i < lines.size(); ++i)
        {
            std::vector<SpectralShape::LineBar> bars;
            Outcome bad;
            if (!lineBarsOf (ctx.app, lines[i], "lines[" + juce::String (i) + "]", bars, bad,
                             ctx.num ("halfHeightHz", -1.0)))
                return bad;
            data.addLine (std::move (bars), false, false, ctx.flag ("smooth", ctx.app.smoothLine()));
        }
        if (data.empty()) return invalid ("lines", "one line or rectangle at least", "nothing to store");
    }
    else if (!ctx.doc->spectralSel.empty())
        data = ctx.doc->spectralSel;
    else if (ctx.app.selection.getLength() > 0.0)
        data.addRect (ctx.app.selection.getStart(), ctx.app.selection.getEnd(), 0.0,
                      0.5 * ctx.app.audioEngine().sampleRate(), false);
    else
        return Outcome::failure (err::failed, "nothing to store: no selection",
                                 obj ({ { "hint", "make a selection first, or pass lines / rects" } }));

    SavedSpectralSelection s;
    s.name = ctx.str ("name").trim();
    if (s.name.isEmpty()) s.name = nextStoredName (*ctx.doc);
    s.comment = ctx.str ("comment");
    s.data = std::move (data);
    ctx.doc->addSavedSelection (std::move (s));
    storedChanged (ctx);
    return Outcome::success (storedVar (*ctx.doc, (int) ctx.doc->savedSelections.size() - 1, false));
}

// Issue #266: several stored selections in one call, each its own entry
// (selections.store's geometry: lines and / or rects, name, comment, smooth,
// halfHeightHz). The whole batch is checked first: one bad entry stores none.
Outcome storeManyCmd (Context& ctx)
{
    const auto list = ctx.get ("selections");
    if (!list.isArray() || list.size() == 0)
        return invalid ("selections", "an array of one entry or more", "nothing to store");
    if (list.size() > 1000)
        return invalid ("selections", "at most 1000 entries", "too many entries");
    const bool smoothDefault = ctx.flag ("smooth", ctx.app.smoothLine());
    const double halfDefault = ctx.num ("halfHeightHz", -1.0);
    std::vector<SavedSpectralSelection> made;
    juce::StringArray names;
    for (const auto& s : ctx.doc->savedSelections) names.add (s.name);
    for (int k = 0; k < list.size(); ++k)
    {
        const auto& e = list[k];
        const juce::String path = "selections[" + juce::String (k) + "]";
        if (!isObj (e))
            return invalid (path, "{name?, comment?, lines?, rects?, smooth?, halfHeightHz?}", "not an entry");
        const auto lines = e.getProperty ("lines", {}), rects = e.getProperty ("rects", {});
        if (!lines.isArray() && !rects.isArray())
            return invalid (path, "lines and / or rects", "an entry needs its geometry");
        const bool smooth = e.hasProperty ("smooth") ? (bool) e.getProperty ("smooth", false) : smoothDefault;
        const double half = e.hasProperty ("halfHeightHz") ? (double) e.getProperty ("halfHeightHz", -1.0) : halfDefault;
        SpectralSelection data;
        for (int i = 0; i < rects.size(); ++i)
        {
            double t0, t1, f0, f1;
            Outcome bad;
            if (!rectOf (ctx.app, rects[i], path + ".rects[" + juce::String (i) + "]", t0, t1, f0, f1, bad)) return bad;
            data.addRect (t0, t1, f0, f1, false, false);
        }
        for (int i = 0; i < lines.size(); ++i)
        {
            std::vector<SpectralShape::LineBar> bars;
            Outcome bad;
            if (!lineBarsOf (ctx.app, lines[i], path + ".lines[" + juce::String (i) + "]", bars, bad, half)) return bad;
            data.addLine (std::move (bars), false, false, smooth);
        }
        if (data.empty()) return invalid (path, "one line or rectangle at least", "nothing to store");
        SavedSpectralSelection sel;
        sel.name = e.getProperty ("name", juce::String()).toString().trim();
        if (sel.name.isEmpty())
            for (int n = 1;; ++n)   // the next free "Selection NN", the batch's own names counted
            {
                const juce::String cand = "Selection " + juce::String (n).paddedLeft ('0', 2);
                if (!names.contains (cand)) { sel.name = cand; break; }
            }
        names.add (sel.name);
        sel.comment = e.getProperty ("comment", juce::String()).toString();
        sel.data = std::move (data);
        made.push_back (std::move (sel));
    }
    juce::Array<juce::var> out;
    for (auto& sel : made)
    {
        ctx.doc->addSavedSelection (std::move (sel));
        out.add (storedVar (*ctx.doc, (int) ctx.doc->savedSelections.size() - 1, false));
    }
    storedChanged (ctx);
    return Outcome::success (obj ({ { "doc", ctx.doc->id }, { "stored", out }, { "count", (int) made.size() },
                                    { "total", (int) ctx.doc->savedSelections.size() } }));
}

Outcome storedDuplicateCmd (Context& ctx)
{
    // A copy of a stored selection, after the original (its group too).
    Outcome bad;
    const int i = storedIndexOf (ctx, bad);
    if (i < 0) return bad;
    SavedSpectralSelection copy = ctx.doc->savedSelections[(size_t) i];
    copy.name = ctx.str ("newName").trim();
    if (copy.name.isEmpty())
    {
        copy.name = ctx.doc->savedSelections[(size_t) i].name + " copy";
        for (int k = 2;; ++k)
        {
            bool used = false;
            for (const auto& e : ctx.doc->savedSelections) used = used || e.name == copy.name;
            if (!used) break;
            copy.name = ctx.doc->savedSelections[(size_t) i].name + " copy " + juce::String (k);
        }
    }
    ctx.doc->savedSelections.insert (ctx.doc->savedSelections.begin() + i + 1, std::move (copy));
    storedChanged (ctx);
    return Outcome::success (storedVar (*ctx.doc, i + 1, false));
}

Outcome storedEditCmd (Context& ctx)
{
    Outcome bad;
    const int i = storedIndexOf (ctx, bad);
    if (i < 0) return bad;
    auto& s = ctx.doc->savedSelections[(size_t) i];
    if (ctx.has ("newName"))
    {
        const auto n = ctx.str ("newName").trim();
        if (n.isEmpty()) return invalid ("newName", "a non-empty name", "a stored selection keeps a name");
        s.name = n;
    }
    if (ctx.has ("comment")) s.comment = ctx.str ("comment");
    storedChanged (ctx);
    return Outcome::success (storedVar (*ctx.doc, i, false));
}

bool indicesOf (Context& ctx, std::vector<int>& out, Outcome& bad)
{
    out.clear();
    const auto a = ctx.get ("indices");
    const int n = (int) ctx.doc->savedSelections.size();
    for (int k = 0; k < a.size(); ++k)
    {
        const int i = (int) a[k];
        if (i < 0 || i >= n)
        {
            bad = invalid ("indices[" + juce::String (k) + "]", "0.." + juce::String (n - 1), "no stored selection at that index");
            return false;
        }
        if (std::find (out.begin(), out.end(), i) == out.end()) out.push_back (i);
    }
    return true;
}

Outcome storedDeleteCmd (Context& ctx)
{
    std::vector<int> rows;
    Outcome bad;
    if (ctx.has ("indices"))
    {
        if (!indicesOf (ctx, rows, bad)) return bad;
    }
    else
    {
        const int i = storedIndexOf (ctx, bad);
        if (i < 0) return bad;
        rows.push_back (i);
    }
    std::sort (rows.begin(), rows.end(), std::greater<int>());
    for (int r : rows)
        ctx.doc->savedSelections.erase (ctx.doc->savedSelections.begin() + r);
    storedChanged (ctx);
    return Outcome::success (obj ({ { "deleted", (int) rows.size() }, { "count", (int) ctx.doc->savedSelections.size() } }));
}

Outcome storedGroupCmd (Context& ctx)
{
    std::vector<int> items;
    Outcome bad;
    if (!indicesOf (ctx, items, bad)) return bad;
    if (items.size() < 2) return invalid ("indices", "two stored selections or more", "a group needs two members");
    ctx.app.groupSavedSelections (items);
    const int g = ctx.doc->savedSelections[(size_t) items.front()].group;
    if (ctx.has ("groupName") && g != 0)
        ctx.app.renameSelectionGroup (g, ctx.str ("groupName"));
    storedChanged (ctx);
    return Outcome::success (obj ({ { "group", g }, { "name", ctx.doc->selectionGroups.nameOf (g) },
                                    { "members", (int) items.size() } }));
}

Outcome storedUngroupCmd (Context& ctx)
{
    std::vector<int> items;
    Outcome bad;
    if (!indicesOf (ctx, items, bad)) return bad;
    if (items.empty()) return invalid ("indices", "one stored selection or more", "nothing to ungroup");
    ctx.app.ungroupSavedSelections (items);
    storedChanged (ctx);
    return storedListCmd (ctx);
}

Outcome storedRenameGroupCmd (Context& ctx)
{
    const int g = ctx.integer ("group", 0);
    bool found = false;
    for (const auto& s : ctx.doc->savedSelections) found = found || s.group == g;
    if (g <= 0 || !found) return invalid ("group", "a group id (selections.list)", "no such group");
    ctx.app.renameSelectionGroup (g, ctx.str ("name"));
    storedChanged (ctx);
    return Outcome::success (obj ({ { "group", g }, { "name", ctx.doc->selectionGroups.nameOf (g) } }));
}

Outcome storedRecallCmd (Context& ctx)
{
    // As the Selection panel's Recall: the stored shapes become the current
    // spectral selection (a group: pass each member's index).
    std::vector<int> items;
    Outcome bad;
    if (ctx.has ("indices"))
    {
        if (!indicesOf (ctx, items, bad)) return bad;
    }
    else
    {
        const int i = storedIndexOf (ctx, bad);
        if (i < 0) return bad;
        items.push_back (i);
    }
    if (items.empty()) return invalid ("indices", "one stored selection or more", "nothing to recall");
    SpectralSelection sel;
    for (int i : items)
        sel.appendShapesFrom (ctx.doc->savedSelections[(size_t) i].data);
    ctx.app.setSpectralSelectionFrom (sel);
    return spectralResult (ctx);
}

std::vector<ParamSpec> whichStored()
{
    return { P ("index", PType::Integer).min (0).describe ("Index in selections.list"),
             P ("name", PType::String).describe ("Or the stored selection's name") };
}

std::vector<ParamSpec> plus (std::vector<ParamSpec> a, std::initializer_list<ParamSpec> b)
{
    for (const auto& x : b) a.push_back (x);
    return a;
}

} // namespace

void registerSelectionCommands (CommandRegistry& r)
{
    const auto mode = P ("mode", PType::String).oneOf ({ "replace", "add", "subtract" }).def ("replace")
                          .describe ("replace the selection (a plain drag), add to it (Shift) or subtract (Ctrl)");
    const auto linePoints = P ("points", PType::Array).req()
        .describe ("Two or more points: [t, f], [t, f, halfHeightHz] or {t, f, halfHeightHz | lowHz + highHz, halfWidthSec}; "
                   "seconds and Hz; a point without a size takes the brush's (selection.brush)");

    r.add ({ "selection.getSpectral", "The spectral selection's shapes: kind, bounds, rectangle box, polygon points, "
                                      "Line points with their sizes, brush strokes", "selection",
             {}, {}, NeedsDoc | Query, {}, getSpectralCmd });
    r.add ({ "selection.addRect", "Add a rectangle (or an ellipse) to the spectral selection, as the Marquee tool", "selection",
             { P ("start", PType::Number).req().min (0), P ("end", PType::Number).req().min (0),
               P ("lowHz", PType::Number).req().min (0), P ("highHz", PType::Number).req().min (0),
               P ("shape", PType::String).oneOf ({ "rect", "ellipse" }).def ("rect"), mode },
             {}, NeedsDoc, {}, addRectCmd });
    r.add ({ "selection.addPolygon", "Add a polygon ([t, f] corners) to the spectral selection, as the Lasso's Alt polygon", "selection",
             { P ("points", PType::Array).req().describe ("Three or more [t, f] corners (seconds, Hz)"), mode },
             {}, NeedsDoc, {}, addPolygonCmd });
    const auto smooth = P ("smooth", PType::Boolean)
        .describe ("A smooth curve through the points (true) or straight segments; default: Selection > Smooth Line");
    r.add ({ "selection.addLine", "Add a Line (points, each with its bar's size) to the spectral selection, as the Line tool", "selection",
             { linePoints, smooth, mode }, {}, NeedsDoc, {}, addLineCmd });
    r.add ({ "selection.clone", "Clone & Multiply: add copies of the spectral selection at frequency multipliers "
                                "(the original stays)", "selection",
             { P ("multipliers", PType::Array).req().items (PType::Number, 0.0).describe ("e.g. [2, 3] for the 2nd and 3rd harmonics") },
             {}, NeedsDoc, {}, cloneCmd });

    r.add ({ "selections.list", "Stored selections of the Selection panel (name, comment, group, bounds)", "selections",
             {}, {}, NeedsDoc | Query, {}, storedListCmd });
    r.add ({ "selections.get", "One stored selection with its shapes (as selection.getSpectral)", "selections",
             whichStored(), {}, NeedsDoc | Query, {}, storedGetCmd });
    r.add ({ "selections.store", "Store a selection: the current one, or one made of the given lines / rectangles", "selections",
             { P ("name", PType::String).describe ("Default: Selection NN"), P ("comment", PType::String),
               P ("lines", PType::Array).describe ("Lines, each an array of points as selection.addLine"), smooth,
               P ("rects", PType::Array).describe ("Rectangles {start, end, lowHz, highHz}"),
               P ("halfHeightHz", PType::Number).min (0)
                   .describe ("Half-height (Hz) of the points given without a size (default: the brush's; issue #266)") },
             {}, NeedsDoc, {}, storeCmd });
    r.add ({ "selections.storeMany", "Store several selections, each its own stored selection (as selections.store); "
                                     "the batch is checked first: one bad entry stores none", "selections",
             { P ("selections", PType::Array).req()
                   .describe ("Entries {name?, comment?, lines?, rects?, smooth?, halfHeightHz?}: lines / rects as selections.store"),
               P ("smooth", PType::Boolean).describe ("Default for the entries without their own (default: Selection > Smooth Line)"),
               P ("halfHeightHz", PType::Number).min (0)
                   .describe ("Default half-height (Hz) of the points given without a size (default: the brush's)") },
             {}, NeedsDoc, {}, storeManyCmd });
    r.add ({ "selections.duplicate", "Copy a stored selection (placed after it)", "selections",
             plus (whichStored(), { P ("newName", PType::String).describe ("Default: \"<name> copy\"") }),
             {}, NeedsDoc, {}, storedDuplicateCmd });
    r.add ({ "selections.edit", "Rename a stored selection and / or change its comment", "selections",
             plus (whichStored(), { P ("newName", PType::String), P ("comment", PType::String) }),
             {}, NeedsDoc, { "selections.rename" }, storedEditCmd });
    r.add ({ "selections.delete", "Delete stored selections (by index, name or indices)", "selections",
             plus (whichStored(), { P ("indices", PType::Array).items (PType::Integer, 0.0) }),
             {}, NeedsDoc, {}, storedDeleteCmd });
    r.add ({ "selections.group", "Group stored selections (two or more): one row in the panel, recalled together", "selections",
             { P ("indices", PType::Array).req().items (PType::Integer, 0.0), P ("groupName", PType::String) },
             {}, NeedsDoc, {}, storedGroupCmd });
    r.add ({ "selections.ungroup", "Free every group the given stored selections belong to", "selections",
             { P ("indices", PType::Array).req().items (PType::Integer, 0.0) }, {}, NeedsDoc, {}, storedUngroupCmd });
    r.add ({ "selections.renameGroup", "Rename a group of stored selections (empty: back to Group N)", "selections",
             { P ("group", PType::Integer).req().min (1), P ("name", PType::String).req() }, {}, NeedsDoc, {}, storedRenameGroupCmd });
    r.add ({ "selections.recall", "Make stored selections the current spectral selection (Recall)", "selections",
             plus (whichStored(), { P ("indices", PType::Array).items (PType::Integer, 0.0) }),
             {}, NeedsDoc, {}, storedRecallCmd });
}

} // namespace sc::control
