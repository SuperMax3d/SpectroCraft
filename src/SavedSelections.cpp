// SpectroCraft - named spectral selections: JSON sidecar persistence.
#include "SavedSelections.h"
#include <algorithm>
#include <cmath>

juce::File savedSelectionsSidecarPath (const juce::File& audioFile)
{
    return juce::File (audioFile.getFullPathName() + ".selections.json");
}

static juce::String jsonEscape (const juce::String& s)
{
    juce::String out;
    for (int i = 0; i < s.length(); ++i)
    {
        const char16_t c = s[i];
        switch (c)
        {
            case '"':  out << "\\\""; break;
            case '\\': out << "\\\\"; break;
            case '\n': out << "\\n";  break;
            case '\r': out << "\\r";  break;
            case '\t': out << "\\t";  break;
            // Cast to juce_wchar: on MSVC char16_t is a distinct type and the
            // unqualified `out << c` would pick the numeric overload.
            default:   out << static_cast<juce_wchar> (c); break;
        }
    }
    return out;
}

static juce::String num (double v)
{
    // Fixed precision keeps the files compact and stable across platforms.
    if (!std::isfinite (v)) return "0";
    return juce::String (v, 9);
}

juce::String serialiseSavedSelections (const std::vector<SavedSpectralSelection>& list)
{
    juce::String s = "{ \"version\": 1, \"selections\": [";
    for (size_t i = 0; i < list.size(); ++i)
    {
        const auto& sel = list[i];
        if (i > 0) s += ",";
        s += "\n { \"name\": \"" + jsonEscape (sel.name) + "\""
           + (sel.comment.isEmpty () ? juce::String() : juce::String(", \"comment\": \"")
                                      + jsonEscape (sel.comment) + "\"")
           + (sel.group != 0 ? ", \"group\": " + juce::String (sel.group) : juce::String())
           + ", \"shapes\": [";

        bool firstShape = true;
        for (const auto& sh : sel.data.shapes())
        {
            if (!firstShape) s += ",";
            firstShape = false;
            s += "\n  { \"kind\": \"";
            switch (sh.kind)
            {
                case SpectralShape::Kind::Rect:    s += "rect";   break;
                // A Line (issue #179) is saved as its polygon plus its bars:
                // older versions read the polygon and ignore the bars.
                case SpectralShape::Kind::Polygon:
                case SpectralShape::Kind::Line:    s += "poly";   break;
                default:                           s += "stroke"; break;
            }
            s += "\", \"sub\": " + juce::String (sh.subtract ? 1 : 0);

            switch (sh.kind)
            {
                case SpectralShape::Kind::Rect:
                    s += ", \"t0\": " + num (sh.t0)
                       + ", \"t1\": " + num (sh.t1)
                       + ", \"f0\": " + num (sh.f0)
                       + ", \"f1\": " + num (sh.f1);
                    break;
                case SpectralShape::Kind::Polygon:
                case SpectralShape::Kind::Line:
                    s += ", \"pts\": [";
                    for (size_t p = 0; p < sh.pts.size(); ++p)
                    {
                        if (p > 0) s += ",";
                        s += num (sh.pts[p].first);
                        s += ",";
                        s += num (sh.pts[p].second);
                    }
                    s += "]";
                    if (sh.kind == SpectralShape::Kind::Line)
                    {
                        // Flat [t, f, lo, hi, ...], one group of four per bar.
                        s += ", \"bars\": [";
                        for (size_t b = 0; b < sh.bars.size(); ++b)
                        {
                            const auto& bar = sh.bars[b];
                            if (b > 0) s += ",";
                            s += num (bar.t) + "," + num (bar.f) + "," + num (bar.lo) + "," + num (bar.hi);
                        }
                        s += "]";
                        // Issue #201: the points' half-widths in seconds, one per
                        // bar, apart from "bars" so older readers keep reading it.
                        s += ", \"barw\": [";
                        for (size_t b = 0; b < sh.bars.size(); ++b)
                            s += (b > 0 ? "," : "") + num (sh.bars[b].w);
                        s += "]";
                        if (sh.smooth)   // issue #226: a curve through the points
                            s += ", \"smooth\": 1";
                    }
                    break;
                default:   // Stroke: re-stamped from pts at load time. The
                          // brush size is a percentage of local frequency.
                    s += ", \"pct\": " + num (sh.strokeRadiusPct);
                    if (sh.strokeRadiusHz > 0.0)   // PR #203: a fixed size in Hz
                        s += ", \"hz\": " + num (sh.strokeRadiusHz);
                    s += ", \"pts\": [";
                    for (size_t p = 0; p < sh.pts.size(); ++p)
                    {
                        if (p > 0) s += ",";
                        s += num (sh.pts[p].first);
                        s += ",";
                        s += num (sh.pts[p].second);
                    }
                    s += "]";
                    if (!sh.strokeTimeRadii.empty())
                    {
                        // Issue #201: the round brush's half-width (s) per point.
                        s += ", \"tr\": [";
                        for (size_t p = 0; p < sh.strokeTimeRadii.size(); ++p)
                            s += (p > 0 ? "," : "") + num (sh.strokeTimeRadii[p]);
                        s += "]";
                    }
                    break;
            }
            s += " }";
        }
        s += "\n ]}";
    }
    if (!list.empty())
        s += "\n";
    s += "]}\n";
    return s;
}

// ---------------------------------------------------------------------------
// Parsing. juce::JSON runs in linear time and decodes every escape; the former
// hand-rolled scanner indexed juce::String with operator[], which is O(index)
// on this build's UTF-8 strings (quadratic on files with long strokes).

bool deserialiseSavedSelections (const juce::String& json,
                                 std::vector<SavedSpectralSelection>& out)
{
    out.clear();
    if (json.isEmpty())
        return false;

    const juce::var root = juce::JSON::parse (json);
    const auto* rootObj = root.getDynamicObject();
    if (rootObj == nullptr)
        return false;
    const juce::var selVar = rootObj->getProperties().getWithDefault ("selections", juce::var());
    const auto* sels = selVar.isArray() ? selVar.getArray() : nullptr;
    if (sels == nullptr)
        return false;

    auto isNum = [] (const juce::var& v) { return v.isDouble() || v.isInt() || v.isInt64() || v.isBool(); };
    auto num = [&isNum] (const juce::NamedValueSet& p, const char* key, double& v) -> bool
    {
        const juce::var x = p.getWithDefault (key, juce::var());
        if (!isNum (x)) return false;
        v = x.isBool() ? (static_cast<bool> (x) ? 1.0 : 0.0) : static_cast<double> (x);
        return true;
    };
    // "pts": flat [t0, f0, t1, f1, ...] (this format) or [[t, f], ...] pairs
    // (the unified .meta.json layout).
    auto points = [&isNum] (const juce::NamedValueSet& p, std::vector<std::pair<double, double>>& pts) -> bool
    {
        const juce::var x = p.getWithDefault ("pts", juce::var());
        const auto* a = x.isArray() ? x.getArray() : nullptr;
        if (a == nullptr) return false;
        if (a->size() > 0 && (*a)[0].isArray())
        {
            for (int i = 0; i < a->size(); ++i)
            {
                const auto* pr = (*a)[i].isArray() ? (*a)[i].getArray() : nullptr;
                if (pr == nullptr || pr->size() != 2 || !isNum ((*pr)[0]) || !isNum ((*pr)[1]))
                    return false;
                pts.emplace_back (static_cast<double> ((*pr)[0]), static_cast<double> ((*pr)[1]));
            }
            return true;
        }
        if (a->size() % 2 != 0) return false;
        for (int i = 0; i + 1 < a->size(); i += 2)
        {
            if (!isNum ((*a)[i]) || !isNum ((*a)[i + 1])) return false;   // not a number -> malformed
            pts.emplace_back (static_cast<double> ((*a)[i]), static_cast<double> ((*a)[i + 1]));
        }
        return true;
    };

    // "bars" of a Line (issue #179): flat [t, f, lo, hi, ...] (this format)
    // or [[t, f, lo, hi], ...]. Absent or malformed: the shape stays a polygon.
    auto lineBars = [&isNum] (const juce::NamedValueSet& p, std::vector<SpectralShape::LineBar>& bars) -> bool
    {
        const juce::var x = p.getWithDefault ("bars", juce::var());
        const auto* a = x.isArray() ? x.getArray() : nullptr;
        if (a == nullptr) return false;
        std::vector<double> v;
        for (int i = 0; i < a->size(); ++i)
        {
            if (const auto* q = (*a)[i].isArray() ? (*a)[i].getArray() : nullptr)
            {
                if (q->size() != 4) return false;
                for (int k = 0; k < 4; ++k)
                {
                    if (!isNum ((*q)[k])) return false;
                    v.push_back (static_cast<double> ((*q)[k]));
                }
            }
            else if (isNum ((*a)[i]))
                v.push_back (static_cast<double> ((*a)[i]));
            else
                return false;
        }
        if (v.size() % 4 != 0) return false;
        for (size_t i = 0; i + 3 < v.size(); i += 4)
            bars.push_back ({ v[i], v[i + 1], v[i + 2], v[i + 3] });
        return bars.size() >= 2;
    };

    // A flat array of numbers (issue #201: "barw" of a Line, "tr" of a
    // stroke). False when absent or malformed.
    auto numbers = [&isNum] (const juce::NamedValueSet& p, const char* key, std::vector<double>& v) -> bool
    {
        const juce::var x = p.getWithDefault (key, juce::var());
        const auto* a = x.isArray() ? x.getArray() : nullptr;
        if (a == nullptr) return false;
        for (int i = 0; i < a->size(); ++i)
        {
            if (!isNum ((*a)[i])) return false;
            v.push_back (static_cast<double> ((*a)[i]));
        }
        return true;
    };

    std::vector<SavedSpectralSelection> list;
    for (int i = 0; i < sels->size(); ++i)
    {
        const auto* o = (*sels)[i].getDynamicObject();
        if (o == nullptr) continue;
        const auto& p = o->getProperties();

        const juce::var nameVar = p.getWithDefault ("name", juce::var());
        if (!nameVar.isString())
            return false;
        SavedSpectralSelection sel;
        sel.name = nameVar.toString();

        // Optional free-form note (older files have no comment key).
        const juce::var commentVar = p.getWithDefault ("comment", juce::var());
        if (commentVar.isString())
            sel.comment = commentVar.toString();
        // Optional group id (Selection panel > Group); absent = in no group.
        double groupV = 0.0;
        if (num (p, "group", groupV))
            sel.group = std::max (0, (int) groupV);

        const juce::var shapesVar = p.getWithDefault ("shapes", juce::var());
        const auto* shapes = shapesVar.isArray() ? shapesVar.getArray() : nullptr;
        if (shapes == nullptr)
            return false;

        for (int k = 0; k < shapes->size(); ++k)
        {
            const auto* so = (*shapes)[k].getDynamicObject();
            if (so == nullptr) continue;
            const auto& sp = so->getProperties();

            const juce::var kindVar = sp.getWithDefault ("kind", juce::var());
            if (!kindVar.isString()) return false;
            const juce::String kind = kindVar.toString();
            double subV = 0.0;
            num (sp, "sub", subV);
            const bool subtract = subV != 0.0;

            if (kind == "rect")
            {
                double t0 = 0, t1 = 0, f0 = 0, f1 = 0;
                if (!num (sp, "t0", t0) || !num (sp, "t1", t1)
                    || !num (sp, "f0", f0) || !num (sp, "f1", f1))
                    return false;
                sel.data.addRect (t0, t1, f0, f1, subtract, false);
            }
            else if (kind == "poly")
            {
                std::vector<std::pair<double, double>> pts;
                if (!points (sp, pts) || pts.size() < 3)
                    return false;
                if (std::vector<SpectralShape::LineBar> bars; lineBars (sp, bars))
                {
                    // Issue #201: the points' widths (none before it).
                    if (std::vector<double> w; numbers (sp, "barw", w) && w.size() == bars.size())
                        for (size_t b = 0; b < bars.size(); ++b)
                            bars[b].w = w[b];
                    // Issue #226: a smooth line (straight before it).
                    const bool smooth = (int) sp.getWithDefault ("smooth", 0) != 0;
                    sel.data.addLine (std::move (bars), subtract, false, smooth);
                }
                else
                    sel.data.addPolygon (pts, subtract, false);
            }
            else if (kind == "stroke")
            {
                double frac = -1.0;   // brush half-width as a fraction of local frequency
                std::vector<std::pair<double, double>> pts;
                if (!points (sp, pts) || pts.empty())
                    return false;
                if (!num (sp, "pct", frac))
                {
                    // Legacy format: absolute radius in Hz. Convert with the
                    // median stroke frequency so old files keep their look.
                    double radius = 0.0;
                    if (!num (sp, "radius", radius)) return false;
                    std::vector<double> fs;
                    for (const auto& p : pts) fs.push_back (std::abs (p.second));
                    std::sort (fs.begin (), fs.end());
                    const double med = fs[fs.size() / 2];
                    frac = (med > 1e-9) ? radius / med : 0.04;
                }
                std::vector<double> timeRadii;   // issue #201: the round brush
                if (!numbers (sp, "tr", timeRadii) || timeRadii.size() != pts.size())
                    timeRadii.clear();
                double hz = 0.0;   // PR #203: a fixed half-height in Hz, when set
                if (!num (sp, "hz", hz)) hz = 0.0;
                sel.data.addStroke (pts, std::max (1e-6, frac), subtract, false, std::move (timeRadii), hz);
            }
            else
                return false;   // unknown shape kind
        }

        list.push_back (std::move (sel));
    }

    out = std::move (list);
    return true;
}
