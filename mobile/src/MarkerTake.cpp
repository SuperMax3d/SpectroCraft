#include "MarkerTake.h"
#include "TrackIndicators.h"
#include <algorithm>
#include <cmath>

namespace scm::markers
{
juce::String nextName (const MarkerManager& m)
{
    return "Marker " + juce::String ((int) m.count() + 1).paddedLeft ('0', 2);
}

int addAt (MarkerManager& m, juce::Range<double> selection, double playhead)
{
    const auto name = nextName (m);
    if (! selection.isEmpty())
        return m.addRegionMarker (selection.getStart(), selection.getEnd(), name);
    return m.addPointMarker (std::max (0.0, playhead), name);
}

int Take::start (MarkerManager& m, double t)
{
    open = m.addPointMarker (std::max (0.0, t), nextName (m));
    return open;
}

void Take::stop (MarkerManager& m, double t)
{
    if (open == 0) return;
    const int id = open;
    open = 0;
    for (const auto& mk : m.markers())
        if (mk.id == id)
        {
            if (t > mk.start + 1e-6) m.setRegion (id, mk.start, t);
            return;
        }
}

std::vector<Marker> shownWhileRecording (const std::vector<Marker>& list, int openId, double now, double loopSecs)
{
    std::vector<Marker> out;
    out.reserve (list.size() + 1);
    const bool loop = loopSecs > 0.0;
    const double lo = loop ? std::max (0.0, now - loopSecs) : 0.0;
    // take time -> document time in the loop window (the recorder's write position)
    const auto wrap = [loopSecs] (double t, double k) { return t - k * loopSecs; };
    for (auto m : list)
    {
        if (m.id == openId && now > m.start) m.end = now;
        if (! loop) { out.push_back (m); continue; }
        if (m.end < 0.0)
        {
            if (m.start < lo || m.start > now) continue;
            m.start = wrap (m.start, std::floor (m.start / loopSecs));
            out.push_back (m);
            continue;
        }
        const double a = std::max (m.start, lo), b = std::min (m.end, now);
        if (b < lo || a > now) continue;
        const double ka = std::floor (a / loopSecs), kb = std::floor (b / loopSecs);
        if (kb - ka < 0.5)   // the same pass through the window
        {
            m.start = wrap (a, ka);
            m.end = wrap (b, ka);
            out.push_back (m);
            continue;
        }
        Marker first = m, second = m;
        first.start = wrap (a, ka);
        first.end = loopSecs;
        out.push_back (first);
        second.start = 0.0;
        second.end = wrap (b, kb);
        second.name = {};
        if (second.end > 0.0) out.push_back (second);
    }
    std::stable_sort (out.begin(), out.end(), [] (const Marker& x, const Marker& y) { return x.start < y.start; });
    return out;
}

std::vector<Marker> toFileTimes (const std::vector<Marker>& list, double dropped)
{
    if (! (dropped > 0.0)) return list;
    std::vector<Marker> out;
    out.reserve (list.size());
    for (auto m : list)
    {
        m.start -= dropped;
        if (m.end >= 0.0)
        {
            m.end -= dropped;
            if (m.end < 0.0) continue;
            m.start = std::max (0.0, m.start);
        }
        else if (m.start < 0.0)
            continue;
        out.push_back (m);
    }
    return out;
}

void draw (juce::Graphics& g, const std::vector<Marker>& list, juce::Rectangle<float> plot,
           const std::function<double (double)>& timeToX)
{
    if (list.empty()) return;
    const auto items = sc::ind::collect (&list, nullptr);
    sc::ind::draw (g, items, plot.toNearestInt(), timeToX, {});
}

int pick (const std::vector<Marker>& list, juce::Point<float> at, juce::Rectangle<float> plot,
          const std::function<double (double)>& timeToX)
{
    if (list.empty() || at.y < plot.getY() || at.y > plot.getY() + (float) kTapBandH
        || at.x < plot.getX() || at.x > plot.getRight())
        return 0;
    const auto items = sc::ind::collect (&list, nullptr);
    const auto* it = sc::ind::pickInTitleBand (items, at.x, timeToX);
    if (it == nullptr || it->index < 0 || it->index >= (int) list.size()) return 0;
    return list[(size_t) it->index].id;
}

juce::String timesText (const Marker& m, bool open)
{
    const auto t = [] (double s) { return juce::String (s, 3); };
    if (open) return t (m.start) + " s - recording";
    if (m.end < 0.0) return t (m.start) + " s";
    return t (m.start) + " - " + t (m.end) + " s";
}

// ---------------------------------------------------------------- edges

Edge hitEdge (const Marker& m, juce::Point<float> at, juce::Rectangle<float> plot,
              const std::function<double (double)>& timeToX)
{
    if (at.y < plot.getY() || at.y > plot.getY() + (float) kHandleBandH
        || at.x < plot.getX() - kHandleReachPx || at.x > plot.getRight() + kHandleReachPx)
        return Edge::None;
    const float xs = (float) timeToX (m.start);
    const float ds = std::abs (at.x - xs);
    if (m.end < 0.0)
        return ds <= kHandleReachPx ? Edge::Start : Edge::None;
    const float de = std::abs (at.x - (float) timeToX (m.end));
    if (ds > kHandleReachPx && de > kHandleReachPx) return Edge::None;
    if (ds < de) return Edge::Start;
    if (de < ds) return Edge::End;
    return at.x < xs ? Edge::Start : Edge::End;   // edges on the same pixel: the finger's side
}

Edge moveEdge (MarkerManager& mm, int id, Edge e, double t, double limit)
{
    if (e == Edge::None) return Edge::None;
    const Marker* m = nullptr;
    for (const auto& mk : mm.markers())
        if (mk.id == id) { m = &mk; break; }
    if (m == nullptr) return Edge::None;
    t = juce::jlimit (0.0, std::max (0.0, limit), t);
    if (m->end < 0.0)
    {
        if (t != m->start) mm.moveMarker (id, t);
        return Edge::Start;
    }
    const double other = e == Edge::Start ? m->end : m->start;
    if (std::abs (t - other) < 1e-6) return e;   // the edges never meet
    const double a = std::min (t, other), b = std::max (t, other);
    const Edge held = t < other ? Edge::Start : Edge::End;
    if (a != m->start || b != m->end) mm.setRegion (id, a, b);
    return held;
}

void drawHandles (juce::Graphics& g, const Marker& m, juce::Rectangle<float> plot,
                  const std::function<double (double)>& timeToX)
{
    const auto handle = [&] (double t)
    {
        const float x = (float) timeToX (t);
        if (x < plot.getX() - 8.0f || x > plot.getRight() + 8.0f) return;
        const juce::Rectangle<float> r (x - 7.0f, plot.getY() + (float) kMarkerTitleBandH + 2.0f, 14.0f, 22.0f);
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.fillRoundedRectangle (r.expanded (1.0f), 4.0f);
        g.setColour (m.colour);
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        for (float dx : { -2.5f, 2.5f })
            g.drawLine (x + dx, r.getY() + 5.0f, x + dx, r.getBottom() - 5.0f, 1.2f);
    };
    handle (m.start);
    if (m.end >= 0.0) handle (m.end);
}

bool EdgeDrag::begin (int fingerIndex, int draggableId, const std::vector<Marker>& shown, juce::Point<float> at,
                      juce::Rectangle<float> plot, const std::function<double (double)>& timeToX)
{
    reset();
    if (draggableId <= 0) return false;
    for (const auto& m : shown)
        if (m.id == draggableId)
        {
            const auto e = hitEdge (m, at, plot, timeToX);
            if (e == Edge::None) return false;
            finger = fingerIndex;
            id = draggableId;
            edge = e;
            down = at;
            return true;
        }
    return false;
}
} // namespace scm::markers
