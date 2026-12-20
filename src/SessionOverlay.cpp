#include "SessionOverlay.h"
#include "TimeFormat.h"   // formatClockTime: where an edge out of sight is (issue #296)

#include <algorithm>
#include <cmath>
#include <limits>

namespace sc::session
{

namespace
{
    // Union of the visible rows of a lane (empty when none is visible).
    juce::Rectangle<int> laneRows (const Session& s, const ViewGeometry& g, int lane)
    {
        juce::Rectangle<int> r;
        for (size_t i = 0; i < g.rows.size() && i < g.rowChannel.size(); ++i)
            if (s.laneOfChannel (g.rowChannel[i]) == lane)
                r = r.isEmpty() ? g.rows[i] : r.getUnion (g.rows[i]);
        return r;
    }

    juce::Rectangle<int> spanBox (const ViewGeometry& g, juce::Rectangle<int> rows, int64_t start, int64_t end)
    {
        if (rows.isEmpty() || g.rate <= 0.0 || g.timeToX == nullptr) return {};
        const double x0 = g.timeToX ((double) start / g.rate);
        const double x1 = g.timeToX ((double) end / g.rate);
        const int left = (int) std::floor (std::max ((double) g.plot.getX(), x0));
        const int right = (int) std::ceil (std::min ((double) g.plot.getRight(), x1));
        if (right <= left) return {};
        return { left, rows.getY(), right - left, rows.getHeight() };
    }
}

std::vector<ClipBox> clipBoxes (const Session& s, const ViewGeometry& g)
{
    std::vector<ClipBox> out;
    for (int i = 0; i < (int) s.clips.size(); ++i)
    {
        const auto& c = s.clips[(size_t) i];
        const auto box = spanBox (g, laneRows (s, g, c.lane), c.offset, c.end());
        if (!box.isEmpty()) out.push_back ({ i, box });
    }
    return out;
}

juce::Rectangle<int> boxFor (const Session& s, const ViewGeometry& g, int clip, int lane, int64_t offset)
{
    if (clip < 0 || clip >= (int) s.clips.size()) return {};
    return spanBox (g, laneRows (s, g, lane), offset, offset + s.clips[(size_t) clip].length);
}

int laneAtY (const Session& s, const ViewGeometry& g, int y)
{
    for (size_t i = 0; i < g.rows.size() && i < g.rowChannel.size(); ++i)
        if (y >= g.rows[i].getY() && y < g.rows[i].getBottom())
            return s.laneOfChannel (g.rowChannel[i]);
    return -1;
}

double timeAtX (const ViewGeometry& g, int x)
{
    if (g.xToTime == nullptr) return 0.0;
    const int l = g.plot.getX(), r = g.plot.getRight();
    const int side = pastPlot (g, x);
    if (side == 0 || g.plot.getWidth() < 2) return g.xToTime (x);
    // The scale of the edge it is past (8 pixels in, or the whole plot when narrower).
    const int edge = side > 0 ? r : l;
    const int in = side > 0 ? std::max (l, r - 8) : std::min (r, l + 8);
    const double perPx = (g.xToTime (edge) - g.xToTime (in)) / (double) (edge - in);
    return g.xToTime (edge) + (double) (x - edge) * perPx;
}

int pastPlot (const ViewGeometry& g, int x)
{
    return x > g.plot.getRight() ? 1 : x < g.plot.getX() ? -1 : 0;
}

juce::Range<double> revealedWindow (const Session& s, int clip, int past, double rate, juce::Range<double> window)
{
    if (past == 0 || rate <= 0.0 || clip < 0 || clip >= (int) s.clips.size()) return window;
    const auto& c = s.clips[(size_t) clip];
    if (past > 0)
        return { window.getStart(), std::max (window.getEnd(), (double) c.end() / rate) };
    return { std::min (window.getStart(), (double) c.offset / rate), window.getEnd() };
}

namespace
{
    const juce::Font& tagFont()
    {
        static const juce::Font f { juce::FontOptions (11.0f) };
        return f;
    }

    juce::String tagText (const Clip& c)
    {
        return c.file.getFileName() + (c.missing ? " (missing)" : "");   // issue #301
    }
}

juce::Rectangle<int> nameTag (const Session& s, const ViewGeometry&, const ClipBox& b)
{
    if (b.clip < 0 || b.clip >= (int) s.clips.size()) return {};
    const auto name = tagText (s.clips[(size_t) b.clip]);
    const int w = std::min (b.box.getWidth() - 4, juce::GlyphArrangement::getStringWidthInt (tagFont(), name) + 8);
    if (w <= 12) return {};
    return { b.box.getX() + 2, b.box.getY() + 2, w, 15 };
}

int clipAtNameTag (const Session& s, const ViewGeometry& g, juce::Point<int> p)
{
    if (!s.active()) return -1;
    for (const auto& b : clipBoxes (s, g))
        if (b.clip >= 0 && nameTag (s, g, b).contains (p))
            return b.clip;
    return -1;
}

int clipAtPoint (const Session& s, const ViewGeometry& g, juce::Point<int> p)
{
    for (const auto& b : clipBoxes (s, g))
        if (b.box.contains (p))
            return b.clip;
    return -1;
}

void paintBorders (juce::Graphics& gr, const Session& s, const ViewGeometry& g)
{
    if (!s.active()) return;
    gr.setFont (tagFont());
    for (const auto& b : clipBoxes (s, g))
    {
        const bool main = b.clip == 0;
        const bool missing = b.clip >= 0 && b.clip < (int) s.clips.size() && s.clips[(size_t) b.clip].missing;
        const auto col = missing ? juce::Colour (0xffff6b6b)
                         : main ? juce::Colour (0xffffd166) : juce::Colour (0xff7fd4ff);
        gr.setColour (col.withAlpha (0.85f));
        gr.drawRect (b.box, 1);
        const auto tag = nameTag (s, g, b);
        if (!tag.isEmpty())
        {
            gr.setColour (juce::Colours::black.withAlpha (0.6f));
            gr.fillRect (tag);
            gr.setColour (col);
            gr.drawText (tagText (s.clips[(size_t) b.clip]), tag.reduced (4, 0),
                         juce::Justification::centredLeft, true);
        }
    }
}

bool MoveGesture::begin (const Session& s, const ViewGeometry& g, juce::Point<int> p)
{
    clip_ = -1;
    if (!s.active() || g.xToTime == nullptr || g.rate <= 0.0) return false;
    for (const auto& b : clipBoxes (s, g))
        if (b.clip >= 0 && b.box.contains (p))
        {
            clip_ = b.clip;
            grabTime_ = g.xToTime (p.x);
            startOffset_ = s.clips[(size_t) b.clip].offset;
            cur_ = { clip_, s.clips[(size_t) clip_].lane, startOffset_, true };
            snapped_ = false;
            return true;
        }
    return false;
}

void MoveGesture::drag (const Session& s, const ViewGeometry& g, juce::Point<int> p, bool snap, double playheadSecs)
{
    if (!active() || clip_ >= (int) s.clips.size()) return;
    const auto& c = s.clips[(size_t) clip_];
    const double t = timeAtX (g, p.x);   // past the end of the tracks too (issue #296)
    int64_t off = std::max<int64_t> (0, startOffset_ + (int64_t) std::llround ((t - grabTime_) * g.rate));
    int lane = laneAtY (s, g, p.y);
    if (lane < 0 || clip_ == 0) lane = cur_.lane;   // the main file keeps its own track
    snapped_ = false;
    if (snap)
    {
        const double secsPerPx = std::abs (g.xToTime (g.plot.getX() + 8) - g.xToTime (g.plot.getX())) / 8.0;
        const int64_t tol = (int64_t) std::llround (8.0 * secsPerPx * g.rate);
        const int64_t snappedOff = snapOffset (s, clip_, off, tol,
                                               { (int64_t) std::llround (playheadSecs * g.rate) });
        snapped_ = snappedOff != off;
        off = snappedOff;
    }
    const bool sameShape = lane >= 0 && lane < s.numLanes()
                           && (s.laneChannels[(size_t) lane] == s.laneChannels[(size_t) c.lane]
                               || (lane != c.lane && s.laneEmpty (lane)));
    // On another file it is not refused any more: it goes in front of it or
    // after it (placeWithInsert), which the preview shows.
    cur_ = { clip_, lane, off, sameShape, pastPlot (g, p.x) };
}

MoveGesture::Target MoveGesture::end()
{
    Target t = cur_;
    if (!active()) t.clip = -1;
    clip_ = -1;
    return t;
}

void MoveGesture::paint (juce::Graphics& gr, const Session& s, const ViewGeometry& g) const
{
    if (!active()) return;
    // Where everything lands: the dragged file, and the files it pushes right
    // when it is dropped in front of one (thin outlines).
    const Session placed = cur_.valid ? placeWithInsert (s, cur_.clip, cur_.lane, cur_.offset) : s;
    if (cur_.valid)
        for (int j = 0; j < (int) placed.clips.size() && j < (int) s.clips.size(); ++j)
            if (j != cur_.clip && placed.clips[(size_t) j].offset != s.clips[(size_t) j].offset)
            {
                const auto pushed = boxFor (placed, g, j, placed.clips[(size_t) j].lane, placed.clips[(size_t) j].offset);
                gr.setColour (juce::Colour (0xff7fff7f).withAlpha (0.6f));
                gr.drawRect (pushed, 1);
            }
    const int64_t at = cur_.valid ? placed.clips[(size_t) cur_.clip].offset : cur_.offset;
    const auto box = boxFor (s, g, cur_.clip, cur_.lane, at);
    if (box.isEmpty()) return;
    const auto col = cur_.valid ? juce::Colour (0xff7fff7f) : juce::Colour (0xffff6060);
    gr.setColour (col.withAlpha (0.18f));
    gr.fillRect (box);
    gr.setColour (col);
    gr.drawRect (box, 2);
    if (snapped_)
    {
        gr.setColour (juce::Colours::yellow);
        gr.drawVerticalLine (box.getX(), (float) g.plot.getY(), (float) g.plot.getBottom());
        gr.drawVerticalLine (box.getRight() - 1, (float) g.plot.getY(), (float) g.plot.getBottom());
    }
}

int TrimGesture::edgeAt (const Session& s, const ViewGeometry& g, juce::Point<int> p, bool* left)
{
    if (!s.active()) return -1;
    for (const auto& b : clipBoxes (s, g))
    {
        if (b.clip < 0 || p.y < b.box.getY() || p.y >= b.box.getBottom()) continue;   // the main file too (#273)
        const auto& c = s.clips[(size_t) b.clip];
        // Only an edge that is really the file's edge (not the view's border).
        const bool leftVisible = g.timeToX != nullptr && std::abs (g.timeToX ((double) c.offset / g.rate) - b.box.getX()) < 1.5;
        const bool rightVisible = g.timeToX != nullptr && std::abs (g.timeToX ((double) c.end() / g.rate) - b.box.getRight()) < 1.5;
        if (leftVisible && std::abs (p.x - b.box.getX()) <= 4)       { if (left) *left = true;  return b.clip; }
        if (rightVisible && std::abs (p.x - b.box.getRight()) <= 4)  { if (left) *left = false; return b.clip; }
    }
    return -1;
}

bool TrimGesture::begin (const Session& s, const ViewGeometry& g, juce::Point<int> p)
{
    clip_ = -1;
    if (g.xToTime == nullptr || g.rate <= 0.0) return false;
    bool left = false;
    const int c = edgeAt (s, g, p, &left);
    if (c < 0) return false;
    clip_ = c;
    left_ = left;
    cur_ = { c, s.clips[(size_t) c].offset, s.clips[(size_t) c].length, true };
    snapped_ = false;
    return true;
}

void TrimGesture::drag (const Session& s, const ViewGeometry& g, juce::Point<int> p, bool snap, double playheadSecs,
                        bool repeat)
{
    if (!active() || clip_ >= (int) s.clips.size()) return;
    const auto& c = s.clips[(size_t) clip_];
    // Past the plot's edges too (issue #296): the last file repeats past the
    // end of the tracks by the mouse's movement.
    int64_t e = (int64_t) std::llround (timeAtX (g, p.x) * g.rate);
    snapped_ = false;
    if (snap)
    {
        const double secsPerPx = std::abs (g.xToTime (g.plot.getX() + 8) - g.xToTime (g.plot.getX())) / 8.0;
        const int64_t tol = (int64_t) std::llround (8.0 * secsPerPx * g.rate);
        std::vector<int64_t> targets { 0, (int64_t) std::llround (playheadSecs * g.rate) };
        for (size_t j = 0; j < s.clips.size(); ++j)
            if ((int) j != clip_) { targets.push_back (s.clips[j].offset); targets.push_back (s.clips[j].end()); }
        int64_t best = e, bestD = tol + 1;
        for (auto t : targets)
            if (std::abs (t - e) <= tol && std::abs (t - e) < bestD) { best = t; bestD = std::abs (t - e); }
        snapped_ = best != e;
        e = best;
    }
    // Inside the whole file (repeating: anywhere), and not over a neighbour
    // of the same track.
    repeat = repeat || c.repeats();
    int64_t lo = repeat ? 0 : c.fileStart(), hi = repeat ? std::numeric_limits<int64_t>::max() / 4 : c.fileEnd();
    for (size_t j = 0; j < s.clips.size(); ++j)
    {
        const auto& o = s.clips[j];
        if ((int) j == clip_ || o.lane != c.lane) continue;
        if (o.end() <= c.offset) lo = std::max (lo, o.end());
        if (o.offset >= c.end()) hi = std::min (hi, o.offset);
    }
    if (left_)
    {
        // Repeating: one whole copy stays before the right edge.
        const int64_t most = repeat ? repeatLeftLimit (c, c.end()) : c.end() - 1;
        const int64_t start = std::clamp<int64_t> (e, std::max<int64_t> (0, lo), std::max<int64_t> (std::max<int64_t> (0, lo), most));
        cur_ = { clip_, start, c.end() - start, true, repeat, pastPlot (g, p.x) };
    }
    else
    {
        const int64_t least = repeat ? repeatRightLimit (c, c.offset) : c.offset + 1;
        const int64_t end = std::clamp<int64_t> (e, least, std::max (least, hi));
        cur_ = { clip_, c.offset, end - c.offset, true, repeat, pastPlot (g, p.x) };
    }
}

namespace
{
    /** Issue #296: while the dragged edge is out of sight (past the plot),
        a tag at the plot's edge says where it is. */
    void paintEdgeOutOfSight (juce::Graphics& gr, const ViewGeometry& g, juce::Rectangle<int> box,
                              int64_t edge, bool left, juce::Colour col)
    {
        if (g.timeToX == nullptr || g.rate <= 0.0 || box.isEmpty()) return;
        const double x = g.timeToX ((double) edge / g.rate);
        const bool hidden = left ? x < (double) g.plot.getX() - 0.5 : x > (double) g.plot.getRight() + 0.5;
        if (! hidden) return;
        const juce::String text = (left ? juce::String ("Start ") : juce::String ("End "))
                                  + formatClockTime ((double) edge / g.rate, 3);
        gr.setFont (tagFont());
        const int w = juce::GlyphArrangement::getStringWidthInt (tagFont(), text) + 10;
        const int y = box.getY() + std::max (0, box.getHeight() / 2 - 8);
        const juce::Rectangle<int> tag (left ? box.getX() + 2 : box.getRight() - w - 2, y, w, 16);
        gr.setColour (juce::Colours::black.withAlpha (0.7f));
        gr.fillRect (tag);
        gr.setColour (col);
        gr.drawRect (tag, 1);
        gr.drawText (text, tag.reduced (5, 0), juce::Justification::centred, false);
    }
}

TrimGesture::Target TrimGesture::end()
{
    Target t = cur_;
    if (!active()) t.clip = -1;
    clip_ = -1;
    return t;
}

void TrimGesture::paint (juce::Graphics& gr, const Session& s, const ViewGeometry& g) const
{
    if (!active() || clip_ >= (int) s.clips.size()) return;
    const auto& c = s.clips[(size_t) clip_];
    if (cur_.repeat)
    {
        // Repeating (#273): the range it will cover, and its copies' starts.
        Session kept = s;
        auto& k = kept.clips[(size_t) clip_];
        k.loopPhase = phaseFor (c, cur_.offset);
        k.loopLength = c.unitLength();
        k.offset = cur_.offset;
        k.length = cur_.length;
        const auto box = boxFor (kept, g, clip_, c.lane, cur_.offset);
        gr.setColour (juce::Colour (0xffffb050).withAlpha (0.16f));
        gr.fillRect (box);
        gr.setColour (juce::Colour (0xffffb050));
        gr.drawRect (box, 2);
        for (int64_t t : repeatStarts (k))
        {
            const int x = (int) std::lround (g.timeToX ((double) t / g.rate));
            if (x > box.getX() && x < box.getRight())
                for (int y = box.getY(); y < box.getBottom(); y += 6)
                    gr.drawVerticalLine (x, (float) y, (float) std::min (y + 3, box.getBottom()));
        }
        paintEdgeOutOfSight (gr, g, box, left_ ? cur_.offset : cur_.offset + cur_.length, left_,
                             juce::Colour (0xffffb050));
        return;
    }
    // The whole file faintly, the part kept clearly.
    Session whole = s;
    whole.clips[(size_t) clip_].offset = c.fileStart();
    whole.clips[(size_t) clip_].length = c.fileEnd() - c.fileStart();
    const auto all = boxFor (whole, g, clip_, c.lane, c.fileStart());
    gr.setColour (juce::Colour (0xff7fd4ff).withAlpha (0.35f));
    gr.drawRect (all, 1);
    Session kept = s;
    kept.clips[(size_t) clip_].length = cur_.length;
    const auto box = boxFor (kept, g, clip_, c.lane, cur_.offset);
    gr.setColour (juce::Colour (0xff7fff7f).withAlpha (0.18f));
    gr.fillRect (box);
    gr.setColour (juce::Colour (0xff7fff7f));
    gr.drawRect (box, 2);
    if (snapped_)
    {
        gr.setColour (juce::Colours::yellow);
        const int x = left_ ? box.getX() : box.getRight() - 1;
        gr.drawVerticalLine (x, (float) g.plot.getY(), (float) g.plot.getBottom());
    }
    paintEdgeOutOfSight (gr, g, box, left_ ? cur_.offset : cur_.offset + cur_.length, left_,
                         juce::Colour (0xff7fff7f));
}

void paintRepeats (juce::Graphics& gr, const Session& s, const ViewGeometry& g)
{
    if (g.timeToX == nullptr || g.rate <= 0.0) return;
    for (const auto& b : clipBoxes (s, g))
    {
        const auto& c = s.clips[(size_t) b.clip];
        if (!c.repeats()) continue;
        const int64_t indicator = c.unitStart() + c.unitLength();
        for (int64_t t : repeatStarts (c))
        {
            if (t <= c.offset || t >= c.end()) continue;
            const int x = (int) std::lround (g.timeToX ((double) t / g.rate));
            if (x < b.box.getX() || x >= b.box.getRight()) continue;
            if (t == indicator)
            {
                // The indicator: solid, with a handle to drag.
                gr.setColour (juce::Colour (0xffffb050));
                gr.drawVerticalLine (x, (float) b.box.getY(), (float) b.box.getBottom());
                juce::Path tri;
                tri.addTriangle ((float) x - 5.0f, (float) b.box.getY(), (float) x + 5.0f, (float) b.box.getY(),
                                 (float) x, (float) b.box.getY() + 7.0f);
                gr.fillPath (tri);
            }
            else
            {
                gr.setColour (juce::Colour (0xffffb050).withAlpha (0.7f));
                for (int y = b.box.getY(); y < b.box.getBottom(); y += 6)
                    gr.drawVerticalLine (x, (float) y, (float) std::min (y + 3, b.box.getBottom()));
            }
        }
    }
}

int LoopGesture::indicatorAt (const Session& s, const ViewGeometry& g, juce::Point<int> p)
{
    if (!s.active() || g.timeToX == nullptr || g.rate <= 0.0) return -1;
    for (const auto& b : clipBoxes (s, g))
    {
        const auto& c = s.clips[(size_t) b.clip];
        if (!c.repeats() || p.y < b.box.getY() || p.y >= b.box.getBottom()) continue;
        const int64_t t = c.unitStart() + c.unitLength();
        if (t >= c.end()) continue;
        const double x = g.timeToX ((double) t / g.rate);
        if (x >= b.box.getX() && x < b.box.getRight() && std::abs (p.x - x) <= 4.0)
            return b.clip;
    }
    return -1;
}

bool LoopGesture::begin (const Session& s, const ViewGeometry& g, juce::Point<int> p)
{
    clip_ = indicatorAt (s, g, p);
    if (clip_ < 0) return false;
    cur_ = { clip_, s.clips[(size_t) clip_].loopLength };
    return true;
}

void LoopGesture::drag (const Session& s, const ViewGeometry& g, juce::Point<int> p)
{
    if (!active() || clip_ >= (int) s.clips.size() || g.xToTime == nullptr) return;
    const auto& c = s.clips[(size_t) clip_];
    const int64_t t = (int64_t) std::llround (g.xToTime (p.x) * g.rate);
    // From the file's visible start, at most to its end, and the copy in
    // place stays whole inside the clip.
    const int64_t most = std::min (c.loopLength + c.tailLength, c.length - c.loopPhase);
    cur_.loopLength = std::clamp<int64_t> (t - c.unitStart(), 1, std::max<int64_t> (1, most));
}

LoopGesture::Target LoopGesture::end()
{
    Target t = cur_;
    if (!active()) t.clip = -1;
    clip_ = -1;
    return t;
}

void LoopGesture::paint (juce::Graphics& gr, const Session& s, const ViewGeometry& g) const
{
    if (!active() || clip_ >= (int) s.clips.size()) return;
    Session next = s;
    auto& c = next.clips[(size_t) clip_];
    c.loopLength = cur_.loopLength;
    c.loopPhase %= c.loopLength;
    const auto box = boxFor (next, g, clip_, c.lane, c.offset);
    gr.setColour (juce::Colour (0xffffb050).withAlpha (0.12f));
    gr.fillRect (box);
    paintRepeats (gr, next, g);
}

} // namespace sc::session
