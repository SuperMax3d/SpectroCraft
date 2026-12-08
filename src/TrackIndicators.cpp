// SpectroCraft - range indicators over the data tracks (issues #124, #154).
#include "TrackIndicators.h"
#include "Application.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace sc::ind
{
namespace
{
// The views' title font (10 px) and the room a title takes before the next
// indicator.
juce::Font titleFont()
{
    return juce::Font (juce::FontOptions (10.0f));
}
constexpr double kTitleInset = 4.0;    // a title starts this far right of its line
constexpr double kTitleGap = 2.0;      // and stops this far before the next start
constexpr double kLineSlop = 3.0;      // a double-click this close to a line counts
}

juce::Colour transcriptionColour()
{
    return juce::Colour::fromRGB (70, 225, 95);
}

float bracketY (juce::Rectangle<int> plot, int lane)
{
    const int l = std::clamp (lane, 0, kMaxLanes - 1);
    return (float) plot.getY() + 6.0f - (float) (kLaneStep * l);
}

std::vector<Indicator> collect (const std::vector<Marker>* markers,
                                const std::vector<ScttSegment>* segments)
{
    std::vector<Indicator> out;
    out.reserve ((markers ? markers->size() : 0) + (segments ? segments->size() : 0));
    if (segments != nullptr)
        for (size_t i = 0; i < segments->size(); ++i)
        {
            const ScttSegment& s = (*segments)[i];
            Indicator it;
            it.kind = Kind::transcription;
            it.index = (int) i;
            it.start = s.startSec;
            it.end = (s.endSec > s.startSec) ? s.endSec : -1.0;
            it.utf8 = &s.text;
            it.colour = transcriptionColour();
            out.push_back (std::move (it));
        }
    if (markers != nullptr)
        for (size_t i = 0; i < markers->size(); ++i)
        {
            const Marker& m = (*markers)[i];
            Indicator it;
            it.kind = Kind::marker;
            it.index = (int) i;
            it.start = m.start;
            it.end = (m.end < 0.0) ? -1.0 : std::max (m.end, m.start);
            it.title = m.name;
            it.colour = m.colour;
            out.push_back (std::move (it));
        }

    std::stable_sort (out.begin(), out.end(), [] (const Indicator& a, const Indicator& b)
    {
        if (a.start != b.start) return a.start < b.start;
        if (a.kind != b.kind) return a.kind == Kind::transcription;
        return a.last() > b.last();
    });

    // Lanes: each range takes the lowest lane whose last range has ended by
    // its start. Points take no lane (they have no bracket).
    std::vector<double> laneEnd;
    for (auto& it : out)
    {
        if (! it.isRegion()) continue;
        size_t k = 0;
        while (k < laneEnd.size() && laneEnd[k] > it.start + 1e-9)
            ++k;
        if (k == laneEnd.size()) laneEnd.push_back (it.end);
        else laneEnd[k] = it.end;
        it.lane = (int) k;
    }
    return out;
}

std::vector<Indicator> forView (const Application& app, const std::vector<Marker>* markers)
{
    const FileDoc* d = app.doc();
    return collect (app.settings.showMarkerIndicators ? markers : nullptr,
                    (app.settings.showTranscriptIndicators && d != nullptr) ? &d->sctt.segments : nullptr);
}

// The title box's right edge: 2 px before the next item's start (none for the
// last one).
static double titleBoxRight (const std::vector<Indicator>& items, size_t i,
                             const std::function<double (double)>& timeToX)
{
    return (i + 1 < items.size()) ? timeToX (items[i + 1].start) - kTitleGap
                                  : std::numeric_limits<double>::max();
}

std::pair<double, double> titleSpan (const std::vector<Indicator>& items, size_t i,
                                     const std::function<double (double)>& timeToX)
{
    const Indicator& it = items[i];
    const double left = timeToX (it.start) + kTitleInset;
    if (! it.hasTitle()) return { left, left };
    const double textRight = left + juce::GlyphArrangement::getStringWidthInt (titleFont(), it.text());
    return { left, std::min (textRight, titleBoxRight (items, i, timeToX)) };
}

const Indicator* pickInTitleBand (const std::vector<Indicator>& items, double x,
                                  const std::function<double (double)>& timeToX)
{
    const Indicator* best = nullptr;
    double bestDist = std::numeric_limits<double>::max();
    for (size_t i = 0; i < items.size(); ++i)
    {
        const Indicator& it = items[i];
        const double x1 = timeToX (it.start);
        if (x1 - kLineSlop > x)
            break;   // sorted by start: neither this range nor its title, nor any later one, reaches x
        const double x2 = it.isRegion() ? timeToX (it.end) : x1;
        const bool inRange = x <= x2 + kLineSlop;
        if (! inRange && x > titleBoxRight (items, i, timeToX))
            continue;   // its title stops before x too
        const auto [t1, t2] = titleSpan (items, i, timeToX);
        const bool hasTitle = t2 > t1;
        const bool onTitle = hasTitle && x >= t1 && x <= t2;
        if (! onTitle && ! inRange) continue;
        // Distance from the click to the title as drawn; a range without a
        // visible title counts from where its title would start.
        const double d = onTitle ? 0.0
                       : hasTitle ? (x < t1 ? t1 - x : x - t2)
                                  : std::abs (x - t1);
        if (d < bestDist)
        {
            bestDist = d;
            best = &it;
        }
    }
    return best;
}

void draw (juce::Graphics& g, const std::vector<Indicator>& items, juce::Rectangle<int> plot,
           const std::function<double (double)>& timeToX, DrawStyle style)
{
    if (items.empty()) return;
    const juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (plot);
    const float top = (float) plot.getY(), bottom = (float) plot.getBottom();
    const double visLeft = plot.getX() - 50.0, visRight = plot.getRight() + 50.0;
    for (size_t i = 0; i < items.size(); ++i)
    {
        const Indicator& it = items[i];
        const double x = timeToX (it.start);
        const double x2 = it.isRegion() ? timeToX (it.end) : x;
        // Off the view: a range that started before it can still cross it.
        if (x > visRight || x2 < visLeft)
            continue;
        g.setColour (it.colour.withAlpha (0.8f));
        if (! it.isRegion())
        {
            g.drawVerticalLine ((int) x, top, bottom);
        }
        else if (! style.brackets)
        {
            g.drawVerticalLine ((int) x,  top, bottom);
            g.drawVerticalLine ((int) x2, top, bottom);
        }
        else
        {
            const float by = bracketY (plot, it.lane);
            g.drawLine ((float) x, by, (float) x2, by, 2.0f);
            g.drawLine ((float) x, by, (float) x, bottom, 1.0f);
            g.drawLine ((float) x2, by, (float) x2, bottom, 1.0f);
        }
        if (! style.titles || ! it.hasTitle() || x < visLeft)
            continue;
        // A title may run past its own range but stops before the next
        // indicator's start so that one's title has room.
        const double textX = x + kTitleInset;
        const double w = std::min (titleBoxRight (items, i, timeToX), visRight) - textX;
        if (w > 0.0)
        {
            g.setFont (titleFont());
            g.setColour (it.colour);
            g.drawText (it.text(), (int) textX, plot.getY() + 8, (int) w, 14,
                        juce::Justification::topLeft, true);
        }
    }
}

std::vector<StoredRange> storedRangesForView (const Application& app)
{
    return app.storedCurveRanges ? app.storedCurveRanges() : std::vector<StoredRange> {};
}

void drawStoredRanges (juce::Graphics& g, const std::vector<StoredRange>& ranges, juce::Rectangle<int> area,
                       const std::function<double (double)>& timeToX)
{
    if (ranges.empty() || area.isEmpty())
        return;
    const juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (area);
    const float top = (float) area.getY(), bottom = (float) area.getBottom();
    for (const auto& r : ranges)
    {
        const double x1 = timeToX (r.start), x2 = timeToX (std::max (r.start, r.end));
        if (x2 < area.getX() - 1 || x1 > area.getRight() + 1)
            continue;
        g.setColour (r.colour.withAlpha (kStoredFillAlpha));
        g.fillRect ((float) x1, top, (float) std::max (0.0, x2 - x1), bottom - top);
        g.setColour (r.colour.withAlpha (kStoredEdgeAlpha));
        g.drawVerticalLine ((int) std::lround (x1), top, bottom);
        g.drawVerticalLine ((int) std::lround (x2), top, bottom);
    }
}
} // namespace sc::ind
