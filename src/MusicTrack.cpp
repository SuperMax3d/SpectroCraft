/*
 * MusicTrack.cpp - the Music Sheet's dedicated track (issue #225). See
 * include/MusicTrack.h.
 */
#include "MusicTrack.h"
#include "AxisScale.h"
#include "WheelGestures.h"

#include <algorithm>
#include <cmath>

namespace md = sc::music::draw;

MusicTrackView::MusicTrackView (Application& appIn) : app (appIn)
{
    setOpaque (true);
    refresh();
}

void MusicTrackView::refresh()
{
    const auto* s = app.doc() != nullptr ? &app.doc()->musicSheet : nullptr;
    score_ = s != nullptr ? sc::music::buildScore (*s) : sc::music::Score();
    repaint();
}

int MusicTrackView::preferredHeight() const
{
    return score_.grand ? 170 : 96;
}

juce::Rectangle<int> MusicTrackView::plotRect() const
{
    const int axisW = app.axisStripWidth();
    const int x0 = app.settings.trackAxisOnRight ? 0 : axisW;
    return { x0, 0, std::max (1, getWidth() - axisW), std::max (1, getHeight()) };
}

double MusicTrackView::timeAtX (float x) const
{
    const auto pr = plotRect();
    return t0 + ((double) x - pr.getX()) / std::max (1, pr.getWidth()) * (t1 - t0);
}

float MusicTrackView::xOfTime (double t) const
{
    const auto pr = plotRect();
    return (float) (pr.getX() + (t - t0) / std::max (1e-12, t1 - t0) * pr.getWidth());
}

void MusicTrackView::setTimeRange (double a, double b)
{
    if (a == t0 && b == t1) return;
    t0 = a;
    t1 = b > a ? b : a + 1e-3;
    repaint();
}

void MusicTrackView::setPlayhead (double t)
{
    if (t == playheadT) return;
    playheadT = t;
    repaint();
}

void MusicTrackView::setSelection (const juce::Range<double>& s)
{
    if (s == sel_) return;
    sel_ = s;
    repaint();
}

int MusicTrackView::barLineNear (float x) const
{
    const auto* d = app.doc();
    if (d == nullptr) return INT_MIN;
    const sc::music::BarMap map (d->musicSheet.tempo);
    const int b = (int) std::lround (map.barAt (timeAtX (x)));
    return std::abs (xOfTime (map.timeOfBar (b)) - x) <= 4.0f ? b : INT_MIN;
}

void MusicTrackView::drawInto (juce::Graphics& g)
{
    const auto* d = app.doc();
    const auto pr = plotRect();
    auto st = md::Style::track();
    st.selectedNote = app.musicSelectedNote;
    st.selectedBar = app.musicSelectedBar;
    const sc::music::BarMap map (d != nullptr ? d->musicSheet.tempo : sc::music::Tempo());
    md::drawTrack (g, score_, map, pr.toFloat(), [this] (double t) { return xOfTime (t); }, t0, t1, st, &hits_);
}

void MusicTrackView::layoutHits()
{
    juce::Image none (juce::Image::ARGB, 1, 1, true);
    juce::Graphics g (none);
    g.reduceClipRegion (0, 0, 0, 0);
    drawInto (g);
}

void MusicTrackView::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour::fromRGB (30, 30, 30));
    const auto* d = app.doc();
    if (d == nullptr || ! app.audioEngine().isFileLoaded()) return;
    const auto pr = plotRect();

    // The selection band under the music.
    if (sel_.getLength() > 0.0)
    {
        const float x0 = std::max ((float) pr.getX(), xOfTime (sel_.getStart()));
        const float x1 = std::min ((float) pr.getRight(), xOfTime (sel_.getEnd()));
        if (x1 > x0)
        {
            g.setColour (juce::Colour (0x302f6fd0));
            g.fillRect (juce::Rectangle<float> (x0, 0.0f, x1 - x0, (float) getHeight()));
        }
    }
    drawInto (g);

    // The axis strip holds the clef(s), on the staff lines.
    const int axisW = app.axisStripWidth();
    const juce::Rectangle<int> strip (app.settings.trackAxisOnRight ? getWidth() - axisW : 0, 0, axisW, getHeight());
    g.setColour (juce::Colour::fromRGB (32, 32, 36));
    g.fillRect (strip);
    const auto geo = md::trackGeom (score_, pr.toFloat());
    const auto st = md::Style::track();
    g.setColour (st.ink.withAlpha (0.5f));
    for (int s = 0; s < geo.staves(); ++s)
        for (int l = 0; l < 5; ++l)
        {
            const float y = geo.topOf (s) + (float) l * geo.sp;
            g.drawLine ((float) strip.getX() + 2.0f, y, (float) strip.getRight() - 2.0f, y, 1.0f);
        }
    for (int s = 0; s < geo.staves(); ++s)
        md::drawClef (g, geo.clefOf (s), (float) strip.getCentreX() - 1.6f * geo.sp, geo, s, st.ink);
    if (d->musicSheet.notes.empty())
    {
        g.setColour (st.faint);
        g.setFont (12.0f);
        g.drawText ("No notes yet: Music Sheet panel > Detect", pr.reduced (8, 2), juce::Justification::topLeft, true);
    }

    // The playhead, as in the other tracks.
    const float px = xOfTime (playheadT);
    if (px >= (float) pr.getX() && px <= (float) pr.getRight())
    {
        g.setColour (juce::Colours::red);
        g.drawLine (px, 0.0f, px, (float) getHeight(), 1.0f);
    }
}

void MusicTrackView::mouseDown (const juce::MouseEvent& e)
{
    dragBar_ = INT_MIN;
    barMoved_ = false;
    if (app.doc() == nullptr || ! plotRect().contains (e.getPosition())) return;
    if (! e.mods.isLeftButtonDown()) return;
    const auto p = e.position;
    if (const int id = hits_.noteAt (p); id != 0)
    {
        app.selectMusicNote (id);
        return;
    }
    if (const int b = barLineNear (p.x); b != INT_MIN)
    {
        dragBar_ = b;   // dragged: the bar line moves
        return;
    }
    if (const auto* bh = hits_.barAt (p))
        app.selectMusicBar (bh->bar);
}

void MusicTrackView::mouseDrag (const juce::MouseEvent& e)
{
    auto* sheet = app.musicSheet();
    if (dragBar_ == INT_MIN || sheet == nullptr) return;
    if (! barMoved_ && std::abs (e.getDistanceFromDragStartX()) < 2) return;
    barMoved_ = true;
    sc::music::moveBarLine (sheet->tempo, dragBar_, std::max (0.0, timeAtX (e.position.x)));
    app.musicSheetChanged();
}

void MusicTrackView::mouseUp (const juce::MouseEvent&)
{
    // A bar line pressed but not moved: the bar after it is picked.
    if (dragBar_ != INT_MIN && ! barMoved_)
        app.selectMusicBar (dragBar_);
    dragBar_ = INT_MIN;
    barMoved_ = false;
}

void MusicTrackView::mouseMove (const juce::MouseEvent& e)
{
    const bool onLine = plotRect().contains (e.getPosition()) && hits_.noteAt (e.position) == 0
                        && barLineNear (e.position.x) != INT_MIN;
    setMouseCursor (onLine ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
}

void MusicTrackView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    // Issue #211 (include/WheelGestures.h): no vertical axis here, so Ctrl and
    // Alt keep the plain time zoom, as in the video window's tracks.
    if (! onTimeWindow) return;
    const auto a = sc::wheel::forTrackView (wheel, e.mods.isShiftDown(), false, plotRect().getWidth());
    const double span = t1 - t0;
    const double dur = app.audioEngine().duration();
    if (a.gesture == sc::wheel::Gesture::PanTime)
    {
        const double start = std::clamp (t0 + a.amount * span, 0.0, std::max (0.0, dur - span));
        onTimeWindow (start, start + span);
    }
    else if (a.gesture == sc::wheel::Gesture::ZoomTime && a.amount > 0.0)
    {
        const double c = timeAtX (e.position.x);
        const double ns = std::clamp (span / a.amount, 1e-3, std::max (1e-3, dur));
        const double start = std::clamp (c - (c - t0) * ns / span, 0.0, std::max (0.0, dur - ns));
        onTimeWindow (start, start + ns);
    }
}

void MusicTrackView::mouseMagnify (const juce::MouseEvent& e, float scaleFactor)
{
    const auto a = sc::wheel::forPinch (scaleFactor, false);
    if (a.gesture != sc::wheel::Gesture::ZoomTime || ! onTimeWindow || ! (a.amount > 0.0)) return;
    const double span = t1 - t0, dur = app.audioEngine().duration();
    const double c = timeAtX (e.position.x);
    const double ns = std::clamp (span / a.amount, 1e-3, std::max (1e-3, dur));
    const double start = std::clamp (c - (c - t0) * ns / span, 0.0, std::max (0.0, dur - ns));
    onTimeWindow (start, start + ns);
}
