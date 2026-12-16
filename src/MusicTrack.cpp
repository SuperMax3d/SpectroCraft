/*
 * MusicTrack.cpp - the Music Sheet's dedicated track (issue #225). See
 * include/MusicTrack.h.
 */
#include "MusicTrack.h"
#include "CollapsibleSectionsView.h"   // collapsible sections skipped (issue #283)
#include "Appearance.h"
#include "AxisScale.h"
#include "WheelGestures.h"

#include <algorithm>
#include <cmath>

namespace md = sc::music::draw;

MusicTrackView::MusicTrackView (Application& appIn) : app (appIn)
{
    setOpaque (true);
    setWantsKeyboardFocus (true);   // Del removes the picked notes (Max's comment on PR #227)
    refresh();
}

void MusicTrackView::refresh()
{
    const auto* s = app.doc() != nullptr ? &app.doc()->musicSheet : nullptr;
    parts_ = s != nullptr ? sc::music::buildParts (*s) : std::vector<sc::music::Score> { sc::music::Score() };
    if (parts_.empty()) parts_.emplace_back();
    repaint();
}

int MusicTrackView::preferredHeight() const
{
    if (parts_.size() == 1) return parts_.front().grand ? 170 : 96;
    int h = 0;
    for (const auto& p : parts_) h += p.grand ? 150 : 80;
    return h;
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
    const double f = ((double) x - pr.getX()) / std::max (1, pr.getWidth());
    if (const auto* fold = sc::csec::view::foldFor (app, t0, t1))   // collapsed sections skipped (issue #283)
        return fold->toReal (fold->toShown (t0) + f * fold->shownSpan (t0, t1));
    return t0 + f * (t1 - t0);
}

float MusicTrackView::xOfTime (double t) const
{
    const auto pr = plotRect();
    if (const auto* fold = sc::csec::view::foldFor (app, t0, t1))   // collapsed sections skipped (issue #283)
        return (float) (pr.getX() + (fold->toShown (t) - fold->toShown (t0)) / fold->shownSpan (t0, t1) * pr.getWidth());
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
    const float lineX = xOfTime (map.timeOfBar (b));
    if (std::abs (lineX - x) > 4.0f) return INT_MIN;
    // Zoomed far out some bars are left out (md::trackLayout): only a line drawn
    // where it is in time is dragged (a drawn bar's start, a bar not widened's end).
    if (hits_.bars.empty()) return b;
    for (const auto& h : hits_.bars)
        if ((h.bar == b && std::abs (h.box.getX() - lineX) < 1.0f)
            || (h.bar == b - 1 && std::abs (h.box.getRight() - lineX) < 1.0f))
            return b;
    return INT_MIN;
}

void MusicTrackView::drawInto (juce::Graphics& g)
{
    const auto* d = app.doc();
    const auto pr = plotRect();
    auto st = md::Style::theme (app.musicView.trackDark);
    st.selectedNote = app.musicSelectedNote;
    st.alsoSelected = app.musicExtraNotes;
    st.selectedBar = app.musicSelectedBar;
    const sc::music::BarMap map (d != nullptr ? d->musicSheet.tempo : sc::music::Tempo());
    md::drawTracks (g, parts_, map, pr.toFloat(), [this] (double t) { return xOfTime (t); }, t0, t1, st, &hits_);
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
    const bool dark = app.musicView.trackDark;
    g.fillAll (md::Style::theme (dark).background);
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
    g.setColour (dark ? juce::Colour::fromRGB (32, 32, 36) : juce::Colour::fromRGB (238, 238, 240));
    g.fillRect (strip);
    const auto st = md::Style::theme (dark);
    const auto areas = md::trackAreas (parts_, pr.toFloat());
    for (size_t p = 0; p < parts_.size() && p < areas.size(); ++p)
    {
        const auto geo = md::trackGeom (parts_[p], areas[p]);
        g.setColour (st.ink.withAlpha (0.5f));
        for (int s = 0; s < geo.staves(); ++s)
            for (int l = 0; l < 5; ++l)
            {
                const float y = geo.topOf (s) + (float) l * geo.sp;
                g.drawLine ((float) strip.getX() + 2.0f, y, (float) strip.getRight() - 2.0f, y, 1.0f);
            }
        for (int s = 0; s < geo.staves(); ++s)
            md::drawClef (g, geo.clefOf (s), (float) strip.getCentreX() - 1.6f * geo.sp, geo, s, st.ink);
        // The track's name, small, at the top of the strip (Multi Track).
        if (parts_.size() > 1 && parts_[p].label.isNotEmpty())
        {
            g.setColour (st.faint);
            g.setFont (10.0f);
            g.drawText (parts_[p].label, juce::Rectangle<float> ((float) strip.getX() + 2.0f, areas[p].getY() + 1.0f,
                                                                 (float) strip.getWidth() - 4.0f, 11.0f),
                        juce::Justification::centredLeft, true);
        }
    }
    if (d->musicSheet.notes.empty())
    {
        g.setColour (st.faint);
        g.setFont (12.0f);
        g.drawText ("No notes yet: Music Sheet panel > Detect", pr.reduced (8, 2), juce::Justification::topLeft, true);
    }
    else
        md::drawPlayButton (g, playButtonBox(), app.musicPlaybackActive(), false, st);

    // The playhead, as in the other tracks.
    const float px = xOfTime (playheadT);
    if (px >= (float) pr.getX() && px <= (float) pr.getRight())
    {
        g.setColour (sc::look::get().playhead);   // Window > Configuration (issue #234)
        g.drawLine (px, 0.0f, px, (float) getHeight(), 1.0f);
    }
}

juce::Rectangle<float> MusicTrackView::playButtonBox() const
{
    // Always at the top left (issue #233): in the axis strip, or over the
    // start of the plot when the vertical axis is on the right.
    const float size = std::clamp ((float) getHeight() * 0.22f, 12.0f, 18.0f);
    return { 3.0f, 3.0f, size, size };
}

void MusicTrackView::mouseDown (const juce::MouseEvent& e)
{
    dragBar_ = INT_MIN;
    barMoved_ = false;
    // The play button (Max's third round on PR #227): the notes played, or stopped.
    if (e.mods.isLeftButtonDown() && app.doc() != nullptr && ! app.doc()->musicSheet.notes.empty()
        && playButtonBox().expanded (2.0f).contains (e.position))
    {
        if (app.musicPlaybackActive()) app.stopMusicPlayback();
        else app.startMusicPlayback();
        repaint();
        return;
    }
    if (app.doc() == nullptr || ! plotRect().contains (e.getPosition())) return;
    if (! e.mods.isLeftButtonDown()) return;
    const auto p = e.position;
    if (const int id = hits_.noteAt (p); id != 0)
    {
        grabKeyboardFocus();   // Del then removes it
        if (e.mods.isShiftDown()) app.toggleMusicNote (id);   // more notes picked
        else app.selectMusicNote (id);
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

bool MusicTrackView::keyPressed (const juce::KeyPress& k)
{
    const int code = k.getKeyCode();
    if ((code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey) && ! app.musicPickedNotes().empty())
    {
        app.deleteMusicNotes();
        return true;
    }
    if (code == juce::KeyPress::escapeKey && (app.musicSelectedNote != 0 || app.musicSelectedBar != INT_MIN))
    {
        app.clearMusicSelection();
        return true;
    }
    return false;   // the main window's keys (Space, the arrows, Del with no note picked...)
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
    const bool onPlay = playButtonBox().expanded (2.0f).contains (e.position);
    setTooltip (onPlay ? juce::String ("Play the notes of the sheet (again to stop)") : juce::String());
    if (onPlay)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        return;
    }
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
