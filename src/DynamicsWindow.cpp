// SpectroCraft - Effects > Compressor / Limiter... (issue #323): the window;
// see include/DynamicsWindow.h.
#include "DynamicsWindow.h"
#include "Application.h"
#include "AlertGate.h"
#include "SpectralMaskProcessor.h"

namespace
{
const juce::Colour kBg (45, 45, 48), kInk (225, 225, 230), kPlotBg (24, 24, 28);
const juce::Colour kGrid (52, 52, 60), kFrame (90, 90, 100), kAxisText (150, 150, 160);
const juce::Colour kCurve (0, 212, 170);        // as the Filter EQ and Envelope curves
const juce::Colour kInput (130, 130, 142), kGain (255, 170, 60), kThreshold (255, 170, 60), kCeiling (240, 90, 90);
constexpr float kHandleR = 5.5f, kPick = 11.0f;
constexpr double kNoSkew = -1.0e9;   // a slider's middle: none, it is even

juce::Font fontOf (float h) { return juce::Font (juce::FontOptions (h)); }

double roundTo (double v, double step) { return std::round (v / step) * step; }

/** The multiples of `step` in the unit shown, as dBFS, from lo to hi. */
std::vector<double> ticks (const sc::dyn::LevelScale& s, double step)
{
    std::vector<double> t;
    for (double v = std::ceil ((s.lo + s.offset) / step - 1e-9) * step; v <= s.hi + s.offset + 1e-9; v += step)
        t.push_back (v - s.offset);
    return t;
}

void dashed (juce::Graphics& g, juce::Line<float> l, float width = 1.0f)
{
    const float d[] = { 4.0f, 4.0f };
    g.drawDashedLine (l, d, 2, width);
}

juce::String signedDb (double db) { return (db >= 0.05 ? "+" : "") + juce::String (std::abs (db) < 0.05 ? 0.0 : db, 1); }
} // namespace

namespace sc::dyn
{

// ================================================================ CurveGraph

CurveGraph::CurveGraph()
{
    setComponentID ("dyn-curve");
    setTooltip ("Output level against input level. Drag the threshold, the knee (diamond), the ratio (right edge), the "
                "make-up gain (left end) and the limiter's ceiling; double-click one to put its default back.\n\n"
                "With the shape Custom Points: click to add a point, drag it, right-click to remove it, double-click to "
                "type its levels.\n\n"
                "The bars at the bottom show how many samples there are at each level.");
}

void CurveGraph::setParams (const Params& p)
{
    params_ = p;
    if (draggedPoint_ >= (int) p.points.size()) draggedPoint_ = -1;
    if (hoveredPoint_ >= (int) p.points.size()) hoveredPoint_ = -1;
    repaint();
}

void CurveGraph::setDot (bool on, double inDb, double outDb)
{
    if (on == dot_ && (! on || (inDb == dotIn_ && outDb == dotOut_)))
        return;
    dot_ = on;
    dotIn_ = inDb;
    dotOut_ = outDb;
    repaint();
}

juce::Rectangle<float> CurveGraph::plot() const
{
    return getLocalBounds().toFloat().withTrimmedLeft (42.0f).withTrimmedRight (10.0f).withTrimmedTop (8.0f).withTrimmedBottom (32.0f);
}

float CurveGraph::xOf (double db) const
{
    const auto b = plot();
    return b.getX() + (float) ((db - scale_.lo) / (scale_.hi - scale_.lo)) * b.getWidth();
}

float CurveGraph::yOf (double db) const
{
    const auto b = plot();
    return b.getBottom() - (float) ((db - scale_.lo) / (scale_.hi - scale_.lo)) * b.getHeight();
}

double CurveGraph::dbAtX (float x) const
{
    const auto b = plot();
    return scale_.lo + (double) (x - b.getX()) / std::max (1.0f, b.getWidth()) * (scale_.hi - scale_.lo);
}

double CurveGraph::dbAtY (float y) const
{
    const auto b = plot();
    return scale_.lo + (double) (b.getBottom() - y) / std::max (1.0f, b.getHeight()) * (scale_.hi - scale_.lo);
}

bool CurveGraph::handlePosition (Handle h, juce::Point<float>& at) const
{
    const auto b = plot();
    const bool ratio = params_.curve == Params::Curve::Ratio;
    const auto onCurve = [&] (float x)
    {
        return juce::Point<float> (x, juce::jlimit (b.getY(), b.getBottom(), yOf (wetDb (params_, dbAtX (x)))));
    };
    switch (h)
    {
        case Handle::Threshold:
            if (! ratio || params_.threshold < scale_.lo || params_.threshold > scale_.hi) return false;
            at = onCurve (xOf (params_.threshold));
            return true;
        case Handle::Ratio:
            if (! ratio || params_.threshold >= scale_.hi) return false;
            at = onCurve (b.getRight());
            return true;
        case Handle::Knee:
            if (! ratio || params_.threshold >= scale_.hi) return false;
            // beside the threshold at a hard knee, so that it can still be taken
            at = onCurve (std::min (xOf (params_.threshold + 0.5 * params_.knee) + 14.0f, b.getRight() - 14.0f));
            return true;
        case Handle::Makeup:
            at = onCurve (b.getX() + 16.0f);
            return true;
        case Handle::Ceiling:
            if (! params_.limiter || params_.ceiling < scale_.lo || params_.ceiling > scale_.hi) return false;
            at = { b.getX() + b.getWidth() * 0.3f, yOf (params_.ceiling) };
            return true;
        default:
            return false;
    }
}

CurveGraph::Handle CurveGraph::handleAt (juce::Point<float> at, int& pointIndex) const
{
    pointIndex = -1;
    float best = kPick;
    Handle found = Handle::None;
    if (params_.curve == Params::Curve::Points)
        for (int i = 0; i < (int) params_.points.size(); ++i)
        {
            const auto& q = params_.points[(size_t) i];
            const float d = at.getDistanceFrom ({ xOf (q.in), juce::jlimit (plot().getY(), plot().getBottom(),
                                                                            yOf (q.out + makeupDb (params_))) });
            if (d < best) { best = d; found = Handle::Point; pointIndex = i; }
        }
    for (const auto h : { Handle::Threshold, Handle::Ratio, Handle::Knee, Handle::Makeup, Handle::Ceiling })
    {
        juce::Point<float> p;
        if (handlePosition (h, p) && at.getDistanceFrom (p) < best)
        {
            best = at.getDistanceFrom (p);
            found = h;
            pointIndex = -1;
        }
    }
    // The ceiling is taken anywhere along its line.
    if (found == Handle::None && params_.limiter && plot().contains (at) && std::abs (at.y - yOf (params_.ceiling)) < 4.0f)
        found = Handle::Ceiling;
    return found;
}

juce::String CurveGraph::readout() const
{
    switch (dragged_ != Handle::None ? dragged_ : hovered_)
    {
        case Handle::Threshold: return "Threshold " + scale_.text (params_.threshold);
        case Handle::Ratio:
            return "Ratio " + (params_.ratio >= kInfiniteRatio ? juce::String ("inf") : juce::String (params_.ratio, 1)) + ":1";
        case Handle::Knee:      return "Knee " + juce::String (params_.knee, 1) + " dB";
        case Handle::Makeup:    return "Make-up gain " + signedDb (makeupDb (params_)) + " dB";
        case Handle::Ceiling:   return "Ceiling " + scale_.text (params_.ceiling);
        case Handle::Point:
        {
            const int i = dragged_ != Handle::None ? draggedPoint_ : hoveredPoint_;
            if (i < 0 || i >= (int) params_.points.size()) return {};
            const auto& q = params_.points[(size_t) i];
            return scale_.text (q.in) + " -> " + scale_.text (q.out);
        }
        case Handle::None: break;
    }
    if (! mouseIn_) return {};
    const double in = dbAtX (mouseX_), out = transferDb (params_, in);
    return scale_.text (in) + " -> " + scale_.text (out) + " (" + signedDb (out - in) + " dB)";
}

void CurveGraph::paint (juce::Graphics& g)
{
    g.fillAll (kPlotBg);
    const auto b = plot();
    if (b.getWidth() < 20.0f || b.getHeight() < 20.0f) return;
    g.setFont (fontOf (10.5f));

    // Grid and labels, every 10 dB of the unit shown.
    for (double db : ticks (scale_, 10.0))
    {
        const float x = xOf (db), y = yOf (db);
        g.setColour (kGrid);
        g.drawVerticalLine (juce::roundToInt (x), b.getY(), b.getBottom());
        g.drawHorizontalLine (juce::roundToInt (y), b.getX(), b.getRight());
        g.setColour (kAxisText);
        const auto label = juce::String (juce::roundToInt (db + scale_.offset));
        g.drawText (label, juce::Rectangle<float> (b.getX() - 38.0f, y - 7.0f, 34.0f, 14.0f), juce::Justification::centredRight);
        g.drawText (label, juce::Rectangle<float> (x - 16.0f, b.getBottom() + 2.0f, 32.0f, 13.0f), juce::Justification::centred);
    }
    g.drawText ("Input (" + scale_.unit + ")", juce::Rectangle<float> (b.getX(), b.getBottom() + 15.0f, b.getWidth(), 14.0f),
                juce::Justification::centred);

    {
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (b.getSmallestIntegerContainer());

        // Where the samples are.
        g.setColour (kInput.withAlpha (0.35f));
        for (int i = 0; i < (int) histogram_.size(); ++i)
        {
            const double db = Overview::kHistogramLoDb + i;
            if (db + 1.0 < scale_.lo || db > scale_.hi || histogram_[(size_t) i] <= 0.0f) continue;
            const float h = 0.22f * b.getHeight() * histogram_[(size_t) i];
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xOf (db) + 0.5f, b.getBottom() - h, xOf (db + 1.0) - 0.5f, b.getBottom()));
        }

        g.setColour (kFrame);   // 1:1
        dashed (g, { xOf (scale_.lo), yOf (scale_.lo), xOf (scale_.hi), yOf (scale_.hi) });

        if (params_.curve == Params::Curve::Ratio)
        {
            g.setColour (kThreshold.withAlpha (0.45f));
            dashed (g, { xOf (params_.threshold), b.getY(), xOf (params_.threshold), b.getBottom() });
        }
        if (params_.limiter)
        {
            g.setColour (kCeiling.withAlpha (0.7f));
            dashed (g, { b.getX(), yOf (params_.ceiling), b.getRight(), yOf (params_.ceiling) });
        }

        const auto pathOf = [&] (auto&& level)
        {
            juce::Path p;
            const int steps = juce::roundToInt (2.0f * b.getWidth());
            for (int i = 0; i <= steps; ++i)
            {
                const float x = b.getX() + b.getWidth() * (float) i / (float) steps;
                const float y = juce::jlimit (b.getY() - 50.0f, b.getBottom() + 50.0f, yOf (level (dbAtX (x))));
                if (i == 0) p.startNewSubPath (x, y);
                else p.lineTo (x, y);
            }
            return p;
        };
        // The processed signal by itself, where the mix or the ceiling hides it.
        if (params_.limiter || params_.mix < 100.0)
        {
            g.setColour (kCurve.withAlpha (0.35f));
            g.strokePath (pathOf ([this] (double db) { return wetDb (params_, db); }), juce::PathStrokeType (1.2f));
        }
        g.setColour (kCurve);
        g.strokePath (pathOf ([this] (double db) { return transferDb (params_, db); }), juce::PathStrokeType (2.0f));
    }

    g.setColour (kFrame);
    g.drawRect (b, 1.0f);

    // The handles.
    const auto active = [this] (Handle h) { return dragged_ != Handle::None ? dragged_ == h : hovered_ == h; };
    if (params_.curve == Params::Curve::Points)
        for (int i = 0; i < (int) params_.points.size(); ++i)
        {
            const auto& q = params_.points[(size_t) i];
            const bool on = active (Handle::Point) && i == (dragged_ != Handle::None ? draggedPoint_ : hoveredPoint_);
            const float r = on ? kHandleR + 1.0f : kHandleR - 0.5f;
            g.setColour (on ? juce::Colours::white : kCurve);
            g.fillEllipse (juce::Rectangle<float> (2.0f * r, 2.0f * r)
                               .withCentre ({ xOf (q.in), juce::jlimit (b.getY(), b.getBottom(), yOf (q.out + makeupDb (params_))) }));
        }
    for (const auto h : { Handle::Makeup, Handle::Ceiling, Handle::Ratio, Handle::Knee, Handle::Threshold })
    {
        juce::Point<float> p;
        if (! handlePosition (h, p)) continue;
        const float r = active (h) ? kHandleR + 1.0f : kHandleR;
        const auto box = juce::Rectangle<float> (2.0f * r, 2.0f * r).withCentre (p);
        const auto colour = h == Handle::Ceiling ? kCeiling : h == Handle::Threshold ? kThreshold : kCurve;
        juce::Path shape;
        if (h == Handle::Threshold || h == Handle::Ratio) shape.addEllipse (box);
        else if (h == Handle::Knee) shape.addPolygon (p, 4, r + 0.5f);
        else shape.addRoundedRectangle (box.reduced (0.0f, 1.5f), 2.0f);
        g.setColour (active (h) ? juce::Colours::white : colour);
        g.fillPath (shape);
        g.setColour (kPlotBg);
        g.strokePath (shape, juce::PathStrokeType (1.0f));
    }

    if (dot_)
    {
        const juce::Point<float> p (juce::jlimit (b.getX(), b.getRight(), xOf (dotIn_)), juce::jlimit (b.getY(), b.getBottom(), yOf (dotOut_)));
        g.setColour (juce::Colours::red);
        g.drawEllipse (juce::Rectangle<float> (13.0f, 13.0f).withCentre (p), 2.0f);
    }

    if (const auto text = readout(); text.isNotEmpty())
    {
        g.setColour (kInk);
        g.setFont (fontOf (12.0f));
        g.drawText (text, b.reduced (7.0f, 4.0f).removeFromTop (16.0f), juce::Justification::left);
    }
}

void CurveGraph::hoverAt (juce::Point<float> at)
{
    int i = -1;
    hovered_ = handleAt (at, i);
    hoveredPoint_ = i;
    mouseIn_ = plot().contains (at);
    mouseX_ = at.x;
    switch (hovered_)
    {
        case Handle::Threshold:
        case Handle::Knee:    setMouseCursor (juce::MouseCursor::LeftRightResizeCursor); break;
        case Handle::Ratio:
        case Handle::Makeup:
        case Handle::Ceiling: setMouseCursor (juce::MouseCursor::UpDownResizeCursor); break;
        case Handle::Point:   setMouseCursor (juce::MouseCursor::PointingHandCursor); break;
        case Handle::None:
            setMouseCursor (params_.curve == Params::Curve::Points && mouseIn_ ? juce::MouseCursor::CrosshairCursor
                                                                               : juce::MouseCursor::NormalCursor);
            break;
    }
    repaint();
}

void CurveGraph::mouseMove (const juce::MouseEvent& e) { hoverAt (e.position); }

void CurveGraph::mouseExit (const juce::MouseEvent&)
{
    hovered_ = Handle::None;
    hoveredPoint_ = -1;
    mouseIn_ = false;
    repaint();
}

void CurveGraph::changed()
{
    if (onChange) onChange (params_);
    repaint();
}

void CurveGraph::mouseDown (const juce::MouseEvent& e)
{
    int i = -1;
    const auto h = handleAt (e.position, i);
    if (e.mods.isPopupMenu())
    {
        // Remove a point; the curve keeps one at least.
        if (h == Handle::Point && params_.points.size() > 1)
        {
            params_.points.erase (params_.points.begin() + i);
            hovered_ = Handle::None;
            hoveredPoint_ = -1;
            changed();
        }
        return;
    }
    atPress_ = params_;
    press_ = e.position;
    makeupAtPress_ = makeupDb (params_);
    dragged_ = h;
    draggedPoint_ = i;
    if (h == Handle::None && params_.curve == Params::Curve::Points && plot().contains (e.position))
    {
        const CurvePoint q { roundTo (dbAtX (e.position.x), 0.1), roundTo (dbAtY (e.position.y) - makeupAtPress_, 0.1) };
        auto& pts = params_.points;
        const auto at = std::lower_bound (pts.begin(), pts.end(), q.in, [] (const CurvePoint& a, double v) { return a.in < v; });
        if ((at == pts.end() || at->in - q.in > 0.05) && (at == pts.begin() || q.in - (at - 1)->in > 0.05))
        {
            draggedPoint_ = (int) (pts.insert (at, q) - pts.begin());
            dragged_ = Handle::Point;
            atPress_ = params_;
            changed();
        }
    }
    repaint();
}

void CurveGraph::mouseDrag (const juce::MouseEvent& e)
{
    if (dragged_ == Handle::None || e.mods.isPopupMenu()) return;
    // A press that does not move leaves the value alone.
    if (e.position.getDistanceFrom (press_) < 1.0f && params_ == atPress_) return;
    const double in = juce::jlimit (scale_.lo, scale_.hi, dbAtX (e.position.x));
    const double out = juce::jlimit (scale_.lo, scale_.hi, dbAtY (e.position.y));
    const double dx = dbAtX (e.position.x) - dbAtX (press_.x), dy = dbAtY (e.position.y) - dbAtY (press_.y);
    switch (dragged_)
    {
        case Handle::Threshold: params_.threshold = roundTo (in, 0.1); break;
        case Handle::Knee:
            params_.knee = roundTo (juce::jlimit (0.0, kMaxKneeDb, atPress_.knee + 2.0 * dx), 0.1);
            break;
        case Handle::Ratio:
        {
            // The slope from the threshold to where the mouse is at the right edge.
            const double run = scale_.hi - params_.threshold;
            if (run <= 0.0) break;
            const double slope = (out - makeupAtPress_ - params_.threshold) / run;
            params_.ratio = slope <= 1.0 / kInfiniteRatio ? kInfiniteRatio : juce::jlimit (1.0, kInfiniteRatio, roundTo (1.0 / slope, 0.1));
            break;
        }
        case Handle::Makeup:
            params_.autoMakeup = false;
            params_.makeup = roundTo (juce::jlimit (-kMaxMakeupDb, kMaxMakeupDb, makeupAtPress_ + dy), 0.1);
            break;
        case Handle::Ceiling: params_.ceiling = roundTo (out, 0.1); break;
        case Handle::Point:
        {
            auto& pts = params_.points;
            if (draggedPoint_ < 0 || draggedPoint_ >= (int) pts.size()) break;
            const size_t k = (size_t) draggedPoint_;
            const double lo = k > 0 ? pts[k - 1].in + 0.1 : scale_.lo, hi = k + 1 < pts.size() ? pts[k + 1].in - 0.1 : scale_.hi;
            pts[k].in = roundTo (juce::jlimit (std::min (lo, hi), std::max (lo, hi), in), 0.1);
            pts[k].out = roundTo (out - makeupAtPress_, 0.1);
            break;
        }
        case Handle::None: break;
    }
    mouseX_ = e.position.x;
    changed();
}

void CurveGraph::mouseUp (const juce::MouseEvent& e)
{
    dragged_ = Handle::None;
    draggedPoint_ = -1;
    hoverAt (e.position);
}

void CurveGraph::mouseDoubleClick (const juce::MouseEvent& e)
{
    int i = -1;
    const auto h = handleAt (e.position, i);
    dragged_ = Handle::None;
    const Params d;
    switch (h)
    {
        case Handle::Point:     if (onEditPoint) onEditPoint (i); return;
        case Handle::Threshold: params_.threshold = d.threshold; break;
        case Handle::Ratio:     params_.ratio = d.ratio; break;
        case Handle::Knee:      params_.knee = d.knee; break;
        case Handle::Makeup:    params_.makeup = d.makeup; params_.autoMakeup = false; break;
        case Handle::Ceiling:   params_.ceiling = d.ceiling; break;
        case Handle::None:      return;
    }
    changed();
}

// ================================================================ LevelGraph

LevelGraph::LevelGraph()
{
    setComponentID ("dyn-levels");
    setTooltip ("The range over time, on the same levels as the curve: before (grey) and after (green), and the gain "
                "applied (orange) under it. Drag the threshold or the ceiling; click to move the playhead.");
}

void LevelGraph::setOverview (Overview o, double start, double end)
{
    overview_ = std::move (o);
    start_ = start;
    end_ = end;
    message_ = {};
    repaint();
}

void LevelGraph::setPlayhead (double secs)
{
    if (std::abs (secs - playhead_) < 1e-6) return;
    playhead_ = secs;
    repaint();
}

void LevelGraph::setMessage (const juce::String& m)
{
    if (m.isNotEmpty()) overview_ = {};
    message_ = m;
    repaint();
}

juce::Rectangle<float> LevelGraph::plot() const
{
    return getLocalBounds().toFloat().withTrimmedLeft (42.0f).withTrimmedRight (10.0f).withTrimmedTop (8.0f)
        .withTrimmedBottom (32.0f + 80.0f);
}

juce::Rectangle<float> LevelGraph::gainPlot() const
{
    auto b = getLocalBounds().toFloat().withTrimmedLeft (42.0f).withTrimmedRight (10.0f).withTrimmedBottom (32.0f);
    return b.removeFromBottom (66.0f);
}

float LevelGraph::yOf (double db) const
{
    const auto b = plot();
    return b.getBottom() - (float) ((db - scale_.lo) / (scale_.hi - scale_.lo)) * b.getHeight();
}

double LevelGraph::dbAtY (float y) const
{
    const auto b = plot();
    return scale_.lo + (double) (b.getBottom() - y) / std::max (1.0f, b.getHeight()) * (scale_.hi - scale_.lo);
}

double LevelGraph::timeAtX (float x) const
{
    const auto b = plot();
    return start_ + (end_ - start_) * juce::jlimit (0.0, 1.0, (double) (x - b.getX()) / std::max (1.0f, b.getWidth()));
}

LevelGraph::Line LevelGraph::lineAt (juce::Point<float> at) const
{
    if (! plot().expanded (0.0f, 4.0f).contains (at)) return Line::None;
    const float toCeiling = params_.limiter ? std::abs (at.y - yOf (params_.ceiling)) : 1e6f;
    const float toThreshold = params_.curve == Params::Curve::Ratio ? std::abs (at.y - yOf (params_.threshold)) : 1e6f;
    if (std::min (toCeiling, toThreshold) > 5.0f) return Line::None;
    return toCeiling < toThreshold ? Line::Ceiling : Line::Threshold;
}

void LevelGraph::paint (juce::Graphics& g)
{
    g.fillAll (kPlotBg);
    const auto b = plot(), gb = gainPlot();
    if (b.getWidth() < 20.0f || b.getHeight() < 20.0f) return;
    g.setFont (fontOf (10.5f));
    for (double db : ticks (scale_, 10.0))
    {
        const float y = yOf (db);
        g.setColour (kGrid);
        g.drawHorizontalLine (juce::roundToInt (y), b.getX(), b.getRight());
        g.setColour (kAxisText);
        g.drawText (juce::String (juce::roundToInt (db + scale_.offset)),
                    juce::Rectangle<float> (b.getX() - 38.0f, y - 7.0f, 34.0f, 14.0f), juce::Justification::centredRight);
    }

    const auto& cols = overview_.columns;
    const int n = (int) cols.size();
    const double length = end_ - start_;

    // The gain's own scale: 0 dB, and all there is.
    const double gLo = std::min (-12.0, std::floor (overview_.minGainDb / 6.0) * 6.0);
    const double gHi = std::max (6.0, std::ceil (overview_.maxGainDb / 6.0) * 6.0);
    const auto gainY = [&] (double db)
    { return gb.getBottom() - (float) ((juce::jlimit (gLo, gHi, db) - gLo) / (gHi - gLo)) * gb.getHeight(); };
    for (double db : { gLo, 0.0, gHi })
    {
        g.setColour (kGrid);
        g.drawHorizontalLine (juce::roundToInt (gainY (db)), gb.getX(), gb.getRight());
        g.setColour (kAxisText);
        g.drawText (juce::String (juce::roundToInt (db)), juce::Rectangle<float> (gb.getX() - 38.0f, gainY (db) - 7.0f, 34.0f, 14.0f),
                    juce::Justification::centredRight);
    }

    if (length > 0.0)
    {
        double step = 1.0;   // 1, 2, 5 x a power of ten: about eight labels
        const double raw = length / 8.0, mag = std::pow (10.0, std::floor (std::log10 (raw)));
        for (double m : { 1.0, 2.0, 5.0, 10.0 })
            if (m * mag >= raw * 0.999) { step = m * mag; break; }
        const int decimals = std::max (0, (int) std::ceil (-std::log10 (step) - 1e-9));
        for (double t = std::ceil (start_ / step - 1e-9) * step; t <= end_ + 1e-9; t += step)
        {
            const float x = b.getX() + (float) ((t - start_) / length) * b.getWidth();
            g.setColour (kGrid);
            g.drawVerticalLine (juce::roundToInt (x), b.getY(), b.getBottom());
            g.drawVerticalLine (juce::roundToInt (x), gb.getY(), gb.getBottom());
            g.setColour (kAxisText);
            g.drawText (juce::String (t, decimals), juce::Rectangle<float> (x - 30.0f, gb.getBottom() + 2.0f, 60.0f, 13.0f),
                        juce::Justification::centred);
        }
        g.drawText ("Time (s)", juce::Rectangle<float> (gb.getX(), gb.getBottom() + 15.0f, gb.getWidth(), 14.0f),
                    juce::Justification::centred);
    }

    if (n > 1)
    {
        const auto xOf = [&] (int i) { return b.getX() + b.getWidth() * (float) i / (float) (n - 1); };
        const auto areaOf = [&] (auto&& level, bool closed)
        {
            juce::Path p;
            for (int i = 0; i < n; ++i)
            {
                const float y = juce::jlimit (b.getY(), b.getBottom(), yOf (level (cols[(size_t) i])));
                if (i == 0) p.startNewSubPath (xOf (i), y);
                else p.lineTo (xOf (i), y);
            }
            if (closed)
            {
                p.lineTo (b.getRight(), b.getBottom());
                p.lineTo (b.getX(), b.getBottom());
                p.closeSubPath();
            }
            return p;
        };
        const auto before = [] (const Overview::Column& c) { return (double) c.inDb; };
        const auto after = [] (const Overview::Column& c) { return (double) c.outDb; };
        g.setColour (kInput.withAlpha (0.55f));
        g.fillPath (areaOf (before, true));
        g.setColour (kCurve.withAlpha (0.30f));
        g.fillPath (areaOf (after, true));
        g.setColour (kCurve);
        g.strokePath (areaOf (after, false), juce::PathStrokeType (1.3f));

        juce::Path gain;
        bool drawing = false;
        for (int i = 0; i < n; ++i)
        {
            if (! cols[(size_t) i].sound) { drawing = false; continue; }   // silence has no gain
            const float y = gainY (cols[(size_t) i].gainDb);
            if (drawing) gain.lineTo (xOf (i), y);
            else gain.startNewSubPath (xOf (i), y);
            drawing = true;
        }
        g.setColour (kGain);
        g.strokePath (gain, juce::PathStrokeType (1.5f));
    }

    const auto level = [&] (double db, juce::Colour c, const juce::String& name, bool on)
    {
        if (db < scale_.lo || db > scale_.hi) return;
        const float y = yOf (db);
        g.setColour (c.withAlpha (on ? 1.0f : 0.8f));
        dashed (g, { b.getX(), y, b.getRight(), y }, on ? 2.0f : 1.2f);
        const bool under = y - 14.0f < b.getY();
        g.drawText (name, juce::Rectangle<float> (b.getX() + 6.0f, under ? y + 1.0f : y - 14.0f, 160.0f, 13.0f), juce::Justification::left);
    };
    if (params_.curve == Params::Curve::Ratio)
        level (params_.threshold, kThreshold, "Threshold", dragged_ == Line::Threshold);
    if (params_.limiter)
        level (params_.ceiling, kCeiling, "Ceiling", dragged_ == Line::Ceiling);

    if (playhead_ >= start_ && playhead_ <= end_ && length > 0.0)
    {
        const float x = b.getX() + (float) ((playhead_ - start_) / length) * b.getWidth();
        g.setColour (juce::Colours::red);
        g.drawLine (x, b.getY(), x, b.getBottom(), 1.0f);
        g.drawLine (x, gb.getY(), x, gb.getBottom(), 1.0f);
    }

    g.setColour (kFrame);
    g.drawRect (b, 1.0f);
    g.drawRect (gb, 1.0f);
    g.setColour (kInk.withAlpha (0.8f));
    g.drawText ("Gain (dB)", gb.reduced (6.0f, 3.0f).removeFromBottom (13.0f), juce::Justification::left);
    {
        auto legend = b.reduced (7.0f, 4.0f).removeFromTop (13.0f).removeFromRight (104.0f);
        g.setColour (kInput);
        g.fillRect (legend.removeFromLeft (9.0f).withSizeKeepingCentre (9.0f, 9.0f));
        g.setColour (kInk.withAlpha (0.8f));
        g.drawText ("Before", legend.removeFromLeft (46.0f).withTrimmedLeft (4.0f), juce::Justification::left);
        g.setColour (kCurve);
        g.fillRect (legend.removeFromLeft (9.0f).withSizeKeepingCentre (9.0f, 9.0f));
        g.setColour (kInk.withAlpha (0.8f));
        g.drawText ("After", legend.withTrimmedLeft (4.0f), juce::Justification::left);
    }
    if (message_.isNotEmpty())
    {
        g.setColour (kInk);
        g.setFont (fontOf (13.0f));
        g.drawText (message_, b, juce::Justification::centred);
    }
}

void LevelGraph::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (lineAt (e.position) != Line::None ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
}

void LevelGraph::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) return;
    dragged_ = lineAt (e.position);
    if (dragged_ == Line::None && end_ > start_ && plot().getUnion (gainPlot()).contains (e.position) && onSeek)
        onSeek (timeAtX (e.position.x));
    repaint();
}

void LevelGraph::mouseDrag (const juce::MouseEvent& e)
{
    if (dragged_ == Line::None) return;
    const double db = roundTo (juce::jlimit (scale_.lo, scale_.hi, dbAtY (e.position.y)), 0.1);
    (dragged_ == Line::Threshold ? params_.threshold : params_.ceiling) = db;
    if (onChange) onChange (params_);
    repaint();
}

void LevelGraph::mouseUp (const juce::MouseEvent&)
{
    dragged_ = Line::None;
    repaint();
}

// ================================================================ DynamicsView

struct DynamicsView::Input
{
    int docId = -1;
    double rate = 0.0;
    double startSecs = 0.0;                    // of the previewed part
    int64_t lead = 0, frames = 0;              // frames read before it, and its own
    std::vector<std::vector<float>> audio;     // every channel: lead + frames + the look-ahead's
    std::vector<std::vector<float>> selected;  // a spectral selection's sound in it (then no lead)
    std::vector<int> affected;
};

struct DynamicsView::Result
{
    std::shared_ptr<const Input> input;
    std::shared_ptr<const AudioEngine::SoloAudio> solo;
    Overview overview;
};

DynamicsView::DynamicsView (Application& a) : app (a)
{
    if (app.recentStore != nullptr)
    {
        Params p;
        if (fromVar (juce::JSON::parse (app.recentStore->getValue ("compressor_params")), p)) params_ = p;
        userPresets_ = parsePresets (app.recentStore->getValue ("compressor_presets"));
    }
    setUp();
    rebuildPresets();
    syncControls();
    setSize (kWidth, kHeight);
    setWantsKeyboardFocus (true);
    refresh();
    startTimer (100);
}

DynamicsView::~DynamicsView()
{
    stopTimer();
    stopListening();
    alive_->store (false);
    worker_.removeAllJobs (true, 60000);
}

void DynamicsView::setUpSlider (juce::Slider& s, double lo, double hi, double step, double middle, const juce::String& unit)
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 66, 20);
    s.setRange (lo, hi, step);
    if (middle > lo && middle < hi) s.setSkewFactorFromMidPoint (middle);
    s.setNumDecimalPlacesToDisplay (step >= 1.0 ? 0 : 1);
    s.setTextValueSuffix (unit);
}

void DynamicsView::addRow (int column, const juce::String& label, juce::Component& c, const juce::String& tip)
{
    auto row = std::make_unique<Row>();
    row->label.setText (label, juce::dontSendNotification);
    row->label.setFont (fontOf (12.5f));
    row->label.setColour (juce::Label::textColourId, kInk);
    row->label.setMinimumHorizontalScale (0.9f);
    row->label.setBorderSize ({ 0, 0, 0, 2 });
    row->label.setTooltip (tip);
    row->control = &c;
    if (label.isNotEmpty()) addAndMakeVisible (row->label);
    addAndMakeVisible (c);
    if (auto* t = dynamic_cast<juce::SettableTooltipClient*> (&c)) t->setTooltip (tip);
    columns_[column].push_back (std::move (row));
}

void DynamicsView::setUp()
{
    addAndMakeVisible (curve_);
    addAndMakeVisible (levels_);
    curve_.onChange = [this] (const Params& p) { graphChanged (p); };
    curve_.onEditPoint = [this] (int i) { editPoint (i); };
    levels_.onChange = [this] (const Params& p) { graphChanged (p); };
    levels_.onSeek = [this] (double t) { app.setPlayhead (t); };

    const char* titles[] = { "Curve", "Time Response", "Detector", "Limiter" };
    for (int i = 0; i < 4; ++i)
    {
        titles_[i].setText (titles[i], juce::dontSendNotification);
        titles_[i].setFont (juce::Font (juce::FontOptions (13.0f, juce::Font::bold)));
        titles_[i].setColour (juce::Label::textColourId, kInk);
        titles_[i].setBorderSize ({ 0, 0, 0, 0 });
        addAndMakeVisible (titles_[i]);
    }

    shape_.addItem ("Threshold and Ratio", 1);
    shape_.addItem ("Custom Points", 2);
    detector_.addItem ("Peak", 1);
    detector_.addItem ("RMS", 2);

    setUpSlider (threshold_, scale_.lo, scale_.hi, 0.1, kNoSkew, {});
    setUpSlider (ratio_, 1.0, kInfiniteRatio, 0.1, 5.0, {});
    setUpSlider (knee_, 0.0, kMaxKneeDb, 0.1, kNoSkew, " dB");
    setUpSlider (makeup_, -kMaxMakeupDb, kMaxMakeupDb, 0.1, kNoSkew, " dB");
    setUpSlider (mix_, 0.0, 100.0, 1.0, kNoSkew, " %");
    setUpSlider (attack_, 0.0, kMaxAttackMs, 0.1, 30.0, " ms");
    setUpSlider (hold_, 0.0, kMaxHoldMs, 0.1, 60.0, " ms");
    setUpSlider (release_, 0.0, kMaxReleaseMs, 1.0, 300.0, " ms");
    setUpSlider (lookAhead_, 0.0, kMaxLookAheadMs, 0.1, 10.0, " ms");
    setUpSlider (rmsWindow_, kMinRmsMs, kMaxRmsMs, 0.1, 30.0, " ms");
    setUpSlider (lowCut_, 0.0, 20000.0, 1.0, 600.0, {});
    setUpSlider (highCut_, 1.0, 20000.0, 1.0, 1500.0, {});
    setUpSlider (ceiling_, scale_.lo, scale_.hi, 0.1, kNoSkew, {});
    setUpSlider (limiterRelease_, 0.0, kMaxReleaseMs, 1.0, 300.0, " ms");

    // Levels are typed and read in the file's unit.
    for (auto* s : { &threshold_, &ceiling_ })
    {
        s->textFromValueFunction = [this] (double v) { return juce::String (v + scale_.offset, 1) + " dB"; };
        s->valueFromTextFunction = [this] (const juce::String& t) { return t.getDoubleValue() - scale_.offset; };
    }
    ratio_.textFromValueFunction = [] (double v)
    { return (v >= kInfiniteRatio ? juce::String ("inf") : juce::String (v, 1)) + ":1"; };
    ratio_.valueFromTextFunction = [] (const juce::String& t)
    { return t.trim().startsWithIgnoreCase ("inf") ? kInfiniteRatio : t.getDoubleValue(); };
    lowCut_.textFromValueFunction = [] (double v) { return v <= 0.0 ? juce::String ("Off") : juce::String (juce::roundToInt (v)) + " Hz"; };
    lowCut_.valueFromTextFunction = [] (const juce::String& t) { return t.getDoubleValue(); };
    highCut_.textFromValueFunction = [] (double v)
    { return v >= 20000.0 ? juce::String ("Off") : juce::String (juce::roundToInt (v)) + " Hz"; };
    highCut_.valueFromTextFunction = [] (const juce::String& t)
    { return t.getDoubleValue() > 0.0 ? t.getDoubleValue() : 20000.0; };
    for (auto* s : { &threshold_, &ceiling_, &ratio_, &lowCut_, &highCut_ }) s->updateText();

    addRow (0, "Shape:", shape_, "Threshold and Ratio: the usual compressor. Custom Points: any curve, drawn point by point on the "
                                 "graph (gates, expanders, louder quiet parts); it starts from the curve shown.");
    addRow (0, "Threshold:", threshold_, "The level from which the sound is turned down.");
    addRow (0, "Ratio:", ratio_, "4:1 = 4 dB more coming in above the threshold give 1 dB more coming out. inf:1 lets nothing "
                                 "above the threshold (type inf).");
    addRow (0, "Knee:", knee_, "How wide the bend around the threshold is: 0 is a corner.");
    addRow (0, "Make-up:", makeup_, "The gain added after the curve.");
    addRow (0, {}, autoMakeup_, "Sets the make-up gain so that a full-scale sound (0 dBFS) stays at full scale.");

    addRow (1, {}, instant_, "No attack, no release, no detector: every sample's amplitude goes through the curve by itself, "
                             "whatever came before it. The limiter then clips at its ceiling.");
    addRow (1, "Attack:", attack_, "How fast the gain follows a rising level (time to 63 % of the change).");
    addRow (1, "Hold:", hold_, "How long the gain stays after a peak before the release starts.");
    addRow (1, "Release:", release_, "How fast the gain follows a falling level (time to 63 % of the change).");
    addRow (1, {}, autoRelease_, "Short peaks recover fast (50 ms), long loud passages slowly (1.2 s).");
    addRow (1, "Look-ahead:", lookAhead_, "The gain starts to move this long before the sound that calls for it. No delay is added.");

    addRow (2, "Level:", detector_, "Peak: the highest sample. RMS: the average power, closer to the loudness.");
    addRow (2, "RMS window:", rmsWindow_, "The time the RMS level is averaged over.");
    addRow (2, "Listen to:", listenTo_, "Loudest channel: one gain for every channel, the stereo image stays. Each channel: its own gain. "
                                        "A channel: its level sets the gain of all (side chain), even when it is hidden and stays as it is.");
    addRow (2, "Low cut:", lowCut_, "Takes the low frequencies out of what the detector hears (12 dB / octave), so that a bass does "
                                    "not pull everything down. The sound itself is not filtered.");
    addRow (2, "High cut:", highCut_, "Takes the high frequencies out of what the detector hears (12 dB / octave). The sound itself "
                                      "is not filtered.");

    addRow (3, {}, limiter_, "Nothing comes out above the ceiling: a limiter with 5 ms of look-ahead, after everything else.");
    addRow (3, "Ceiling:", ceiling_, "The highest level that comes out.");
    addRow (3, "Release:", limiterRelease_, "How fast the limiter lets go after a peak.");
    addRow (3, {}, truePeak_, "Also holds the peaks between the samples, which a converter or an MP3 brings back (4 x oversampled).");
    addRow (3, "Mix:", mix_, "How much of the processed sound: under 100 %, the untouched sound is added back before the limiter "
                             "(parallel compression).");

    const auto bind = [this] (juce::Slider& s, double Params::* member)
    {
        s.onValueChange = [this, &s, member]
        {
            if (settingControls_) return;
            params_.*member = s.getValue();
            controlChanged();
        };
    };
    bind (threshold_, &Params::threshold);
    bind (ratio_, &Params::ratio);
    bind (knee_, &Params::knee);
    bind (makeup_, &Params::makeup);
    bind (mix_, &Params::mix);
    bind (attack_, &Params::attack);
    bind (hold_, &Params::hold);
    bind (release_, &Params::release);
    bind (lookAhead_, &Params::lookAhead);
    bind (rmsWindow_, &Params::rmsWindow);
    bind (lowCut_, &Params::lowCut);
    bind (ceiling_, &Params::ceiling);
    bind (limiterRelease_, &Params::limiterRelease);
    highCut_.onValueChange = [this]
    {
        if (settingControls_) return;
        params_.highCut = highCut_.getValue() >= 20000.0 ? 0.0 : highCut_.getValue();
        controlChanged();
    };
    const auto bindToggle = [this] (juce::ToggleButton& b, bool Params::* member)
    {
        b.setColour (juce::ToggleButton::textColourId, kInk);
        b.onClick = [this, &b, member]
        {
            params_.*member = b.getToggleState();
            controlChanged();
        };
    };
    bindToggle (autoMakeup_, &Params::autoMakeup);
    bindToggle (instant_, &Params::instant);
    bindToggle (autoRelease_, &Params::autoRelease);
    bindToggle (limiter_, &Params::limiter);
    bindToggle (truePeak_, &Params::truePeak);
    shape_.onChange = [this]
    {
        if (settingControls_) return;
        if (shape_.getSelectedId() == 2 && params_.points.empty())
            params_.points = curveAsPoints (params_, scale_.lo, scale_.hi);
        params_.curve = shape_.getSelectedId() == 2 ? Params::Curve::Points : Params::Curve::Ratio;
        controlChanged();
    };
    detector_.onChange = [this]
    {
        if (settingControls_) return;
        params_.detector = detector_.getSelectedId() == 2 ? Params::Detector::Rms : Params::Detector::Peak;
        controlChanged();
    };
    listenTo_.onChange = [this]
    {
        if (settingControls_) return;
        const int id = listenTo_.getSelectedId();   // 1 linked, 2 each, 10 + channel
        params_.keyChannel = id >= 10 ? id - 10 : -1;
        params_.linked = id != 2;
        controlChanged();
    };

    presets_.setTextWhenNothingSelected ("Presets");
    presets_.setTooltip ("Built-in and saved settings.");
    presets_.onChange = [this]
    {
        if (settingControls_ || presets_.getSelectedId() == 0) return;
        choosePreset (presets_.getText());
    };
    savePreset_.setTooltip ("Saves the settings under a name (the same name replaces it).");
    savePreset_.onClick = [this] { askPresetName(); };
    deletePreset_.setTooltip ("Deletes the saved preset chosen (the built-in ones stay).");
    deletePreset_.onClick = [this] { deletePreset (presets_.getText()); };
    listenBtn_.setTooltip ("Plays the part shown in a loop with these settings, and follows every change. Nothing is edited.");
    listenBtn_.onClick = [this] { if (listen_.active || listenWhenReady_) stopListening(); else startListening(); };
    originalBtn_.setTooltip ("While listening: the sound without the effect, to compare.");
    originalBtn_.setClickingTogglesState (true);
    originalBtn_.onClick = [this] { setOriginal (originalBtn_.getToggleState()); };
    reset_.setTooltip ("Puts every setting back to its default.");
    reset_.onClick = [this] { setParams ({}); };
    apply_.setTooltip ("Applies the effect to the whole range (one undo step) and closes.");
    apply_.onClick = [this] { if (onApply) onApply(); };
    close_.onClick = [this] { if (onClose) onClose(); };
    for (auto* c : std::initializer_list<juce::Component*> { &presets_, &savePreset_, &deletePreset_, &listenBtn_, &originalBtn_,
                                                             &reset_, &apply_, &close_, &range_, &stats_ })
        addAndMakeVisible (*c);
    for (auto* l : { &range_, &stats_ })
    {
        l->setFont (fontOf (12.0f));
        l->setColour (juce::Label::textColourId, kInk);
        l->setMinimumHorizontalScale (0.8f);
    }
    range_.setJustificationType (juce::Justification::centredRight);
    stats_.setTooltip ("The part shown, before -> after.");
}

// ---------------------------------------------------------------- settings

void DynamicsView::syncControls()
{
    const juce::ScopedValueSetter<bool> guard (settingControls_, true);
    const auto& p = params_;
    const auto quiet = juce::dontSendNotification;
    shape_.setSelectedId (p.curve == Params::Curve::Points ? 2 : 1, quiet);
    threshold_.setValue (p.threshold, quiet);
    ratio_.setValue (p.ratio, quiet);
    knee_.setValue (p.knee, quiet);
    makeup_.setValue (makeupDb (p), quiet);
    mix_.setValue (p.mix, quiet);
    attack_.setValue (p.attack, quiet);
    hold_.setValue (p.hold, quiet);
    release_.setValue (p.release, quiet);
    lookAhead_.setValue (p.lookAhead, quiet);
    rmsWindow_.setValue (p.rmsWindow, quiet);
    lowCut_.setValue (p.lowCut, quiet);
    highCut_.setValue (p.highCut > 0.0 ? p.highCut : 20000.0, quiet);
    ceiling_.setValue (p.ceiling, quiet);
    limiterRelease_.setValue (p.limiterRelease, quiet);
    autoMakeup_.setToggleState (p.autoMakeup, quiet);
    instant_.setToggleState (p.instant, quiet);
    autoRelease_.setToggleState (p.autoRelease, quiet);
    limiter_.setToggleState (p.limiter, quiet);
    truePeak_.setToggleState (p.truePeak, quiet);
    detector_.setSelectedId (p.detector == Params::Detector::Rms ? 2 : 1, quiet);

    const int channels = app.audioEngine().isFileLoaded() ? app.audioEngine().numChannels() : 0;
    listenTo_.clear (quiet);
    listenTo_.addItem ("Loudest channel (linked)", 1);
    listenTo_.addItem ("Each channel by itself", 2);
    for (int ch = 0; ch < channels; ++ch)
        listenTo_.addItem ("Channel " + juce::String (ch + 1), 10 + ch);
    listenTo_.setSelectedId (p.keyChannel >= 0 && p.keyChannel < channels ? 10 + p.keyChannel : p.linked ? 1 : 2, quiet);

    // What has no effect with these settings is greyed.
    const bool ratio = p.curve == Params::Curve::Ratio, timed = ! p.instant;
    for (auto* s : { &threshold_, &ratio_, &knee_ }) s->setEnabled (ratio);
    makeup_.setEnabled (! p.autoMakeup);
    for (juce::Component* c : std::initializer_list<juce::Component*> { &attack_, &hold_, &autoRelease_, &lookAhead_, &detector_,
                                                                        &listenTo_, &lowCut_, &highCut_ })
        c->setEnabled (timed);
    release_.setEnabled (timed && ! p.autoRelease);
    rmsWindow_.setEnabled (timed && p.detector == Params::Detector::Rms);
    ceiling_.setEnabled (p.limiter);
    limiterRelease_.setEnabled (p.limiter && timed);
    truePeak_.setEnabled (p.limiter && timed);
    for (auto& column : columns_)
        for (auto& row : column)
            row->label.setAlpha (row->control->isEnabled() ? 1.0f : 0.45f);
}

void DynamicsView::controlChanged()
{
    {
        const juce::ScopedValueSetter<bool> guard (settingControls_, true);
        presets_.setSelectedId (0, juce::dontSendNotification);
        deletePreset_.setEnabled (false);
    }
    paramsChanged();
}

void DynamicsView::graphChanged (const Params& p)
{
    params_ = p;
    controlChanged();
}

void DynamicsView::paramsChanged()
{
    syncControls();
    curve_.setParams (params_);
    levels_.setParams (params_);
    render();
}

void DynamicsView::setParams (const Params& p)
{
    params_ = clamped (p);
    controlChanged();
}

void DynamicsView::remember() const
{
    if (app.recentStore != nullptr)
        app.recentStore->setValue ("compressor_params", juce::JSON::toString (toVar (params_, true), true));
}

// ---------------------------------------------------------------- presets

juce::StringArray DynamicsView::presetNames() const
{
    juce::StringArray names;
    for (const auto& p : builtInPresets()) names.add (p.name);
    for (const auto& p : userPresets_) names.add (p.name);
    return names;
}

void DynamicsView::rebuildPresets (const juce::String& select)
{
    const juce::ScopedValueSetter<bool> guard (settingControls_, true);
    presets_.clear (juce::dontSendNotification);
    int id = 1, chosen = 0;
    for (const auto& p : builtInPresets())
        presets_.addItem (p.name, id++);
    if (! userPresets_.empty()) presets_.addSeparator();
    for (const auto& p : userPresets_)
    {
        if (p.name == select) chosen = id;
        presets_.addItem (p.name, id++);
    }
    presets_.setSelectedId (chosen, juce::dontSendNotification);
    deletePreset_.setEnabled (chosen != 0);
}

void DynamicsView::savePresets()
{
    if (app.recentStore != nullptr)
        app.recentStore->setValue ("compressor_presets", serialisePresets (userPresets_));
}

bool DynamicsView::choosePreset (const juce::String& name)
{
    for (const auto* list : { &builtInPresets(), static_cast<const std::vector<Preset>*> (&userPresets_) })
        for (int i = 0; i < (int) list->size(); ++i)
            if ((*list)[(size_t) i].name == name)
            {
                setParams ((*list)[(size_t) i].params);   // forgets which preset was chosen
                const bool user = list == &userPresets_;
                const juce::ScopedValueSetter<bool> guard (settingControls_, true);
                presets_.setSelectedId ((user ? (int) builtInPresets().size() : 0) + i + 1, juce::dontSendNotification);
                deletePreset_.setEnabled (user);
                return true;
            }
    return false;
}

bool DynamicsView::storePreset (const juce::String& nameIn)
{
    const auto name = nameIn.trim();
    if (name.isEmpty()) return false;
    for (const auto& p : builtInPresets())
        if (p.name == name)
        {
            stats_.setText ("\"" + name + "\" is a built-in preset: choose another name.", juce::dontSendNotification);
            return false;
        }
    const auto it = std::find_if (userPresets_.begin(), userPresets_.end(), [&] (const Preset& p) { return p.name == name; });
    if (it != userPresets_.end()) it->params = params_;
    else userPresets_.push_back ({ name, params_ });
    savePresets();
    rebuildPresets (name);
    return true;
}

bool DynamicsView::deletePreset (const juce::String& name)
{
    const auto it = std::find_if (userPresets_.begin(), userPresets_.end(), [&] (const Preset& p) { return p.name == name; });
    if (it == userPresets_.end()) return false;
    userPresets_.erase (it);
    savePresets();
    rebuildPresets();
    return true;
}

void DynamicsView::askPresetName()
{
    if (presetNameForTests)
    {
        storePreset (presetNameForTests());
        return;
    }
    if (sc::alert::isHeadless()) return;   // no dialog in test runs
    juce::AlertWindow dlg ("Save Preset", "Name of the preset (the same name replaces it):", juce::AlertWindow::NoIcon, this);
    dlg.addTextEditor ("name", {}, "Name:");
    dlg.addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    dlg.addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    if (dlg.runModalLoop() == 1)
        storePreset (dlg.getTextEditorContents ("name"));
}

void DynamicsView::editPoint (int index)
{
    if (index < 0 || index >= (int) params_.points.size()) return;
    const auto q = params_.points[(size_t) index];
    double in = q.in + scale_.offset, out = q.out + scale_.offset;
    if (pointForTests)
    {
        if (! pointForTests (in, out)) return;
    }
    else
    {
        if (sc::alert::isHeadless()) return;
        juce::AlertWindow dlg ("Edit Point", "The levels of this point (" + scale_.unit + "):", juce::AlertWindow::NoIcon, this);
        dlg.addTextEditor ("in", juce::String (in, 1), "Input:");
        dlg.addTextEditor ("out", juce::String (out, 1), "Output:");
        dlg.addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
        dlg.addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        if (dlg.runModalLoop() != 1) return;
        const auto read = [&dlg] (const char* name, double& v)
        {
            const auto t = dlg.getTextEditorContents (name).trim().replaceCharacter (',', '.');
            if (t.isNotEmpty() && t.containsOnly ("+-.0123456789")) v = t.getDoubleValue();   // else as it was
        };
        read ("in", in);
        read ("out", out);
    }
    if (index >= (int) params_.points.size()) return;
    auto p = params_;
    p.points.erase (p.points.begin() + index);
    p.points.push_back ({ in - scale_.offset, out - scale_.offset });   // sorted by clamped(), the typed one wins
    setParams (p);
}

// ---------------------------------------------------------------- the preview

juce::String DynamicsView::currentStateKey() const
{
    const FileDoc* d = app.doc();
    if (d == nullptr || ! d->engine.isFileLoaded()) return "none";
    const auto r = app.dynamicsRange();
    const auto bb = d->spectralSel.boundingBox();
    juce::String key;
    key << d->id << "|" << (juce::int64) d->engine.contentVersion() << "|" << (juce::int64) r.getStart() << "|"
        << (juce::int64) r.getEnd() << "|" << d->spectralSel.count() << "|" << juce::String (bb.getX(), 6) << "|"
        << juce::String (bb.getY(), 3) << "|" << juce::String (bb.getRight(), 6) << "|" << juce::String (bb.getBottom(), 3)
        << "|" << juce::String (app.scale().levelOffsetDb(), 3) << app.scale().levelUnitLabel();
    for (int ch : app.visibleChannels) key << "," << ch;
    return key;
}

void DynamicsView::setScale (const LevelScale& s)
{
    if (s == scale_) return;
    scale_ = s;
    {
        const juce::ScopedValueSetter<bool> guard (settingControls_, true);
        for (auto* sl : { &threshold_, &ceiling_ })
        {
            sl->setRange (s.lo, s.hi, 0.1);
            sl->updateText();
        }
    }
    syncControls();
    curve_.setScale (s);
    levels_.setScale (s);
}

void DynamicsView::refresh (bool force)
{
    const auto key = currentStateKey();
    if (! force && key == stateKey_) return;
    const bool wasListening = listen_.active;
    if (wasListening) stopListening();
    stateKey_ = pendingKey_ = key;
    input_.reset();
    solo_.reset();
    preview_ = {};
    curve_.setHistogram ({});
    stats_.setText ({}, juce::dontSendNotification);
    syncControls();
    curve_.setParams (params_);
    levels_.setParams (params_);

    FileDoc* d = app.doc();
    const auto r = app.dynamicsRange();
    const bool usable = d != nullptr && d->engine.isFileLoaded() && r.getLength() > 0 && ! app.visibleChannels.empty();
    apply_.setEnabled (usable);
    listenBtn_.setEnabled (usable);
    if (! usable)
    {
        const juce::String why = d == nullptr || ! d->engine.isFileLoaded() ? "No file open."
                                 : r.getLength() <= 0 ? "The range is empty." : "No channel is shown.";
        range_.setText (why, juce::dontSendNotification);
        levels_.setMessage (why);
        return;
    }
    auto& eng = d->engine;
    const double rate = eng.sampleRate();
    const int channels = eng.numChannels();

    // Calibrated files: levels in their unit (one offset for every channel).
    LevelScale s = scale_;
    const auto& cal = app.scale();
    s.offset = 0.0;
    s.unit = "dBFS";
    if (cal.isCalibrated())
    {
        bool same = cal.isCalibratedFor (0);
        for (int ch = 1; ch < channels; ++ch)
            same = same && cal.isCalibratedFor (ch) && std::abs (cal.levelOffsetDb (ch) - cal.levelOffsetDb (0)) < 1e-9;
        if (same)
        {
            s.offset = cal.levelOffsetDb (0);
            s.unit = cal.levelUnitLabel();
        }
    }
    setScale (s);

    // 30 s at most (less with many channels: about 100 MB), from the playhead
    // when it is in the range.
    const int64_t most = std::max<int64_t> (1, std::min ((int64_t) (kMaxPreviewSecs * rate), (int64_t) 24000000 / std::max (1, channels)));
    int64_t start = r.getStart();
    const int64_t frames = std::min (r.getLength(), most);
    if (frames < r.getLength())
    {
        const int64_t at = (int64_t) (app.playhead * rate);
        if (at > r.getStart() && at < r.getEnd()) start = std::min (at, r.getEnd() - frames);
    }
    auto in = std::make_shared<Input>();
    in->docId = d->id;
    in->rate = rate;
    in->startSecs = (double) start / rate;
    in->frames = frames;
    in->affected = app.visibleChannels;
    const bool spectral = app.hasSpectralSelection();
    in->lead = spectral ? 0 : std::min (start, (int64_t) (3.0 * rate));
    const int64_t tail = spectral ? 0 : std::min (eng.numSamples() - start - frames, (int64_t) (kMaxLookAheadMs * 0.001 * rate) + 1);
    bool ok = false;
    try
    {
        ok = eng.readRange (start - in->lead, in->lead + frames + tail, in->audio)
             && (! spectral || SpectralMask::extractMasked (eng, { start, start + frames }, d->spectralSel, in->selected));
    }
    catch (const std::bad_alloc&) {}
    if (! ok)
    {
        levels_.setMessage ("Could not read the audio.");
        return;
    }
    input_ = in;
    preview_ = { in->startSecs, in->startSecs + (double) frames / rate };

    const int shown = (int) app.visibleChannels.size();
    juce::String text = (spectral ? "Spectral selection: " : ! app.selection.isEmpty() ? "Selection: " : "Whole file: ")
                        + juce::String ((double) r.getStart() / rate, 3) + " - " + juce::String ((double) r.getEnd() / rate, 3) + " s, "
                        + (shown < channels ? juce::String (shown) + " of " : juce::String()) + juce::String (channels)
                        + (channels == 1 ? " channel" : " channels");
    if (frames < r.getLength())
        text << " (shown: " << juce::String (preview_.getLength(), 0) << " s from " << juce::String (preview_.getStart(), 1) << " s)";
    range_.setText (text, juce::dontSendNotification);
    levels_.setMessage ("...");
    render();
}

void DynamicsView::render()
{
    if (input_ == nullptr) return;
    if (rendering_)   // the settings then, not these: one more pass once it ends
    {
        again_ = true;
        return;
    }
    rendering_ = true;
    again_ = false;
    worker_.addJob ([this, guard = alive_, in = input_, p = params_]
    {
        auto r = std::make_shared<Result>();
        r->input = in;
        try
        {
            const bool spectral = ! in->selected.empty();
            // What goes through the effect, then the part shown of it.
            auto work = spectral ? in->selected : in->audio;
            std::vector<float*> channels;
            for (auto& c : work) channels.push_back (c.data());
            const int64_t total = work.empty() ? 0 : (int64_t) work[0].size();
            process (channels, total, in->lead, in->lead + in->frames, in->rate, in->affected, p);
            const auto part = [&] (const std::vector<float>& c)
            {
                const auto first = c.begin() + (std::ptrdiff_t) in->lead;
                return std::vector<float> (first, first + (std::ptrdiff_t) in->frames);
            };
            std::vector<std::vector<float>> before, after;
            for (size_t ch = 0; ch < work.size(); ++ch)
            {
                before.push_back (spectral ? in->selected[ch] : part (in->audio[ch]));
                after.push_back (part (work[ch]));
            }
            r->overview = overview (before, after, in->affected, 1200);
            if (spectral)   // the rest of the sound around the selected one
                for (int ch : in->affected)
                    if (ch >= 0 && ch < (int) after.size())
                        for (size_t i = 0; i < after[(size_t) ch].size(); ++i)
                            after[(size_t) ch][i] += in->audio[(size_t) ch][i] - before[(size_t) ch][i];
            auto solo = std::make_shared<AudioEngine::SoloAudio>();
            solo->rate = in->rate;
            solo->offsetSecs = in->startSecs;
            if (spectral)   // a hidden channel is heard as it is
                for (size_t ch = 0; ch < after.size(); ++ch)
                    if (std::find (in->affected.begin(), in->affected.end(), (int) ch) == in->affected.end())
                        after[ch] = in->audio[ch];
            if (after.size() == 1) after.push_back (after[0]);   // a mono file plays on both outputs
            solo->data = std::move (after);
            r->solo = solo;
        }
        catch (const std::bad_alloc&) { r->solo.reset(); }
        juce::MessageManager::callAsync ([this, guard, r] { if (guard->load()) renderDone (r); });
    });
}

void DynamicsView::renderDone (std::shared_ptr<const Result> r)
{
    rendering_ = false;
    ++renders_;
    if (r->input != input_)   // another range meanwhile
    {
        again_ = false;
        render();
        return;
    }
    if (r->solo == nullptr)
    {
        levels_.setMessage ("Not enough memory for the preview.");
        return;
    }
    solo_ = r->solo;
    const auto& o = r->overview;
    // Room above 0 dBFS for a file that goes there.
    LevelScale s = scale_;
    s.hi = juce::jlimit (0.0, kMaxLevelDb, std::ceil (o.peakInDb / 10.0 - 1e-6) * 10.0);
    setScale (s);
    curve_.setHistogram (o.histogram);
    levels_.setOverview (o, preview_.getStart(), preview_.getEnd());
    const auto level = [this] (double db) { return db <= -199.0 ? juce::String ("-inf") : juce::String (db + scale_.offset, 1); };
    stats_.setText ("Peak " + level (o.peakInDb) + " -> " + level (o.peakOutDb) + ", RMS " + level (o.rmsInDb) + " -> "
                        + level (o.rmsOutDb) + " " + scale_.unit + ", gain " + signedDb (o.minGainDb) + " to " + signedDb (o.maxGainDb) + " dB",
                    juce::dontSendNotification);
    if (listen_.active) updateSolo();
    if (listenWhenReady_) startListening();
    if (again_)
    {
        again_ = false;
        render();
    }
}

// ---------------------------------------------------------------- listening

void DynamicsView::updateSolo()
{
    for (auto& d : app.docs)
        if (d->id == listen_.docId)
            d->engine.setSoloAudio (listen_.original ? nullptr : solo_);
}

void DynamicsView::startListening()
{
    if (listen_.active) return;
    refresh (false);   // the selection may have changed a moment ago
    FileDoc* d = app.doc();
    if (d == nullptr || input_ == nullptr) return;
    // A long range: listen where the playhead is.
    if (app.playhead < preview_.getStart() - 1e-6 || app.playhead >= preview_.getEnd() - 0.01)
        if (const auto r = app.dynamicsRange(); r.getLength() > input_->frames && app.playhead * input_->rate > (double) r.getStart()
                                                && app.playhead * input_->rate < (double) r.getEnd())
            refresh (true);
    listenBtn_.setButtonText ("Stop");
    if (solo_ == nullptr || input_ == nullptr)
    {
        listenWhenReady_ = input_ != nullptr;
        if (! listenWhenReady_) listenBtn_.setButtonText ("Listen");
        return;
    }
    listenWhenReady_ = false;
    app.stopMusicPlayback();   // Play Notes uses the same way out
    auto& eng = d->engine;
    listen_.active = true;
    listen_.docId = d->id;
    listen_.wasLooping = eng.isLooping();
    listen_.oldLoop = eng.loopRange();
    listen_.original = originalBtn_.getToggleState();
    updateSolo();
    eng.setLoopRange (preview_);
    eng.setLooping (true);
    if (app.playhead < preview_.getStart() || app.playhead >= preview_.getEnd() - 0.01)
        app.setPlayhead (preview_.getStart());
    app.play (false);
}

void DynamicsView::stopListening()
{
    listenWhenReady_ = false;
    listenBtn_.setButtonText ("Listen");
    curve_.setDot (false);
    if (! listen_.active) return;
    listen_.active = false;
    for (auto& d : app.docs)
        if (d->id == listen_.docId)
        {
            auto& eng = d->engine;
            if (eng.isPlaying()) eng.pause();
            if (! app.musicPlaybackActive()) eng.setSoloAudio (nullptr);
            eng.setLoopRange (listen_.oldLoop);
            eng.setLooping (listen_.wasLooping);
        }
    if (onListenEnded) onListenEnded();
}

void DynamicsView::setOriginal (bool original)
{
    originalBtn_.setToggleState (original, juce::dontSendNotification);
    listen_.original = original;
    if (listen_.active) updateSolo();
}

void DynamicsView::timerCallback()
{
    if (listen_.active)
    {
        const FileDoc* d = app.doc();
        if (d == nullptr || d->id != listen_.docId || ! d->engine.isPlaying() || app.musicPlaybackActive())
            stopListening();   // Stop, another file, Play Notes
    }
    const auto& eng = app.audioEngine();
    const double at = eng.isFileLoaded() ? (eng.isPlaying() ? eng.position() : app.playhead) : -1.0;
    levels_.setPlayhead (at);
    const auto& cols = levels_.overview().columns;
    if (eng.isPlaying() && ! cols.empty() && at >= preview_.getStart() && at < preview_.getEnd())
    {
        const auto& c = cols[(size_t) std::clamp ((int) ((at - preview_.getStart()) / preview_.getLength() * (double) cols.size()),
                                                  0, (int) cols.size() - 1)];
        curve_.setDot (c.sound, c.inDb, listen_.original && listen_.active ? c.inDb : c.outDb);
    }
    else
        curve_.setDot (false);

    // The selection, the file or its channels changed: read again once it rests
    // (a selection being dragged changes at every tick). Not while recording.
    if (app.recording.active) return;
    const auto key = currentStateKey();
    if (key == stateKey_) return;
    if (key == pendingKey_) refresh();
    else pendingKey_ = key;
}

// ---------------------------------------------------------------- layout

void DynamicsView::resized()
{
    auto b = getLocalBounds().reduced (12);
    auto top = b.removeFromTop (26);
    presets_.setBounds (top.removeFromLeft (250));
    top.removeFromLeft (6);
    savePreset_.setBounds (top.removeFromLeft (64));
    top.removeFromLeft (6);
    deletePreset_.setBounds (top.removeFromLeft (64));
    top.removeFromLeft (8);
    range_.setBounds (top);
    b.removeFromTop (8);

    auto buttons = b.removeFromBottom (28);
    b.removeFromBottom (10);
    listenBtn_.setBounds (buttons.removeFromLeft (88));
    buttons.removeFromLeft (6);
    originalBtn_.setBounds (buttons.removeFromLeft (80));
    close_.setBounds (buttons.removeFromRight (84));
    buttons.removeFromRight (6);
    apply_.setBounds (buttons.removeFromRight (84));
    buttons.removeFromRight (6);
    reset_.setBounds (buttons.removeFromRight (84));
    stats_.setBounds (buttons.reduced (8, 0));

    constexpr int kRowH = 27, kTitleH = 22, kGap = 18;
    size_t rows = 0;
    for (const auto& c : columns_) rows = std::max (rows, c.size());
    auto controls = b.removeFromBottom (kTitleH + (int) rows * kRowH);
    b.removeFromBottom (8);
    const int w = (controls.getWidth() - 3 * kGap) / 4;
    for (int i = 0; i < 4; ++i)
    {
        auto col = controls.removeFromLeft (w);
        controls.removeFromLeft (kGap);
        titles_[i].setBounds (col.removeFromTop (kTitleH));
        for (auto& row : columns_[i])
        {
            auto r = col.removeFromTop (kRowH).withTrimmedBottom (4);
            if (row->label.getText().isNotEmpty())
                row->label.setBounds (r.removeFromLeft (76));
            row->control->setBounds (r);
        }
    }

    // The curve about square, the levels in the rest.
    curve_.setBounds (b.removeFromLeft (std::min (b.getWidth() / 2, b.getHeight() + 12)));
    b.removeFromLeft (8);
    levels_.setBounds (b);
}

void DynamicsView::paint (juce::Graphics& g) { g.fillAll (kBg); }

bool DynamicsView::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress (juce::KeyPress::escapeKey) && onClose)
    {
        onClose();
        return true;
    }
    return false;
}

} // namespace sc::dyn

// ================================================================ the window

DynamicsWindow::DynamicsWindow (Application& app)
    : juce::DocumentWindow ("Compressor / Limiter", kBg, juce::DocumentWindow::closeButton)
{
    view_ = std::make_unique<sc::dyn::DynamicsView> (app);
    view_->onClose = [this] { closeButtonPressed(); };
    setUsingNativeTitleBar (true);
    setContentNonOwned (view_.get(), true);
    setResizable (true, false);
    setResizeLimits (940, 540, 4000, 3000);
    centreWithSize (getWidth(), getHeight());
    setVisible (true);
}

DynamicsWindow::~DynamicsWindow() { clearContentComponent(); }

void DynamicsWindow::closeButtonPressed()
{
    view_->remember();
    view_->stopListening();
    if (onCloseRequested) onCloseRequested();
}
