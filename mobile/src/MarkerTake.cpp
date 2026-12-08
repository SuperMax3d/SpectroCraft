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
} // namespace scm::markers
