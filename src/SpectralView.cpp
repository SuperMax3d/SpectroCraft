/**
 * SpectroCraft - Spectral View Implementation
 * Time window is shared with the waveform view (MainWindow keeps them in sync);
 * the frequency axis limits are local to this view. Each visible channel gets
 * its own row, like the waveform view; both views use the same left-axis width
 * so their plots start at the same x coordinate.
 */

#include "SpectralView.h"
#include "Appearance.h"   // Window > Configuration (issue #234)
#include "MusicNotation.h"   // the Music Sheet's notes over the spectrogram (issue #225)
#include "Diagnostics.h"
#include "WaveformView.h"   // niceTimeStep / formatRulerTime (shared ruler style)
#include "AudioEngine.h"
#include "MarkerManager.h"
#include "TrackIndicators.h"
#include "PngWriter.h"
#include "LineBreakEditor.h"   // Shift+Enter in the text typed on the spectrogram (#202)
#include "ToolCursors.h"   // the tools' pointers (issue #205)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>
#include <limits>

// Time-pan speed: content moves this many px per cursor pixel (0.5 = half
// speed, matching the waveform view's grab pan).
static constexpr double kPanSpeedFactor = 0.5;

namespace
{
    /** The editor of a text typed on the spectrogram: says at once when
        characters went in, so the view widens it before it would scroll
        (its own change message comes later, posted). */
    class InPlaceTextEditor : public sc::ui::LineBreakEditor   // Shift+Enter: a new line
    {
    public:
        std::function<void()> onInserted;
        void insertTextAtCaret (const juce::String& t) override
        {
            juce::TextEditor::insertTextAtCaret (t);
            if (onInserted) onInserted();
        }
    };
}

juce::StringArray SpectralView::textLines (const juce::String& text)
{
    juce::StringArray lines;
    lines.addLines (text);   // "\n", "\r\n" or "\r"; a final line break gives an empty last line
    if (lines.isEmpty())
        lines.add ({});
    return lines;
}

float SpectralView::textLineStep (float textSize)
{
    return juce::Font (juce::FontOptions (textSize)).getHeight();
}

juce::Rectangle<float> SpectralView::textScreenBox (float x, float anchorY, const juce::String& text,
                                                    float textSize, float minWidth)
{
    // As drawDrawings writes it: left-aligned from the anchor, the first line
    // centred a quarter of the size below it, the next ones one line step
    // lower each.
    const juce::Font font { juce::FontOptions (textSize) };
    const auto lines = textLines (text);
    float w = minWidth;
    for (const auto& l : lines)
        w = std::max (w, juce::GlyphArrangement::getStringWidth (font, l));
    return { x, anchorY - 0.35f * textSize, w,
             1.2f * textSize + (float) (lines.size() - 1) * textLineStep (textSize) };
}

juce::Rectangle<int> SpectralView::plotRect() const
{
    if (haveExportLayout_)
        return exportLayout_;   // offscreen export canvas layout
    // The axis strip always takes axisW() of horizontal space; only
    // its side changes with the View menu choice.
    const int x0 = axisOnRight() ? 0 : axisW();
    // When the ruler is at the top and a dedicated tables track sits below it,
    // that strip's height is reserved inside this view.
    const int inset = topTracksInset();
    const int ruY = (showOwnTimeRuler && rulerAtBottom()) ? 0 : rulerH() + inset;
    return { x0, ruY,
             std::max (1, getWidth() - axisW()),
             std::max (1, getHeight() - rulerH() - inset) };
}

int SpectralView::topTracksInset() const
{
    if (haveExportLayout_) return 0;   // an export has no tracks above its plot
    return (showOwnTimeRuler && !rulerAtBottom()) ? tablesTopInset : 0;
}

int SpectralView::rulerAnchorTop() const
{
    return plotRect().getY() - topTracksInset();
}

void SpectralView::setShowOwnTimeRuler (bool show)
{
    if (show == showOwnTimeRuler) return;
    showOwnTimeRuler = show;
    dirty = true;      // plot area moved: the cached image no longer fits
    imageDirty = true;
    repaint();
}

// One row per visible channel with a dark gap between the rows. The layout
// is shared with the waveform view so both tracks line up identically.
std::vector<juce::Rectangle<int>> SpectralView::rowRects() const
{
    // Channel rows in absolute view coordinates: full component width (so
    // axis drags can hit-test them too), positioned inside the plot area
    // below the top time ruler.
    const auto pr = plotRect();
    auto rows = WaveformView::channelRowRects (layoutWidth(), pr.getHeight(), (int) channels.size());
    for (auto& r : rows)
        r.setY (r.getY() + pr.getY());
    return rows;
}

SpectralView::SpectralView (Application& appIn)
    : app (appIn), spectral (appIn.spectralEngine)   // audio read live via app.audioEngine()
{
    // Grab keyboard focus when clicked so the arrow keys keep controlling
    // the playhead/selection even after the user has interacted with other
    // widgets. The view never consumes key events; they bubble up to
    // MainWindow's KeyListener.
    setWantsKeyboardFocus (true);
    settings_ = appIn.settings;
    if (settings_.freqScale() == FreqScale::Mel)
    {
        freqMin = 0.0;
        const double nyq = app.audioEngine().sampleRate() * 0.5;
        freqMax = nyq > 0.0 ? nyq : (double) appIn.settings.maxFrequency;
    }
    else
    {
        freqMin = std::max (1.0, (double) appIn.settings.minFrequency);
        freqMax = std::min (app.audioEngine().sampleRate() * 0.5, (double) appIn.settings.maxFrequency);
    }
}

SpectralView::~SpectralView() {}

std::array<std::pair<float, float>, 2> SpectralView::arrowHeadBarbs (float x0, float y0,
                                                                   float x1, float y1,
                                                                   double headLen)
{
    // The barbs trail behind the tip: from the tip back along the shaft
    // direction, rotated ~26 degrees either way.
    const double ang = std::atan2 ((double) (y0 - y1), (double) (x0 - x1));
    static const int sides[2] = { -1, 1 };
    std::array<std::pair<float, float>, 2> out;
    for (int i = 0; i < 2; ++i)
    {
        const double a2 = ang + sides[i] * 0.45;
        out[i] = { x0 - (float) (headLen * std::cos (a2)),
                   y0 - (float) (headLen * std::sin (a2)) };
    }
    return out;
}

void SpectralView::setWindow (double t0, double t1)
{
    if (t0 != viewStart || t1 != viewEnd)
    {
        viewStart = t0;
        viewEnd = t1;
        imageDirty = true;
        repaint();
        if (onChange) onChange (viewStart, viewEnd);
    }
}

using sc::csec::view::foldFor;   // issue #283

double SpectralView::xToTime (int x) const
{
    const auto pr = plotRect();
    if (pr.getWidth() <= 0 || viewEnd <= viewStart) return viewStart;
    const double f = ((double) std::clamp (x, pr.getX(), pr.getRight()) - (double) pr.getX())
                     / (double) pr.getWidth();
    if (const auto* fold = foldFor (app, viewStart, viewEnd))   // collapsed sections skipped (issue #283)
        return std::clamp (fold->toReal (fold->toShown (viewStart) + f * fold->shownSpan (viewStart, viewEnd)),
                           viewStart, viewEnd);
    return viewStart + f * (viewEnd - viewStart);
}

double SpectralView::timeToX (double t) const
{
    const auto pr = plotRect();
    const double w = viewEnd - viewStart;
    if (w <= 0 || pr.getWidth() <= 0) return (float) pr.getX();
    if (const auto* fold = foldFor (app, viewStart, viewEnd))   // collapsed sections skipped (issue #283)
        return (float) pr.getX() + (fold->toShown (t) - fold->toShown (viewStart))
                                   / fold->shownSpan (viewStart, viewEnd) * (double) pr.getWidth();
    return (float) pr.getX() + (t - viewStart) / w * (double) pr.getWidth();
}

double SpectralView::shownSpan() const
{
    if (const auto* fold = foldFor (app, viewStart, viewEnd))
        return fold->shownSpan (viewStart, viewEnd);
    return viewEnd - viewStart;
}

juce::Rectangle<int> SpectralView::sectionStrip() const
{
    if (rulerH() <= 0) return {};
    const auto pr = plotRect();
    return sc::axes::timeStrip (0, pr.getX(), pr.getWidth(), rulerAnchorTop(), pr.getBottom(), rulerH(),
                                rulerAtBottom());
}

std::vector<sc::csec::view::Item> SpectralView::sectionItems() const
{
    const FileDoc* d = app.doc();
    if (d == nullptr || d->sections.empty()) return {};
    const auto pr = plotRect();
    return sc::csec::view::layout (d->sections, [this] (double t) { return timeToX (t); }, sectionStrip(),
                                   pr.getX(), pr.getRight());
}

float SpectralView::freqToY (double freq, int height) const
{
    const double rate = app.audioEngine().sampleRate();
    const FreqScale sc = settings_.freqScale();
    const double floorHz = (sc == FreqScale::Mel) ? 0.0 : 1.0;
    const double fMin = std::max (floorHz, freqMin);
    const double fMax = std::min (rate * 0.5, freqMax);
    if (fMax <= fMin) return 0;
    const double aMin = freqToAxis (fMin, sc);
    const double aMax = freqToAxis (fMax, sc);
    const double t = (freqToAxis (std::max (floorHz, freq), sc) - aMin) / (aMax - aMin);
    return (float) ((1.0 - t) * height);
}

double SpectralView::yToFreq (float y, int height) const
{
    const double rate = app.audioEngine().sampleRate();
    const FreqScale sc = settings_.freqScale();
    const double floorHz = (sc == FreqScale::Mel) ? 0.0 : 1.0;
    const double fMin = std::max (floorHz, freqMin);
    const double fMax = std::min (rate * 0.5, freqMax);
    const double t = 1.0 - (double) y / std::max (1, height);
    const double aMin = freqToAxis (fMin, sc);
    const double aMax = freqToAxis (fMax, sc);
    return axisToFreq (aMin + t * (aMax - aMin), sc);
}

void SpectralView::resized() { dirty = true; imageDirty = true; }

// ---------------------------------------------------------------- interaction

// Builds the right-click context menu (zoom + edit actions); showViewContextMenu
// below shows it from a mouse handler, so withMousePosition() lands exactly where
// clicked. When onFreqAxis is true (right-click on the frequency axis strip) the menu
// gains an FFT Size submenu plus the Linear/Logarithmic toggle - the same
// actions and shortcuts as the Spectral Controls panel.
juce::PopupMenu SpectralView::contextMenuFor (Application& app, double clickT, double clickF,
                                              bool onFreqAxis, int autoFftSize,
                                              const std::array<int, 3>& multiResSizes,
                                              int sessionClip, int sessionLane)
{
    juce::PopupMenu m;
    using enum ContextMenuIDs;
    // Issue #258: while Window > Issues is open, an issue on the selection
    // (or the playhead) first.
    if (app.issuesPanelShown && app.issuesPanelShown() && app.audioEngine().isFileLoaded())
    {
        m.addItem (CtxCreateIssue, "Create Issue\tCtrl+F8", true, false);
        m.addSeparator();
    }
    app.addSessionContextItems (m, sessionClip, sessionLane);   // Add Track, Remove File / Track
    const bool hasSel = !app.selection.isEmpty();
    m.addItem (CtxZoomToSelection, "Zoom to Selection", hasSel, false);
    m.addItem (CtxZoomOutFull,     "Zoom Out Full",
               app.audioEngine().isFileLoaded(), false);
    m.addItem (CtxSelectAll,       "Select All\tCtrl+A",
               app.audioEngine().isFileLoaded(), false);
    // Issue #283: the time selection as a section that can be collapsed.
    m.addItem (CtxNewCollapsibleSection, "New Collapsible Section", hasSel, false);

    // Move/Scale the spectral selection: offered only when right-clicking ON it.
    auto* d = app.doc ();
    const bool onSpectralSel = d != nullptr && !d->spectralSel.empty ()
                               && d->spectralSel.contains (clickT, clickF);
    if (onSpectralSel)
    {
        m.addSeparator();
        m.addItem (CtxMoveSelection,  "Move Selection");
        m.addItem (CtxScaleSelection, "Scale Selection");
    }
    // The Tables panel's "Table from Spectral Selection", one click closer
    // (issue #51): the tracked frequency and level of the selection, as a table.
    if (d != nullptr && !d->spectralSel.empty ())
    {
        if (! onSpectralSel) m.addSeparator();
        m.addItem (CtxTableFromSpectralSel, "Table from Spectral Selection");
        // Issue #219: the selected partial's other harmonics, found in the
        // spectrum (sc::harmonics) through a settings dialog, added to the
        // selection or stored.
        m.addItem (CtxSelectHarmonics, "Select Harmonics...");
        m.addItem (CtxStoreHarmonicsGroup, "Store Harmonics as Group...");
    }
    // The Music Sheet's notes over the spectrogram (Max's third round on PR
    // #227): Add Note (the spectral selection's note, else one where clicked)
    // and Delete Note (the picked notes).
    if (d != nullptr && app.musicOverlayShown && app.musicOverlayShown())
    {
        m.addSeparator();
        m.addItem (CtxMusicAddNote, d->spectralSel.empty() ? "Add Note Here" : "Add Note from Selection");
        const auto picked = app.musicPickedNotes();
        m.addItem (CtxMusicDeleteNotes, picked.size() > 1 ? "Delete Notes" : "Delete Note", ! picked.empty(), false);
    }

    m.addSeparator();
    m.addItem (CtxCut,   "Cut\tCtrl+X",   hasSel, false);
    m.addItem (CtxCopy,  "Copy\tCtrl+C",  hasSel, false);
    m.addItem (CtxCopyToNewFile, "Copy to New File\tCtrl+Shift+C",
               app.audioEngine().isFileLoaded()
                   && app.audioEngine().numSamples() > 0,
               false);
    m.addItem (CtxPaste, "Paste\tCtrl+V", app.canPaste(), false);
    m.addItem (CtxPasteMix, "Paste Mix\tCtrl+Shift+V", app.canPaste(), false);
    m.addItem (CtxDelete,"Delete\tDel",   hasSel, false);

    // The Scale form: one dialog for every axis of this file. It replaces the
    // old Scale submenu (Time Axis / Vertical Axis) and the Alternative Scale
    // submenu: axes, units, offsets, scales, order and visibility are all in
    // one place, and "Footer Only" is the old alternative-scale readout.
    m.addSeparator();
    m.addItem (CtxScaleForm, "Scale...", true, false);
    // The file this document came from (a brand-new document has none yet).
    const bool hasPath = app.doc() != nullptr
                         && ! app.doc()->file.getFullPathName().isEmpty();
    m.addItem (CtxOpenFolder, "Open Containing Folder", hasPath, false);
    m.addItem (CtxCopyFullFilename, "Copy Full Filename", hasPath, false);   // issue #315

    // Frequency-axis extras: an "FFT Size" submenu with the size ladder
    // (same steps and shortcuts as Alt+Shift+= / Alt+Shift+-), an "Auto (N)"
    // entry showing the size Auto mode would resolve to, and below that a
    // Linear/Logarithmic toggle for the axis scale.
    if (onFreqAxis)
    {
        juce::PopupMenu fftMenu;
        fftMenu.addItem (CtxFftIncrease, "Increase\tAlt+Shift+=", true, false);
        fftMenu.addItem (CtxFftReduce,   "Reduce\tAlt+Shift+-",  true, false);
        juce::String autoLab = "Auto";
        if (autoFftSize > 0)
            autoLab = "Auto (" + juce::String (autoFftSize) + ")";
        fftMenu.addItem (CtxFftAuto, autoLab, app.settings.fftAuto && !app.settings.fftMultiRes);
        fftMenu.addItem (CtxFftMultiRes, SpectralEngine::multiResLabel (multiResSizes), true,
                         app.settings.fftMultiRes);
        fftMenu.addSeparator();
        const FreqScale fs = app.settings.freqScale();
        fftMenu.addItem (CtxAxisLinear, "Linear",      fs == FreqScale::Linear);
        fftMenu.addItem (CtxAxisLog,    "Logarithmic", fs == FreqScale::Log);
        fftMenu.addItem (CtxAxisMel,    "Mel",         fs == FreqScale::Mel);

        m.addSeparator();
        m.addSubMenu ("FFT Size", fftMenu);
    }
    return m;
}

// Shows contextMenuFor() at the mouse and passes the chosen item on.
static void showViewContextMenu (Application& app, double clickT, double clickF,
                                 bool onFreqAxis, int autoFftSize,
                                 const std::array<int, 3>& multiResSizes,
                                 int sessionClip, int sessionLane,
                                 const std::function<void(int)>& onAction)
{
    if (!onAction) return;
    auto m = SpectralView::contextMenuFor (app, clickT, clickF, onFreqAxis, autoFftSize,
                                           multiResSizes, sessionClip, sessionLane);
    if (const int sel = m.showMenu (juce::PopupMenu::Options().withMousePosition());
        sel != 0)
        onAction (sel);
}

sc::session::ViewGeometry SpectralView::sessionGeometry() const
{
    sc::session::ViewGeometry g;
    g.rowChannel = channels;
    g.rows = rowRects();
    g.plot = plotRect();
    g.timeToX = [this] (double t) { return timeToX (t); };
    g.xToTime = [this] (int x) { return xToTime (x); };
    g.rate = app.audioEngine().sampleRate();
    return g;
}

void SpectralView::revealSessionDrop (int clip, int past)
{
    const FileDoc* d = app.doc();
    if (d == nullptr || past == 0) return;
    const auto w = sc::session::revealedWindow (d->session, clip, past, app.audioEngine().sampleRate(),
                                                { viewStart, viewEnd });
    if (w.getStart() != viewStart || w.getEnd() != viewEnd)
        setWindow (w.getStart(), w.getEnd());   // onChange: both views and MainWindow follow
}

void SpectralView::paintOverChildren (juce::Graphics& g)
{
    const FileDoc* d = app.doc ();
    if (d == nullptr || !d->session.active ())
        return;
    const auto geo = sessionGeometry ();
    if (app.sessionBordersShown ())
        sc::session::paintBorders (g, d->session, geo);
    sc::session::paintRepeats (g, d->session, geo);   // issue #273: where files repeat
    sessionMove_.paint (g, d->session, geo);
    sessionTrim_.paint (g, d->session, geo);
    sessionLoop_.paint (g, d->session, geo);
}

void SpectralView::mouseDown (const juce::MouseEvent& e)
{
    // A press outside the text being typed keeps that text (the #202
    // review), then does what it does.
    endTextEdit (true);
    if (!app.audioEngine().isFileLoaded()) return;
    // Issue #179: another tool took over while a line was being placed.
    if (!lineDraft_.empty() && (app.selMode != SpectralSelMode::Line || app.moveTool))
        cancelLineDraft();
    // Issue #199: the same for a polygon being placed with the Lasso tool.
    if (!polyDraft_.empty() && (app.selMode != SpectralSelMode::Lasso || app.moveTool))
        cancelPolygonDraft();
    if (e.getNumberOfClicks() < 2)
        swallowDoubleClick_ = false;
    // Issue #162: the volume slider on the selection takes the press (a
    // right click while dragging it cancels).
    if (gainDrag_.active)
    {
        if (e.mods.isRightButtonDown()) { gainDrag_ = {}; repaint(); }
        return;
    }
    // Issue #283: a click on a collapsible section's icon collapses / expands
    // it, a right-click shows its menu (Collapse All, Expand All, Remove).
    if (const int sec = sc::csec::view::iconAt (sectionItems(), e.getPosition()); sec >= 0)
    {
        dragMode = DragMode::None;
        if (e.mods.isPopupMenu() || e.mods.isRightButtonDown())
            sc::csec::view::showMenu (app, sec);
        else if (e.mods.isLeftButtonDown())
            sc::csec::view::runMenuItem (app, sec, sc::csec::view::kMenuToggle);
        return;
    }
    if (e.mods.isLeftButtonDown() && !e.mods.isPopupMenu()
        && selectionGainHandle().contains (e.getPosition()))
    {
        gainDrag_ = sc::selgain::begin (e.getPosition(), plotRect());
        repaint();
        return;
    }

    // A click on a channel number mutes/unmutes that channel; Ctrl+click
    // (Cmd+click on macOS, where Ctrl+click is the context menu) solos it.
    if (e.mods.isLeftButtonDown() && !e.mods.isPopupMenu())
        if (const int ch = channelAtLabel (e.getPosition()); ch >= 0)
        {
            app.clickChannelMute (ch, e.mods.isCommandDown());
            return;
        }

    // Model panel picking (issue #40): a left click in the plot sets the
    // fundamental, or adds / removes the harmonic nearest the mouse.
    if (app.modelPick != Application::ModelPick::none && e.mods.isLeftButtonDown()
        && ! e.mods.isPopupMenu() && plotRect().contains (e.getPosition()))
    {
        app.modelPickClick (xToTime ((double) e.x), freqAtY ((int) e.y));
        repaint();
        return;
    }

    // Tables panel alignment flow: a left click is consumed as the reference
    // point in this view and reported to the panel. The second value is the
    // fitted [-1,+1] position of the clicked frequency - the same domain
    // drawTablesOverlay() maps into, so two-point alignments can solve the
    // vertical mapping.
    if (onAlignClick && e.mods.isLeftButtonDown() && !e.mods.isRightButtonDown()
        && !e.mods.isMiddleButtonDown())
    {
        const double fHz = freqAtY ((int) e.y);
        const double nyq = app.audioEngine().sampleRate() * 0.5;
        const double tied = sc::tables::spectralOverlayFitted (fHz, true, getFreqMin(), getFreqMax(), nyq);
        const double height = sc::tables::spectralOverlayFitted (fHz, false, getFreqMin(), getFreqMax(), nyq);
        const double t = xToTime ((double) e.x);
        alignMarks.push_back ({ t, fHz });
        repaint();
        auto cb = onAlignClick;   // the panel may disarm (and clear it) inside
        cb (t, tied, height);
        return;
    }

    // Armed scale calibration (Scale / Alternative Scale menu): a left click
    // inside the plot places the reference point - a circle is drawn and
    // MainWindow prompts for its value. Any other click cancels the flow.
    if (app.refClickTarget != Application::RefClickTarget::None)
    {
        const auto pr = plotRect();
        const bool inPlot = e.x >= pr.getX() && e.x < pr.getRight()
                            && e.y >= pr.getY() && e.y < pr.getBottom();
        if (e.mods.isLeftButtonDown() && !e.mods.isRightButtonDown() && inPlot)
        {
            app.refClickT = xToTime ((double) e.x);
            app.refClickF = freqAtY (e.y);
            app.haveRefClickPt = true;
            repaint();
            if (onRefClickPlaced) onRefClickPlaced (app.refClickT, app.refClickF);
            return;
        }
        app.refClickTarget = Application::RefClickTarget::None;
        app.haveRefClickPt = false;
        repaint();
        // Fall through: a right-click still shows the context menu.
    }

    // Move/Scale selection gesture: left clicks inside the plot set the
    // reference point first, then apply the change on the second click.
    if (e.mods.isLeftButtonDown() && !e.mods.isRightButtonDown()
        && !onAxisX (e.x) && !onRulerY (e.y) && app.isSelGesturing ())
    {
        selGestLastClickMs = juce::Time::getMillisecondCounter();
        app.selGestureClick (xToTime ((double) e.x), freqAtY (e.y),
                             axisLockForEvent (e));
        return;
    }

    // Clone & Multiply picking (Selection panel): left clicks inside the plot
    // pick a reference frequency first, then target frequencies afterwards.
    if (e.mods.isLeftButtonDown() && !e.mods.isRightButtonDown()
        && !onAxisX (e.x) && !onRulerY (e.y) && app.isClonePicking ())
    {
        // ~8 px hit radius in data units: clicking on a picked point removes it.
        const double dtTol = std::abs (xToTime (e.x + 4) - xToTime (e.x - 4));
        const double dfTol = std::abs (freqAtY (e.y + 4) - freqAtY (e.y - 4));
        app.clonePickClick (xToTime ((double) e.x), freqAtY (e.y), dtTol, dfTol);
        return;
    }

    // A drawing tool armed by the Drawing panel, the toolbar or the t/a/r/d/o
    // shortcuts: a left click inside the plot starts an item (Text places
    // immediately, the other kinds drag). The tool stays armed for the next
    // drawing (issue #202) until Esc or another tool is chosen.
    if (havePendingDraw_ && !isPendingDraw())
        havePendingDraw_ = false;   // a selection tool or Move was chosen since
    if (isPendingDraw() && e.mods.isLeftButtonDown() && !e.mods.isRightButtonDown())
    {
        const auto pr = plotRect();
        const bool inPlot = e.x >= pr.getX() && e.x < pr.getRight()
                            && e.y >= pr.getY() && e.y < pr.getBottom();
        if (inPlot)
        {
            const double t = xToTime ((double) e.x);
            const double f = freqAtY (e.y);
            if (pendingDraw_ == DrawingItem::Kind::Text)
            {
                // The text is typed right there (the #202 review); a
                // click on an existing text edits it instead.
                const auto row = rowAt (e.y);
                const int hit = row.isEmpty() ? -1 : drawingHit (e.getPosition(), row);
                const FileDoc* d = app.doc();
                if (hit >= 0 && d != nullptr && d->drawings[(size_t) hit].kind == DrawingItem::Kind::Text)
                    beginTextEdit (hit, 0.0, 0.0, e.getPosition());
                else
                    beginTextEdit (-1, t, f, e.getPosition());
                return;
            }
            drawingNew_ = true;
            drawStartX_ = e.x;  drawStartY_ = e.y;
            drawEndX_   = e.x;  drawEndY_   = e.y;
            drawStartT_ = t;    drawStartF_ = f;
            lastFreeX_  = e.x;  lastFreeY_  = e.y;
            freePts_.clear ();
            freePts_.push_back ({ t, f });
            repaint();
            return;
        }
        // Outside the plot (the axes, the ruler): what a click does there,
        // the tool staying armed.
    }

    // Drawings, with the Move tool (V) only (issue #41; the selection tools
    // only make selections): a click on one selects it (its whole group;
    // Shift adds it to the selection). With drawings selected, a drag on a
    // corner handle resizes them and a drag inside their box moves them. A
    // click anywhere else drops the selection, then does what Move does there.
    if (app.moveTool && e.mods.isLeftButtonDown() && !e.mods.isPopupMenu() && !e.mods.isAltDown()
        && app.showAllDrawings && app.doc() != nullptr)
    {
        const auto row = rowAt (e.y);
        if (!row.isEmpty() && plotRect().contains (e.getPosition()))
        {
            int handle = -1;
            bool inBox = false;
            if (!app.selectedDrawings.empty())
            {
                handle = drawingHandleAt (e.getPosition(), row);
                inBox = selectionScreenBox (row).expanded (2.0f).contains (e.getPosition().toFloat());
            }
            if (handle < 0 && (!inBox || e.mods.isShiftDown()))
            {
                const int hit = drawingHit (e.getPosition(), row);
                if (hit >= 0)
                {
                    auto sel = e.mods.isShiftDown() ? app.selectedDrawings : std::vector<int>();
                    sel.push_back (hit);
                    app.setDrawingSelection (sel);
                    inBox = true;
                }
            }
            if (handle >= 0 || inBox)
            {
                beginDrawingEdit (handle >= 0 ? DrawEdit::resize : DrawEdit::move, handle, row, e.getPosition());
                return;
            }
            if (!app.selectedDrawings.empty())
                app.setDrawingSelection ({});
        }
    }

    // The Music Sheet's notes over the spectrogram, with Move (V): moved in
    // time and pitch, resized, their pitch alone dragged with Alt (issue
    // #233); the Autotune's green lines
    // redrawn (the #227 review). A drawing under the mouse wins, above.
    if (app.moveTool && e.mods.isLeftButtonDown() && !e.mods.isPopupMenu() && musicMouseDown (e))
        return;

    // Issue #245: with Move (V), a drag from inside the spectral selection
    // moves it, a drag from its edge stretches it (drawings and notes under
    // the mouse win, above).
    if (app.moveTool && e.mods.isLeftButtonDown() && !e.mods.isPopupMenu() && selectionEditMouseDown (e))
        return;

    // Sessions (issue #21): with Move (V) a left drag on a file moves it (a
    // drawing under the mouse wins, above); a drag from a file's name tag
    // moves it whatever the tool.
    if (e.mods.isLeftButtonDown() && !e.mods.isPopupMenu())
        if (const FileDoc* d = app.doc(); d != nullptr && d->session.active())
        {
            const auto geo = sessionGeometry();
            const bool onTag = app.sessionBordersShown()
                               && sc::session::clipAtNameTag (d->session, geo, e.getPosition()) >= 0;
            if (app.moveTool && sessionLoop_.begin (d->session, geo, e.getPosition()))   // issue #273
            {
                repaint();
                return;
            }
            if (app.moveTool && sessionTrim_.begin (d->session, geo, e.getPosition()))
            {
                // Issue #296: the edge follows the mouse past the screen's edge too
                // (the cursor hides there), so the last file repeats as far as wanted.
                e.source.enableUnboundedMouseMovement (true, true);
                repaint();
                return;
            }
            if ((app.moveTool || onTag) && sessionMove_.begin (d->session, geo, e.getPosition()))
            {
                repaint();
                return;
            }
        }

    // Right button: box-zoom drag. A plain right-click (no significant
    // movement) still shows the context menu, deferred to mouseUp.
    if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown())
    {
        app.cancelSelGesture ();   // a right button always ends the gesture first
        dragMode = DragMode::ZoomDrag;
        dragStartX = e.x;
        dragStartY = e.y;
        haveZoomRect = false;
        return;   // right-button never moves the playhead
    }

    dragStartX = e.x;
    dragStartY = e.y;
    dragStartTime = xToTime (e.x);

    const bool leftOnAxis = e.mods.isLeftButtonDown() && !e.mods.isRightButtonDown()
                            && !e.mods.isMiddleButtonDown() && onAxisX (e.x);

    // Line (issue #179): clicks place the points, or drag a finished line's
    // bar handles. Like the other tools, it never moves the playhead.
    if (app.selMode == SpectralSelMode::Line && !app.moveTool
        && e.mods.isLeftButtonDown() && !e.mods.isRightButtonDown()
        && !e.mods.isMiddleButtonDown() && !onAxisX (e.x) && !onRulerY (e.y))
    {
        lineMouseDown (e);
        return;
    }

    // Lasso with Alt (issue #199): a polygon, one corner per click. Once one
    // is being placed, every click goes to it, Alt held or not.
    if (app.selMode == SpectralSelMode::Lasso && !app.moveTool
        && e.mods.isLeftButtonDown() && !e.mods.isRightButtonDown()
        && !e.mods.isMiddleButtonDown() && !onAxisX (e.x) && !onRulerY (e.y)
        && (!polyDraft_.empty() || e.mods.isAltDown()))
    {
        polygonMouseDown (e);
        return;
    }

    // Spectral selection tools (Selection menu): a left-drag on the plot draws
    // a shape in time-frequency space. Plain = replace, SHIFT = add,
    // CTRL = subtract. Tool drags never move the playhead; a Rectangle / Lasso
    // click does, on release (issue #186). Not with Move (issue #253): the
    // selection tool chosen before it makes no selection.
    if (e.mods.isLeftButtonDown() && !e.mods.isRightButtonDown()
        && !e.mods.isMiddleButtonDown() && !onAxisX (e.x)
        && !onRulerY (e.y) && !app.moveTool
        && app.selMode != SpectralSelMode::TimeRange
        && app.selMode != SpectralSelMode::Line)
    {
        toolSubtract = e.mods.isCtrlDown();
        toolReplace = !e.mods.isShiftDown() && !toolSubtract;
        lassoPts.clear ();
        strokePts.clear ();
        liveT0 = liveT1 = liveF0 = liveF1 = 0.0;
        toolRow = rowIndexAtY (e.y);   // the drag stays inside this channel row
        toolMoved = false;
        marqueeEllipse_ = false;

        switch (app.selMode)
        {
            case SpectralSelMode::Marquee:
                dragMode = DragMode::Marquee;
                marqueeEllipse_ = e.mods.isAltDown();   // issue #199: Alt draws an ellipse
                break;
            case SpectralSelMode::Lasso:
                dragMode = DragMode::Lasso;
                lassoPts.emplace_back (dragStartTime, toolFreqAtY (e.y));
                break;
            default:   // Paintbrush
                if (e.mods.isAltDown ())
                {
                    const double t = dragStartTime;
                    const double f = toolFreqAtY (e.y);
                    if (haveLineAnchor)
                    {
                        // Straight line from the last stroke's end point to here.
                        dragMode = DragMode::LineDrag;
                        lineEndT = t;
                        lineEndF = f;
                        syncToolTimeExtent ({ std::min (lineAnchorT, t),
                                              std::max (lineAnchorT, t) });
                    }
                    else
                    {
                        // No previous stroke yet: just remember this point as
                        // the anchor for the next ALT+click.
                        haveLineAnchor = true;
                        lineAnchorT = t;
                        lineAnchorF = f;
                    }
                }
                else
                {
                    dragMode = DragMode::Paint;
                    strokePts.emplace_back (dragStartTime, toolFreqAtY (e.y));
                }
                break;
        }
        // Issue #199: a new selection that replaces the old one hides it at
        // once - its shapes (drawSpectralShapesOverlay) and its time range.
        if (toolReplace && (dragMode == DragMode::Marquee || dragMode == DragMode::Lasso
                            || dragMode == DragMode::Paint))
            syncToolTimeExtent ({ dragStartTime, dragStartTime });
        repaint();
        return;
    }

    if (!leftOnAxis)
    {
        // Clicking moves the playhead to that position
        // (clamped; also updates the transport position without starting playback).
        app.setPlayhead (dragStartTime);
        setPlayhead (app.playhead);
    }

    if (e.mods.isLeftButtonDown() && !e.mods.isRightButtonDown() && !e.mods.isMiddleButtonDown())
    {
        const bool onTimeRuler = onRulerY (e.y);
        if (onTimeRuler)
        {
            // Left-drag on the top time ruler pans horizontally at half speed
            // (same as the waveform view's ruler).
            dragMode = DragMode::TimePan;
            panLastX = e.x;
        }
        else if (leftOnAxis)
        {
            // Left-drag on the frequency axis pans the vertical range; it must
            // not move the playhead.
            dragMode = DragMode::VPan;
            panLastY = e.y;
        }
        else if (app.moveTool)
        {
            // Issue #253: Move makes no time selection either. The press has
            // moved the playhead (above); the selection stays as it was.
            dragMode = DragMode::None;
        }
        else
        {
            dragMode = DragMode::Select;
            // Time-range selections span every channel row: edits apply to
            // all channels, so the highlight covers them all too.
            app.selectionRow = -1;
            if (app.onStateChange) app.onStateChange ();   // repaint both views
            app.setSelection ({ dragStartTime, dragStartTime });
            selection = app.selection;
        }
    }
    else if (e.mods.isMiddleButtonDown() || e.mods.isRightButtonDown())
    {
        // Middle-drag pans both axes: the shared time window horizontally and
        // the frequency window vertically, both at half cursor speed like the
        // axis strips.
        dragMode = DragMode::Pan;
        panLastX = e.x;
        panLastY = e.y;
    }

    // Push the new playhead/selection to both views.
    if (onChange) onChange (viewStart, viewEnd);
}

void SpectralView::mouseDrag (const juce::MouseEvent& e)
{
    if (!app.audioEngine().isFileLoaded()) return;
    if (gainDrag_.active)   // issue #162: the volume slider
    {
        sc::selgain::update (gainDrag_, e.y);
        repaint();
        return;
    }
    if (musicDrag_.mode != MusicEdit::none)   // a note or a green line (the #227 review)
    {
        musicMouseDrag (e);
        return;
    }
    if (selEditActive_)   // issue #245: the spectral selection moved / stretched
    {
        selectionEditMouseDrag (e);
        return;
    }
    reportHoverTime (e, true);
    if (sessionLoop_.active())   // issue #273: a repeated file's indicator
    {
        if (const FileDoc* d = app.doc())
            sessionLoop_.drag (d->session, sessionGeometry(), e.getPosition());
        repaint();
        return;
    }
    if (sessionTrim_.active())
    {
        // Snaps unless Alt; Shift repeats the file past its ends (#273).
        if (const FileDoc* d = app.doc())
            sessionTrim_.drag (d->session, sessionGeometry(), e.getPosition(),
                               !e.mods.isAltDown(), app.playhead, e.mods.isShiftDown());
        repaint();
        return;
    }
    if (sessionMove_.active())
    {
        if (const FileDoc* d = app.doc())
            sessionMove_.drag (d->session, sessionGeometry(), e.getPosition(),
                               !e.mods.isShiftDown(), app.playhead);   // snaps unless Shift
        repaint();
        return;
    }

    // Keep the status-bar probe / brush cursor position current.
    probeX = e.x;
    probeY = e.y;
    if (app.selMode == SpectralSelMode::Paintbrush && !app.moveTool && !isPendingDraw())
        updateMouseCursor (e.getPosition(), e.mods);   // the brush's outline keeps its size there (#205)
    if (!lineDraft_.empty())   // the line's next bar follows a held mouse too
    {
        lineMouseX_ = e.x;
        lineMouseY_ = e.y;
        repaint();
    }
    if (!polyDraft_.empty())   // and so does the polygon's next edge (#199)
    {
        polyMouseX_ = e.x;
        polyMouseY_ = e.y;
        repaint();
    }

    // Moving or resizing the selected drawings.
    if (drawEdit_ != DrawEdit::none)
    {
        drawEditLive_ = transformedDrawings (e.getPosition());
        if (e.getPosition().getDistanceFrom (drawEditGrab_) > 2)
            drawEditMoved_ = true;
        repaint();
        return;
    }

    // Live drag of a new Arrow/Rectangle/Oval/Freehand drawing: track the end
    // point (freehand decimates to ~2 px steps) and repaint the preview.
    if (drawingNew_)
    {
        drawEndX_ = e.x;
        drawEndY_ = e.y;
        // Shift draws a circle: the same width and height on screen.
        if (pendingDraw_ == DrawingItem::Kind::Ellipse && e.mods.isShiftDown())
        {
            const int dx = e.x - drawStartX_, dy = e.y - drawStartY_;
            const int side = std::max (std::abs (dx), std::abs (dy));
            drawEndX_ = drawStartX_ + (dx < 0 ? -side : side);
            drawEndY_ = drawStartY_ + (dy < 0 ? -side : side);
        }
        if (pendingDraw_ == DrawingItem::Kind::Freehand
            && std::abs (e.x - lastFreeX_) + std::abs (e.y - lastFreeY_) >= 2)
        {
            freePts_.push_back ({ xToTime ((double) e.x), freqAtY (e.y) });
            lastFreeX_ = e.x;
            lastFreeY_ = e.y;
        }
        repaint();
        return;
    }

    // Move/Scale gesture: dragging from the reference click previews live too.
    if (app.haveSelGestureRef ())
    {
        updateSelGestureFromEvent (e);
        return;
    }

    if ((dragMode == DragMode::Marquee || dragMode == DragMode::Lasso)
        && (std::abs (e.x - dragStartX) > kToolClickSlopPx || std::abs (e.y - dragStartY) > kToolClickSlopPx))
        toolMoved = true;

    switch (dragMode)
    {
        case DragMode::Marquee:
        {
            marqueeEllipse_ = e.mods.isAltDown();   // issue #199: Alt draws an ellipse
            const double tA = xToTime (std::min (dragStartX, e.x));
            const double tB = xToTime (std::max (dragStartX, e.x));
            const double fA = toolFreqAtY (std::min (dragStartY, e.y));
            const double fB = toolFreqAtY (std::max (dragStartY, e.y));
            liveT0 = tA;
            liveT1 = tB;
            liveF0 = std::min (fA, fB);
            liveF1 = std::max (fA, fB);
            syncToolTimeExtent ({ liveT0, liveT1 });
            repaint();
            break;
        }
        case DragMode::Lasso:
        {
            const double t = xToTime (e.x);
            const double f = toolFreqAtY (e.y);
            const auto last = lassoPts.empty() ? std::pair<double, double> (-1e30, -1e30)
                                               : lassoPts.back();
            if (std::abs (t - last.first) >= 1e-3 || std::abs (f - last.second) >= 8.0)
                lassoPts.emplace_back (t, f);

            // Live time extent: union of the path's bounds with any kept shapes.
            double tMin = 1e30, tMax = -1e30;
            for (auto& p : lassoPts) { tMin = std::min (tMin, p.first); tMax = std::max (tMax, p.first); }
            syncToolTimeExtent ({ tMin, tMax });
            repaint();
            break;
        }
        case DragMode::Paint:
        {
            const double t = xToTime (e.x);
            const double f = toolFreqAtY (e.y);
            const auto last = strokePts.empty() ? std::pair<double, double> (-1e30, -1e30)
                                                : strokePts.back();
            if (std::abs (t - last.first) >= 1e-3 || std::abs (f - last.second) >= 8.0)
                strokePts.emplace_back (t, f);

            // The round brush's width counts (issue #201).
            const auto radii = brushTimeRadii (strokePts);
            double tMin = 1e30, tMax = -1e30;
            for (size_t i = 0; i < strokePts.size(); ++i)
            {
                tMin = std::min (tMin, strokePts[i].first - radii[i]);
                tMax = std::max (tMax, strokePts[i].first + radii[i]);
            }
            syncToolTimeExtent ({ tMin, tMax });
            repaint();
            break;
        }
        case DragMode::LineEdit:
            lineEditDrag (e);
            break;
        case DragMode::LineDrag:
        {
            lineEndT = xToTime (e.x);
            lineEndF = toolFreqAtY (e.y);
            syncToolTimeExtent ({ std::min (lineAnchorT, lineEndT),
                                  std::max (lineAnchorT, lineEndT) });
            repaint();
            break;
        }
        case DragMode::Select:
        {
            const double t = xToTime (e.x);
            // snapEdges: with "Snap to Zero Crossings" enabled, both edges
            // land on the nearest zero crossing of the first visible channel.
            app.setSelection ({ std::min (dragStartTime, t), std::max (dragStartTime, t) }, true);
            selection = app.selection;
            if (onChange) onChange (viewStart, viewEnd);
            repaint();
            break;
        }
        case DragMode::Pan:
        {
            // Grab-and-drag at half speed (like the waveform view): content
            // follows the cursor but moves 0.5 px per cursor pixel, so panning
            // stays gentle even on wide windows. The delta is measured from
            // the last delivered position and that anchor always advances to
            // the cursor — deltas eaten by an edge clamp do not accumulate,
            // so reversing direction responds immediately instead of first
            // unwinding a dead zone (and dragging past the view's edge keeps
            // panning smoothly). setWindow() inside panByTime notifies MainWindow.
            const auto pr = plotRect();
            if (pr.getWidth() > 0)
                panByTime (-(e.x - panLastX) * kPanSpeedFactor
                           * shownSpan() / (double) pr.getWidth());
            panLastX = e.x;
            // A middle grab pans x and y together.
            panFrequencyByCursorY (e.y);
            break;
        }
        case DragMode::TimePan:
        {
            // Ruler drag: horizontal pan at half cursor speed, like the
            // waveform view's ruler and the middle-button grab pan.
            const auto pr = plotRect();
            if (pr.getWidth() > 0)
                panByTime (-(e.x - panLastX) * kPanSpeedFactor
                           * shownSpan() / (double) pr.getWidth());
            panLastX = e.x;
            break;
        }
        case DragMode::VPan:
            // Frequency-axis drag: the same half-speed grab, log-aware.
            panFrequencyByCursorY (e.y);
            break;
        case DragMode::ZoomDrag:
        {
            const int x = std::clamp (e.x, 0, getWidth());
            const int y = std::clamp (e.y, 0, getHeight());
            if (!haveZoomRect && (std::abs (x - dragStartX) >= 4 || std::abs (y - dragStartY) >= 4))
                haveZoomRect = true;
            if (haveZoomRect)
            {
                auto zr = juce::Rectangle<int> (std::min (dragStartX, x), std::min (dragStartY, y),
                                                std::abs (x - dragStartX), std::abs (y - dragStartY));
                // The vertical extent is clipped to the channel row the drag
                // started on: a box-zoom never spans more than one channel's
                // data area. Ruler drags are time-only and keep full height.
                const bool startOnRuler = !onAxisX (dragStartX) && onRulerY (dragStartY);
                if (!startOnRuler)
                {
                    auto rows = rowRects ();
                    int rowIdx = -1;
                    for (size_t r = 0; r < rows.size (); ++r)
                        if (dragStartY >= rows[(size_t) r].getY()) rowIdx = (int) r;
                    if (rowIdx >= 0)
                        zr = zr.getIntersection (rows[(size_t) rowIdx]);
                }
                zoomRect = zr;
                repaint();
            }
            break;
        }
        default: break;
    }
}

void SpectralView::mouseUp (const juce::MouseEvent& e)
{
    if ((dragMode == DragMode::Marquee || dragMode == DragMode::Lasso)
        && (std::abs (e.x - dragStartX) > kToolClickSlopPx || std::abs (e.y - dragStartY) > kToolClickSlopPx))
        toolMoved = true;   // released away from the press point: a drag, not a click (#186)
    // A selection tool's click (no drag) on one of the Music Sheet's notes also
    // picks it, Shift+click picks more; Del then removes them (Max's comment on PR #227).
    const bool selectionClick = ! app.moveTool && ! e.mods.isPopupMenu()
                                && (((dragMode == DragMode::Marquee || dragMode == DragMode::Lasso) && ! toolMoved)
                                    || (dragMode == DragMode::Select && std::abs (e.x - dragStartX) <= kToolClickSlopPx
                                        && std::abs (e.y - dragStartY) <= kToolClickSlopPx));
    const int clickedNote = selectionClick ? musicNoteAt ({ dragStartX, dragStartY }) : 0;
    const bool clickedShift = e.mods.isShiftDown();
    struct PickOnExit
    {
        Application& app;
        int note;
        bool shift;
        ~PickOnExit()
        {
            if (note == 0) return;
            if (shift) app.toggleMusicNote (note);
            else app.selectMusicNote (note);
        }
    } pickOnExit { app, clickedNote, clickedShift };
    if (gainDrag_.active)   // issue #162: released, the gain is applied
    {
        const double db = gainDrag_.db;
        gainDrag_ = {};
        repaint();
        if (db != 0.0 && onSelectionGain) onSelectionGain (db);
        return;
    }
    if (musicDrag_.mode != MusicEdit::none)   // the #227 review
    {
        musicMouseUp (e);
        return;
    }
    if (selEditActive_)   // issue #245
    {
        selectionEditMouseUp (e);
        return;
    }
    if (sessionLoop_.active())   // issue #273
    {
        const auto t = sessionLoop_.end();
        repaint();
        if (t.clip >= 0)
            app.setSessionLoopLength (t.clip, t.loopLength);
        return;
    }
    if (sessionTrim_.active())
    {
        const auto t = sessionTrim_.end();
        repaint();
        if (t.clip >= 0 && t.valid)
        {
            const bool done = t.repeat ? app.repeatSessionFile (t.clip, t.offset, t.length)   // issue #273
                                       : app.trimSessionFile (t.clip, t.offset, t.length);
            if (done) revealSessionDrop (t.clip, t.past);   // issue #296
        }
        return;
    }
    if (sessionMove_.active())
    {
        const auto t = sessionMove_.end();
        repaint();
        if (t.clip >= 0 && t.valid && app.moveSessionFile (t.clip, t.lane, t.offset))
            revealSessionDrop (t.clip, t.past);   // issue #296
        return;
    }
    // Finish a move or resize of the selected drawings: one undoable step.
    if (drawEdit_ != DrawEdit::none)
    {
        const bool moved = drawEditMoved_;
        const bool resize = drawEdit_ == DrawEdit::resize;
        drawEdit_ = DrawEdit::none;
        if (moved)
            app.transformDrawings (drawEditItems_, drawEditLive_, resize ? "Resize Drawing" : "Move Drawing");
        drawEditItems_.clear ();
        drawEditOrig_.clear ();
        drawEditLive_.clear ();
        repaint();
        return;
    }

    // Finish a new Arrow/Rectangle/Oval/Freehand drawing. Accidental clicks
    // (drags under 3 px in either axis) and near-empty freehand strokes are
    // discarded without creating an item.
    if (drawingNew_)
    {
        drawingNew_ = false;   // the tool stays armed (issue #202)

        DrawingItem item;
        bool ok = false;
        const double tEnd = xToTime ((double) drawEndX_);
        const double fEnd = freqAtY (drawEndY_);
        if (pendingDraw_ == DrawingItem::Kind::Arrow
            || pendingDraw_ == DrawingItem::Kind::Rectangle
            || pendingDraw_ == DrawingItem::Kind::Ellipse)
        {
            if (std::abs (drawEndX_ - drawStartX_) >= 3
                && std::abs (drawEndY_ - drawStartY_) >= 3)
            {
                item.kind = pendingDraw_;
                std::pair<double, double> p0 { drawStartT_, drawStartF_ };
                std::pair<double, double> p1 { tEnd, fEnd };
                // An arrow's tip is its first point: where the mouse was
                // released (issue #202; it used to be where the drag began).
                if (pendingDraw_ == DrawingItem::Kind::Arrow) std::swap (p0, p1);
                item.points.push_back (p0);
                item.points.push_back (p1);
                ok = true;
            }
        }
        else if (pendingDraw_ == DrawingItem::Kind::Freehand && freePts_.size() >= 3)
        {
            item.kind = pendingDraw_;
            item.points = freePts_;
            ok = true;
        }

        freePts_.clear ();
        repaint();
        if (ok)
        {
            // Inside the spectrogram: a drag past its edge stops there.
            for (auto& p : item.points) p = app.clampToSpectrogram (p);
            // New shapes take the Drawing panel's current ink colour and
            // line width, exactly like text items do.
            item.colourARGB = app.settings.drawColourARGB;
            item.widthPx    = app.settings.drawWidth;
            if (onDrawingCreated) onDrawingCreated (item);
        }
        return;
    }

    // A finished line's bar handle released (issue #179).
    if (dragMode == DragMode::LineEdit)
    {
        dragMode = DragMode::None;
        lineEdit_ = {};
        lineEditStartBars_.clear();
        app.refreshSpectralSelectionUI ();
        selection = app.selection;
        setSpectralSelectionChanged ();
        return;
    }

    if (dragMode == DragMode::ZoomDrag)
    {
        if (!haveZoomRect)
        {
            // Right-clicking the frequency axis (left or right) makes
            // "Zoom Out Full" reset the vertical range instead of the time
            // window.
            const bool onAxis = onAxisX (dragStartX);
            // Only show the menu when there is something to do with it: an
            // external action callback, or a local axis reset. (Headless test
            // views have neither and must not enter a modal loop.)
            int sClip = -1, sLane = -1;
            if (const FileDoc* d = app.doc(); d != nullptr && d->session.active())
            {
                const auto geo = sessionGeometry();
                sClip = sc::session::clipAtPoint (d->session, geo, { dragStartX, dragStartY });
                sLane = sc::session::laneAtY (d->session, geo, dragStartY);
            }
            // A right-click on a note of the Music Sheet picks it first, so the
            // menu's Delete Note acts on it (Max's third round on PR #227).
            if (const int noteId = musicNoteAt ({ dragStartX, dragStartY }); noteId != 0)
            {
                const auto picked = app.musicPickedNotes();
                if (std::find (picked.begin(), picked.end(), noteId) == picked.end())
                {
                    app.musicSelectedNote = noteId;
                    app.musicExtraNotes.clear();
                    app.musicSelectedBar = INT_MIN;
                    if (app.onMusicSheetChanged) app.onMusicSheetChanged();
                }
            }
            const double clickT = xToTime ((double) dragStartX), clickF = freqAtY (dragStartY);
            if (onAxis || onContextAction)
                showViewContextMenu (app,
                                     clickT, clickF,
                                     onAxis, autoFftSizeForCurrentZoom (),
                                     multiResSizesForCurrentZoom (),
                                     sClip, sLane,
                                     [this, onAxis, sClip, sLane, clickT, clickF] (int id)
                {
                    using enum ContextMenuIDs;
                    if (id == CtxZoomOutFull && onAxis) { resetFrequencyRange(); return; }
                    if (id == CtxMusicAddNote) { app.addMusicNoteAt (clickT, clickF); return; }
                    if (id == CtxMusicDeleteNotes) { app.deleteMusicNotes(); return; }
                    if (app.runSessionContextItem (id, sClip, sLane)) return;
                    // Move/Scale start a local gesture in this view.
                    if (id == CtxMoveSelection || id == CtxScaleSelection)
                    {
                        app.startSelGesture (id == CtxScaleSelection);
                        return;
                    }
                    if (onContextAction) onContextAction (id);
                });
        }
        else
        {
            // The drag START position selects which axes get zoomed:
            //  - inside the plot ("the track"): BOTH axes — time from the box's
            //    x span, frequency from its y span;
            //  - on the frequency axis: vertical only;
            //  - on the time ruler: horizontal only.
            const bool startOnAxis  = onAxisX (dragStartX);
            const bool startOnRuler = !startOnAxis && onRulerY (dragStartY);

            auto zoomTime = [this] ()
            {
                // Zoom BOTH views to the dragged time range (setWindow notifies
                // MainWindow via onChange).
                const double t0 = xToTime (zoomRect.getX());
                const double t1 = xToTime (zoomRect.getRight());
                if (t1 - t0 > 1e-9) setWindow (t0, t1);
            };

            auto zoomFreq = [this] ()
            {
                // Set the frequency axis to the dragged span, mapped through
                // the channel row containing the drag start.
                const auto rows = rowRects ();
                if (!rows.empty() && zoomRect.getHeight() >= 2)
                {
                    juce::Rectangle<int> row = rows.front();
                    for (const auto& rr : rows)
                        if (rr.contains (dragStartX, dragStartY)) { row = rr; break; }
                    const double f1 = yToFreq ((float) (std::min (zoomRect.getY(), zoomRect.getBottom()) - row.getY()),
                                               row.getHeight());
                    const double f2 = yToFreq ((float) (std::max (zoomRect.getY(), zoomRect.getBottom()) - row.getY()),
                                               row.getHeight());
                    setFrequencyRange (std::min (f1, f2), std::max (f1, f2));
                }
            };

            if (startOnAxis)
                zoomFreq ();
            else if (startOnRuler)
                zoomTime ();
            else
            {
                zoomTime ();
                zoomFreq ();
            }
        }
        haveZoomRect = false;
        zoomRect = {};
        repaint();
    }
    else if ((dragMode == DragMode::Marquee || dragMode == DragMode::Lasso) && !toolMoved)
    {
        // Issue #186: a click (no drag) with Rectangle or Lasso works like the Time Range
        // tool's: a plain click clears the selection, and the playhead goes to the clicked
        // time. SHIFT / CTRL clicks keep the selection (nothing to add or subtract).
        if (auto* d = app.doc(); d != nullptr && toolReplace && !toolSubtract)
            d->spectralSel.clear ();
        lassoPts.clear ();
        liveT0 = liveT1 = liveF0 = liveF1 = 0.0;
        app.refreshSpectralSelectionUI ();   // also drops any time extent synced by a tiny drag
        app.setPlayhead (dragStartTime);
        setPlayhead (app.playhead);
        selection = app.selection;
        setSpectralSelectionChanged ();
        if (onChange) onChange (viewStart, viewEnd);   // push the playhead to both views
    }
    else if (dragMode == DragMode::Marquee || dragMode == DragMode::Lasso
             || dragMode == DragMode::Paint || dragMode == DragMode::LineDrag)
    {
        auto* d = app.doc();
        bool changed = false;

        if (d)
        {
            switch (dragMode)
            {
                case DragMode::Marquee:
                    // A degenerate marquee (no real span) clears on a plain drag.
                    if (liveT1 - liveT0 > 1e-6 && liveF1 - liveF0 > 1.0 && marqueeEllipse_)
                        d->spectralSel.addEllipse (liveT0, liveT1, liveF0, liveF1,
                                                   toolSubtract, toolReplace);   // Alt (#199)
                    else if (liveT1 - liveT0 > 1e-6 && liveF1 - liveF0 > 1.0)
                        d->spectralSel.addRect (liveT0, liveT1, liveF0, liveF1,
                                                toolSubtract, toolReplace);
                    else if (toolReplace && !toolSubtract)
                        d->spectralSel.clear ();
                    changed = true;
                    break;
                case DragMode::Lasso:
                    if (lassoPts.size() >= 3)
                        d->spectralSel.addPolygon (lassoPts, toolSubtract, toolReplace);
                    else if (toolReplace && !toolSubtract)
                        d->spectralSel.clear ();   // tiny lasso = clear
                    changed = true;
                    break;
                case DragMode::LineDrag:
                {
                    // Straight line in LINEAR-frequency space from the anchor
                    // to the release point (see straightLinePoints()), with
                    // a round brush (issue #201).
                    auto pts = straightLinePoints (lineAnchorT, lineAnchorF, lineEndT, lineEndF);
                    auto radii = brushTimeRadii (pts);
                    d->spectralSel.addStroke (std::move (pts), app.brushRadiusPct (), toolSubtract,
                                              toolReplace, std::move (radii), app.brushRadiusHz ());
                    haveLineAnchor = true;
                    lineAnchorT = lineEndT;
                    lineAnchorF = lineEndF;
                    changed = true;
                    break;
                }
                default:   // Paint
                    if (!strokePts.empty())
                    {
                        d->spectralSel.addStroke (strokePts, app.brushRadiusPct (),
                                                  toolSubtract, toolReplace,
                                                  brushTimeRadii (strokePts),   // round (#201)
                                                  app.brushRadiusHz ());        // Hz (PR #203)
                        haveLineAnchor = true;
                        lineAnchorT = strokePts.back().first;
                        lineAnchorF = strokePts.back().second;
                    }
                    changed = true;
                    break;
            }
        }

        lassoPts.clear ();
        strokePts.clear ();

        if (changed)
        {
            // Mirror the committed selection's time extent into the shared time
            // selection, re-install the playback mask and refresh both views +
            // panels. This must go through refreshSpectralSelectionUI() rather
            // than a plain setSelection(): the live drag already synced the same
            // extent via syncToolTimeExtent(), so a bare setSelection would be a
            // no-op, fire no notification and leave the Selection panel with
            // stale button states (e.g. Save disabled after a plain replace-drag).
            app.refreshSpectralSelectionUI ();
            // Like the time-selection tool, jump to the committed selection's
            // start so playback begins where the selected region does.
            if (app.selection.getLength() > 1e-9)
                app.setPlayhead (app.selection.getStart());
            selection = app.selection;
            setSpectralSelectionChanged ();
        }
    }
    else if (dragMode == DragMode::Select && app.selection.getLength() <= 1e-6)
    {
        app.setSelection ({ 0, 0 }); // plain click clears the selection
        selection = app.selection;
        repaint();
        if (onChange) onChange (viewStart, viewEnd); // push the cleared selection to both views
    }
    dragMode = DragMode::None;
}

// Status-bar probe: time + frequency + level of that frequency under the cursor.
void SpectralView::mouseMove (const juce::MouseEvent& e)
{
    reportHoverTime (e, false);
    // Issue #283: a collapsible section's icon lights up and says what it does.
    {
        const int sec = sc::csec::view::iconAt (sectionItems(), e.getPosition());
        if (sec != sectionHover_)
        {
            sectionHover_ = sec;
            const FileDoc* d = app.doc();
            setTooltip (sec >= 0 && d != nullptr ? sc::csec::view::tooltipFor (d->sections, sec) : juce::String());
            repaint();
        }
    }

    // Line tool (issue #179): the next bar follows the mouse; over a finished
    // line's handle the cursor says it can be dragged. Shift near a line
    // shows where a click adds a point (issue #199).
    if (app.selMode == SpectralSelMode::Line && !app.moveTool && app.audioEngine().isFileLoaded())
    {
        lineMouseX_ = e.x;
        lineMouseY_ = e.y;
        lineHover_ = lineDraft_.empty() ? lineHandleAt (e.getPosition()) : LineHit {};
        updateLineInsertHover (e.getPosition(), e.mods);
        repaint();
    }
    // Polygon lasso (issue #199): its next edge follows the mouse.
    if (!polyDraft_.empty() && app.selMode == SpectralSelMode::Lasso)
    {
        polyMouseX_ = e.x;
        polyMouseY_ = e.y;
        repaint();
    }
    // Paintbrush (issue #201): the round brush follows the mouse.
    if (app.selMode == SpectralSelMode::Paintbrush && !app.moveTool)
    {
        probeX = e.x;
        probeY = e.y;
        repaint();
    }
    updateMouseCursor (e.getPosition(), e.mods);

    // Move/Scale gesture: the live preview follows the cursor even without a
    // button held (must not depend on onCursorInfo being set).
    if (app.haveSelGestureRef ())
        updateSelGestureFromEvent (e);

    // Model panel picking: the guide follows the mouse.
    if (app.modelPick != Application::ModelPick::none
        && (modelMouseX != e.x || modelMouseY != e.y))
    {
        modelMouseX = e.x;
        modelMouseY = e.y;
        repaint();
    }

    // Harmonic markers (Spectral Controls panel): follow the cursor so the
    // white circles track it. Only repaint when the position changed.
    if (app.settings.specHarmVisible && app.settings.specHarmMaxK >= 1
        && app.settings.specHarmN >= 1)
    {
        if (harmMouseX != e.x || harmMouseY != e.y)
        {
            harmMouseX = e.x;
            harmMouseY = e.y;
            repaint();
        }
    }

    // Table overlay hover values (spectrogram mode): show the raw parameter
    // value of curves near the cursor - like the dedicated track's readout.
    if (app.tablesMode () == sc::tables::kModeSpectrogram)
    {
        collectTableHoverLabels (e.x, e.y);
        repaint();
    }

    if (!onCursorInfo) return;
    const auto pr = plotRect();
    if (e.x < pr.getX() || e.x >= pr.getRight()
        || e.y < pr.getY() || e.y >= pr.getBottom()) { onCursorInfo (""); return; }

    // Which channel row is the cursor in?
    const auto rows = rowRects ();
    int rowIdx = -1;
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i].contains ((int) e.x, (int) e.y)) { rowIdx = (int) i; break; }
    if (rowIdx < 0 || rowIdx >= (int) channels.size())
    {
        if (onCursorInfo) onCursorInfo ("");
        return;
    }

    const int ch = channels[(size_t) rowIdx];
    const auto& row = rows[(size_t) rowIdx];
    const double t = xToTime ((int) e.x);
    const double freq = yToFreq (e.y - row.getY(), row.getHeight());

    // Use the same mipmap level as the rendered image so the tiles are cached.
    const double rate = app.audioEngine().sampleRate();
    const int64_t s0 = std::max ((int64_t) 0, (int64_t) (viewStart * rate));
    const int64_t s1 = std::min (app.audioEngine().numSamples(), (int64_t) (viewEnd * rate));
    const double spp = (s1 > s0)
        ? ((double) (s1 - s0) / std::max (1, pr.getWidth())) : 0.0;
    const int level = SpectralEngine::pickMipLevel (spp, settings_.hopSize);

    // Auto FFT-size mode: probe with the same effective size the image used,
    // so the tiles are already cached and the bin mapping matches.
    const float dB = spectral.probeMagnitude (app.audioEngine(), ch, t, freq,
                                              effectiveSettingsForRender (settings_, pr.getWidth(), row.getHeight()),
                                              level);

    // With a scale calibration the probe shows absolute levels
    // (dB-SPL for Pascal files; linear V/g values for volts/grams files)
    // instead of relative dB.

    // Time part follows the active time-axis scale mode.
    juce::String tText;
    switch (app.timeAxisMode)
    {
        case TimeAxisMode::Sample:     tText = "t=" + formatDisplayedTime (t, app.timeAxisMode,
                                                                           app.timeOffsetSecs, rate) + " smp"; break;
        case TimeAxisMode::TimeOffset:
            tText = "t=" + formatDisplayedTime (t, app.timeAxisMode, app.timeOffsetSecs, rate); break;
        default:                       tText = "t=" + juce::String (t, 3) + " s"; break;
    }

    const double factor = (app.specFreqScaleMode == 1) ? app.specFreqFactor : 1.0;
    juce::String info = tText + "   f=" + formatFreqAxisLabel (freq, factor)
                        + "   " + ScaleCalibration::formatSpectralLevel (dB, app.scale(), ch);
    if (isCoherenceMap (spectral.getColourMap()))
    {
        // Issue #220: what the Coherence map's colour stands for, here.
        const float coh = spectral.probeCoherence (app.audioEngine(), ch, t, freq,
                                                   effectiveSettingsForRender (settings_, pr.getWidth(), row.getHeight()),
                                                   level);
        if (coh >= 0.0f)
            info += "   coherence=" + juce::String (coh, 2);
    }

    // The secondary axes ("Axis and Footer" and "Footer Only"), each in its
    // own unit - exactly what its axis strip shows. This used the derived
    // references, a bare factor: a "%" axis read f * scale here and
    // f * scale / Nyquist * 100 on its strip (issue #54). A caller that filled
    // the reference lists directly (no entries) still gets its readouts.
    const auto timeSec = sc::axes::secondary (app.axisEntries, sc::axes::Kind::Time);
    const auto freqSec = sc::axes::secondary (app.axisEntries, sc::axes::Kind::Frequency);
    if (! timeSec.empty() || ! freqSec.empty())
    {
        for (const auto& e : timeSec)
            info += "   | " + e.name + "=" + sc::axes::formatTime (e, t, rate);
        for (const auto& e : freqSec)
            info += "   | " + e.name + "=" + sc::axes::formatFrequency (e, freq, rate * 0.5);
    }
    else
    {
        for (const auto& r : app.altTimeRefs)
            if (r.enabled && std::abs (r.refMain) > 1e-9)
                info += "   | " + r.name + "=" + juce::String (t * r.altValue / r.refMain, 3);
        for (const auto& r : app.altFreqRefs)
            if (r.enabled && std::abs (r.refMain) > 1e-9)
                info += "   | " + r.name + "=" + juce::String (freq * r.altValue / r.refMain, 3);
    }

    if (onCursorInfo)
        onCursorInfo (info);
}

/* One cursor for what a press would do here. First the tool's own pointer
   (issue #205, toolCursorAt), with "+" or "-" while Shift or Ctrl make the
   next shape add or subtract (issue #199). With the Move tool (V): the
   drawing handles' resize pointers, then the session's trim edge. The Line
   tool's handles. A drawing tool in use: the Text tool's text cursor, a
   cross for the others. The volume slider (#162) wins everywhere. */
void SpectralView::updateMouseCursor (juce::Point<int> p, juce::ModifierKeys mods)
{
    juce::MouseCursor cursor = toolCursorAt (p, selectionBadgeAt (p, mods));
    const FileDoc* d = app.doc();
    if (isPendingDraw())
    {
        // A drawing tool in use (issue #202: it stays until another tool):
        // toolCursorAt's text cursor for the Text tool everywhere in the plot
        // (over a text a click edits it), a cross for the others (#205).
    }
    else if (app.moveTool)
    {
        const auto row = rowAt (p.y);
        bool onDrawing = false;
        if (app.showAllDrawings && !row.isEmpty() && plotRect().contains (p))
        {
            static const juce::MouseCursor::StandardCursorType corners[4] {
                juce::MouseCursor::TopLeftCornerResizeCursor, juce::MouseCursor::TopRightCornerResizeCursor,
                juce::MouseCursor::BottomRightCornerResizeCursor, juce::MouseCursor::BottomLeftCornerResizeCursor };
            if (const int h = drawingHandleAt (p, row); h >= 0)
            {
                cursor = corners[h];
                onDrawing = true;
            }
            else if ((!app.selectedDrawings.empty()
                      && selectionScreenBox (row).contains (p.toFloat()))
                     || drawingHit (p, row) >= 0)
            {
                onDrawing = true;   // Move's four arrows (issue #205)
            }
        }
        if (!onDrawing && d != nullptr && d->session.active()
            && (sc::session::TrimGesture::edgeAt (d->session, sessionGeometry(), p) >= 0
                || sc::session::LoopGesture::indicatorAt (d->session, sessionGeometry(), p) >= 0))
            cursor = juce::MouseCursor::LeftRightResizeCursor;
        // Issue #245: the spectral selection's edges stretch it (inside, the
        // four arrows already say it moves).
        if (!onDrawing)
            switch (selectionEditAt (p).part)
            {
                case sc::seledit::Part::timeEdge: cursor = juce::MouseCursor::LeftRightResizeCursor; break;
                case sc::seledit::Part::freqEdge: cursor = juce::MouseCursor::UpDownResizeCursor; break;
                case sc::seledit::Part::inside:
                case sc::seledit::Part::none:     break;
            }
        // The Music Sheet's notes and the Autotune's green lines (the #227 review).
        if (!onDrawing)
            switch (musicEditAt (p, mods))
            {
                case MusicEdit::tune:  cursor = juce::MouseCursor::CrosshairCursor; break;
                case MusicEdit::move:  cursor = juce::MouseCursor::DraggingHandCursor; break;
                case MusicEdit::start:
                case MusicEdit::end:   cursor = juce::MouseCursor::LeftRightResizeCursor; break;
                case MusicEdit::pitch: cursor = juce::MouseCursor::UpDownResizeCursor; break;
                case MusicEdit::none:  break;
            }
    }

    // Line tool: a point can be dragged (Ctrl+click removes it: the "-"
    // stays), a bar's end pulled up or down.
    if (app.selMode == SpectralSelMode::Line && !app.moveTool && !isPendingDraw() && app.audioEngine().isFileLoaded())
    {
        if (lineHover_.part == LinePart::centre && !mods.isCtrlDown())
            cursor = juce::MouseCursor::DraggingHandCursor;
        else if (lineHover_.part == LinePart::top || lineHover_.part == LinePart::bottom)
            cursor = juce::MouseCursor::UpDownResizeCursor;
    }

    // Issue #162: the volume slider says it can be dragged up and down.
    const bool h = selectionGainHandle().contains (p);
    if (h != gainHover_) { gainHover_ = h; repaint(); }
    if (h) cursor = juce::MouseCursor::UpDownResizeCursor;

    setMouseCursor (cursor);
}

int SpectralView::selectionBadgeAt (juce::Point<int> p, juce::ModifierKeys mods) const
{
    if (app.moveTool || app.selMode == SpectralSelMode::TimeRange
        || !app.audioEngine().isFileLoaded() || !plotRect().contains (p))
        return 0;
    // A line or polygon being placed keeps what its first click chose.
    if (!lineDraft_.empty() && app.selMode == SpectralSelMode::Line)
        return lineSubtract_ ? -1 : (lineReplace_ ? 0 : 1);
    if (!polyDraft_.empty() && app.selMode == SpectralSelMode::Lasso)
        return polySubtract_ ? -1 : (polyReplace_ ? 0 : 1);
    if (mods.isCtrlDown()) return -1;   // Ctrl wins, as for the shapes
    if (mods.isShiftDown()) return 1;
    return 0;
}

juce::MouseCursor SpectralView::toolCursorAt (juce::Point<int> p, int badge)
{
    namespace cur = sc::cursors;
    if (!app.audioEngine().isFileLoaded() || !plotRect().contains (p))
        return juce::MouseCursor::NormalCursor;
    if (isPendingDraw())
        return pendingDraw_ == DrawingItem::Kind::Text ? juce::MouseCursor (juce::MouseCursor::IBeamCursor)
                                                       : cur::glyph (cur::Glyph::cross, 0);
    if (app.moveTool)
        return cur::glyph (cur::Glyph::move, 0);
    switch (app.selMode)
    {
        case SpectralSelMode::TimeRange:
            return cur::glyph (cur::Glyph::timeBar, 0);
        case SpectralSelMode::Marquee:   // the ellipse (Alt) too
        case SpectralSelMode::Lasso:     // the polygon (Alt) too
            return cur::glyph (cur::Glyph::cross, badge);
        case SpectralSelMode::Paintbrush:
        case SpectralSelMode::Line:
        {
            // The hollow outline of what a click selects; a brush too large
            // for a pointer: a cross, the view draws the outline (paint).
            const auto outline = toolOutlineAt (p);
            if (cur::outlineFits (outline))
                return cur::outline (outline, badge);
            return cur::glyph (cur::Glyph::cross, badge);
        }
    }
    return juce::MouseCursor::NormalCursor;
}

juce::Path SpectralView::toolOutlineAt (juce::Point<int> p) const
{
    juce::Path out;
    if (app.moveTool || isPendingDraw()) return out;
    if (app.selMode == SpectralSelMode::Paintbrush)
    {
        out = brushOutline (p.x, p.y);
    }
    else if (app.selMode == SpectralSelMode::Line)
    {
        // The next point's oval (issue #201), where the next click puts it.
        const auto rows = rowRects ();
        const int ri = lineDraft_.empty() ? rowIndexAtY (p.y) : lineRow_;
        if (ri < 0 || ri >= (int) rows.size()) return out;
        const auto& r = rows[(size_t) ri];
        const int yc = juce::jlimit (r.getY(), r.getBottom(), p.y);   // stays in the line's row
        const double f = yToFreq ((float) (yc - r.getY()), r.getHeight());
        const auto bar = roundLineBar (SpectralShape::lineBarFor (xToTime ((double) p.x), f, app.brushRadiusPct (),
                                                                  app.brushRadiusHz ()), ri);
        if (bar.w <= 0.0) return out;
        const int rh = std::max (1, r.getHeight());
        const auto pts = SpectralShape::lineBarOval (bar, 48);
        for (size_t k = 0; k < pts.size(); ++k)
        {
            const float x = (float) timeToX (pts[k].first);
            const float y = (float) r.getY() + freqToY (pts[k].second, rh);
            if (k == 0) out.startNewSubPath (x, y); else out.lineTo (x, y);
        }
        out.closeSubPath();
    }
    if (!out.isEmpty())
        out.applyTransform (juce::AffineTransform::translation ((float) -p.x, (float) -p.y));
    return out;
}

juce::Path SpectralView::brushOutline (int px, int py) const
{
    // Round (issue #201): as many pixels wide as its frequency span is tall.
    // What the brush selects is an ellipse in linear frequency, so on a
    // logarithmic axis its lower half is a little taller.
    juce::Path p;
    const auto rows = rowRects ();
    const int ri = rowIndexAtY (py);
    if (ri < 0 || ri >= (int) rows.size()) return p;
    const auto& row = rows[(size_t) ri];
    const double f = freqAtY (py);
    // The brush is a percentage of the cursor's own frequency, or a fixed
    // size in Hz (Selection > Size in Percentage off, PR #203).
    const double r = SpectralShape::brushHalfHeight (app.brushRadiusPct (), app.brushRadiusHz (), f);
    const double lo = std::max (0.0, f - r);
    const int rh = std::max (1, row.getHeight());
    const double yTop = row.getY() + freqToY (f + r, rh);
    const double yBot = row.getY() + freqToY (lo, rh);
    const double halfW = 0.5 * std::abs (yBot - yTop);
    if (!std::isfinite (halfW)) return p;
    constexpr int n = 48;
    for (int k = 0; k < n; ++k)
    {
        const double a = juce::MathConstants<double>::twoPi * (double) k / (double) n;
        const double sn = std::sin (a);
        const double fk = sn >= 0.0 ? f + r * sn : f + (f - lo) * sn;
        const float x = (float) (px + halfW * std::cos (a));
        const float y = (float) (row.getY() + freqToY (fk, rh));
        if (k == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
    }
    p.closeSubPath();
    return p;
}

void SpectralView::modifierKeysChanged (const juce::ModifierKeys& mods)
{
    // Shift / Ctrl pressed or released while the mouse rests over the view:
    // the cursor's "+" / "-" and the Line tool's insertion point follow.
    if (isMouseOver() && !mods.isAnyMouseButtonDown())
    {
        const auto p = getMouseXYRelative();
        if (app.selMode == SpectralSelMode::Line && !app.moveTool && app.audioEngine().isFileLoaded())
        {
            updateLineInsertHover (p, mods);
            repaint();
        }
        updateMouseCursor (p, mods);
    }
    juce::Component::modifierKeysChanged (mods);
}

void SpectralView::updateLineInsertHover (juce::Point<int> p, juce::ModifierKeys mods)
{
    lineInsertHover_ = {};
    if (lineDraft_.empty() && lineHover_.part == LinePart::none
        && mods.isShiftDown() && !mods.isCtrlDown())
        lineInsertHover_ = lineSegmentAt (p);
}

void SpectralView::reportHoverTime (const juce::MouseEvent& e, bool dragging)
{
    if (!onHoverTime) return;
    const auto pr = plotRect();
    const bool loaded = app.audioEngine().isFileLoaded() && pr.getWidth() > 0;
    const bool inside = e.x >= pr.getX() && e.x < pr.getRight()
                        && e.y >= pr.getY() && e.y < pr.getBottom();
    if (!loaded || (!dragging && !inside)) { onHoverTime (-1.0); return; }
    const int x = std::clamp (e.x, pr.getX(), pr.getRight() - 1);
    onHoverTime (std::clamp (xToTime (x), 0.0, app.audioEngine().duration()));
}

void SpectralView::mouseExit (const juce::MouseEvent&)
{
    if (onHoverTime) onHoverTime (-1.0);
    if (onCursorInfo) onCursorInfo ("");

    if (probeX >= 0 && app.selMode == SpectralSelMode::Paintbrush)   // the brush leaves with the mouse (#201)
    {
        probeX = probeY = -1;
        repaint();
    }

    if (lineMouseX_ >= 0)   // the Line tool's next bar leaves with the mouse
    {
        lineMouseX_ = lineMouseY_ = -1;
        lineHover_ = {};
        lineInsertHover_ = {};
        if (app.selMode == SpectralSelMode::Line) repaint();
    }
    if (polyMouseX_ >= 0)   // and the polygon's next edge (#199)
    {
        polyMouseX_ = polyMouseY_ = -1;
        if (!polyDraft_.empty()) repaint();
    }

    if (modelMouseX >= 0)
    {
        modelMouseX = modelMouseY = -1;
        if (app.modelPick != Application::ModelPick::none) repaint();
    }

    // Harmonic markers: hide the circles once the cursor leaves the view.
    if (harmMouseX >= 0 || harmMouseY >= 0)
    {
        harmMouseX = -1;
        harmMouseY = -1;
        if (app.settings.specHarmVisible && app.settings.specHarmMaxK >= 1
            && app.settings.specHarmN >= 1) repaint();
    }

    // Table overlay hover values: hide them once the cursor leaves the view.
    if (!tblHoverLabels.empty ())
    {
        tblHoverLabels.clear ();
        tblHoverPos = { -1.0f, -1.0f };
        repaint();
    }
}

void SpectralView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (!app.audioEngine().isFileLoaded()) return;
    // Issue #211 (include/WheelGestures.h): the wheel zooms in time, Shift +
    // wheel or a sideways trackpad swipe pans in time; over the frequency axis
    // (left or right) the wheel zooms the frequency range around the cursor
    // and Shift + wheel or a trackpad swipe pans it. Issue #216: Ctrl + wheel
    // pans and Alt + wheel zooms the frequencies from anywhere.
    applyWheelAction (sc::wheel::forTrackView (wheel, sc::wheel::Keys::of (e.mods), onAxisX (e.x),
                                               plotRect().getWidth(), wheelRowHeight (e.y)), e);
}

void SpectralView::mouseMagnify (const juce::MouseEvent& e, float scaleFactor)
{
    if (!app.audioEngine().isFileLoaded()) return;
    applyWheelAction (sc::wheel::forPinch (scaleFactor, onAxisX (e.x)), e);   // trackpad pinch (#211)
}

int SpectralView::wheelRowHeight (int y) const
{
    const auto rows = rowRects();
    for (const auto& r : rows)
        if (y >= r.getY() && y < r.getBottom()) return std::max (1, r.getHeight());
    return rows.empty() ? std::max (1, plotRect().getHeight()) : std::max (1, rows.front().getHeight());
}

void SpectralView::applyWheelAction (const sc::wheel::Action& a, const juce::MouseEvent& e)
{
    using sc::wheel::Gesture;
    switch (a.gesture)
    {
        case Gesture::ZoomTime:     zoomAtX (e.x, a.amount); break;   // notifies via setWindow()
        case Gesture::PanTime:      panByTime (a.amount * shownSpan()); break;
        case Gesture::ZoomVertical: zoomFreqAtY ((float) e.y, a.amount); break;
        case Gesture::PanVertical:  panFrequencyBy (a.amount); break;
        case Gesture::None:         return;
    }
    repaint();
}

void SpectralView::mouseDoubleClick (const juce::MouseEvent& e)
{
    // Only left-button double-clicks select; middle/right are pan/menu buttons.
    if (!e.mods.isLeftButtonDown() || !app.audioEngine().isFileLoaded())
        return;
    // Two quick clicks on a channel number are two mute toggles, not a zoom.
    if (channelAtLabel (e.getPosition()) >= 0)
        return;
    // With Move, a double-click on a text edits it in place (the #202
    // review), the caret where it was clicked.
    if (app.moveTool && app.showAllDrawings && plotRect().contains (e.getPosition()))
        if (const auto row = rowAt (e.y); !row.isEmpty())
            if (const int hit = drawingHit (e.getPosition(), row); hit >= 0)
                if (const FileDoc* d = app.doc(); d != nullptr && d->drawings[(size_t) hit].kind == DrawingItem::Kind::Text)
                {
                    beginTextEdit (hit, 0.0, 0.0, e.getPosition());
                    return;
                }
    // Line tool (issue #179): the double-click's second press ended the line.
    if (app.selMode == SpectralSelMode::Line && !app.moveTool)
        return;
    // Polygon lasso (issue #199): it ended a polygon, or added its corners.
    if (swallowDoubleClick_ || !polyDraft_.empty())
    {
        swallowDoubleClick_ = false;
        return;
    }

    // A move/scale gesture click must not also trigger "fit whole file": the
    // applying second click of a quick click-click sequence would otherwise
    // double-fire.
    if (juce::Time::getMillisecondCounter () - selGestLastClickMs < 400)
        return;

    // Double-clicking a marker or a transcription segment in the title band
    // at the top of the plot sets the selection to its range (issues #124,
    // #154; where ranges overlap, the one whose title is the closest). Lower
    // down, inside a range or not, a double-click selects the whole file. A
    // view that does not show the titles (the spectrogram under the waveform)
    // has no band.
    const auto pr = plotRect();
    if (showMarkerTitles && pr.contains ((int) e.x, (int) e.y) && e.y < pr.getY() + kMarkerTitleBandH)
    {
        const auto items = sc::ind::forView (app, markerList);
        if (const auto* m = sc::ind::pickInTitleBand (items, e.x, [this] (double t) { return timeToX (t); }))
        {
            app.selectionRow = -1;   // marker selections span all rows
            app.setSelection ({ m->start, m->last() });
            setSelection (app.selection); // local copy for immediate repaint
            if (onChange) onChange (viewStart, viewEnd); // sync both views via MainWindow
            return;
        }
    }

    // Double-click selects the whole file and keeps the time and frequency
    // zoom (issue #284: before, it also fitted the file to the view and reset
    // the frequency range).
    app.selectAll();
    setSelection (app.selection); // local copy for immediate repaint
    if (onChange) onChange (viewStart, viewEnd); // sync both views via MainWindow
}

// ------------------------------------------------------- independent zooming

void SpectralView::zoomAtX (int x, double factor)
{
    const auto pr = plotRect();
    if (pr.getWidth() <= 0 || viewEnd <= viewStart) return;

    // In shown time: the collapsed sections take no room (issue #283).
    static const sc::csec::Fold noFold;
    const auto* fold = foldFor (app, viewStart, viewEnd);
    const double ratio = std::clamp ((double) (x - pr.getX()) / (double) pr.getWidth(), 0.0, 1.0);
    const auto [ns, ne] = sc::csec::zoomWindow (fold != nullptr ? *fold : noFold, viewStart, viewEnd, ratio, factor,
                                                app.audioEngine().duration());
    if (ne <= ns) return; // zoomed past the limits

    setWindow (ns, ne);
}

void SpectralView::zoomHorizontalAtCenter (double factor)
{
    const auto pr = plotRect();
    zoomAtX (pr.getX() + pr.getWidth() / 2, factor);
}

void SpectralView::fitAll()
{
    setWindow (0.0, app.audioEngine().duration());
}

void SpectralView::resetFrequencyRange()
{
    const double rate = app.audioEngine().sampleRate();
    const double nyq = rate * 0.5;
    const bool isMel = (settings_.freqScale() == FreqScale::Mel);
    const double lo = isMel ? 0.0 : std::max (1.0, (double) app.settings.minFrequency);
    const double hi = isMel ? nyq : std::min (nyq, (double) app.settings.maxFrequency);
    if (lo == freqMin && hi == freqMax)
        return;
    freqMin = lo;
    freqMax = hi;
    imageDirty = true;
    repaint();   // e.g. Ctrl+0 with the time window already full: no other setter
                 // fires, so this must schedule the re-render itself.
    if (onFrequencyRangeChanged) onFrequencyRangeChanged (freqMin, freqMax);
}

void SpectralView::setFrequencyRange (double lo, double hi)
{
    const double rate = app.audioEngine().sampleRate();
    const double nyq = rate * 0.5;
    const FreqScale sc = settings_.freqScale();
    const double floorHz = (sc == FreqScale::Mel) ? 0.0 : 1.0;
    lo = std::clamp (lo, floorHz, nyq);
    hi = std::clamp (hi, floorHz, nyq);
    if (!(hi > lo)) return;
    // Allow translating an existing valid span (e.g. panning a narrow Mel
    // window up to high frequencies where Hz width is < 1% of lo) while
    // keeping the minimum-span guard when zooming in to a smaller window.
    const double curLo = std::max (floorHz, freqMin), curHi = std::min (nyq, freqMax);
    const double curAxisSpan = (curHi > curLo) ? (freqToAxis (curHi, sc) - freqToAxis (curLo, sc)) : 0.0;
    const double newAxisSpan = freqToAxis (hi, sc) - freqToAxis (lo, sc);
    const bool isTranslation = curAxisSpan > 0.0 && newAxisSpan >= curAxisSpan * (1.0 - 1e-6);
    if (!isTranslation && hi <= std::max (lo * 1.01, lo + 0.01)) return; // degenerate zoom range
    if (!((float) hi > (float) lo)) return;                              // collapses at render precision
    if (lo == freqMin && hi == freqMax)
        return;
    freqMin = lo;
    freqMax = hi;
    imageDirty = true;
    repaint();
    if (onFrequencyRangeChanged) onFrequencyRangeChanged (freqMin, freqMax);
}

bool SpectralView::saveAsPng (const juce::File& file,
                             const std::atomic<bool>* cancel,
                             const SpectralExportOptions& opts)
{
    auto* mm = juce::MessageManager::getInstanceWithoutCreating();
    if (mm == nullptr || mm->isThisTheMessageThread())
    {
        const auto job = preparePngExport (file, opts);
        return job != nullptr && job (cancel);
    }

    // Called from a worker thread: the view state must not be read here
    // (paint() and the UI keep mutating it). Take the snapshot on the
    // message thread, then run the heavy part on this thread. Polling (not
    // a blocking get) so a cancel or a message that is never delivered
    // cannot hang this thread.
    auto promise = std::make_shared<std::promise<PngExportJob>>();
    auto future = promise->get_future();
    if (!juce::MessageManager::callAsync ([this, promise, file, opts]
            { promise->set_value (preparePngExport (file, opts)); }))
        return false;
    for (;;)
    {
        if (future.wait_for (std::chrono::milliseconds (20)) == std::future_status::ready)
            break;
        if (cancel != nullptr && cancel->load())
            return false;   // the async snapshot (if it still runs) is discarded
    }
    PngExportJob job;
    try { job = future.get(); }
    catch (const std::future_error&) { return false; }   // message dropped unrun
    return job != nullptr && job (cancel);
}

SpectralView::PngExportJob SpectralView::preparePngExport (const juce::File& file,
                                                           const SpectralExportOptions& opts,
                                                           SpectralExportLayout* layout)
{
    // Everything that reads the component happens HERE, on the message
    // thread; the returned job only uses the values captured below.
    jassert (juce::MessageManager::getInstanceWithoutCreating() == nullptr
             || juce::MessageManager::existsAndIsCurrentThread());
    if (!app.audioEngine().isFileLoaded() || channels.empty()) return {};
    const auto pr = plotRect();
    // Issue #266: a size and a frequency window / scale of its own; the view
    // is left as it is (its window is put back once the overlays are drawn).
    const int pw = opts.plotWidth > 0 ? opts.plotWidth : pr.getWidth();
    const int ph = opts.plotHeight > 0 ? opts.plotHeight : pr.getHeight();
    if (pw <= 0 || ph <= 0) return {};
    const double nyq = app.audioEngine().sampleRate() * 0.5;
    const double viewFreqMin = freqMin, viewFreqMax = freqMax;
    const bool viewLog = settings_.logFrequency;
    const bool viewMel = settings_.melFrequency;
    struct Restore
    {
        SpectralView& v; double lo, hi; bool log, mel;
        ~Restore() { v.freqMin = lo; v.freqMax = hi; v.settings_.logFrequency = log; v.settings_.melFrequency = mel; }
    } restore { *this, viewFreqMin, viewFreqMax, viewLog, viewMel };
    if (opts.logScale >= 0)
        settings_.setFreqScale (opts.logScale == 2 ? FreqScale::Mel
                                : (opts.logScale != 0 ? FreqScale::Log : FreqScale::Linear));
    const double rawLo = (opts.lowHz >= 0.0 && opts.highHz > opts.lowHz) ? opts.lowHz : freqMin;
    const double rawHi = (opts.lowHz >= 0.0 && opts.highHz > opts.lowHz) ? opts.highHz : freqMax;
    float effLo = 0.0f, effHi = 0.0f;
    if (!resolveExportFreqRange (settings_.freqScale(), rawLo, rawHi, nyq, true, effLo, effHi))
    {
        if (layout != nullptr)
        {
            layout->invalidRange = true;
            layout->freqScale = settings_.freqScale();
            layout->lowHz = rawLo;
            layout->highHz = rawHi;
        }
        return {};
    }
    freqMin = (double) effLo;
    freqMax = (double) effHi;

    Settings rs = settings_;
    rs.minFrequency = effLo;
    rs.maxFrequency = effHi;
    const RenderSnapshot snap = makeRenderSnapshot();

    // The export canvas follows the current axis/ruler placement (View
    // menu); with axes, the axis strip and the time ruler are added on
    // whichever side they currently sit.
    // An export always carries its own ruler (independent of a stacked live
    // view, which hides its ruler because the other view draws it).
    const int exportRuler = app.rulerStackHeight();
    // The plot (and its axes) inside the inner canvas [W0 x H0]...
    const int ox0 = (opts.axes && !axisOnRight()) ? axisW() : 0;
    const int oy0 = (opts.axes && !rulerAtBottom()) ? exportRuler : 0;
    const int W0 = pw + (opts.axes ? axisW() : 0);
    const int H0 = ph + (opts.axes ? exportRuler : 0);

    // ...which File > Spectrogram > Save Filename header (#30) puts inside a
    // frame: the file name in a band on top and a thin border in the axis
    // colour on every side that has no axis, so the plot is framed all
    // round. Without the option there is no frame and the canvas is as
    // before.
    const bool header = opts.filenameHeader;
    const int headerH = header ? kExportHeaderH : 0;
    const int frameL = (header && ! (opts.axes && !axisOnRight())) ? kExportFrame : 0;
    const int frameR = (header && ! (opts.axes && axisOnRight())) ? kExportFrame : 0;
    const int frameB = (header && ! (opts.axes && rulerAtBottom())) ? kExportFrame : 0;
    const int ox = frameL + ox0, oy = headerH + oy0;   // the plot in the final canvas
    const int W = W0 + frameL + frameR;
    const int H = H0 + headerH + frameB;
    if (layout != nullptr)
    {
        layout->imageWidth = W;
        layout->imageHeight = H;
        layout->plotX = ox;
        layout->plotY = oy;
        layout->plotWidth = pw;
        layout->plotHeight = ph;
        layout->start = viewStart;
        layout->end = viewEnd;
        layout->lowHz = rs.minFrequency;
        layout->highHz = rs.maxFrequency;
        layout->logFrequency = rs.logFrequency;
        layout->freqScale = rs.freqScale();
    }
    juce::String headerText;
    if (header)
    {
        if (const auto* d = app.doc())  headerText = d->name;
        if (headerText.isEmpty())       headerText = app.audioEngine().getFile().getFileName();
    }

    // Overlays are cheap: compose them now into a transparent layer laid
    // over the spectral plot by the job. For this block only, plotRect() /
    // rulerH() and everything built on them (row rects, timeToX, rulers,
    // overlays) address the inner export canvas instead of the live bounds;
    // the frame is drawn around it, the rest is shifted in by the origin.
    // Software images: no platform/GPU image thread affinity for the job.
    juce::Image overlay;
    if (opts.axes || opts.selections || opts.markers || opts.drawings || header)
    {
        overlay = juce::Image (juce::Image::ARGB, W, H, true, juce::SoftwareImageType());
        if (header)
        {
            juce::Graphics g (overlay);
            g.setColour (sc::axes::axisStripFill());
            g.fillRect (0, 0, W, headerH);
            if (frameL > 0) g.fillRect (0, headerH, frameL, H0);
            if (frameR > 0) g.fillRect (W - frameR, headerH, frameR, H0);
            if (frameB > 0) g.fillRect (0, H - frameB, W, frameB);
            // Centred over the plot, in the axis labels' colour and family.
            g.setColour (sc::axes::axisLabelColour());
            g.setFont (sc::axes::axisLabelFont().withHeight (13.0f));
            g.drawText (headerText, juce::Rectangle<int> (ox, 0, pw, headerH).reduced (4, 0),
                        juce::Justification::centred, true);
        }
        haveExportLayout_ = true;
        exportLayout_ = juce::Rectangle<int> (ox0, oy0, pw, ph);
        exportRulerH_ = opts.axes ? app.rulerStackHeight() : 0;
        {
            juce::Graphics g (overlay);
            g.setOrigin (frameL, headerH);
            g.reduceClipRegion (0, 0, W0, H0);
            if (opts.axes)
            {
                // Opaque ruler background so the labels stay readable over the spectrum.
                g.setColour (juce::Colour::fromRGB (32, 32, 36));
                if (axisOnRight())
                    g.fillRect (W0 - axisW(), 0, axisW(), H0);
                else
                    g.fillRect (0, 0, axisW(), H0);
                drawFrequencyRuler (g);
                drawTimeRuler (g);
                drawChannelLabels (g, false);   // an export never carries the mute state
            }

            if (opts.selections)
            {
                drawTimeSelectionOverlay (g);
                drawSpectralShapesOverlay (g, false);   // committed shapes only
            }
            // An export has no waveform above it: the titles always go in.
            if (opts.markers)  drawMarkersOverlay (g, true, true);
            if (opts.drawings) drawDrawings (g, false); // committed items only
        }
        haveExportLayout_ = false;
        exportRulerH_ = 0;
    }

    SpectralEngine* const engine = &spectral;
    AudioEngine* const audio = &app.audioEngine();   // pinned: not whatever doc is active later
    return [engine, audio, snap, rs, overlay, file, ox, oy, pw, ph, W, H]
           (const std::atomic<bool>* cancel) -> bool
    {
        // The spectral content is the only long-running step.
        juce::Image plotImg (juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
        if (!renderSpectralRows (*engine, *audio, snap, plotImg, rs, cancel))
            return false;   // cancelled: no PNG is written

        juce::Image img (juce::Image::ARGB, W, H, true, juce::SoftwareImageType());
        {
            juce::Graphics g (img);
            g.fillAll (juce::Colours::black);
            g.drawImageAt (plotImg, ox, oy);
            if (overlay.isValid())
                g.drawImageAt (overlay, 0, 0);
        }

        // Extract raw pixels through one BitmapData (not getPixelAt per
        // pixel) and write a PNG with our own writer.
        std::vector<uint8_t> rgba ((size_t) W * H * 4);
        {
            const juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x)
                {
                    const juce::Colour c = bd.getPixelColour (x, y);
                    const size_t o = ((size_t) y * W + x) * 4;
                    rgba[o + 0] = (uint8_t) c.getRed();
                    rgba[o + 1] = (uint8_t) c.getGreen();
                    rgba[o + 2] = (uint8_t) c.getBlue();
                    rgba[o + 3] = (uint8_t) c.getAlpha();
                }
        }
        return PngWriter::writePng (file, W, H, rgba);
    };
}

void SpectralView::zoomFrequencyBy (double factor)
{
    // Keyboard vertical zoom: zoom the frequency range around its centre.
    if (!app.audioEngine().isFileLoaded()) return;
    const auto pr = plotRect();
    zoomFreqAtY ((float) (pr.getY() + pr.getHeight() * 0.5), factor);
}

void SpectralView::panByTime (double dt)
{
    // dt is shown time: the collapsed sections are skipped (issue #283).
    static const sc::csec::Fold noFold;
    const auto* fold = foldFor (app, viewStart, viewEnd);
    const auto [ns, ne] = sc::csec::panWindow (fold != nullptr ? *fold : noFold, viewStart, viewEnd, dt,
                                               app.audioEngine().duration());
    setWindow (ns, ne);
}

void SpectralView::panFrequencyByCursorY (int y)
{
    // Incremental half-speed grab, same feel as the waveform view's axis
    // drag: content follows the cursor at 0.5 px per cursor pixel and the
    // delta is measured from the last delivered position, so reversing
    // direction responds immediately (deltas eaten by an edge pin do not
    // accumulate). Log axes shift in log space (half a step = square root of
    // the full-step ratio) so the zoom level is preserved.
    const auto rows = rowRects ();
    if (rows.empty()) { panLastY = y; return; }

    juce::Rectangle<int> row = rows.front();
    for (const auto& rr : rows)
        if (rr.contains (dragStartX, dragStartY)) { row = rr; break; }

    // Linear drags keep moving outside the row (#216). On a log or Mel
    // axis keep the existing limit of one row per pass.
    const auto dragY = [&] (int pos)
    {
        return settings_.freqScale() == FreqScale::Linear ? pos
            : std::clamp (pos, row.getY(), row.getBottom());
    };
    const int dy = dragY (y) - dragY (panLastY);
    panLastY = y;
    if (dy == 0 || row.getHeight() <= 0) return;
    panFrequencyBy (kPanSpeedFactor * dy / row.getHeight());
}

void SpectralView::panFrequencyBy (double fraction)
{
    // Moves the frequency range by `fraction` of its span in the axis' own
    // scale (linear, log, or Mel), keeping the span at the limits (issue #211).
    if (!std::isfinite (fraction) || fraction == 0.0) return;
    const double nyq = app.audioEngine().sampleRate() * 0.5;
    const FreqScale sc = settings_.freqScale();
    const double floorHz = (sc == FreqScale::Mel) ? 0.0 : 1.0;
    const double lo = std::max (floorHz, freqMin), hi = std::min (nyq, freqMax);
    if (!(hi > lo)) return;
    const double a0 = freqToAxis (lo, sc), a1 = freqToAxis (hi, sc);
    const double aMin = freqToAxis (floorHz, sc), aMax = freqToAxis (nyq, sc);
    const double shift = std::clamp ((a1 - a0) * fraction, aMin - a0, aMax - a1);
    if (shift == 0.0) return;
    setFrequencyRange (axisToFreq (a0 + shift, sc), axisToFreq (a1 + shift, sc));
}

void SpectralView::zoomFreqAtY (float y, double factor)
{
    // Map the absolute screen position into the channel row under it (each
    // row has its own frequency axis; issue #216), else the plot area.
    auto pr = rowAt ((int) std::floor (y));
    if (pr.isEmpty())
        pr = plotRect();
    const float yc = std::clamp (y, (float) pr.getY(), (float) pr.getBottom());

    const double rate = app.audioEngine().sampleRate();
    const double nyq = rate * 0.5;
    const FreqScale sc = settings_.freqScale();
    const double floorHz = (sc == FreqScale::Mel) ? 0.0 : 1.0;
    const double fCursor = std::clamp (yToFreq (yc - (float) pr.getY(), pr.getHeight()), floorHz, nyq);
    double lo = std::max (floorHz, freqMin);
    double hi = std::min (nyq, freqMax);

    const double aLo = freqToAxis (lo, sc), aHi = freqToAxis (hi, sc), aF = freqToAxis (fCursor, sc);
    const double aMin = freqToAxis (floorHz, sc), aMax = freqToAxis (nyq, sc);
    lo = axisToFreq (std::clamp (aF + (aLo - aF) / factor, aMin, aMax), sc);
    hi = axisToFreq (std::clamp (aF + (aHi - aF) / factor, aMin, aMax), sc);

    if (hi <= std::max (lo * 1.01, lo + 0.01) || (lo == freqMin && hi == freqMax))
        return; // degenerate or unchanged range
    freqMin = lo;
    freqMax = hi;
    imageDirty = true;
    if (onFrequencyRangeChanged) onFrequencyRangeChanged (freqMin, freqMax);
}

// ------------------------------------------------------------------- painting

void SpectralView::paint (juce::Graphics& g)
{
    sc::diag::ScopedPaint diagPaint ("spectral", getWidth(), getHeight());   // paint.slow above 50 ms
    const auto bounds = getLocalBounds();
    g.fillAll (juce::Colours::black);

    if (!app.audioEngine().isFileLoaded() || channels.empty())
    {
        g.setColour (juce::Colour::fromRGBA (200, 200, 200, 120));
        g.setFont (14.0f);
        g.drawText ("No audio file loaded", bounds, juce::Justification::centred, true);
        return;
    }

    const auto pr = plotRect();
    const int w = pr.getWidth(), h = pr.getHeight();

    // Re-render the spectral image when the view range, size or the audio
    // content itself changed: a recording mutates the doc in place (append,
    // or loop-mode overwrite at constant length), which must refresh the
    // picture even though the time window did not move. Between two refreshes
    // of a take (issue #299) a repaint for another reason - the mouse moving
    // over the view - keeps the picture: rendering holds the recording's ticks up.
    const bool heldByTake = haveImage && app.recordingViewsHeld() && app.recDoc() == app.doc();
    const int64_t cvNow = heldByTake ? imgContentVer : app.audioEngine().contentVersion();
    const auto* foldNow = foldFor (app, viewStart, viewEnd);   // collapsed sections (issue #283)
    const auto& gapsNow = foldNow != nullptr ? foldNow->gaps : std::vector<std::pair<double, double>> {};
    if (imageDirty || !haveImage || w != imgW || h != imgH
        || viewStart != imgT0 || viewEnd != imgT1 || cvNow != imgContentVer || gapsNow != imgGaps)
    {
        // The engine uses the passed Settings for everything: feed it this
        // view's local frequency limits.
        Settings rs = settings_;
        const double floorHz = (rs.freqScale() == FreqScale::Mel) ? 0.0 : 1.0;
        rs.minFrequency = (float) std::max (floorHz, freqMin);
        rs.maxFrequency = (float) std::min (app.audioEngine().sampleRate() * 0.5, freqMax);

        // Reuse the image while its size holds (no full-frame reallocation
        // on every re-render, e.g. each recorded block or pan step).
        if (!cachedImage.isValid() || cachedImage.getWidth() != w || cachedImage.getHeight() != h)
            cachedImage = juce::Image (juce::Image::ARGB, w, h, true);
        else
            cachedImage.clear (cachedImage.getBounds());
        renderSpectralContent (cachedImage, rs);

        imgW = w; imgH = h; imgT0 = viewStart; imgT1 = viewEnd;
        imgGaps = gapsNow;
        imgContentVer = cvNow;
        haveImage = true;
        imageDirty = false;
    }

    if (haveImage)
    {
        g.drawImage (cachedImage,
                     juce::Rectangle<float> ((float) pr.getX(), (float) pr.getY(),
                                             (float) w, (float) h),
                     juce::RectanglePlacement::fillDestination);

        // Muted channels (click on their number) are drawn darker; the
        // cached picture itself stays as rendered.
        const auto rows = rowRects ();
        for (size_t r = 0; r < rows.size() && r < channels.size(); ++r)
            if (app.audioEngine().isChannelMuted (channels[r]))
            {
                g.setColour (juce::Colours::black.withAlpha (0.55f));
                g.fillRect (pr.getX(), rows[r].getY(), pr.getWidth(), rows[r].getHeight());
            }
    }

    // Opaque ruler background so the labels stay readable over the spectrum.
    g.setColour (juce::Colour::fromRGB (32, 32, 36));
    if (axisOnRight())
        g.fillRect (getWidth() - axisW(), 0, axisW(), getHeight());
    else
        g.fillRect (0, 0, axisW(), getHeight());
    drawFrequencyRuler (g);
    drawThirdOctaveGrid (g);
    drawTimeRuler (g);
    // Issue #283: a line down the tracks where a collapsed section was.
    if (const FileDoc* d = app.doc(); d != nullptr && ! d->sections.empty())
    {
        const juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (pr);
        sc::csec::view::drawCuts (g, d->sections, [this] (double t) { return timeToX (t); }, pr);
    }

    // Channel labels on the left of each track: "L"/"R" for stereo files,
    // channel numbers otherwise. Shown even when a single channel is visible
    // so the axis always says which track it is.
    drawChannelLabels (g);

    drawOverlays (g);
    drawDrawings (g);
    placeTextEdit();   // the editor of a text being typed follows zoom and scroll
    drawTablesOverlay (g);
    drawTableHoverLabels (g);

    // Right-drag box-zoom rubber band: the same translucent blue as the
    // time selection in the tracks, so it reads as "this region" rather
    // than a generic white marquee. When the drag starts on the frequency
    // axis the band stretches across its full width (matching what mouseUp
    // will actually zoom).
    if (haveZoomRect && dragMode == DragMode::ZoomDrag)
    {
        auto zr = zoomRect;
        const bool startOnAxis  = onAxisX (dragStartX);
        const bool startOnRuler = !startOnAxis && onRulerY (dragStartY);
        if (startOnAxis)
            zr = juce::Rectangle<int> (axisOnRight() ? getWidth() - axisW() : 0,
                                       zr.getY(), axisW(), zr.getHeight());
        else if (startOnRuler)
            zr = juce::Rectangle<int> (zr.getX(), rulerAtBottom() ? getHeight() - rulerH() : 0,
                                       zr.getWidth(), rulerH());

        g.setColour (juce::Colour::fromRGBA (70, 130, 255, 80));
        g.fillRect (zr);
        g.setColour (juce::Colour::fromRGB (96, 150, 255).withAlpha (0.9f));
        g.drawRect (zr, 1);
    }

    // Issue #283: the collapsible sections' icons on the ruler, on top.
    sc::csec::view::drawIcons (g, sectionItems(), sectionHover_);

    // Issue #162: the volume slider on the selection, the large one on top
    // of everything while it is dragged.
    if (gainDrag_.active) sc::selgain::drawSlider (g, gainDrag_);
    else                  sc::selgain::drawHandle (g, selectionGainHandle(), gainHover_);
}

// Renders the spectral content (one row per visible channel with dark gaps)
// into an ARGB image of size w×h. Used by paint() and saveAsPng().
Settings SpectralView::effectiveSettingsForRender (const Settings& base, int widthPx, int rowHeightPx) const
{
    return effectiveSettingsFor (base, widthPx, rowHeightPx, makeRenderSnapshot());
}

SpectralView::RenderSnapshot SpectralView::makeRenderSnapshot() const
{
    RenderSnapshot s;
    s.channels = channels;
    s.stereoPan = stereoPan_ && channels.size () == 1 && app.audioEngine().numChannels() == 2;
    s.t0 = viewStart;
    s.t1 = viewEnd;
    s.shownSpan = viewEnd - viewStart;
    // Issue #283: around the collapsed sections, one piece per visible part.
    if (const auto* fold = foldFor (app, viewStart, viewEnd))
    {
        const double s0 = fold->toShown (viewStart), span = fold->shownSpan (viewStart, viewEnd);
        s.shownSpan = span;
        for (const auto& [a, b] : fold->pieces (viewStart, viewEnd))
            s.pieces.push_back ({ a, b, (fold->toShown (a) - s0) / span, (fold->toShown (b) - s0) / span });
    }
    s.fMin = freqMin;
    s.fMax = freqMax;
    s.sampleRate = app.audioEngine().sampleRate();
    return s;
}

Settings SpectralView::effectiveSettingsFor (const Settings& base, int widthPx, int rowHeightPx,
                                             const RenderSnapshot& s)
{
    Settings rs = base;
    // The frequency axis may have been zoomed/panned since the panel last
    // sent its settings: render with this view's live limits, not whatever
    // minFrequency/maxFrequency the caller's copy still carries.
    const double floorHz = (rs.freqScale() == FreqScale::Mel) ? 0.0 : 1.0;
    rs.minFrequency = (float) std::max (floorHz, s.fMin);
    rs.maxFrequency = (float) std::min (s.sampleRate * 0.5, s.fMax);
    // The shown length: the collapsed sections take no pixels (issue #283).
    const double span = s.shownSpan > 0.0 ? s.shownSpan : s.t1 - s.t0;
    if (rs.fftMultiRes)   // multi-resolution picks its own sizes, following the time zoom too
        rs.multiResTimeScale = SpectralEngine::multiResTimeScale (span, std::max (1, widthPx),
                                                                  std::max (1, rowHeightPx));
    else if (rs.fftAuto)
        rs.fftSize = SpectralEngine::chooseFftSize (span, s.sampleRate,
                                                    std::max (1, widthPx), std::max (1, rowHeightPx),
                                                    s.fMin, s.fMax);
    return rs;
}

int SpectralView::firstRowHeight() const
{
    int h = std::max (1, plotRect().getHeight());
    if (!channels.empty ())
    {
        const auto rows = WaveformView::channelRowRects (layoutWidth(),
                                                         plotRect().getHeight(),
                                                         (int) channels.size());
        if (!rows.empty()) h = std::max (1, rows[0].getHeight());
    }
    return h;
}

int SpectralView::autoFftSizeForCurrentZoom() const
{
    if (!app.audioEngine().isFileLoaded())
        return 2048;   // no file: fall back to the default manual size
    return SpectralEngine::chooseFftSize (shownSpan(),
                                          app.audioEngine().sampleRate(),
                                          std::max (1, plotRect().getWidth()), firstRowHeight(),
                                          freqMin, freqMax);
}

std::array<int, 3> SpectralView::multiResSizesForCurrentZoom() const
{
    const double rate = app.audioEngine().isFileLoaded() ? app.audioEngine().sampleRate() : 48000.0;
    Settings s = settings_;
    const double floorHz = (s.freqScale() == FreqScale::Mel) ? 0.0 : 1.0;
    s.minFrequency = (float) std::max (floorHz, freqMin);
    s.maxFrequency = (float) std::min (rate * 0.5, freqMax);
    const double timeScale = app.audioEngine().isFileLoaded()
        ? SpectralEngine::multiResTimeScale (shownSpan(), std::max (1, plotRect().getWidth()),
                                             firstRowHeight())
        : 1.0;
    return SpectralEngine::multiResFftSizes (rate, SpectralEngine::multiResZoom (s, rate), timeScale);
}

bool SpectralView::renderSpectralContent (juce::Image& img, const Settings& rs,
                                          const std::atomic<bool>* cancel)
{
    return renderSpectralRows (spectral, app.audioEngine(), makeRenderSnapshot(),
                               img, rs, cancel);
}

// Reads nothing but its arguments: runs on the message thread (paint) or on
// an export worker thread (preparePngExport job).
bool SpectralView::renderSpectralRows (SpectralEngine& spectral, AudioEngine& audio,
                                       const RenderSnapshot& s, juce::Image& img,
                                       const Settings& rs, const std::atomic<bool>* cancel)
{
    const auto& channels = s.channels;
    auto cancelled = [cancel] { return cancel != nullptr && cancel->load(); };

    const int w = img.getWidth(), h = img.getHeight();
    if (w <= 0 || h <= 0) return true;

    const juce::Image::BitmapData bd (img, 0, 0, w, h, juce::Image::BitmapData::writeOnly);

    // One row per visible channel (like the waveform view), separated by
    // dark gaps of the axis colour. Each row gets its own frequency axis on
    // the left.
    const auto rows = WaveformView::channelRowRects (w, h, (int) channels.size());
    std::vector<uint8_t> pixels;   // reused across rows (the engine re-assigns it)
    for (size_t r = 0; r < rows.size(); ++r)
    {
        if (cancelled()) return false;

        const int ch = channels[r];
        const auto rr = rows[r];
        if (rr.getHeight() <= 0) continue;

        // Auto FFT-size mode: the effective size depends on this row's height
        // and the current zoom levels, so it is resolved per row from the
        // caller's base settings (which carry the live frequency limits).
        const Settings rsRow = effectiveSettingsFor (rs, w, rr.getHeight(), s);
        // One render per visible part of the window, side by side (issue
        // #283: the collapsed sections take no columns); the whole window
        // without one.
        std::vector<RenderSnapshot::Piece> parts = s.pieces;
        if (parts.empty()) parts.push_back ({ s.t0, s.t1, 0.0, 1.0 });
        for (const auto& part : parts)
        {
            const int x0 = parts.size() == 1 ? 0 : (int) std::lround (part.f0 * w);
            const int x1 = parts.size() == 1 ? w : std::min (w, (int) std::lround (part.f1 * w));
            const int pw = x1 - x0;
            if (pw <= 0) continue;
            if (s.stereoPan)
                spectral.renderPanToPixels (audio, rsRow, pw, rr.getHeight(), part.t0, part.t1, 0, 1, pixels, cancel);
            else
                spectral.renderToPixels (audio, rsRow, pw, rr.getHeight(), part.t0, part.t1, { ch }, pixels, cancel);
            if (cancelled()) return false;

            for (int y = 0; y < rr.getHeight(); ++y)
            {
                uint8_t* row = static_cast<uint8_t*> (bd.data) + (size_t) (rr.getY() + y) * bd.lineStride;
                const uint8_t* src = pixels.data() + (size_t) y * pw * 4; // RGBA from engine
                for (int x = 0; x < pw; ++x)
                    ((juce::PixelARGB*) row)[x0 + x] = juce::PixelARGB (255, src[x * 4],
                                                                       src[x * 4 + 1], src[x * 4 + 2]);
            }
        }
    }

    // Paint the gap rows in the axis background colour so the channel tracks
    // are separated by a dark band matching the left axis.
    if (rows.size() > 1)
    {
        for (size_t r = 1; r < rows.size(); ++r)
        {
            const int y0 = rows[r - 1].getBottom();
            const int y1 = std::min (h, rows[r].getY());
            for (int y = y0; y < y1; ++y)
            {
                uint8_t* row = static_cast<uint8_t*> (bd.data) + (size_t) y * bd.lineStride;
                for (int x = 0; x < w; ++x)
                    ((juce::PixelARGB*) row)[x] = juce::PixelARGB (255, 32, 32, 36);
            }
        }
    }
    return true;
}

// Top time ruler: same tick scheme and style as the waveform view's, so the
// spectrogram keeps a visible time axis even when it is shown on its own
// (F9 "spectrogram only" mode).
void SpectralView::drawTimeRuler (juce::Graphics& g)
{
    rulerLabels_.clearQuick();
    const auto pr = plotRect();
    const double w = shownSpan();   // the collapsed sections take no room (issue #283)
    if (w <= 0 || pr.getWidth() <= 0 || rulerH() <= 0)
        return;

    // The ruler strip sits at the top by default or at the bottom when moved
    // there via the View menu; ticks point from the plot edge into it.
    // Relative to the plot rect so offscreen exports lay out identically. The
    // stack holds the main ruler plus one narrower strip per extra time axis.
    // At the top it hangs above the dedicated tracks' strip, when there is one
    // (issue #295).
    const int stackH = rulerH();
    const int anchorTop = rulerAnchorTop();
    const auto mainStrip = sc::axes::timeStrip (0, pr.getX(), pr.getWidth(),
                                                anchorTop, pr.getBottom(), stackH,
                                                rulerAtBottom());
    const int rulerTop = mainStrip.getY();
    const int rulerHgt = mainStrip.getHeight();
    const float sepY   = rulerAtBottom() ? (float) (mainStrip.getY() + 1)
                                         : (float) (anchorTop - 1);
    const float tickEnd   = rulerAtBottom() ? sepY + 7.0f : sepY - 7.0f;
    const float minorEnd  = rulerAtBottom() ? sepY + 3.0f : sepY - 3.0f;

    // Opaque background so the labels stay readable over the spectrum - over
    // the strip itself, which is below the plot when the ruler is at the
    // bottom and above it when the ruler is at the top. Painting it at
    // plotTop - stackH in the bottom case covered the top of the spectrogram
    // and left the ruler area unpainted (a black bar).
    const int stackTop = rulerAtBottom() ? pr.getBottom()
                                         : anchorTop - stackH;
    g.setColour (sc::axes::axisStripFill());
    g.fillRect (pr.getX(), stackTop, pr.getWidth(), stackH);
    // Issue #283: the expanded collapsible sections' grey bands, under the ticks.
    sc::csec::view::drawBands (g, sectionItems(), mainStrip, pr.getX(), pr.getRight());

    // Ticks are placed at nice values of the DISPLAYED axis: seconds for the
    // time modes, sample counts for Sample.
    const double pxPerSec = pr.getWidth() / w;
    const TimeAxisMode mode = app.timeAxisMode;
    const double off = app.timeOffsetSecs;
    const double sc  = (app.timeScaleFactor != 0.0 ? app.timeScaleFactor : 1.0);
    const double rate = std::max (1.0, app.audioEngine().sampleRate());

    auto dispToTime = [mode, off, rate, sc] (double d) -> double
    {
        if (mode == TimeAxisMode::Sample)
            return (d / sc) / rate - off;
        return (d / sc) - off;
    };

    const double dispStart = timeToDisplayValue (viewStart, mode, off, rate, sc);
    const double dispEnd   = timeToDisplayValue (viewEnd,   mode, off, rate, sc);
    const double pxPerUnit = pxPerSec * sc;
    const double major = (mode == TimeAxisMode::Sample)
                         ? niceSampleStep ((rate / pxPerSec) * sc)
                         : niceTimeStep (pxPerUnit);
    // Subdivide each major interval into five when there is room for it.
    // (In Sample mode `major` counts samples, so convert to pixels first.)
    const double majorPx = (mode == TimeAxisMode::Sample)
                           ? (major / (rate * sc)) * pxPerSec : major * pxPerUnit;
    const bool showMinors = majorPx >= 40.0;

    g.setColour (sc::axes::axisGridColour());
    g.drawLine ((float) pr.getX(), sepY, (float) pr.getRight(), sepY, 1.0f);

    // The ticks of each visible part of the window: a collapsed section's
    // time is skipped (issue #283; one part without one).
    std::vector<std::pair<double, double>> parts { { viewStart, viewEnd } };
    if (const auto* fold = foldFor (app, viewStart, viewEnd))
        parts = fold->pieces (viewStart, viewEnd);
    bool anyTick = false;

    g.setFont (sc::axes::axisLabelFont());
    std::vector<std::pair<float, double>> axisTicks;   // x -> real seconds
    for (const auto& [p0, p1] : parts)
    {
        const double pStart = parts.size() == 1 ? dispStart : timeToDisplayValue (p0, mode, off, rate, sc);
        const double pEnd   = parts.size() == 1 ? dispEnd   : timeToDisplayValue (p1, mode, off, rate, sc);
        const double first = std::ceil (pStart / major) * major;
        if (first > pEnd + 1e-9)
            continue;   // this part is shorter than one tick step
        anyTick = true;

        const int nTicks = (int) std::floor ((pEnd - first) / major + 1e-9) + 1;
        for (int i = 0; i < nTicks; ++i)
        {
            const double d = first + (double) i * major;
            if (d > pEnd + 1e-9) break;
            const double t = dispToTime (d);
            if (t < p0 - 1e-9 || t > p1 + 1e-9) continue;
            const float x = timeToX (t);
            axisTicks.push_back ({ x, t });

            g.setColour (sc::axes::axisGridColour());
            g.drawLine (x, std::min (sepY, tickEnd), x, std::max (sepY, tickEnd), 1.0f);

            if (showMinors)
                for (int j = 1; j < 5; ++j)
                {
                    const double tm = dispToTime (d + (double) j * major / 5.0);
                    if (tm > p1 + 1e-9 || tm < p0 - 1e-9) break;
                    g.drawLine (timeToX (tm), std::min (sepY, minorEnd),
                                timeToX (tm), std::max (sepY, minorEnd), 1.0f);
                }

            // In the axis' own unit at every zoom (issue #307).
            const juce::String label = formatRulerTime (d, mode, major);
            rulerLabels_.add (label);

            g.setColour (sc::axes::axisLabelColour());
            // Below the ticks when the ruler hangs under the plot (its ticks point
            // down from the top edge); at the top of the strip otherwise.
            const int labelY = rulerAtBottom() ? rulerTop + 9 : rulerTop + 2;
            const int labelH = std::max (10, rulerHgt - (rulerAtBottom() ? 11 : 4));
            g.drawText (label, (int) x + 3, labelY, 90, labelH,
                        juce::Justification::centredLeft, false);
        }
    }
    if (! anyTick)
        return;   // the visible span is shorter than one tick step

    int index = 1;
    for (const auto& e : sc::axes::extras (app.axisEntries, sc::axes::Kind::Time))
    {
        const auto strip = sc::axes::timeStrip (index, pr.getX(), pr.getWidth(),
                                                anchorTop, pr.getBottom(), stackH,
                                                rulerAtBottom());
        sc::axes::drawExtraTimeAxis (g, e, strip, axisTicks, rate);
        ++index;
    }
}

// One frequency axis per visible channel row: tick lines across the plot and
// labels in the left ruler area for each row.
juce::String SpectralView::formatFreqAxisLabel (double fHz, double factor)
{
    if (std::abs (factor - 1.0) < 1e-12)
        return fHz >= 1000 ? juce::String (fHz / 1000.0, 1) + " kHz"
                           : juce::String ((int) std::lround (fHz)) + " Hz";

    // Custom units: the scaled value as a plain number (no unit suffix).
    const double d = fHz * factor;
    if (std::abs (d) >= 100.0)
        return juce::String ((int) std::lround (d));
    juce::String s = juce::String (d, 2);
    while (s.endsWith ("0")) s = s.dropLastCharacters (1);
    if (s.endsWith (".")) s = s.dropLastCharacters (1);
    return s;
}

juce::String SpectralView::formatFreqTickLabel (double displayed, bool plainHz)
{
    if (! plainHz) return sc::axes::formatTickNumber (displayed);
    if (std::abs (displayed) >= 1000.0) return sc::axes::formatTickNumber (displayed / 1000.0) + " kHz";
    return sc::axes::formatTickNumber (displayed) + " Hz";
}

void SpectralView::drawFrequencyRuler (juce::Graphics& g)
{
    const double rate = app.audioEngine().sampleRate();
    const FreqScale sc = settings_.freqScale();
    const double fMax = std::min (rate * 0.5, freqMax);
    const double fMin = std::max (sc == FreqScale::Mel ? 0.0 : 1.0, freqMin);

    // A channel label sits at the vertical centre of each row; keep tick
    // labels out of that zone.
    const bool hasChanLabel = (channels.size() > 1 || app.audioEngine().numChannels() == 2);

    const auto rows = rowRects ();
    g.setFont (sc::axes::axisLabelFont());

    // The main axis labels stay inside the main strip (nearest the plot) and
    // hug the plot on either side. No room is kept for the channel label: the
    // labels skip the row centre where it sits (hasChanLabel below), and the
    // 24 px it took on a left axis cut "10.0 kHz" to "10.0 k" (issue #27).
    const sc::axes::List freqExtras = sc::axes::extras (app.axisEntries, sc::axes::Kind::Frequency);
    const int nFreq = 1 + (int) freqExtras.size();
    const auto mainLab = sc::axes::verticalLabelRect (0, nFreq, axisW(), plotRect().getX(),
                                                      layoutWidth() - (axisOnRight() ? axisW() : 0),
                                                      plotRect().getY(), plotRect().getBottom(),
                                                      axisOnRight(), 0);
    const juce::Justification mainJ = axisOnRight() ? juce::Justification::bottomLeft
                                                    : juce::Justification::bottomRight;
    const double factor = (app.specFreqScaleMode == 1 && app.specFreqFactor > 0.0) ? app.specFreqFactor : 1.0;
    const double nyq = rate * 0.5;

    // Every axis picks its ticks at nice values of ITS displayed unit
    // (displayed = k * Hz) and draws each one at the exact frequency it stands
    // for, so a label reads exactly what its line points at. Ticks used to sit
    // at nice Hz values of the main axis and show the scaled (or extra-unit)
    // value rounded: "1.6 kHz" next to a line at 1605 Hz (issue #54).
    auto forEachTick = [&] (const juce::Rectangle<int>& rr, double k,
                            const std::function<void (double, bool, bool)>& emit)
    {
        const double dMin = fMin * k, dMax = fMax * k;
        auto put = [&] (double d, bool minor, bool label) { emit (d / k, minor, label); };

        if (sc == FreqScale::Log)
        {
            // Adaptive log ticks so the axis never goes empty when zoomed in:
            // decades stay major and every digit per decade is drawn a bit
            // darker at mid zooms (thinned to 1-2-5 when crowded); inside a
            // sub-decade range a nice linear step provides the divisions.
            const double spanDec = std::log10 (std::max (1e-9, dMax / dMin));
            if (spanDec < 0.7)
            {
                const double span = std::max (1e-9, dMax - dMin);
                bool done = false;
                for (double e = std::floor (std::log10 (span / 8.0));
                     !done && e <= std::ceil (std::log10 (span / 3.0)) + 1.0; ++e)
                    for (double m : { 1.0, 2.0, 5.0 })
                    {
                        const double step = m * std::pow (10.0, e);
                        if (span / step >= 3.0 && span / step <= 8.0)
                        {
                            for (double i = std::ceil (dMin / step - 1e-9); i * step <= dMax + step * 1e-6; ++i)
                                put (i * step, false, true);
                            done = true;
                            break;
                        }
                    }
                if (!done)
                    for (int i = 0; i <= 4; ++i)
                        put (dMin + span * (double) i / 4.0, false, true);
            }
            else
            {
                auto collect = [&] (const int* digs, int n)
                {
                    std::vector<double> t;
                    for (double p = std::ceil (std::log10 (dMin)) - 1.0;
                         p <= std::floor (std::log10 (dMax)); ++p)
                        for (int i = 0; i < n; ++i)
                        {
                            const double d = (double) digs[i] * std::pow (10.0, p);
                            if (d >= dMin * (1.0 - 1e-9) && d <= dMax * (1.0 + 1e-9)) t.push_back (d);
                        }
                    return t;
                };
                static const int allD[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9 };
                static const int fewD[] = { 1, 2, 5 };
                auto ticks = collect (allD, 9);
                if ((int) ticks.size() > 14) ticks = collect (fewD, 3);

                // Gap-fill: where two adjacent structural points are far apart
                // on screen — e.g. the partial decade between 1k and 2k when
                // zoomed to [100 Hz, 2 kHz] — add nice linear subdivisions so
                // sub-decade regions never look empty.
                const double gapThresh = std::max (24.0, rr.getHeight() * 0.18);
                auto yOf = [&] (double d) { return (float) rr.getY() + freqToY (d / k, rr.getHeight()); };
                auto fillGap = [&] (double a, double b)
                {
                    if (b <= a * 1.0001) return;
                    const double gapPx = std::abs (yOf (b) - yOf (a));
                    if (gapPx < gapThresh) return;
                    const double span = b - a;
                    bool done = false;
                    for (double e = std::floor (std::log10 (span / 8.0));
                         !done && e <= std::ceil (std::log10 (span / 3.0)) + 1.0; ++e)
                        for (double m : { 1.0, 2.0, 5.0 })
                        {
                            const double step = m * std::pow (10.0, e);
                            if (span / step >= 3.0 && span / step <= 8.0)
                            {
                                const int nDiv = (int) std::lround (span / step);
                                const bool label = gapPx / (nDiv + 1) >= 16.0;
                                for (double i = std::ceil (a / step - 1e-9); i * step < b - step * 1e-3; ++i)
                                    if (i * step > a + step * 1e-3) put (i * step, true, label);
                                done = true;
                                break;
                            }
                        }
                };
                double prev = dMin;
                for (double d : ticks) { fillGap (prev, d); prev = d; }
                fillGap (prev, dMax);

                for (double d : ticks)
                    put (d, std::abs (std::log10 (d) - std::round (std::log10 (d))) > 1e-9, true);
            }
        }
        else if (sc == FreqScale::Mel)
        {
            // Mel ruler: hierarchical nice frequencies filtered by minimum pixel
            // separation so full-range 0..22 kHz shows clean, well-spaced ticks
            // (100..500, 700, 1k, 1.2k, 1.5k, 2k..5k by 0.5k, 6k..10k, 12k, 15k, 20k)
            // while zooming in smoothly subdivides with 1-2-5 steps.
            auto yOf = [&] (double d) { return (float) rr.getY() + freqToY (d / k, rr.getHeight()); };
            const double minGapPx = 17.5;

            struct MelTick { double d; bool minor; };
            std::vector<MelTick> chosen;
            auto fits = [&] (double d)
            {
                if (d < dMin - 1e-9 || d > dMax + 1e-9) return false;
                if (d <= 0.0) return false;
                const float y = yOf (d);
                for (const auto& t : chosen)
                    if (std::abs (yOf (t.d) - y) < minGapPx) return false;
                return true;
            };
            auto tryAdd = [&] (double d, bool minor)
            {
                if (fits (d)) chosen.push_back ({ d, minor });
            };

            const int pLo = (int) std::floor (std::log10 (std::max (1e-6, dMin > 0.0 ? dMin : dMax * 1e-4))) - 1;
            const int pHi = (int) std::ceil (std::log10 (std::max (1e-6, dMax)));

            // Descending by decade so higher landmarks (e.g. 100 Hz) take
            // precedence over crowded sub-decade values (e.g. 50 Hz) at full zoom.
            // Tier 0 (major landmarks): 1, 2, 5 * 10^p
            for (int p = pHi; p >= pLo; --p)
            {
                const double base = std::pow (10.0, (double) p);
                for (double m : { 5.0, 2.0, 1.0 })
                    tryAdd (m * base, false);
            }
            // Tier 1 (primary ticks): 1.5, 3, 4, 7, 6, 8 * 10^p
            for (int p = pHi; p >= pLo; --p)
            {
                const double base = std::pow (10.0, (double) p);
                for (double m : { 1.5, 3.0, 4.0, 7.0, 6.0, 8.0 })
                    tryAdd (m * base, false);
            }
            // Tier 2 (intermediate ticks): 1.2, 2.5, 3.5, 4.5, 9 * 10^p
            for (int p = pHi; p >= pLo; --p)
            {
                const double base = std::pow (10.0, (double) p);
                for (double m : { 1.2, 2.5, 3.5, 4.5, 9.0 })
                    tryAdd (m * base, true);
            }

            std::sort (chosen.begin(), chosen.end(),
                       [] (const MelTick& a, const MelTick& b) { return a.d < b.d; });

            // Gap-fill when zoomed in (or where adjacent ticks are far apart on screen).
            const double gapThresh = std::max (48.0, rr.getHeight() * 0.16);
            std::vector<double> anchors;
            anchors.push_back (dMin);
            for (const auto& t : chosen) anchors.push_back (t.d);
            anchors.push_back (dMax);

            for (size_t idx = 0; idx + 1 < anchors.size(); ++idx)
            {
                const double a = anchors[idx], b = anchors[idx + 1];
                if (b <= a + 1e-9) continue;
                const double gapPx = std::abs (yOf (b) - yOf (a));
                if (gapPx < gapThresh) continue;
                const double span = b - a;
                for (double e = std::floor (std::log10 (span / 8.0));
                     e <= std::ceil (std::log10 (span / 2.0)) + 1.0; ++e)
                {
                    bool found = false;
                    for (double m : { 1.0, 2.0, 5.0 })
                    {
                        const double step = m * std::pow (10.0, e);
                        const double count = span / step;
                        if (count >= 2.0 && count <= 8.0 && gapPx / count >= minGapPx)
                        {
                            for (double i = std::ceil (a / step - 1e-9); i * step < b - step * 1e-3; ++i)
                                if (i * step > a + step * 1e-3 && fits (i * step))
                                    chosen.push_back ({ i * step, true });
                            found = true;
                            break;
                        }
                    }
                    if (found) break;
                }
            }

            std::sort (chosen.begin(), chosen.end(),
                       [] (const MelTick& a, const MelTick& b) { return a.d < b.d; });
            for (const auto& t : chosen)
                put (t.d, t.minor, true);
        }
        else
        {
            // Linear: a nice 1-2-5 step giving about as many ticks as the
            // row has room for.
            const int target = rr.getHeight() >= 64 ? 5 : 2;
            const double span = std::max (1e-9, dMax - dMin);
            const double raw = span / target;
            const double mag = std::pow (10.0, std::floor (std::log10 (raw)));
            double step = mag;
            for (double m : { 1.0, 2.0, 5.0, 10.0 })
                if (m * mag >= raw * 0.999) { step = m * mag; break; }
            for (double i = std::ceil (dMin / step - 1e-9); i * step <= dMax + step * 1e-6; ++i)
                put (i * step, false, true);
        }
    };

    // Where a label may go in a row: clear of the channel label at the row
    // centre and of the neighbouring row's edge.
    auto labelFits = [&] (const juce::Rectangle<int>& rr, float y)
    {
        if (hasChanLabel && std::abs (y - ((float) rr.getY() + rr.getHeight() * 0.5f)) < 10.0f)
            return false;
        return ! ((float) y < rr.getY() + 13.0f || (float) y > rr.getBottom() - 1.0f);
    };

    for (const auto& rr : rows)
    {
        if (rr.getHeight() <= 0) continue;
        // Labels only when the row is tall enough to hold them.
        const bool showLabels = rr.getHeight() >= 48;

        forEachTick (rr, factor, [&] (double f, bool minor, bool withLabel)
        {
            const float y = (float) rr.getY() + freqToY (f, rr.getHeight());
            // Grid line spans the plot only; labels sit in the axis strip on
            // whichever side it is placed.
            const float tickX0 = axisOnRight() ? 0.0f : (float) axisW();
            const float tickX1 = axisOnRight() ? (float) (layoutWidth() - axisW())
                                               : (float) layoutWidth();
            // The grey grid line can be hidden from the View menu; the axis
            // labels below are unaffected. Same colour as the other tracks.
            if (app.settings.showFreqGrid)
            {
                g.setColour (minor ? sc::axes::axisGridColour().darker (0.35f)
                                   : sc::axes::axisGridColour());
                g.drawLine (tickX0, y, tickX1, y, 1.0f);
            }
            if (!showLabels || !withLabel || !labelFits (rr, y)) return;
            g.setColour (minor ? sc::axes::axisMinorLabelColour()
                               : sc::axes::axisLabelColour());
            g.drawText (formatFreqTickLabel (f * factor, std::abs (factor - 1.0) < 1e-12),
                       mainLab.getX(), (int) y - 12, mainLab.getWidth(), 12,
                       mainJ, false);
        });

        // Extra frequency axes, in the strips further out: their own nice
        // values, each with a short tick at the exact height it stands for.
        // The engine renders one frequency window for every channel row, so a
        // frequency axis is always shared.
        const int axW = axisW();
        int index = 1;
        for (const auto& e : freqExtras)
        {
            const auto strip = sc::axes::verticalStrip (index, nFreq, axW, plotRect().getX(),
                                                        layoutWidth() - (axisOnRight() ? axW : 0),
                                                        plotRect().getY(), plotRect().getBottom(),
                                                        axisOnRight(), 0);
            if (axisOnRight() ? strip.getRight() > layoutWidth() : strip.getX() < 0) break;
            const auto lab = sc::axes::verticalLabelRect (index, nFreq, axW, plotRect().getX(),
                                                          layoutWidth() - (axisOnRight() ? axW : 0),
                                                          plotRect().getY(), plotRect().getBottom(),
                                                          axisOnRight(), 0);
            ++index;
            const double k = sc::axes::displayValueFrequency (e, 1.0, nyq);
            if (! (k > 0.0)) continue;

            // Secondary axis: the same smaller type the extra time axes use;
            // its minor labels a shade darker, like the main axis' own.
            g.setFont (juce::Font { juce::FontOptions (8.5f) });
            const float edgeX = axisOnRight() ? (float) strip.getX() : (float) strip.getRight();
            const float dir = axisOnRight() ? 1.0f : -1.0f;
            forEachTick (rr, k, [&] (double f, bool minor, bool withLabel)
            {
                const float y = (float) rr.getY() + freqToY (f, rr.getHeight());
                const auto c = minor ? sc::axes::axisMinorLabelColour().darker (0.25f)
                                     : sc::axes::axisMinorLabelColour();
                g.setColour (c);
                g.drawLine (edgeX, y, edgeX + dir * (minor ? 2.0f : 4.0f), y, 1.0f);
                if (!showLabels || !withLabel || !labelFits (rr, y)) return;
                const auto box = juce::Rectangle<int> (lab.getX(), (int) y - 12, lab.getWidth(), 12);
                // With the unit spelled out: an extra axis in Hz must read as Hz.
                g.drawText (sc::axes::formatFrequencyTick (e, f * k), box,
                            axisOnRight() ? juce::Justification::bottomLeft
                                          : juce::Justification::bottomRight, true);
            });
        }
        g.setFont (sc::axes::axisLabelFont());
    }
}

std::optional<float> SpectralView::thirdOctaveLabelY (float yc, float topY, float botY,
                                                      const juce::Rectangle<int>& row,
                                                      bool hasChanLabel, float labH)
{
    auto fits = [&] (float cy) -> bool
    {
        const float t = cy - labH * 0.5f, b = cy + labH * 0.5f;
        if (t < topY || b > botY) return false;              // inside the band
        if (t < row.getY() || b > row.getBottom()) return false;   // inside the row
        const float c = (float) row.getY() + row.getHeight() * 0.5f;
        if (hasChanLabel && t < c + 8.0f && b > c - 8.0f)
            return false;                                    // clear of L/R / "N"
        return true;
    };

    if (fits (yc)) return yc;

    // The centre collides with the channel label: try just above, then below.
    const float c = (float) row.getY() + row.getHeight() * 0.5f;
    if (hasChanLabel && std::abs (yc - c) < 8.0f + labH * 0.5f)
    {
        if (fits (c - (8.0f + labH * 0.5f))) return c - (8.0f + labH * 0.5f);
        if (fits (c + (8.0f + labH * 0.5f))) return c + (8.0f + labH * 0.5f);
    }
    return std::nullopt;
}

std::vector<double> SpectralView::thirdOctaveCentres (double fMin, double fMax)
{
    // IEC 61260-1 preferred centre frequencies: {1, 1.25, 1.6, 2, 2.5,
    // 3.15, 4, 5, 6.3, 8} x 10^m Hz.
    static const double mant[] = { 1.0, 1.25, 1.6, 2.0, 2.5, 3.15, 4.0, 5.0,
                                   6.3, 8.0 };
    std::vector<double> out;
    for (int p = -1; p <= 6; ++p)
        for (double m : mant)
        {
            const double f = m * std::pow (10.0, p);
            if (f >= fMin - 1e-9 && f <= fMax + 1e-9) out.push_back (f);
        }
    std::sort (out.begin(), out.end());
    return out;
}

void SpectralView::drawThirdOctaveGrid (juce::Graphics& g)
{
    if (!app.settings.showThirdOctaveGrid) return;

    const double rate = app.audioEngine().sampleRate();
    const double fMax = std::min (rate * 0.5, freqMax);
    const double fMin = std::max (1.0, freqMin);
    if (fMax <= fMin) return;

    const auto centres = thirdOctaveCentres (fMin, fMax);
    if (centres.empty()) return;

    // Band borders sit at the geometric mean of neighbouring centre
    // frequencies; the outermost visible bands fall back to the range edges.
    auto border = [] (double a, double b) { return std::sqrt (a * b); };

    const float x0 = axisOnRight() ? 0.0f : (float) axisW();
    const float x1 = axisOnRight() ? (float) (layoutWidth() - axisW())
                                   : (float) layoutWidth();
    // The centre label sits just inside the plot, on the same side as the
    // vertical frequency axis.
    const int labelW = 56;
    const float labelX = axisOnRight() ? x1 - labelW : x0 + 2;

    // A channel label ("L"/"R") sits at each row's centre; keep band labels
    // out of that zone, like the frequency ruler does.
    const bool hasChanLabel = (channels.size() > 1 || app.audioEngine().numChannels() == 2);

    g.setFont (9.0f);
    const float labH = g.getCurrentFont().getHeight();
    static const float dash[] = { 4.0f, 3.0f };

    for (const auto& rr : rowRects())
    {
        if (rr.getHeight() <= 0) continue;
        auto yOf = [&] (double f) { return (float) rr.getY() + freqToY (f, rr.getHeight()); };

        for (size_t i = 0; i < centres.size(); ++i)
        {
            const double fc = centres[i];
            // Nothing is drawn below the 40 Hz band: "40" is the lowest label
            // and its lower border (~35.5 Hz) the lowest grid line.
            if (fc < 40.0) continue;
            const double lo = (i > 0) ? border (centres[i - 1], fc) : fMin;
            const double hi = (i + 1 < centres.size()) ? border (fc, centres[i + 1]) : fMax;

            // On-screen band height in pixels. Fully zoomed out, the bands
            // compress to a few pixels and the dashed borders alias into a
            // dense mess: fade the grid as the height shrinks and stop drawing
            // it below 5 px per band so it recedes instead of cluttering.
            const float h = std::abs (yOf (hi) - yOf (lo));
            if (h < 5.0f) continue;
            const float fade = std::clamp ((h - 5.0f) / (12.0f - 5.0f), 0.0f, 1.0f);

            // Thin delicate white dashed lines at the band borders.
            g.setColour (juce::Colour::fromRGBA (255, 255, 255, (int) std::lround (70.0 * fade)));
            g.drawDashedLine (juce::Line<float> (x0, yOf (lo), x1, yOf (lo)), dash, 2, 1.0f);
            g.drawDashedLine (juce::Line<float> (x0, yOf (hi), x1, yOf (hi)), dash, 2, 1.0f);

            // Centre value between the borders; nudge it clear of the channel
            // label when needed and drop it only if no position fits.
            const float yc = yOf (fc);
            const auto labY = thirdOctaveLabelY (yc, yOf (hi), yOf (lo), rr,
                                                 hasChanLabel, labH);
            if (!labY) continue;

            juce::String lab;
            if (fc >= 1000.0)
            {
                juce::String s = juce::String (fc / 1000.0, 2);
                while (s.endsWith ("0")) s = s.dropLastCharacters (1);
                if (s.endsWith (".")) s = s.dropLastCharacters (1);
                lab = s + "k";
            }
            else
                lab = juce::String ((int) std::lround (fc));

            g.setColour (juce::Colours::white);
            g.drawText (lab, (int) labelX, (int) std::lround (*labY - labH * 0.5f), labelW,
                        (int) std::ceil (labH),
                        axisOnRight() ? juce::Justification::bottomRight
                                      : juce::Justification::bottomLeft,
                        false);
        }
    }
}

// ------------------------------------------------ Move tool on the spectral selection (issue #245)

sc::seledit::Hit SpectralView::selectionEditAt (juce::Point<int> p) const
{
    const FileDoc* d = app.doc();
    if (! app.moveTool || isPendingDraw() || d == nullptr || d->spectralSel.empty() || ! d->spectralSel.hasAdditiveShape()
        || ! app.audioEngine().isFileLoaded() || app.isSelGesturing() || app.isClonePicking()
        || ! plotRect().contains (p))
        return {};
    const auto row = rowAt (p.y);
    if (row.isEmpty() || ! row.contains (p))
        return {};
    const auto& sel = d->spectralSel;
    // The selection goes on past the plot's and the row's edges: the probes
    // read it there too (yToFreq goes on beyond the row).
    return sc::seledit::hitAt ([this, &sel, &row, p] (int dx, int dy)
    {
        return sel.contains (xToTime (p.x + dx), yToFreq ((float) (p.y + dy - row.getY()), row.getHeight()));
    });
}

bool SpectralView::selectionEditMouseDown (const juce::MouseEvent& e)
{
    const auto hit = selectionEditAt (e.getPosition());
    if (hit.part == sc::seledit::Part::none)
        return false;
    FileDoc* d = app.doc();
    if (d == nullptr)
        return false;
    const auto rows = rowRects();
    selEditRow_ = -1;
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i].contains (e.getPosition())) { selEditRow_ = (int) i; break; }
    if (selEditRow_ < 0)
        return false;
    const auto& row = rows[(size_t) selEditRow_];
    const double t = xToTime (e.x);
    const double f = yToFreq ((float) (e.y - row.getY()), row.getHeight());
    selEdit_ = sc::seledit::begin (d->spectralSel, hit, t, f);
    selEditActive_ = true;
    selEditMoved_ = false;
    dragStartX = e.x;
    dragStartY = e.y;
    dragMode = DragMode::None;
    return true;
}

void SpectralView::selectionEditMouseDrag (const juce::MouseEvent& e)
{
    FileDoc* d = app.doc();
    if (d == nullptr || ! selEditActive_)
        return;
    if (! selEditMoved_ && std::abs (e.x - dragStartX) <= kToolClickSlopPx && std::abs (e.y - dragStartY) <= kToolClickSlopPx)
        return;   // not a drag yet
    selEditMoved_ = true;
    const auto rows = rowRects();
    if (selEditRow_ < 0 || selEditRow_ >= (int) rows.size())
        return;
    const auto& row = rows[(size_t) selEditRow_];
    // The frequency goes on past the row's edges (yToFreq), so a stretch can
    // reach beyond what is shown.
    const double t = xToTime (e.x);
    const double f = yToFreq ((float) (e.y - row.getY()), row.getHeight());
    const bool shift = e.mods.isShiftDown();
    // Shift on a move: only along the axis the mouse went furthest, in pixels.
    auto lock = sc::seledit::Lock::none;
    if (shift && selEdit_.hit.part == sc::seledit::Part::inside)
        lock = std::abs (e.x - dragStartX) >= std::abs (e.y - dragStartY) ? sc::seledit::Lock::timeOnly
                                                                          : sc::seledit::Lock::freqOnly;
    sc::seledit::Limits lim;
    lim.duration = app.audioEngine().duration();
    lim.nyquist = app.audioEngine().sampleRate() * 0.5;
    d->spectralSel = sc::seledit::dragged (selEdit_, t, f, lock, shift, lim);
    app.refreshSpectralSelectionUI();
    repaint();
}

void SpectralView::selectionEditMouseUp (const juce::MouseEvent& e)
{
    if (! selEditMoved_)
    {
        selEditActive_ = false;
        // A click, not a drag: the playhead goes there, as elsewhere with Move.
        selEdit_ = {};
        app.setPlayhead (xToTime (e.x));
        setPlayhead (app.playhead);
        if (onChange) onChange (viewStart, viewEnd);
        return;
    }
    selectionEditMouseDrag (e);   // where it was released
    selEditActive_ = false;
    selEditMoved_ = false;
    selEdit_ = {};
    app.refreshSpectralSelectionUI();
    updateMouseCursor (e.getPosition(), e.mods);
    repaint();
}

bool SpectralView::cancelSelectionEdit()
{
    if (! selEditActive_)
        return false;
    selEditActive_ = false;
    selEditMoved_ = false;
    if (FileDoc* d = app.doc())
        d->spectralSel = selEdit_.base;
    selEdit_ = {};
    app.refreshSpectralSelectionUI();
    repaint();
    return true;
}

juce::Rectangle<int> SpectralView::selectionGainHandle() const
{
    // Issue #162: on the spectral selection, or on the time selection when
    // there is none - in the top channel row.
    if (onSelectionGain == nullptr || !app.audioEngine().isFileLoaded()) return {};
    if (app.isSelectionHidden()) return {};   // View > Hide Selection (issue #265)
    // Not while a selection is being drawn (issue #199): it is about to
    // change, and the clicks belong to the tool.
    if (selectionGestureLive()) return {};
    const auto pr = plotRect();
    const auto rows = rowRects ();
    if (rows.empty()) return {};
    const auto& row = rows.front();
    const FileDoc* d = app.doc();
    if (d != nullptr && !d->spectralSel.empty())
    {
        const auto bb = d->spectralSel.boundingBox();   // x: seconds, y: Hz (low edge)
        auto yOf = [this, &row] (double f)
        {
            const float y = freqToY (f, row.getHeight());
            return (float) row.getY() + (std::isfinite (y) ? std::clamp (y, 0.0f, (float) row.getHeight())
                                                           : (float) row.getHeight());
        };
        const float x1 = (float) timeToX (bb.getX()), x2 = (float) timeToX (bb.getRight());
        const float yTop = yOf (bb.getBottom()), yBot = yOf (bb.getY());
        return sc::selgain::handleRect ({ x1, yTop, x2 - x1, yBot - yTop }, row.getIntersection (pr));
    }
    if (selection.isEmpty()) return {};
    int selTop = pr.getY(), selBot = pr.getBottom();
    if (app.selectionRow >= 0 && app.selectionRow < (int) rows.size ())
    {
        selTop = rows[(size_t) app.selectionRow].getY();
        selBot = rows[(size_t) app.selectionRow].getBottom();
    }
    const float x1 = (float) timeToX (selection.getStart()), x2 = (float) timeToX (selection.getEnd());
    return sc::selgain::handleRect ({ x1, (float) selTop, x2 - x1, (float) (selBot - selTop) }, pr);
}

// Time selection — blue fill with solid edge lines so it stays clearly
// visible over the spectrogram image. Clipped to the plot so an edge that
// lies before the visible window never paints over the frequency axis.
void SpectralView::drawTimeSelectionOverlay (juce::Graphics& g)
{
    const auto pr = plotRect();
    if (selection.isEmpty()) return;
    const double x1 = timeToX (selection.getStart());
    const double x2 = timeToX (selection.getEnd());
    // Vertical extent: the channel row a drag-selection started on, or all
    // rows when it came from elsewhere (Select All, markers, ...).
    int selTop = pr.getY(), selBot = pr.getBottom();
    {
        const auto rows = rowRects ();   // absolute coordinates
        if (app.selectionRow >= 0 && app.selectionRow < (int) rows.size ())
        {
            const auto& rrSel = rows[(size_t) app.selectionRow];
            selTop = rrSel.getY();
            selBot = rrSel.getBottom();
        }
    }
    const juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (pr);
    // The time range of a spectral selection (any tool) is half as opaque
    // (issue #199): the shapes' own mask is what is selected.
    const FileDoc* d = app.doc();
    const bool ofSpectral = (d != nullptr && !d->spectralSel.empty()) || selectionGestureLive();
    // Window > Configuration (issues #234, #246): the colour and both opacities.
    const auto& look = sc::look::get();
    g.setColour (ofSpectral ? look.spectralBandFill() : look.selectionFill());
    g.fillRect ((float) x1, (float) selTop, (float) std::max (0.0, x2 - x1), (float) (selBot - selTop));
    g.setColour (look.selectionEdge());
    g.drawVerticalLine ((float) x1, (float) selTop, (float) selBot);
    g.drawVerticalLine ((float) x2, (float) selTop, (float) selBot);
}

// Committed spectral selection shapes from the active doc plus (optionally)
// the live preview while a tool drag is in progress. They are evaluated
// TOGETHER so a Ctrl-drag shows its hole in the existing selection
// immediately.
void SpectralView::drawSpectralShapesOverlay (juce::Graphics& g, bool includeLivePreview, bool hideCommittedShapes)
{
    static const std::vector<SpectralShape> emptyShapes;
    auto* d = app.doc();
    const std::vector<SpectralShape>& committed =
        (d && !d->spectralSel.empty ()) ? d->spectralSel.shapes () : emptyShapes;

    SpectralShape live;
    bool haveLive = false;
    if (includeLivePreview)
    {
        if (dragMode == DragMode::Marquee && marqueeEllipse_)
        {
            // Issue #199: Alt draws the ellipse inscribed in the box.
            live.kind = SpectralShape::Kind::Polygon;
            live.subtract = toolSubtract;
            live.pts = ellipsePoints (liveT0, liveT1, liveF0, liveF1);
            haveLive = liveT1 > liveT0 && liveF1 > liveF0;
        }
        else if (dragMode == DragMode::Marquee)
        {
            live.kind = SpectralShape::Kind::Rect;
            live.subtract = toolSubtract;
            live.t0 = liveT0;  live.t1 = liveT1;
            live.f0 = liveF0;  live.f1 = liveF1;
            haveLive = true;
        }
        else if ((dragMode == DragMode::Paint && !strokePts.empty ())
                 || dragMode == DragMode::LineDrag)
        {
            // The lasso is not here: it is not filled until it ends (issue
            // #199), drawLassoDrafts() draws its path.
            live.kind = SpectralShape::Kind::Stroke;
            live.subtract = toolSubtract;
            if (dragMode == DragMode::LineDrag)
                live.pts = straightLinePoints (lineAnchorT, lineAnchorF,
                                               lineEndT, lineEndF);
            else
                live.pts = strokePts;
            live.strokeTimeRadii = brushTimeRadii (live.pts);   // a round brush (issue #201)
            live.strokeRadiusHz = app.brushRadiusHz ();          // a size in Hz (PR #203)
            live.rasteriseStroke (app.brushRadiusPct ());   // grid needed for contains()
            haveLive = true;
        }
        else if (app.selMode == SpectralSelMode::Line && !lineDraft_.empty())
        {
            live = lineDraftShape (true);   // issue #179: the line being placed
            haveLive = live.kind == SpectralShape::Kind::Line;
        }
    }

    // Issue #199: a new selection that will replace this one hides it as
    // soon as it starts, not when it ends.
    const bool hideCommitted = hideCommittedShapes || (includeLivePreview && selectionGestureReplaces());
    const auto& shown = hideCommitted ? emptyShapes : committed;

    // Same blue family as the time selection; previews are brighter.
    // Window > Configuration (issue #234): the selection's colour and opacity.
    const auto& look = sc::look::get();
    const juce::Colour fillCol = haveLive ? look.selection.withAlpha (std::min (1.0f, look.selectionFill().getFloatAlpha() * 1.2f))
                                          : look.selectionFill();
    const juce::Colour edgeCol = haveLive ? look.selection.brighter (0.6f) : look.selectionEdge();
    drawSpectralShapes (g, shown, haveLive ? &live : nullptr, fillCol, edgeCol);
}

bool SpectralView::selectionGestureLive() const
{
    return dragMode == DragMode::Marquee || dragMode == DragMode::Lasso
           || dragMode == DragMode::Paint || dragMode == DragMode::LineDrag
           || dragMode == DragMode::LineEdit
           || (!lineDraft_.empty() && app.selMode == SpectralSelMode::Line)
           || (!polyDraft_.empty() && app.selMode == SpectralSelMode::Lasso);
}

bool SpectralView::selectionGestureReplaces() const
{
    switch (dragMode)
    {
        case DragMode::Marquee:
        case DragMode::Lasso:
        case DragMode::Paint:
        case DragMode::LineDrag:
            return toolReplace && !toolSubtract;
        default: break;
    }
    if (!lineDraft_.empty() && app.selMode == SpectralSelMode::Line)
        return lineReplace_ && !lineSubtract_;
    if (!polyDraft_.empty() && app.selMode == SpectralSelMode::Lasso)
        return polyReplace_ && !polySubtract_;
    return false;
}

void SpectralView::drawLassoDrafts (juce::Graphics& g)
{
    const bool freehand = dragMode == DragMode::Lasso && lassoPts.size() >= 2;
    const bool polygon = !polyDraft_.empty() && app.selMode == SpectralSelMode::Lasso;
    if (!freehand && !polygon) return;
    const auto rows = rowRects ();
    const int ri = freehand ? toolRow : polyRow_;
    if (ri < 0 || ri >= (int) rows.size()) return;
    const auto& row = rows[(size_t) ri];
    const int rh = std::max (1, row.getHeight());
    const juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (row.getIntersection (plotRect()));
    auto pointAt = [&] (double t, double f)
    {
        return juce::Point<float> ((float) timeToX (t), (float) (row.getY() + freqToY (f, rh)));
    };
    const juce::Colour edge = juce::Colour::fromRGB (140, 180, 255);

    if (freehand)
    {
        // The path drawn so far, open: no closing edge, no fill.
        juce::Path p;
        p.startNewSubPath (pointAt (lassoPts.front().first, lassoPts.front().second));
        for (size_t i = 1; i < lassoPts.size(); ++i)
            p.lineTo (pointAt (lassoPts[i].first, lassoPts[i].second));
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.strokePath (p, juce::PathStrokeType (3.0f));
        g.setColour (edge);
        g.strokePath (p, juce::PathStrokeType (1.2f));
        return;
    }

    // The polygon's corners, joined by edges straight in linear frequency
    // (drawn through points every few pixels, curved on a log axis), then
    // the edge to the mouse.
    auto corners = polyDraft_;
    const bool haveMouse = polyMouseX_ >= 0 && plotRect().contains (polyMouseX_, polyMouseY_);
    if (haveMouse)
    {
        const int yc = juce::jlimit (row.getY(), row.getBottom(), polyMouseY_);
        corners.emplace_back (xToTime ((double) polyMouseX_), yToFreq ((float) (yc - row.getY()), rh));
    }
    if (corners.size() >= 2)
    {
        juce::Path p;
        for (size_t i = 0; i + 1 < corners.size(); ++i)
        {
            const auto& a = corners[i];
            const auto& b = corners[i + 1];
            const auto pa = pointAt (a.first, a.second), pb = pointAt (b.first, b.second);
            const int steps = std::clamp ((int) (pa.getDistanceFrom (pb) / 4.0f), 1, 64);
            if (i == 0) p.startNewSubPath (pa);
            for (int k = 1; k <= steps; ++k)
            {
                const double u = (double) k / steps;
                p.lineTo (pointAt (a.first + (b.first - a.first) * u, a.second + (b.second - a.second) * u));
            }
        }
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.strokePath (p, juce::PathStrokeType (3.0f));
        g.setColour (edge);
        g.strokePath (p, juce::PathStrokeType (1.2f));
    }
    // The corners; the first one larger when a click there would close it.
    const auto first = pointAt (polyDraft_.front().first, polyDraft_.front().second);
    const bool closeHot = haveMouse && polyDraft_.size() >= 3
                          && first.getDistanceFrom ({ (float) polyMouseX_, (float) polyMouseY_ }) <= (float) kLineHandlePx;
    for (size_t i = 0; i < polyDraft_.size(); ++i)
    {
        const auto c = pointAt (polyDraft_[i].first, polyDraft_[i].second);
        const float r = (i == 0 && closeHot) ? 5.0f : 3.0f;
        g.setColour (juce::Colours::white);
        g.fillEllipse (c.x - r, c.y - r, 2.0f * r, 2.0f * r);
        g.setColour (juce::Colours::black);
        g.drawEllipse (c.x - r, c.y - r, 2.0f * r, 2.0f * r, 1.0f);
    }
}

// Markers and transcription segments (issue #154) - clipped to the plot so
// lines and titles never paint over the left frequency axis. While the
// waveform is stacked above (showMarkerTitles == false) only the vertical
// delimiter lines are drawn in the live view; the bracket line and titles
// live on the waveform instead. A lone spectrogram draws the full overlay,
// and so does an export, which never carries the waveform (#30); an export
// draws the markers only (File > Spectrogram > Save Markers), whatever the
// View menu shows.
void SpectralView::drawMarkersOverlay (juce::Graphics& g, bool withTitles, bool forExport)
{
    const auto items = forExport ? sc::ind::collect (markerList, nullptr)
                                 : sc::ind::forView (app, markerList);
    sc::ind::draw (g, items, plotRect(), [this] (double t) { return timeToX (t); },
                   { withTitles, withTitles });
}

// Model panel picking (issue #40). Fundamental: a level line at the mouse.
// Harmonics: the chosen orders as thin lines that follow the component's
// parameter across the view, the order nearest the mouse highlighted (it is
// what a click adds or removes) with a dot snapped onto it and its label.
void SpectralView::drawModelPickGuide (juce::Graphics& g)
{
    if (app.modelPick == Application::ModelPick::none) return;
    const FileDoc* d = app.doc();
    if (d == nullptr) return;
    const int ci = d->soundModel.indexOf (app.modelPickId);
    if (ci < 0) return;
    const auto& c = d->soundModel.components[(size_t) ci];
    const auto pr = plotRect();
    const bool inside = modelMouseX >= pr.getX() && modelMouseX < pr.getRight()
                     && modelMouseY >= pr.getY() && modelMouseY < pr.getBottom();
    g.saveState();
    g.reduceClipRegion (pr);
    g.setFont (12.0f);

    if (app.modelPick == Application::ModelPick::fundamental)
    {
        if (inside)
        {
            g.setColour (juce::Colour::fromRGB (255, 210, 60));
            g.drawHorizontalLine (modelMouseY, (float) pr.getX(), (float) pr.getRight());
            const double f = freqAtY (modelMouseY);
            g.drawText ("Fundamental " + juce::String (f, 1) + " Hz: click to set",
                        modelMouseX + 8, modelMouseY - 16, 220, 14, juce::Justification::centredLeft);
        }
        g.restoreState();
        return;
    }

    const auto param = app.modelParamFn (*d);
    const double fMax = getFreqMax();
    auto curve = [&] (double order, juce::Colour col, float thickness)
    {
        g.setColour (col);
        for (const auto& row : rowRects())
        {
            juce::Path path;
            bool started = false;
            for (int x = pr.getX(); x <= pr.getRight(); x += 3)
            {
                const double t = xToTime ((double) x);
                const double f = order * c.fundamentalAt (param (c.parameter, t, nullptr));
                if (! (f > 0.0) || f > fMax) { started = false; continue; }
                const float y = (float) (row.getY() + freqToY (f, row.getHeight()));
                if (! started) { path.startNewSubPath ((float) x, y); started = true; }
                else path.lineTo ((float) x, y);
            }
            g.strokePath (path, juce::PathStrokeType (thickness));
        }
    };
    for (const auto& l : c.lines)
        if (! l.isTrack()) curve (l.order, juce::Colour::fromRGBA (90, 220, 255, 170), 1.0f);

    if (inside)
    {
        const double t = xToTime ((double) modelMouseX);
        const int k = app.modelPickOrderAt (t, freqAtY (modelMouseY));
        if (k > 0)
        {
            const bool chosen = std::any_of (c.lines.begin(), c.lines.end(), [k] (const auto& l)
                                             { return ! l.isTrack() && std::abs (l.order - k) < 1e-9; });
            curve (k, juce::Colour::fromRGB (255, 210, 60), 2.0f);
            const double f = k * c.fundamentalAt (param (c.parameter, t, nullptr));
            for (const auto& row : rowRects())
            {
                const float y = (float) (row.getY() + freqToY (f, row.getHeight()));
                g.setColour (juce::Colour::fromRGB (255, 210, 60));
                g.fillEllipse ((float) modelMouseX - 4.0f, y - 4.0f, 8.0f, 8.0f);
                const juce::String text = "H" + juce::String (k) + "  " + juce::String (f, 1) + " Hz: click to "
                                        + (chosen ? "remove" : "add");
                const bool onLeft = modelMouseX + 230 > pr.getRight();
                g.drawText (text, onLeft ? modelMouseX - 230 : modelMouseX + 10, (int) y - 16, 220, 14,
                            onLeft ? juce::Justification::centredRight : juce::Justification::centredLeft);
            }
        }
    }
    g.restoreState();
}

void SpectralView::drawOverlays (juce::Graphics& g)
{
    const auto pr = plotRect();

    // Issue #171: the time segments of the Frequency Analysis curves shown
    // from this file, in their buttons' colours, under the time selection
    // (live view only; an export never carries them).
    sc::ind::drawStoredRanges (g, sc::ind::storedRangesForView (app), pr,
                               [this] (double t) { return timeToX (t); },
                               sc::look::get().storedRangeOpacity, sc::look::get().storedRangeEdgeAlpha());
    // View > Hide Selection (issue #265): the selection is not drawn, a new
    // one being drawn is (its gesture changes the selection, which shows it).
    const bool selectionHidden = app.isSelectionHidden();
    if (!selectionHidden)
        drawTimeSelectionOverlay (g);
    drawSpectralShapesOverlay (g, true, selectionHidden);
    drawMarkersOverlay (g, showMarkerTitles, false);
    // Issue #225: the Music Sheet's notes and bar lines, while its panel or
    // its track is shown.
    if (app.musicOverlayShown && app.musicOverlayShown())
        if (const FileDoc* d = app.doc())
            sc::music::draw::drawOverlay (g, d->musicSheet, pr, rowRects(),
                                          [this] (double t) { return (float) timeToX (t); },
                                          [this] (double f, const juce::Rectangle<int>& row)
                                          { return (float) row.getY() + freqToY (f, row.getHeight()); },
                                          getViewStart(), getViewEnd(), app.musicSelectedNote, app.musicSelectedBar,
                                          channels, app.musicExtraNotes);
    drawAutotuneLines (g);   // the #227 review
    drawModelPickGuide (g);
    drawLineBars (g);
    drawLassoDrafts (g);

    // Paintbrush: the pointer is the brush's hollow outline (issue #205);
    // a brush too large for a pointer has its outline drawn here, at the
    // brush's frequency in every channel row.
    if (app.selMode == SpectralSelMode::Paintbrush && !app.moveTool && !isPendingDraw()
        && probeX >= pr.getX() && probeX <= pr.getRight()
        && probeY >= pr.getY() && probeY <= pr.getBottom())
    {
        const auto at = brushOutline (probeX, probeY);
        const auto rows = rowRects ();
        const int ri = rowIndexAtY (probeY);
        if (!at.isEmpty() && ri >= 0 && ri < (int) rows.size()
            && !sc::cursors::outlineFits (at))   // the size alone counts
        {
            for (int i = 0; i < (int) rows.size(); ++i)
            {
                const juce::Graphics::ScopedSaveState save (g);
                if (!g.reduceClipRegion (rows[(size_t) i].getIntersection (pr))) continue;   // not over the axis (#252)
                auto p = at;
                p.applyTransform (juce::AffineTransform::translation (
                    0.0f, (float) (rows[(size_t) i].getY() - rows[(size_t) ri].getY())));
                g.setColour (juce::Colours::black.withAlpha (0.6f));
                g.strokePath (p, juce::PathStrokeType (2.8f));
                g.setColour (juce::Colours::white);
                g.strokePath (p, juce::PathStrokeType (1.1f));
            }
        }
    }

    // Harmonic markers (Spectral Controls panel): small white circles at the
    // harmonics of the frequency under the mouse - no lines. Half the size of
    // the orange selection-scaling reference circle (10 px -> 5 px). With
    // "Show harmonic numbers" on, a small white number sits next to each dot.
    if (app.settings.specHarmVisible && app.settings.specHarmMaxK >= 1
        && app.settings.specHarmN >= 1)
    {
        if (harmMouseX >= pr.getX() && harmMouseX < pr.getRight()
            && harmMouseY >= pr.getY() && harmMouseY < pr.getBottom())
        {
            const double fMouse = freqAtY (harmMouseY);
            const int N = std::max (1, app.settings.specHarmN);
            const double fFund = fMouse / (double) N;
            if (fFund > 0.0 && std::isfinite (fFund))
            {
                const int kHi = app.settings.specHarmMaxK;
                g.setColour (juce::Colours::white);
                for (int k = 1; k <= kHi; ++k)
                {
                    const double f = (double) k * fFund;
                    for (const auto& row : rowRects ())
                    {
                        const int y = freqToY (f, row.getHeight());
                        if (y < 0 || y >= row.getHeight()) continue;
                        g.fillEllipse ((float) harmMouseX - 2.5f,
                                      (float) row.getY() + y - 2.5f, 5.0f, 5.0f);
                        if (app.settings.specHarmNumbers)
                        {
                            // Small number next to the dot; flip to the left side
                            // when the cursor is close to the right edge.
                            g.setFont (12.0f);
                            const bool onLeft = harmMouseX + 38 > pr.getRight();
                            if (onLeft)
                                g.drawText (juce::String (k), harmMouseX - 36,
                                            row.getY() + y - 7, 29, 14,
                                            juce::Justification::centredRight);
                            else
                                g.drawText (juce::String (k), harmMouseX + 7,
                                            row.getY() + y - 7, 29, 14,
                                            juce::Justification::centredLeft);
                        }
                    }
                }
            }
        }
    }

    // Clone & Multiply picking markers: the reference point (orange) and each
    // clicked target (cyan), drawn on every channel row.
    if (app.isClonePicking ())
    {
        const auto& pts = app.clonePickPoints ();
        for (size_t i = 0; i < pts.size(); ++i)
        {
            const double t = pts[i].first, f = pts[i].second;
            if (t < viewStart || t > viewEnd) continue;
            const int x = timeToX (t);
            g.setColour (i == 0 ? juce::Colours::orange : juce::Colours::cyan);
            for (const auto& row : rowRects ())
            {
                const int y = freqToY (f, row.getHeight());
                if (y < 0 || y >= row.getHeight()) continue;
                g.drawEllipse ((float) x - 5.0f, (float) row.getY() + y - 5.0f,
                              10.0f, 10.0f, 1.5f);
            }
        }
    }

    // Armed scale calibration: the placed reference point, drawn with the
    // same round orange indicator as Clone & Multiply picking. It stays on
    // screen while MainWindow prompts for its value and is cleared after.
    if (app.haveRefClickPt)
    {
        const double t = app.refClickT, f = app.refClickF;
        if (t >= viewStart && t <= viewEnd)
        {
            const int x = timeToX (t);
            g.setColour (juce::Colours::orange);
            for (const auto& row : rowRects ())
            {
                const int y = freqToY (f, row.getHeight());
                if (y < 0 || y >= row.getHeight()) continue;
                g.drawEllipse ((float) x - 5.0f, (float) row.getY() + y - 5.0f,
                              10.0f, 10.0f, 1.5f);
            }
        }
    }

    // Move/Scale selection gesture: the reference point, drawn with the same
    // round orange indicator as Clone & Multiply picking.
    if (app.haveSelGestureRef ())
    {
        const double t = app.selGestureRefT(), f = app.selGestureRefF();
        if (t >= viewStart && t <= viewEnd)
        {
            const int x = timeToX (t);
            g.setColour (juce::Colours::orange);
            for (const auto& row : rowRects ())
            {
                const int y = freqToY (f, row.getHeight());
                if (y < 0 || y >= row.getHeight()) continue;
                g.drawEllipse ((float) x - 5.0f, (float) row.getY() + y - 5.0f,
                              10.0f, 10.0f, 1.5f);
            }
        }
    }

    // Tables alignment (issue #155): the points already clicked here, with
    // the same round orange indicator.
    if (onAlignClick)
        for (const auto& [t, f] : alignMarks)
        {
            if (t < viewStart || t > viewEnd) continue;
            const int x = timeToX (t);
            g.setColour (juce::Colours::orange);
            for (const auto& row : rowRects ())
            {
                const int y = freqToY (f, row.getHeight());
                if (y < 0 || y >= row.getHeight()) continue;
                g.drawEllipse ((float) x - 5.0f, (float) row.getY() + y - 5.0f, 10.0f, 10.0f, 1.5f);
            }
        }

    // Playhead: a plain red line spanning the plot and continuing into this
    // view's own time ruler strip when one is shown.
    const double px = timeToX (playhead);
    if (px >= pr.getX() && px <= pr.getRight())
    {
        g.setColour (sc::look::get().playhead);
        const float yTop = (showOwnTimeRuler && !rulerAtBottom()) ? 0.0f : (float) pr.getY();
        const float yBot = (showOwnTimeRuler && rulerAtBottom()) ? (float) getLocalBounds().getHeight()
                                                                 : (float) pr.getBottom();
        g.drawVerticalLine ((int) px, yTop, yBot);
    }
}

// ------------------------------------------------- drawings (Drawing panel)

void SpectralView::startPendingDraw (DrawingItem::Kind k)
{
    havePendingDraw_ = true;
    pendingDrawChoice_ = app.toolChoices;   // until another tool is chosen (#202)
    pendingDraw_ = k;
    drawingNew_ = false;
    freePts_.clear ();
    repaint();   // the status-bar hint comes from MainWindow's mode text
}

void SpectralView::cancelPendingDraw()
{
    if (!havePendingDraw_ && !drawingNew_) return;
    havePendingDraw_ = false;
    drawingNew_ = false;
    freePts_.clear ();
    repaint();
}

// ------------------------------------- text typed on the spectrogram (#202)

bool SpectralView::beginTextEdit (int item, double t, double f, juce::Point<int> at)
{
    endTextEdit (true);   // one at a time: an open one is kept
    const FileDoc* d = app.doc();
    if (d == nullptr) return false;

    DrawingItem it;
    if (item >= 0)
    {
        if (item >= (int) d->drawings.size() || d->drawings[(size_t) item].kind != DrawingItem::Kind::Text)
            return false;
        it = d->drawings[(size_t) item];
    }
    else
    {
        it.kind       = DrawingItem::Kind::Text;
        it.t0 = it.t1 = t;
        it.f0 = it.f1 = f;
        it.colourARGB = app.settings.drawColourARGB;
        it.widthPx    = app.settings.drawWidth;
        it.textSize   = app.settings.drawTextSize;
    }

    const auto rows = rowRects();
    textEditRow_ = 0;
    for (size_t r = 0; r < rows.size(); ++r)
        if (at.y >= rows[r].getY() && at.y < rows[r].getBottom())
            textEditRow_ = (int) r;

    if (textEdit_ == nullptr)
    {
        auto ed = std::make_unique<InPlaceTextEditor>();
        // Multi-line (Shift+Enter, sc::ui::LineBreakEditor); Enter alone
        // ends the typing (onReturnKey).
        ed->setScrollbarsShown (false);
        ed->setIndents (kTextEditIndent, 0);
        ed->setBorder ({});
        ed->setSelectAllWhenFocused (false);
        ed->setOpaque (false);
        // Transparent: the view draws the text, with its halo, where it will
        // stay; the editor shows only the caret and the selected characters.
        for (const int id : { (int) juce::TextEditor::backgroundColourId, (int) juce::TextEditor::outlineColourId,
                              (int) juce::TextEditor::focusedOutlineColourId, (int) juce::TextEditor::shadowColourId,
                              (int) juce::TextEditor::textColourId, (int) juce::TextEditor::highlightedTextColourId })
            ed->setColour (id, juce::Colours::transparentBlack);
        ed->setColour (juce::TextEditor::highlightColourId, juce::Colours::white.withAlpha (0.35f));
        ed->setTitle ("Drawing text");
        ed->onInserted   = [this] { placeTextEdit(); repaint(); };
        ed->onTextChange = [this] { placeTextEdit(); repaint(); };
        ed->onReturnKey  = [this] { endTextEdit (true); };
        ed->onEscapeKey  = [this] { endTextEdit (false); };
        // Focus gone elsewhere (another panel, another application) keeps the
        // text. The message comes posted: by then a click on the spectrogram
        // may have ended this text and opened the next one, which has it.
        ed->onFocusLost  = [this]
        {
            if (textEditActive_ && textEdit_ != nullptr && !textEdit_->hasKeyboardFocus (true))
                endTextEdit (true);
        };
        textEdit_ = std::move (ed);
        addChildComponent (*textEdit_);
    }

    textEditActive_ = true;
    textEditItem_   = item;
    textEditOrig_   = it;
    textEditDocId_  = d->id;

    const juce::Font font { juce::FontOptions (it.textSize) };
    textEdit_->setColour (juce::CaretComponent::caretColourId, it.colour().withAlpha (1.0f));
    textEdit_->setFont (font);
    textEdit_->setText (it.text, false);
    textEdit_->applyFontToAllText (font);
    placeTextEdit();
    textEdit_->setVisible (true);
    // The caret: at the end of a new text, at the clicked character of an
    // existing one.
    int caret = textEdit_->getTotalNumChars();
    if (item >= 0)
        caret = juce::jlimit (0, textEdit_->getTotalNumChars(),
                              textEdit_->getTextIndexAt (at - textEdit_->getPosition()));
    textEdit_->setCaretPosition (caret);
    if (textEdit_->isShowing())   // a view off screen (tests, exports) has no focus to give
        textEdit_->grabKeyboardFocus();
    repaint();
    return true;
}

bool SpectralView::endTextEdit (bool commit)
{
    if (!textEditActive_) return false;
    textEditActive_ = false;   // first: hiding the editor moves the focus, which calls back here

    // One kind of line break, none at either end.
    const juce::String typed = textEdit_ != nullptr
        ? textEdit_->getText().replace ("\r\n", "\n").replaceCharacter ('\r', '\n').trim()
        : juce::String();
    if (textEdit_ != nullptr)
    {
        if (textEdit_->hasKeyboardFocus (true) && isShowing())
            grabKeyboardFocus();   // the keys go to the view again (arrows, tools)
        textEdit_->setVisible (false);
    }

    FileDoc* d = app.doc();
    if (commit && d != nullptr && d->id == textEditDocId_)
    {
        // The box's far corner, for fitting the text into view: worked out
        // from the anchor in the row it was typed in.
        double t1 = textEditOrig_.t0, f1 = textEditOrig_.f0;
        const auto rows = rowRects();
        if (!rows.empty())
        {
            const auto& rr = rows[(size_t) std::clamp (textEditRow_, 0, (int) rows.size() - 1)];
            estimateTextExtent ((int) timeToX (textEditOrig_.t0),
                                rr.getY() + (int) freqToY (textEditOrig_.f0, rr.getHeight()),
                                typed, textEditOrig_.textSize, t1, f1);
        }
        if (textEditItem_ < 0)
        {
            if (typed.isNotEmpty())
            {
                DrawingItem it = textEditOrig_;
                it.text = typed;
                it.t1 = std::max (it.t0, t1);
                it.f1 = std::max (it.f0, f1);
                app.addDrawing (it);
            }
        }
        else if (const int i = textEditTarget(); i >= 0)
            app.setDrawingText (i, typed, t1, f1);
    }
    textEditItem_ = -1;
    textEditDocId_ = -1;
    repaint();
    return true;
}

int SpectralView::textEditTarget() const
{
    const FileDoc* d = app.doc();
    if (textEditItem_ < 0 || d == nullptr || d->id != textEditDocId_) return -1;
    auto same = [this] (const DrawingItem& it)
    {
        return it.kind == DrawingItem::Kind::Text && it.t0 == textEditOrig_.t0 && it.f0 == textEditOrig_.f0
               && it.text == textEditOrig_.text;
    };
    if (textEditItem_ < (int) d->drawings.size() && same (d->drawings[(size_t) textEditItem_]))
        return textEditItem_;
    for (size_t i = 0; i < d->drawings.size(); ++i)   // the list changed meanwhile
        if (same (d->drawings[i]))
            return (int) i;
    return -1;
}

void SpectralView::placeTextEdit()
{
    if (!textEditActive_ || textEdit_ == nullptr) return;
    const FileDoc* d = app.doc();
    if (d == nullptr || d->id != textEditDocId_)
    {
        // Another document is shown: what was typed is dropped (later, not
        // from inside paint).
        juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<SpectralView> (this)]
                                         { if (sp != nullptr) sp->endTextEdit (false); });
        return;
    }
    const auto rows = rowRects();
    if (rows.empty()) return;
    const auto& rr = rows[(size_t) std::clamp (textEditRow_, 0, (int) rows.size() - 1)];
    const float ts = textEditOrig_.textSize;
    const juce::Font font { juce::FontOptions (ts) };
    const auto lines = textLines (textEdit_->getText());
    float textW = 0.0f;
    for (const auto& l : lines)
        textW = std::max (textW, juce::GlyphArrangement::getStringWidth (font, l));
    // Where drawDrawings writes the text: from the anchor's x, its first line
    // centred in a box from (int) ts above the anchor, (int) (2.5 ts) tall,
    // the next ones a line step lower each. The editor's first line is at its
    // top (no top indent): the caret sits on the text.
    const float ay = (float) rr.getY() + freqToY (textEditOrig_.f0, rr.getHeight());
    const float centreY = (float) ((int) ay - (int) ts) + 0.5f * (float) (int) (ts * 2.5f);
    const float lineH = font.getHeight();
    // Wider than the text and a line taller: a typed character or a new line
    // (Shift+Enter) never makes it scroll before it grows.
    const int w = kTextEditIndent + (int) std::ceil (textW) + std::max (24, (int) (2.0f * ts));
    const int h = (int) std::ceil ((float) (lines.size() + 1) * lineH) + 2;
    const juce::Rectangle<int> b ((int) timeToX (textEditOrig_.t0) - kTextEditIndent,
                                  juce::roundToInt (centreY - 0.5f * lineH), w, h);
    if (textEdit_->getBounds() != b)
        textEdit_->setBounds (b);
}

void SpectralView::estimateTextExtent (int px, int py, const juce::String& text,
                                       float textSizePx, double& outT1,
                                       double& outF1) const
{
    auto rows = rowRects ();
    if (rows.empty()) { outT1 = 0.0; outF1 = 0.0; return; }

    // The channel row containing the anchor pixel position.
    juce::Rectangle<int> rr = rows.front();
    for (const auto& r2 : rows)
        if (r2.contains (px, py)) { rr = r2; break; }

    const double dtPerPx  = std::abs (xToTime (rr.getX () + 1) - xToTime (rr.getX ()));
    const float dfPerPx   = std::abs (yToFreq (1.0f, rr.getHeight ())
                                     - yToFreq (0.0f, rr.getHeight ()));

    // Rough glyph metrics: ~55% of the font size per character (of the
    // longest line), 120% line height.
    int longest = 0;
    for (const auto& l : textLines (text))
        longest = std::max (longest, l.length ());
    const double wPx = (text.isEmpty () ? 4 : longest) * 0.55 * textSizePx;
    const double hPx = textSizePx * 1.2;

    outT1 = xToTime ((double) px + wPx);
    // The text body sits ABOVE its baseline anchor pixel.
    outF1 = yToFreq ((float) std::max (0, py - rr.getY () - (int) hPx),
                     rr.getHeight());
}

// Channel labels on the left of each track: "L"/"R" for stereo files,
// channel numbers otherwise. Shown even when a single channel is visible so
// the axis always says which track it is.
void SpectralView::drawChannelLabels (juce::Graphics& g, bool showMuteState)
{
    const auto rows = rowRects ();
    g.setFont (13.0f);   // the same size the waveform uses: both say which track
    for (size_t r = 0; r < rows.size() && r < channels.size(); ++r)
    {
        const int ch = channels[r];
        const auto& rr = rows[r];
        const bool muted = showMuteState && app.audioEngine().isChannelMuted (ch);
        g.setColour (muted ? juce::Colour::fromRGB (255, 80, 80)
                           : juce::Colour::fromRGB (215, 215, 220));
        // Centred in a slightly wider box: never clipped by a metrics difference.
        g.drawText (channelLabel (ch), channelLabelBounds (ch, rr.getY() + rr.getHeight() / 2).expanded (4, 0),
                    juce::Justification::centred, false);
    }
}

juce::String SpectralView::channelLabel (int ch) const
{
    if (stereoPan_ && channels.size () == 1 && app.audioEngine().numChannels() == 2)
        return "LR";   // the stereo pan row stands for both channels (#97)
    return app.channelName (ch);   // per track in a session (L, R, L, R)
}

juce::Rectangle<int> SpectralView::channelLabelBounds (int ch, int centreY) const
{
    const juce::Font f (juce::FontOptions (13.0f));   // the label's g.setFont (13.0f)
    const int textW = (int) std::ceil (juce::GlyphArrangement::getStringWidth (f, channelLabel (ch)));
    // At the OUTER edge of the axis area: left of the frequency units when the
    // axis is on the left, right of them when it is on the right. The axis
    // keeps sc::axes::channelGutter() px there for exactly this.
    const int x = axisOnRight() ? layoutWidth() - 2 - textW : 2;
    return { x, centreY - 10, textW, 20 };
}

juce::String SpectralView::getTooltip()
{
    if (app.audioEngine().isFileLoaded() && channelAtLabel (getMouseXYRelative()) >= 0)
        return "Click to mute or unmute this channel; Ctrl+click (Cmd+click on macOS) solos it.";
    return juce::SettableTooltipClient::getTooltip();
}

int SpectralView::channelAtLabel (juce::Point<int> p) const
{
    // Only inside the axis strip: the widened target must never take clicks
    // from the plot next to it.
    if (!app.audioEngine().isFileLoaded() || !onAxisX (p.x)) return -1;
    const auto rows = rowRects ();
    for (size_t r = 0; r < rows.size() && r < channels.size(); ++r)
    {
        const auto& rr = rows[r];
        const auto text = channelLabelBounds (channels[r], rr.getY() + rr.getHeight() / 2);
        // A comfortable target around the small text.
        if (text.withSizeKeepingCentre (std::max (text.getWidth() + 8, 18), 18).contains (p))
            return channels[r];
    }
    return -1;
}

void SpectralView::drawDrawings (juce::Graphics& g, bool includeLivePreview)
{
    auto* d = app.doc ();
    if (d == nullptr && !(drawingNew_ && includeLivePreview)) return;

    // Committed items from the active doc plus the live in-progress preview.
    std::vector<DrawingItem> items;
    if (d != nullptr) items = d->drawings;   // copy: cheap, and paint-safe

    DrawingItem live;
    bool haveLive = false;
    if (drawingNew_ && includeLivePreview)
    {
        const double tEnd = xToTime ((double) drawEndX_);
        const double fEnd = freqAtY (drawEndY_);
        live.kind = pendingDraw_;
        // Preview with the same ink colour / line width the committed item
        // will get, so what you drag is what you place.
        live.colourARGB = app.settings.drawColourARGB;
        live.widthPx    = app.settings.drawWidth;
        if (pendingDraw_ == DrawingItem::Kind::Freehand)
            live.points = freePts_;
        else
        {
            std::pair<double, double> p0 { drawStartT_, drawStartF_ };
            std::pair<double, double> p1 { tEnd, fEnd };
            if (pendingDraw_ == DrawingItem::Kind::Arrow) std::swap (p0, p1);   // the tip follows the mouse (#202)
            live.points.push_back (p0);
            live.points.push_back (p1);
        }
        live.normaliseBounds ();   // rectangles and ovals draw from their box
        haveLive = true;
    }

    // A text being typed in place (the #202 review): drawn as it will
    // stay, from the editor's content; the drawing it edits is not drawn.
    DrawingItem liveText;
    bool haveLiveText = false;
    if (includeLivePreview && textEditActive_ && textEdit_ != nullptr && d != nullptr && d->id == textEditDocId_)
    {
        liveText = textEditOrig_;
        liveText.text = textEdit_->getText();
        liveText.hidden = false;
        if (const int i = textEditTarget(); i >= 0 && i < (int) items.size ())
            items[(size_t) i].hidden = true;
        haveLiveText = true;
    }

    const auto rows = rowRects ();
    if (rows.empty()) return;

    // Draw every item on every visible channel row, like the spectral
    // selection shapes: geometry is in data coordinates so it stays anchored.
    // A drawing being moved or resized is drawn where it goes.
    if (includeLivePreview && drawEdit_ != DrawEdit::none)
        for (size_t k = 0; k < drawEditItems_.size () && k < drawEditLive_.size (); ++k)
            if (drawEditItems_[k] >= 0 && drawEditItems_[k] < (int) items.size ())
                items[(size_t) drawEditItems_[k]] = drawEditLive_[k];

    for (const auto& rr : rows)
    {
        const juce::Graphics::ScopedSaveState save (g);
        // The row inside the plot only: a drawing never spills over the
        // frequency axis or the time ruler.
        g.reduceClipRegion (rr.getIntersection (plotRect ()));

        auto drawOne = [&] (const DrawingItem& it, bool preview)
        {
            // Every ink pass is preceded by a dark halo so the default bright
            // colours stay readable over any part of the colour map (the classic
            // map's yellow end would otherwise swallow thin green lines).
            const float alphaScale = preview ? 0.6f : 1.0f;
        const juce::Colour ink  = it.colour().withAlpha (alphaScale);
        const juce::Colour halo = juce::Colours::black.withAlpha (0.55f * alphaScale);

            switch (it.kind)
            {
                case DrawingItem::Kind::Text:
                {
                    g.setFont (it.textSize);
                    const float x = timeToX (it.t0);
                    const float y = rr.getY () + freqToY (it.f0, rr.getHeight());
                    const juce::String txt = it.text.isEmpty () ? juce::String ("(text)") : it.text;
                    // One line after another (Shift+Enter while typing), a
                    // line step apart; the first one where a single line goes.
                    const auto lines = textLines (txt);
                    const float step = textLineStep (it.textSize);
                    const int off = std::max (1, (int) (it.textSize / 12.0f));
                    static const int offs[3] = { -1, 0, 1 };
                    for (int li = 0; li < lines.size (); ++li)
                    {
                        if (lines[li].isEmpty ()) continue;
                        const int top = (int) y - (int) it.textSize + juce::roundToInt ((float) li * step);
                        // Halo: the same text in dark ink at 8 small offsets.
                        g.setColour (halo);
                        for (int oi = 0; oi < 3; ++oi)
                            for (int oj = 0; oj < 3; ++oj)
                                if (offs[oi] != 0 || offs[oj] != 0)
                                    g.drawText (lines[li], (int) x + offs[oi] * off, top + offs[oj] * off,
                                                4096, (int) (it.textSize * 2.5f),
                                                juce::Justification::centredLeft);
                        g.setColour (ink);
                        g.drawText (lines[li], (int) x, top, 4096, (int) (it.textSize * 2.5f),
                                    juce::Justification::centredLeft);
                    }
                    break;
                }
                case DrawingItem::Kind::Arrow:
                {
                    if (it.points.size () < 2) break;
                    // The tip is the first point: where the mouse was released
                    // (issue #202). Arrows drawn before #202 kept the drag's
                    // start there, so they still point where they did.
                    const float x0 = timeToX (it.points[0].first);
                    const float y0 = rr.getY () + freqToY (it.points[0].second, rr.getHeight());
                    const float x1 = timeToX (it.points[1].first);
                    const float y1 = rr.getY () + freqToY (it.points[1].second, rr.getHeight());
                    // Arrowhead: two short lines at ~26 degrees off the shaft.
                    const double headLen = 8.0 + 3.0 * it.widthPx;
                    const auto barbs = arrowHeadBarbs (x0, y0, x1, y1, headLen);
                    auto drawArrow = [&] (float w)
                    {
                        g.drawLine (x1, y1, x0, y0, w);
                        for (int i = 0; i < 2; ++i)
                            g.drawLine (x0, y0, barbs[i].first, barbs[i].second, w);
                    };
                    g.setColour (halo);  drawArrow (it.widthPx + 3.0f);
                    g.setColour (ink);   drawArrow (it.widthPx);
                    break;
                }
                case DrawingItem::Kind::Rectangle:
                {
                    // Outline only: the inside stays empty.
                    const float x0 = timeToX (it.t0);
                    const float x1 = timeToX (it.t1);
                    const float yTop = rr.getY () + freqToY (it.f1, rr.getHeight());
                    const float yBot = rr.getY () + freqToY (it.f0, rr.getHeight());
                    const juce::Rectangle<float> box (x0, std::min (yTop, yBot),
                                                     std::max (1.0f, x1 - x0),
                                                     std::max (1.0f, std::abs (yBot - yTop)));
                    g.setColour (halo);  g.drawRect (box, it.widthPx + 3.0f);
                    g.setColour (ink);   g.drawRect (box, it.widthPx);
                    break;
                }
                case DrawingItem::Kind::Ellipse:
                {
                    // Oval / circle inscribed in its box, outline only.
                    const float x0 = timeToX (it.t0);
                    const float x1 = timeToX (it.t1);
                    const float yTop = rr.getY () + freqToY (it.f1, rr.getHeight());
                    const float yBot = rr.getY () + freqToY (it.f0, rr.getHeight());
                    const juce::Rectangle<float> box (std::min (x0, x1), std::min (yTop, yBot),
                                                     std::max (1.0f, std::abs (x1 - x0)),
                                                     std::max (1.0f, std::abs (yBot - yTop)));
                    g.setColour (halo);  g.drawEllipse (box, it.widthPx + 3.0f);
                    g.setColour (ink);   g.drawEllipse (box, it.widthPx);
                    break;
                }
                case DrawingItem::Kind::Freehand:
                {
                    juce::Path p;
                    for (size_t i = 0; i < it.points.size (); ++i)
                    {
                        const float x = timeToX (it.points[i].first);
                        const float y = rr.getY () + freqToY (it.points[i].second, rr.getHeight());
                        if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
                    }
                    auto strokeIt = [&] (float w)
                    {
                        juce::PathStrokeType st (w);
                        st.setJointStyle (juce::PathStrokeType::curved);
                        g.strokePath (p, st);
                    };
                    g.setColour (halo);  strokeIt (it.widthPx + 3.0f);
                    g.setColour (ink);   strokeIt (it.widthPx);
                    break;
                }
            }
        };

        // Committed items respect the master switch and each item's own
        // visibility toggle; the live preview always draws so a new item can
        // be placed even while everything else is hidden.
        for (const auto& it : items)
            if (app.showAllDrawings && !it.hidden)
                drawOne (it, false);
        if (haveLive)
            drawOne (live, true);
        if (haveLiveText)
        {
            if (liveText.text.isNotEmpty ())
                drawOne (liveText, false);
            // A thin frame around it in the row it is typed in, so an empty
            // text still shows where it goes.
            if (&rr == &rows[(size_t) std::clamp (textEditRow_, 0, (int) rows.size () - 1)])
            {
                const auto frame = textScreenBox ((float) timeToX (liveText.t0),
                                                  (float) rr.getY () + freqToY (liveText.f0, rr.getHeight ()),
                                                  liveText.text, liveText.textSize, liveText.textSize)
                                       .expanded (3.0f, 1.0f);
                const float dashes[] = { 3.0f, 3.0f };
                g.setColour (juce::Colours::white.withAlpha (0.6f));
                g.drawDashedLine ({ frame.getTopLeft (), frame.getTopRight () }, dashes, 2);
                g.drawDashedLine ({ frame.getTopRight (), frame.getBottomRight () }, dashes, 2);
                g.drawDashedLine ({ frame.getBottomRight (), frame.getBottomLeft () }, dashes, 2);
                g.drawDashedLine ({ frame.getBottomLeft (), frame.getTopLeft () }, dashes, 2);
            }
        }

        // The selected drawings (live view only): their box, and with the
        // Move tool its four corner handles - drag a handle to resize,
        // inside to move. The selection tools show the box only.
        if (includeLivePreview && app.showAllDrawings && !app.selectedDrawings.empty () && !haveLiveText)
        {
            const auto box = selectionScreenBox (rr);
            if (!box.isEmpty ())
            {
                const float dashes[] = { 4.0f, 3.0f };
                g.setColour (juce::Colours::white.withAlpha (0.8f));
                g.drawDashedLine ({ box.getTopLeft (), box.getTopRight () }, dashes, 2);
                g.drawDashedLine ({ box.getTopRight (), box.getBottomRight () }, dashes, 2);
                g.drawDashedLine ({ box.getBottomRight (), box.getBottomLeft () }, dashes, 2);
                g.drawDashedLine ({ box.getBottomLeft (), box.getTopLeft () }, dashes, 2);
                for (const auto c : { box.getTopLeft (), box.getTopRight (), box.getBottomRight (), box.getBottomLeft () })
                {
                    if (!app.moveTool) break;
                    const auto h = juce::Rectangle<float> (7.0f, 7.0f).withCentre (c);
                    g.setColour (juce::Colours::white);
                    g.fillRect (h);
                    g.setColour (juce::Colours::black);
                    g.drawRect (h, 1.0f);
                }
            }
        }
    }
}

juce::Rectangle<int> SpectralView::rowAt (int y) const
{
    for (const auto& r : rowRects ())
        if (y >= r.getY () && y < r.getBottom ())
            return r;
    return {};
}

juce::Rectangle<float> SpectralView::drawingScreenBox (const DrawingItem& it, const juce::Rectangle<int>& row) const
{
    auto X = [this] (double t) { return (float) timeToX (t); };
    auto Y = [this, &row] (double f) { return (float) row.getY () + (float) freqToY (f, row.getHeight ()); };
    if (it.kind == DrawingItem::Kind::Text)
    {
        // As drawn: left-aligned from the anchor, centred a quarter of the
        // size below it, its other lines below.
        return textScreenBox (X (it.t0), Y (it.f0), it.text.isEmpty () ? juce::String ("(text)") : it.text,
                              it.textSize, 4.0f);
    }
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    auto add = [&] (double t, double f)
    {
        const float x = X (t), y = Y (f);
        x0 = std::min (x0, x); x1 = std::max (x1, x);
        y0 = std::min (y0, y); y1 = std::max (y1, y);
    };
    if (!it.points.empty ())
        for (const auto& p : it.points) add (p.first, p.second);
    else
    {
        add (it.t0, it.f0);
        add (it.t1, it.f1);
    }
    return juce::Rectangle<float>::leftTopRightBottom (x0, y0, std::max (x1, x0 + 1.0f), std::max (y1, y0 + 1.0f));
}

juce::Rectangle<float> SpectralView::selectionScreenBox (const juce::Rectangle<int>& row) const
{
    const FileDoc* d = app.doc ();
    if (d == nullptr) return {};
    juce::Rectangle<float> box;
    for (int i : app.selectedDrawings)
    {
        if (i < 0 || i >= (int) d->drawings.size ()) continue;
        const DrawingItem* it = &d->drawings[(size_t) i];
        for (size_t k = 0; k < drawEditItems_.size () && k < drawEditLive_.size (); ++k)
            if (drawEdit_ != DrawEdit::none && drawEditItems_[k] == i) it = &drawEditLive_[k];
        const auto b = drawingScreenBox (*it, row);
        box = box.isEmpty () ? b : box.getUnion (b);
    }
    return box;
}

namespace
{
    float distToSegment (juce::Point<float> p, juce::Point<float> a, juce::Point<float> b)
    {
        const auto ab = b - a;
        const float len2 = ab.x * ab.x + ab.y * ab.y;
        const float t = len2 > 0.0f ? std::clamp (((p - a).x * ab.x + (p - a).y * ab.y) / len2, 0.0f, 1.0f) : 0.0f;
        return p.getDistanceFrom (a + ab * t);
    }
}

int SpectralView::drawingHit (juce::Point<int> pi, const juce::Rectangle<int>& row) const
{
    const FileDoc* d = app.doc ();
    if (d == nullptr || !app.showAllDrawings || row.isEmpty ()) return -1;
    const auto p = pi.toFloat ();
    auto X = [this] (double t) { return (float) timeToX (t); };
    auto Y = [this, &row] (double f) { return (float) row.getY () + (float) freqToY (f, row.getHeight ()); };
    for (int i = (int) d->drawings.size () - 1; i >= 0; --i)   // the top-most first
    {
        const auto& it = d->drawings[(size_t) i];
        if (it.hidden) continue;
        const float tol = 5.0f + it.widthPx * 0.5f;
        const auto box = drawingScreenBox (it, row);
        switch (it.kind)
        {
            case DrawingItem::Kind::Text:
                if (box.contains (p)) return i;
                break;
            case DrawingItem::Kind::Rectangle:
                if (box.expanded (tol).contains (p) && ! box.reduced (tol).contains (p)) return i;
                break;
            case DrawingItem::Kind::Ellipse:
            {
                const float rx = box.getWidth () * 0.5f, ry = box.getHeight () * 0.5f;
                if (rx < 1.0f || ry < 1.0f) { if (box.expanded (tol).contains (p)) return i; break; }
                const float nx = (p.x - box.getCentreX ()) / rx, ny = (p.y - box.getCentreY ()) / ry;
                if (std::abs (std::sqrt (nx * nx + ny * ny) - 1.0f) * std::min (rx, ry) <= tol) return i;
                break;
            }
            default:   // Arrow, Freehand: along the stroke
                for (size_t k = 1; k < it.points.size (); ++k)
                {
                    const juce::Point<float> a (X (it.points[k - 1].first), Y (it.points[k - 1].second));
                    const juce::Point<float> b (X (it.points[k].first), Y (it.points[k].second));
                    if (distToSegment (p, a, b) <= tol) return i;
                }
                break;
        }
    }
    return -1;
}

int SpectralView::drawingHandleAt (juce::Point<int> p, const juce::Rectangle<int>& row) const
{
    if (!app.moveTool || app.selectedDrawings.empty () || row.isEmpty ()) return -1;   // handles: Move tool only
    const auto box = selectionScreenBox (row);
    if (box.isEmpty ()) return -1;
    const juce::Point<float> corners[4] { box.getTopLeft (), box.getTopRight (), box.getBottomRight (), box.getBottomLeft () };
    for (int k = 0; k < 4; ++k)
        if (juce::Rectangle<float> (11.0f, 11.0f).withCentre (corners[k]).contains (p.toFloat ()))
            return k;
    return -1;
}

void SpectralView::beginDrawingEdit (DrawEdit mode, int handle, juce::Rectangle<int> row, juce::Point<int> p)
{
    const FileDoc* d = app.doc ();
    if (d == nullptr) return;
    drawEditItems_.clear ();
    drawEditOrig_.clear ();
    for (int i : app.selectedDrawings)
        if (i >= 0 && i < (int) d->drawings.size ())
        {
            drawEditItems_.push_back (i);
            drawEditOrig_.push_back (d->drawings[(size_t) i]);
        }
    if (drawEditItems_.empty ()) return;
    drawEditLive_ = drawEditOrig_;
    drawEdit_ = mode;
    drawEditHandle_ = handle;
    drawEditRow_ = row;
    drawEditGrab_ = p;
    drawEditMoved_ = false;
    drawEditBox_ = {};
    for (const auto& it : drawEditOrig_)
    {
        const auto b = drawingScreenBox (it, row);
        drawEditBox_ = drawEditBox_.isEmpty () ? b : drawEditBox_.getUnion (b);
    }
    repaint ();
}

std::vector<DrawingItem> SpectralView::transformedDrawings (juce::Point<int> pi) const
{
    const auto& row = drawEditRow_;
    const auto p = pi.toFloat ();
    const double dur = app.audioEngine ().duration ();
    const double nyq = app.audioEngine ().sampleRate () * 0.5;
    // The spectrogram's own edges in this row's pixels: the file's duration,
    // 0 (1 Hz on a log axis) to Nyquist. Nothing goes past them.
    const float L = (float) timeToX (0.0), R = (float) timeToX (dur);
    const float T = (float) row.getY () + (float) freqToY (nyq, row.getHeight ());
    const float B = (float) row.getY () + (float) freqToY (settings_.freqScale() == FreqScale::Log ? 1.0 : 0.0, row.getHeight ());
    const auto box = drawEditBox_;

    std::function<juce::Point<float> (juce::Point<float>)> map;
    float sizeScale = 1.0f;
    if (drawEdit_ == DrawEdit::move)
    {
        float dx = p.x - (float) drawEditGrab_.x, dy = p.y - (float) drawEditGrab_.y;
        dx = std::max (L - box.getX (), std::min (dx, R - box.getRight ()));
        dy = std::max (T - box.getY (), std::min (dy, B - box.getBottom ()));
        map = [dx, dy] (juce::Point<float> q) { return q.translated (dx, dy); };
    }
    else
    {
        const juce::Point<float> corners[4] { box.getTopLeft (), box.getTopRight (), box.getBottomRight (), box.getBottomLeft () };
        const auto c = corners[(size_t) std::clamp (drawEditHandle_, 0, 3)];
        const auto f = corners[(size_t) ((std::clamp (drawEditHandle_, 0, 3) + 2) % 4)];   // the opposite corner stays
        const juce::Point<float> q (std::clamp (p.x, std::min (L, R), std::max (L, R)), std::clamp (p.y, std::min (T, B), std::max (T, B)));
        auto scaleOf = [] (float to, float from, float fixed)
        {
            if (std::abs (from - fixed) < 1.0f) return 1.0f;
            float s = (to - fixed) / (from - fixed);
            if (std::abs (s) < 0.02f) s = s < 0.0f ? -0.02f : 0.02f;   // never flat
            return s;
        };
        const float sx = scaleOf (q.x, c.x, f.x), sy = scaleOf (q.y, c.y, f.y);
        sizeScale = std::abs (sy);
        map = [f, sx, sy] (juce::Point<float> v) { return juce::Point<float> (f.x + (v.x - f.x) * sx, f.y + (v.y - f.y) * sy); };
    }

    auto toScreen = [this, &row] (double t, double fr)
    { return juce::Point<float> ((float) timeToX (t), (float) row.getY () + (float) freqToY (fr, row.getHeight ())); };
    auto toData = [this, &row] (juce::Point<float> v)
    {
        return app.clampToSpectrogram ({ xToTime ((double) v.x),
                                         yToFreq (v.y - (float) row.getY (), row.getHeight ()) });
    };
    std::vector<DrawingItem> out = drawEditOrig_;
    for (auto& it : out)
    {
        if (it.kind == DrawingItem::Kind::Text)
        {
            // A text is its anchor and its size; its extent follows from them.
            const auto anchor = map (toScreen (it.t0, it.f0));
            const auto a = toData (anchor);
            it.t0 = a.first; it.f0 = a.second;
            it.textSize = std::clamp (it.textSize * sizeScale, 6.0f, 72.0f);
            double t1 = it.t0, f1 = it.f0;
            estimateTextExtent ((int) std::lround (anchor.x), (int) std::lround (anchor.y), it.text, it.textSize, t1, f1);
            it.t1 = std::max (it.t0, t1);
            it.f1 = std::max (it.f0, f1);
            continue;
        }
        for (auto& pt : it.points)
            pt = toData (map (toScreen (pt.first, pt.second)));
        const auto a = toData (map (toScreen (it.t0, it.f0)));
        const auto b = toData (map (toScreen (it.t1, it.f1)));
        it.t0 = a.first; it.f0 = a.second;
        it.t1 = b.first; it.f1 = b.second;
        it.normaliseBounds ();
    }
    return out;
}

// Tables overlay (Overlay on Spectrogram mode): one curve per visible
// parameter whose alignment target is the spectrogram. Each parameter's raw
// range is fitted into [-1,+1] (visible regardless of units), then mapped
// linearly onto this view's current frequency range and drawn through its own
// frequency axis.
void SpectralView::drawTablesOverlay (juce::Graphics& g)
{
    if (app.tablesMode() != sc::tables::kModeSpectrogram) return;
    const auto& tables = app.activeTables();
    if (tables.empty()) return;

    const auto pr = plotRect();
    if (pr.getWidth() <= 1 || pr.getHeight() <= 1) return;

    // One identical curve per visible channel row, mapped into that row's own
    // frequency span - the same layout renderSpectralContent() uses for data.
    const auto rows = rowRects ();

    for (const auto& rr : rows)
    {
        for (const auto& t : tables)
        {
            if (!t.visible) continue;
            for (const auto& p : t.params)
            {
                if (!p.visible || p.alignTarget != 1 || p.values.size() < 2) continue;

                // Empty cells (NaN) never influence the overlay's auto-scaled axis.
                double mn = 0.0, mx = 0.0;
                if (!sc::tables::finiteMinMax (p.values, mn, mx)) continue;
                const auto [off, sc] = t.effectiveTimeMap (p);

                juce::Path path;
                bool started = false;
                for (int i = 0; i < pr.getWidth(); ++i)
                {
                    const double tDoc = xToTime ((double) (pr.getX() + i));
                    const double tTab = (tDoc - off) / sc;
                    if (tTab < 0.0 || tTab > p.duration (t.sampleRate)) { started = false; continue; }
                    const double v = sc::tables::overlayValue (
                        sc::tables::paramValueAt (t, p, tTab), p, mn, mx, 1);
                    if (!std::isfinite ((float) v)) { started = false; continue; }
                    // Tied to frequencies (issue #155) or to the track's height.
                    const double fHz = sc::tables::spectralOverlayHz (v, p.tiedToData[1], getFreqMin(), getFreqMax(),
                                                                      app.audioEngine().sampleRate() * 0.5);
                    if (!(fHz >= 0.0)) { started = false; continue; }
                    const float y = rr.getY() + freqToY (fHz, rr.getHeight());
                    const float x = (float) (pr.getX() + i) + 0.5f;
                    if (!started) { path.startNewSubPath (x, y); started = true; }
                    else          path.lineTo (x, y);
                }
                g.setColour (sc::tables::tableColourAt (p.colorIndex,
                                                       app.settings.tableCustomColours));
                g.strokePath (path, juce::PathStrokeType (2.0f));
            }
        }
    }
}

// Hover value labels for the table overlay curves: the raw parameter values
// of curves near the cursor, stacked from the top so they never overlap -
// like the dedicated track's hover readout.
void SpectralView::collectTableHoverLabels (int mouseX, int mouseY)
{
    tblHoverPos = { (float) mouseX, (float) mouseY };
    tblHoverLabels.clear ();

    const auto pr = plotRect();
    if (mouseX < pr.getX () || mouseX >= pr.getRight ()) return;
    const double tDoc = xToTime ((int) mouseX);

    struct Hit { float y; juce::String text; juce::Colour colour; };
    std::vector<Hit> hits;
    for (const auto& t : app.activeTables())
    {
        if (!t.visible) continue;
        for (const auto& p : t.params)
        {
            if (!p.visible || p.alignTarget != 1 || p.values.size() < 2) continue;
            double mn = p.values[0], mx = p.values[0];
            for (double v : p.values) { mn = std::min (mn, v); mx = std::max (mx, v); }
            const auto [off, sc] = t.effectiveTimeMap (p);
            const double tTab = (tDoc - off) / sc;
            if (tTab < 0.0 || tTab > p.duration (t.sampleRate)) continue;
            const double vRaw = sc::tables::paramValueAt (t, p, tTab);
            const double vMap = sc::tables::overlayValue (vRaw, p, mn, mx, 1);
            if (!std::isfinite ((float) vMap)) continue;
            const double fHz = sc::tables::spectralOverlayHz (vMap, p.tiedToData[1], getFreqMin(), getFreqMax(),
                                                              app.audioEngine().sampleRate() * 0.5);
            // The curve is drawn on every visible channel row: hit-test each.
            for (const auto& rr : rowRects ())
            {
                const float y = rr.getY() + freqToY (fHz, rr.getHeight());
                if (std::abs (y - (float) mouseY) <= 8.0f)
                    hits.push_back ({ y, p.name + "  " + juce::String (vRaw, 4),
                                     sc::tables::tableColourAt (p.colorIndex,
                                                                app.settings.tableCustomColours) });
            }
        }
    }

    std::sort (hits.begin(), hits.end (),
               [] (const Hit& a, const Hit& b) { return a.y < b.y; });
    for (const auto& h : hits)
        tblHoverLabels.push_back ({ h.text, h.y, h.colour });   // next to its curve (#155)
}

void SpectralView::drawTableHoverLabels (juce::Graphics& g)
{
    // Next to the cursor at the curves' heights, never overlapping (#155).
    sc::tables::drawCursorLabels (g, tblHoverLabels, tblHoverPos.x, plotRect());
}

// ------------------------------------------------- spectral selection tools

int SpectralView::rowIndexAtY (int y) const
{
    const auto rows = rowRects ();
    int best = -1;
    int bestDist = std::numeric_limits<int>::max();
    for (int i = 0; i < (int) rows.size(); ++i)
    {
        const auto& r = rows[(size_t) i];
        const int dy = y < r.getY() ? r.getY() - y
                        : y > r.getBottom() ? y - r.getBottom() : 0;
        if (dy < bestDist) { bestDist = dy; best = i; }
    }
    return best;
}

double SpectralView::freqAtY (int y) const
{
    const auto rows = rowRects ();
    const int i = rowIndexAtY (y);
    if (i < 0) return 0.0;
    const auto& r = rows[(size_t) i];
    return yToFreq ((float) (y - r.getY()), r.getHeight());
}

double SpectralView::toolFreqAtY (int y) const
{
    const auto rows = rowRects ();
    if (toolRow < 0 || toolRow >= (int) rows.size()) return freqAtY (y);
    const auto& r = rows[(size_t) toolRow];
    const int yc = juce::jlimit (r.getY(), r.getBottom(), y);
    return yToFreq ((float) (yc - r.getY()), r.getHeight());
}

void SpectralView::syncToolTimeExtent (juce::Range<double> ext)
{
    // Tool drags create a new time selection that spans every channel row.
    app.selectionRow = -1;

    // When adding to an existing selection, keep the union of extents so both
    // views track everything that will be affected.
    auto* d = app.doc();
    if (!toolReplace && d && !d->spectralSel.empty ())
        ext = ext.getUnionWith (d->spectralSel.timeExtent ());

    const double dur = std::max (1e-9, app.audioEngine().duration ());
    ext = ext.getIntersectionWith ({ 0, dur });
    if (ext.getLength() <= 1e-9)
        app.setSelection ({ 0, 0 });
    else
        app.setSelection (ext);
    selection = app.selection;
}

// SHIFT locks the gesture to the axis with the larger SCREEN-space delta from
// the reference point ("the main direction of the mouse").
Application::AxisLock SpectralView::axisLockForEvent (const juce::MouseEvent& e) const
{
    if (!e.mods.isShiftDown ()) return Application::AxisLock::None;

    const auto rows = rowRects ();
    juce::Rectangle<int> row = plotRect();
    for (const auto& rr : rows)
        if (rr.contains ((int) e.x, (int) e.y)) { row = rr; break; }

    const int refX = (int) std::lround (timeToX (app.selGestureRefT ()));
    const int refY = row.getY() + (int) std::lround (freqToY (app.selGestureRefF (),
                                                             row.getHeight ()));
    return std::abs (e.x - refX) >= std::abs (e.y - refY)
               ? Application::AxisLock::X
               : Application::AxisLock::Y;
}

void SpectralView::updateSelGestureFromEvent (const juce::MouseEvent& e)
{
    app.updateSelGesture (xToTime ((double) e.x), freqAtY (e.y),
                          axisLockForEvent (e));
}

void SpectralView::drawSpectralShapes (juce::Graphics& g,
                                      const std::vector<SpectralShape>& committedIn,
                                      const SpectralShape* live,
                                      juce::Colour fillCol,
                                      juce::Colour edgeCol)
{
    const bool preview = (live != nullptr);
    if (committedIn.empty() && !preview) return;
    const auto rows = rowRects ();
    if (rows.empty()) return;

    // Ordered iteration over committed shapes followed by the live preview.
    const int nShapes = (int) committedIn.size() + (preview ? 1 : 0);
    auto shapeAt = [&] (int i) -> const SpectralShape&
    {
        return i < (int) committedIn.size() ? committedIn[(size_t) i] : *live;
    };

    // The caller supplies the colours (blue for the live selection, amber for
    // highlighted stored selections); previews stay dashed as before.

    // Rasterise the ordered shape list into a per-pixel boolean mask: additive
    // shapes set bits, subtractive ones clear them. This is exactly what
    // SpectralSelection::contains() computes, so the overlay shows real holes
    // where Ctrl-dragged regions were cut out instead of painting more blue on
    // top - what you see is precisely what gets edited / played back.
    // Sized from the drawing layout, not the component bounds: an export
    // canvas can be taller (axes added below a hidden own ruler) and its plot
    // starts at x = 0 without axes.
    const auto pr = plotRect();
    const int W = std::max (layoutWidth(), pr.getRight());
    const int maskH = std::max ({ 1, layoutHeight(), rows.back().getBottom() });
    const size_t totalPx = (size_t) W * (size_t) maskH;
    if (selMask.size() < totalPx) selMask.assign (totalPx, 0);
    std::fill (selMask.begin(), selMask.begin() + totalPx, 0);

    // The mask covers the plot only; a right-placed axis keeps its strip out.
    const int plotX = std::max (0, pr.getX());
    const int plotRight = pr.getRight() - 1;

    for (const auto& row : rows)
    {
        // This JUCE build has no save/restoreGraphicsContext: use the RAII
        // ScopedSaveState + reduceClipRegion instead.
        const juce::Graphics::ScopedSaveState save (g);
        // The plot's part of the row only: a shape's border never crosses
        // onto the frequency axis (issue #252; the rows span the axis strip).
        if (!g.reduceClipRegion (row.getIntersection (pr))) continue;   // row outside the repaint clip
        // Only the clipped part can show: rasterise just that (a playhead
        // repaint is a few pixels wide).
        const auto clip = g.getClipBounds();

        const int rh = std::max (1, row.getHeight());

        // Per-row frequency lookup so per-pixel tests stay cheap.
        std::vector<double> freqAtY ((size_t) rh);
        for (int y = 0; y < rh; ++y)
            freqAtY[(size_t) y] = yToFreq ((float) y, rh);

        // Apply every shape in order to this row's pixels.
        for (int si = 0; si < nShapes; ++si)
        {
            const SpectralShape& s = shapeAt (si);
            const juce::Rectangle<double> bb = s.boundingBox();
            if (bb.getWidth() <= 0 || bb.getHeight() <= 0) continue;
            // timeToX clamps to the plot, so reject off-screen shapes explicitly.
            if (bb.getRight() <= viewStart || bb.getX() >= viewEnd) continue;

            int x0 = std::max ({ plotX, clip.getX() - 1, (int) std::floor (timeToX (bb.getX())) });
            int x1 = std::min ({ plotRight, clip.getRight(), (int) std::ceil (timeToX (bb.getRight())) });
            if (x1 < x0) continue;

            // Frequency span -> row-local y range (high frequency at the top).
            const double fLo = bb.getY(), fHi = bb.getY() + bb.getHeight();
            int yTop = std::max ({ 0, clip.getY() - row.getY() - 1,
                                   (int) std::floor ((double) freqToY (fHi, rh)) });
            int yBot  = std::min ({ rh - 1, clip.getBottom() - row.getY(),
                                    (int) std::ceil ((double) freqToY (fLo, rh)) });
            if (yBot < yTop) continue;

            uint8_t* const maskBase = selMask.data() + (size_t) row.getY() * W;

            if (s.kind == SpectralShape::Kind::Rect)
            {
                // Whole-pixel fill/clear - no per-pixel tests needed.
                for (int y = yTop; y <= yBot; ++y)
                    std::fill_n (maskBase + (size_t) y * W + x0, x1 - x0 + 1,
                                 s.subtract ? uint8_t (0) : uint8_t (1));
            }
            else if (s.kind == SpectralShape::Kind::Line)
            {
                // Issue #199: the band between each pair of neighbouring bars,
                // any of them (as contains()): where a line crosses itself the
                // overlap stays selected. Per column, the spans at its time.
                const double tAtX0 = xToTime (x0);
                const double dtPx  = xToTime (x0 + 1) - tAtX0;
                const uint8_t v = s.subtract ? uint8_t (0) : uint8_t (1);
                for (int x = x0; x <= x1; ++x)
                {
                    s.forEachLineSpanAt (tAtX0 + dtPx * (double) (x - x0), [&] (double lo, double hi)
                    {
                        // Rows whose frequency may be in [lo, hi] (high frequencies at the top).
                        const double yHi = (double) freqToY (hi, rh), yLo = (double) freqToY (lo, rh);
                        const int ya = std::max (yTop, std::isfinite (yHi) ? (int) std::floor (yHi) - 1 : yTop);
                        const int yb = std::min (yBot, std::isfinite (yLo) ? (int) std::ceil (yLo) + 1 : yBot);
                        for (int y = ya; y <= yb; ++y)
                        {
                            const double f = freqAtY[(size_t) y];
                            if (f >= lo && f <= hi)
                                maskBase[(size_t) y * W + (size_t) x] = v;
                        }
                    });
                }
            }
            else if (s.isPolygonal() && s.pts.size() >= 3)
            {
                const double tAtX0 = xToTime (x0);
                const double dtPx  = xToTime (x0 + 1) - tAtX0;
                for (int y = yTop; y <= yBot; ++y)
                {
                    const double f = freqAtY[(size_t) y];
                    uint8_t* line = maskBase + (size_t) y * W;
                    // Even-odd ray casting against the polygon edges.
                    for (int x = x0; x <= x1; ++x)
                    {
                        const double t = tAtX0 + dtPx * (double) (x - x0);
                        bool inside = false;
                        const auto& pts = s.pts;
                        for (size_t i = 0, j = pts.size() - 1; i < pts.size(); j = i++)
                        {
                            if ((pts[i].second > f) != (pts[j].second > f))
                            {
                                const double xCross = pts[i].first
                                    + (f - pts[i].second)
                                      * (pts[j].first - pts[i].first)
                                      / (pts[j].second - pts[i].second);
                                if (t < xCross) inside = !inside;
                            }
                        }
                        if (inside)
                            line[x] = s.subtract ? uint8_t (0) : uint8_t (1);
                    }
                }
            }
            else // Stroke: the committed grid answers contains() in O(1).
            {
                const double tAtX0 = xToTime (x0);
                const double dtPx  = xToTime (x0 + 1) - tAtX0;
                for (int y = yTop; y <= yBot; ++y)
                {
                    const double f = freqAtY[(size_t) y];
                    uint8_t* line = maskBase + (size_t) y * W;
                    for (int x = x0; x <= x1; ++x)
                        if (s.contains (tAtX0 + dtPx * (double) (x - x0), f))
                            line[x] = s.subtract ? uint8_t (0) : uint8_t (1);
                }
            }
        }

        // Paint the boolean result as horizontal blue runs.
        g.setColour (fillCol);
        for (int y = 0; y < rh; ++y)
        {
            const uint8_t* line = selMask.data() + ((size_t) row.getY() + (size_t) y) * W;
            int x = plotX;
            while (x <= plotRight)
            {
                if (!line[x]) { ++x; continue; }
                const int xs = x;
                while (x <= plotRight && line[x]) ++x;
                g.fillRect ((float) xs, (float) (row.getY() + y),
                            (float) (x - xs), 1.0f);
            }
        }

        // Borders: solid for committed additive shapes, dashed for subtractive
        // ones and live previews (same convention as before).
        g.setColour (edgeCol);
        static const float dash[] = { 4.0f, 3.0f };
        for (int si = 0; si < nShapes; ++si)
        {
            const SpectralShape& s = shapeAt (si);
            if (s.kind == SpectralShape::Kind::Rect)
            {
                const double x0 = timeToX (std::min (s.t0, s.t1));
                const double x1 = timeToX (std::max (s.t0, s.t1));
                if (x1 <= plotX || x0 >= plotRight) continue;
                const float rx = (float) std::max ((double) plotX, x0);
                const float rw = (float) std::max (1.0, std::min ((double) plotRight, x1) - rx);
                if (rw <= 0) continue;
                const double yTop = freqToY (std::max (s.f0, s.f1), rh);
                const double yBot = freqToY (std::min (s.f0, s.f1), rh);
                const float ry = (float) std::clamp ((double) std::min (yTop, yBot), 0.0, (double) (rh - 1));
                const float rb = (float) std::clamp ((double) std::max (yTop, yBot), 0.0, (double) (rh - 1));
                if (preview || s.subtract)
                {
                    g.drawDashedLine (juce::Line<float> (rx, ry + row.getY(), rx + rw, ry + row.getY()), dash, 2, 1.0f);
                    g.drawDashedLine (juce::Line<float> (rx + rw, ry + row.getY(), rx + rw, rb + row.getY()), dash, 2, 1.0f);
                    g.drawDashedLine (juce::Line<float> (rx + rw, rb + row.getY(), rx, rb + row.getY()), dash, 2, 1.0f);
                    g.drawDashedLine (juce::Line<float> (rx, rb + row.getY(), rx, ry + row.getY()), dash, 2, 1.0f);
                }
                else
                    g.drawRect (rx, ry + row.getY(), rw, std::max (1.0f, rb - ry), 1.0f);
            }
            else if (s.isPolygonal() && s.pts.size() >= 3)
            {
                // Issues #179, #199: a line, a polygon or an ellipse has few,
                // far apart points. An edge is straight in linear frequency
                // (what contains() selects), so on another axis it is drawn
                // through points every few pixels (a freehand lasso's close
                // points take one step each).
                juce::Path p;
                auto addEdge = [&] (const std::pair<double, double>& a, const std::pair<double, double>& b, bool start)
                {
                    const double xa = timeToX (a.first), ya = freqToY (a.second, rh);
                    const double xb = timeToX (b.first), yb = freqToY (b.second, rh);
                    const int steps = std::clamp ((int) (std::hypot (xb - xa, yb - ya) / 4.0), 1, 64);
                    if (start) p.startNewSubPath ((float) xa, (float) (row.getY() + ya));
                    for (int k = 1; k <= steps; ++k)
                    {
                        const double u = (double) k / steps;
                        p.lineTo ((float) timeToX (a.first + (b.first - a.first) * u),
                                  (float) (row.getY() + freqToY (a.second + (b.second - a.second) * u, rh)));
                    }
                };
                const bool dashed = preview || s.subtract;
                if (s.kind == SpectralShape::Kind::Line)
                {
                    // Issue #201: the outline of the round points' stroke (the
                    // pieces' edges outside the other pieces). Edges that
                    // follow on from each other make one run. Issue #226: a
                    // dashed border is dashed run by run - JUCE's dashes go
                    // on from one sub-path to the next, which drew lines
                    // across the band between unrelated edges (a smooth
                    // line has many).
                    bool joined = false;
                    std::pair<double, double> last;
                    for (const auto& [a, b] : s.lineOutlineSegments())
                    {
                        if (std::max (a.first, b.first) < viewStart || std::min (a.first, b.first) > viewEnd)
                        {
                            joined = false;
                            continue;
                        }
                        const bool start = !joined || a != last;
                        if (start && dashed && !p.isEmpty())
                        {
                            juce::Path run;
                            juce::PathStrokeType (1.0f).createDashedStroke (run, p, dash, 2);
                            g.fillPath (run);
                            p.clear();
                        }
                        addEdge (a, b, start);
                        joined = true;
                        last = b;
                    }
                }
                else
                {
                    const size_t n = s.pts.size();
                    for (size_t i = 0; i < n; ++i)
                        addEdge (s.pts[i], s.pts[(i + 1) % n], i == 0);
                    p.closeSubPath ();
                }
                if (dashed)
                {
                    juce::Path run;
                    juce::PathStrokeType (1.0f).createDashedStroke (run, p, dash, 2);
                    g.fillPath (run);
                }
                else
                    g.strokePath (p, juce::PathStrokeType (1.0f));
            }
            // Strokes need no extra border: the mask already paints their band.
        }

        // ScopedSaveState restores the clip on scope exit.
    }
}

// ------------------------------------------------------- Line tool (#179)

std::pair<int, double> SpectralView::roundScale (int row) const
{
    const auto pr = plotRect();
    if (pr.getWidth() <= 0 || !(viewEnd > viewStart)) return { 1, 0.0 };
    const auto rows = rowRects ();
    int rh = pr.getHeight();
    if (row >= 0 && row < (int) rows.size()) rh = rows[(size_t) row].getHeight();
    else if (!rows.empty())                   rh = rows.front().getHeight();
    return { std::max (1, rh), shownSpan() / (double) pr.getWidth() };
}

double SpectralView::roundHalfWidth (double lo, double hi, int row) const
{
    const auto [rh, secPerPx] = roundScale (row);
    const double hPx = std::abs ((double) freqToY (lo, rh) - (double) freqToY (hi, rh));
    return std::isfinite (hPx) ? 0.5 * hPx * secPerPx : 0.0;
}

SpectralShape::LineBar SpectralView::roundLineBar (SpectralShape::LineBar b, int row) const
{
    b.w = roundHalfWidth (b.lo, b.hi, row);
    return b;
}

std::vector<double> SpectralView::brushTimeRadii (const std::vector<std::pair<double, double>>& pts) const
{
    std::vector<double> out;
    out.reserve (pts.size());
    const double pct = app.brushRadiusPct ();
    const double hz = app.brushRadiusHz ();   // PR #203: 0 in percentage mode
    const auto [rh, secPerPx] = roundScale (toolRow);   // once: a stroke has many points
    for (const auto& p : pts)
    {
        // The brush's frequency span there, as rasteriseStroke() stamps it.
        const double r = SpectralShape::brushHalfHeight (pct, hz, p.second);
        const double hPx = std::abs ((double) freqToY (std::max (0.0, p.second - r), rh)
                                     - (double) freqToY (p.second + r, rh));
        out.push_back (std::isfinite (hPx) ? 0.5 * hPx * secPerPx : 0.0);
    }
    return out;
}

bool SpectralView::lineCursorBar (SpectralShape::LineBar& out) const
{
    if (lineMouseX_ < 0 || !plotRect().contains (lineMouseX_, lineMouseY_)) return false;
    const auto rows = rowRects ();
    const int ri = lineDraft_.empty() ? rowIndexAtY (lineMouseY_) : lineRow_;
    if (ri < 0 || ri >= (int) rows.size()) return false;
    const auto& r = rows[(size_t) ri];
    const int yc = juce::jlimit (r.getY(), r.getBottom(), lineMouseY_);   // stays in the line's row
    const double f = yToFreq ((float) (yc - r.getY()), r.getHeight());
    out = roundLineBar (SpectralShape::lineBarFor (xToTime ((double) lineMouseX_), f, app.brushRadiusPct (),
                                                   app.brushRadiusHz ()), ri);
    return true;
}

SpectralShape SpectralView::lineDraftShape (bool withCursor) const
{
    SpectralShape s;
    s.subtract = lineSubtract_;
    s.bars = lineDraft_;
    SpectralShape::LineBar c;
    if (withCursor && lineCursorBar (c))
        s.bars.push_back (c);
    if (s.bars.size() >= 2)
    {
        s.kind = SpectralShape::Kind::Line;
        s.smooth = app.smoothLine ();   // issue #226
        s.rebuildLineOutline ();
    }
    return s;
}

void SpectralView::syncLineDraftExtent()
{
    if (lineDraft_.empty()) return;
    double lo = 1e300, hi = -1e300;
    for (const auto& b : lineDraft_)
    {
        lo = std::min (lo, b.t - b.w);   // the round points' widths (issue #201)
        hi = std::max (hi, b.t + b.w);
    }
    toolReplace = lineReplace_;   // the union with the selection when adding
    syncToolTimeExtent ({ lo, hi });
}

void SpectralView::lineMouseDown (const juce::MouseEvent& e)
{
    dragMode = DragMode::None;
    auto* d = app.doc();
    if (d == nullptr) return;

    if (lineDraft_.empty())
    {
        auto startEdit = [&] (LineHit hit)
        {
            const auto& bars = d->spectralSel.shapes()[(size_t) hit.shape].bars;
            lineEdit_ = hit;
            lineEditStart_ = bars[(size_t) hit.bar];
            lineEditStartBars_ = bars;
            toolRow = rowIndexAtY (e.y);
            lineEditGrabT_ = xToTime ((double) e.x);
            lineEditGrabF_ = toolFreqAtY (e.y);
            dragMode = DragMode::LineEdit;
        };
        auto selectionChanged = [&]
        {
            lineHover_ = {};
            lineInsertHover_ = {};
            app.refreshSpectralSelectionUI ();
            selection = app.selection;
            setSpectralSelectionChanged ();
        };

        const auto hit = lineHandleAt (e.getPosition());
        // Issue #199: Ctrl+click on a point removes it (a line left with one
        // point goes).
        if (hit.part == LinePart::centre && e.mods.isCtrlDown())
        {
            if (d->spectralSel.removeLineBar (hit.shape, hit.bar))
                selectionChanged();
            return;
        }
        // A finished line's handle: drag it (an end up or down, the centre anywhere).
        if (hit.part != LinePart::none)
        {
            startEdit (hit);
            return;
        }
        // Issue #199: Shift+click near a finished line adds a point on it
        // there (the area stays as it was); the press goes on dragging it.
        if (e.mods.isShiftDown() && !e.mods.isCtrlDown())
            if (const auto seg = lineSegmentAt (e.getPosition()); seg.shape >= 0)
            {
                const auto& shape = d->spectralSel.shapes()[(size_t) seg.shape];
                // On the line as drawn: straight, or on its curve (issue #226).
                const auto nb = SpectralShape::lineBarOnPath (shape.bars, seg.seg, seg.u, shape.smooth);
                if (d->spectralSel.insertLineBar (seg.shape, seg.seg + 1, nb))
                {
                    selectionChanged();
                    startEdit ({ seg.shape, seg.seg + 1, LinePart::centre });
                }
                return;
            }
        // The rest of a double-click that has just ended a line.
        if (e.getNumberOfClicks() >= 2)
            return;

        // The first point: its modifiers decide what the line does.
        lineSubtract_ = e.mods.isCtrlDown();
        lineReplace_ = !e.mods.isShiftDown() && !lineSubtract_;
        lineRow_ = rowIndexAtY (e.y);
    }
    else
    {
        // A double-click, or a click on the last point, ends the line.
        const auto& last = lineDraft_.back();
        const auto rows = rowRects ();
        bool onLast = false;
        if (lineRow_ >= 0 && lineRow_ < (int) rows.size())
        {
            const auto& r = rows[(size_t) lineRow_];
            onLast = std::abs (e.x - timeToX (last.t)) <= kLineHandlePx
                     && std::abs (e.y - (r.getY() + freqToY (last.f, r.getHeight()))) <= kLineHandlePx;
        }
        if (e.getNumberOfClicks() >= 2 || onLast)
        {
            finishLineDraft();
            return;
        }
    }

    toolRow = lineRow_;
    lineMouseX_ = e.x;
    lineMouseY_ = e.y;
    lineDraft_.push_back (roundLineBar (SpectralShape::lineBarFor (xToTime ((double) e.x), toolFreqAtY (e.y),
                                                                   app.brushRadiusPct (), app.brushRadiusHz ()),
                                        lineRow_));   // as wide as it is tall (issue #201)
    syncLineDraftExtent();
    if (app.onStateChange) app.onStateChange();   // the status bar's hint
    repaint();
}

bool SpectralView::finishLineDraft()
{
    if (lineDraft_.empty()) return false;
    auto bars = std::move (lineDraft_);
    lineDraft_.clear();
    if (auto* d = app.doc())
    {
        if (bars.size() >= 2)
            d->spectralSel.addLine (std::move (bars), lineSubtract_, lineReplace_, app.smoothLine ());
        else if (lineReplace_ && !lineSubtract_)
            d->spectralSel.clear();   // a lone point selects nothing, as a click with the other tools
        // As the other tools' release: mirror the extent, push the playback
        // mask, start the playhead at the selection.
        app.refreshSpectralSelectionUI ();
        if (app.selection.getLength() > 1e-9)
            app.setPlayhead (app.selection.getStart());
        selection = app.selection;
        setSpectralSelectionChanged ();
    }
    repaint();
    return true;
}

bool SpectralView::cancelLineDraft()
{
    if (lineDraft_.empty()) return false;
    lineDraft_.clear();
    app.refreshSpectralSelectionUI ();   // the time selection mirrors the selection again
    selection = app.selection;
    repaint();
    return true;
}

// ------------------------------------------------ Polygon lasso (#199)

void SpectralView::polygonMouseDown (const juce::MouseEvent& e)
{
    dragMode = DragMode::None;
    if (app.doc() == nullptr) return;
    const auto rows = rowRects ();

    if (polyDraft_.empty())
    {
        // The first corner: its modifiers decide what the polygon does.
        polySubtract_ = e.mods.isCtrlDown();
        polyReplace_ = !e.mods.isShiftDown() && !polySubtract_;
        polyRow_ = rowIndexAtY (e.y);
    }
    else if (polyRow_ >= 0 && polyRow_ < (int) rows.size())
    {
        // A double-click, or a click on the first or the last corner, ends it.
        const auto& r = rows[(size_t) polyRow_];
        auto atCorner = [&] (const std::pair<double, double>& c)
        {
            return std::abs (e.x - timeToX (c.first)) <= kLineHandlePx
                   && std::abs (e.y - (r.getY() + freqToY (c.second, r.getHeight()))) <= kLineHandlePx;
        };
        const bool onFirst = polyDraft_.size() >= 3 && atCorner (polyDraft_.front());
        if (e.getNumberOfClicks() >= 2 || onFirst || atCorner (polyDraft_.back()))
        {
            swallowDoubleClick_ = e.getNumberOfClicks() >= 2;   // not a whole-file selection
            finishPolygonDraft();
            return;
        }
    }

    // The corner, in the polygon's channel row.
    toolRow = polyRow_;
    polyMouseX_ = e.x;
    polyMouseY_ = e.y;
    polyDraft_.emplace_back (xToTime ((double) e.x), toolFreqAtY (e.y));
    double lo = 1e300, hi = -1e300;
    for (const auto& c : polyDraft_)
    {
        lo = std::min (lo, c.first);
        hi = std::max (hi, c.first);
    }
    toolReplace = polyReplace_;   // the union with the selection when adding
    syncToolTimeExtent ({ lo, hi });
    if (app.onStateChange) app.onStateChange();   // the status bar's hint
    repaint();
}

bool SpectralView::finishPolygonDraft()
{
    if (polyDraft_.empty()) return false;
    auto corners = std::move (polyDraft_);
    polyDraft_.clear();
    if (auto* d = app.doc())
    {
        if (corners.size() >= 3)
            d->spectralSel.addPolygon (std::move (corners), polySubtract_, polyReplace_);
        else if (polyReplace_ && !polySubtract_)
            d->spectralSel.clear();   // too few corners select nothing, as a click with the lasso
        // As the other tools' release: mirror the extent, push the playback
        // mask, start the playhead at the selection.
        app.refreshSpectralSelectionUI ();
        if (app.selection.getLength() > 1e-9)
            app.setPlayhead (app.selection.getStart());
        selection = app.selection;
        setSpectralSelectionChanged ();
    }
    repaint();
    return true;
}

bool SpectralView::cancelPolygonDraft()
{
    if (polyDraft_.empty()) return false;
    polyDraft_.clear();
    app.refreshSpectralSelectionUI ();   // the time selection mirrors the selection again
    selection = app.selection;
    repaint();
    return true;
}

SpectralView::LineHit SpectralView::lineHandleAt (juce::Point<int> p) const
{
    LineHit best;
    const FileDoc* d = app.doc();
    if (d == nullptr || !plotRect().expanded (kLineHandlePx).contains (p)) return best;
    const auto row = rowAt (p.y);
    if (row.isEmpty()) return best;
    const int rh = std::max (1, row.getHeight());
    double bestScore = 1e300;
    const auto& shapes = d->spectralSel.shapes();
    // The last shapes are drawn on top: they win a tie.
    for (int si = (int) shapes.size() - 1; si >= 0; --si)
    {
        const auto& s = shapes[(size_t) si];
        if (s.kind != SpectralShape::Kind::Line) continue;
        for (int bi = 0; bi < (int) s.bars.size(); ++bi)
        {
            const auto& b = s.bars[(size_t) bi];
            if (b.t < viewStart || b.t > viewEnd) continue;   // timeToX clamps to the plot
            const double dx = std::abs (p.x - timeToX (b.t));
            if (dx > kLineHandlePx) continue;
            const double yc = row.getY() + freqToY (b.f, rh);
            const double yTop = row.getY() + freqToY (b.hi, rh);
            const double yBot = row.getY() + freqToY (b.lo, rh);
            // The point's dot first (3 px), then the end on the mouse's side
            // of it, then the rest of the point's reach: a short bar keeps a
            // point to drag, and one shrunk to its point can be pulled open.
            const double dyc = p.y - yc;
            LinePart part = LinePart::none;
            double dy = 0.0;
            if (std::abs (dyc) <= 3.0)                                      { part = LinePart::centre; dy = std::abs (dyc); }
            else if (dyc < 0.0 && std::abs (p.y - yTop) <= kLineHandlePx)   { part = LinePart::top;    dy = std::abs (p.y - yTop); }
            else if (dyc > 0.0 && std::abs (p.y - yBot) <= kLineHandlePx)   { part = LinePart::bottom; dy = std::abs (p.y - yBot); }
            else if (std::abs (dyc) <= kLineHandlePx)                       { part = LinePart::centre; dy = std::abs (dyc); }
            if (part == LinePart::none) continue;
            if (dx + dy < bestScore)
            {
                bestScore = dx + dy;
                best = { si, bi, part };
            }
        }
    }
    return best;
}

int SpectralView::linePathSteps (const SpectralShape::LineBar& a, const SpectralShape::LineBar& b,
                                 int rowHeight, bool curved) const
{
    const double dx = std::abs (timeToX (b.t) - timeToX (a.t));
    if (! curved)
        return std::clamp ((int) (dx / 4.0), 1, 64);
    // A curve (issue #226): a point every 3 pixels or so along its chord,
    // enough to stay round where it bends.
    const double dy = std::abs ((double) freqToY (b.f, rowHeight) - (double) freqToY (a.f, rowHeight));
    return std::clamp ((int) ((dx + dy) / 3.0), 8, 160);
}

SpectralView::LineSegHit SpectralView::lineSegmentAt (juce::Point<int> p) const
{
    LineSegHit best;
    const FileDoc* d = app.doc();
    if (d == nullptr || !plotRect().contains (p)) return best;
    const auto row = rowAt (p.y);
    if (row.isEmpty()) return best;
    const int rh = std::max (1, row.getHeight());
    const juce::Point<double> q ((double) p.x, (double) p.y);
    double bestDist = (double) kLineNearPx;
    const auto& shapes = d->spectralSel.shapes();
    // The last shapes are drawn on top: they win a tie.
    for (int si = (int) shapes.size() - 1; si >= 0; --si)
    {
        const auto& s = shapes[(size_t) si];
        if (s.kind != SpectralShape::Kind::Line) continue;
        for (int i = 0; i + 1 < (int) s.bars.size(); ++i)
        {
            const auto& a = s.bars[(size_t) i];
            const auto& b = s.bars[(size_t) i + 1];
            // A curve (issue #226) may bulge past its points' times: a
            // margin of the segment's own length.
            const double margin = s.smooth ? std::abs (b.t - a.t) : 0.0;
            if (std::max (a.t, b.t) + margin < viewStart || std::min (a.t, b.t) - margin > viewEnd) continue;
            // As drawLineBars() draws it: straight in linear frequency, or
            // its curve (issue #226), through points every few pixels.
            const int steps = linePathSteps (a, b, rh, s.smooth && s.bars.size() >= 3);
            const auto samples = SpectralShape::lineSegmentSamples (s.bars, i, steps, s.smooth);
            auto at = [&] (int k)
            {
                const auto& c = samples[(size_t) k];
                return juce::Point<double> (timeToX (c.t), row.getY() + (double) freqToY (c.f, rh));
            };
            auto p0 = at (0);
            for (int k = 1; k <= steps; ++k)
            {
                const double u0 = (double) (k - 1) / steps, u1 = (double) k / steps;
                const auto p1 = at (k);
                const auto seg = p1 - p0;
                const double len2 = seg.x * seg.x + seg.y * seg.y;
                const double frac = len2 > 0.0 ? std::clamp (((q - p0).x * seg.x + (q - p0).y * seg.y) / len2, 0.0, 1.0)
                                               : 0.0;
                const double dist = q.getDistanceFrom (p0 + seg * frac);
                if (dist < bestDist)
                {
                    bestDist = dist;
                    best = { si, i, u0 + (u1 - u0) * frac };
                }
                p0 = p1;
            }
        }
    }
    return best;
}

void SpectralView::lineEditDrag (const juce::MouseEvent& e)
{
    auto* d = app.doc();
    if (d == nullptr || lineEdit_.part == LinePart::none) return;
    const double dt = xToTime ((double) e.x) - lineEditGrabT_;
    const double df = toolFreqAtY (e.y) - lineEditGrabF_;
    const auto& b0 = lineEditStart_;
    auto b = b0;
    switch (lineEdit_.part)
    {
        case LinePart::centre:
            // The point follows the mouse; its bar scales in proportion, as
            // Scale Selection does (the ends are percentages of the point's
            // frequency, as placed). With a size in Hz (Size in Percentage
            // off, PR #203) the bar keeps its height in Hz instead.
            b.t = b0.t + dt;
            b.f = std::max (0.0, b0.f + df);
            if (! app.brushSizeInPercent ())
                b = SpectralShape::lineBarWithHalfHeight (b, b0.hi - b0.f);   // the top end never clips
            else if (b0.f > 1e-6)
            {
                const double k = b.f / b0.f;
                b.lo = b0.lo * k;
                b.hi = b0.hi * k;
            }
            else
            {
                b.lo = std::max (0.0, b0.lo + df);
                b.hi = b0.hi + df;
            }
            break;
        // An end follows the mouse and the other end mirrors it about the
        // point (issue #179: the bar stays symmetric, in Hz as placed).
        case LinePart::top:    b = SpectralShape::lineBarWithHalfHeight (b0, b0.hi + df - b0.f); break;
        case LinePart::bottom: b = SpectralShape::lineBarWithHalfHeight (b0, b0.f - (b0.lo + df)); break;
        default:               return;
    }
    // Issue #199: Shift while dragging an end makes every bar of the line
    // as many times taller (or shorter) as this one; released, the others
    // go back to where they were. A bar closed on its point scales nothing.
    // Issue #201: a point stays as wide on screen as its bar is tall.
    b = roundLineBar (b, toolRow);
    auto bars = lineEditStartBars_;
    const bool all = e.mods.isShiftDown() && lineEdit_.part != LinePart::centre;
    if (all && (b0.hi - b0.lo) > 1e-9)
    {
        const double k = (b.hi - b.lo) / (b0.hi - b0.lo);
        for (auto& o : bars) o = roundLineBar (SpectralShape::lineBarScaled (o, k), toolRow);
    }
    bool ok = false;
    if (lineEdit_.bar >= 0 && lineEdit_.bar < (int) bars.size())
    {
        bars[(size_t) lineEdit_.bar] = b;
        ok = d->spectralSel.setLineBars (lineEdit_.shape, std::move (bars));
    }
    if (!ok)
        ok = d->spectralSel.setLineBar (lineEdit_.shape, lineEdit_.bar, b);
    if (ok)
    {
        app.refreshSpectralSelectionUI ();   // the mask and the panels follow live
        selection = app.selection;
    }
    repaint();
}

void SpectralView::drawLineBars (juce::Graphics& g)
{
    if (app.selMode != SpectralSelMode::Line || app.moveTool || isPendingDraw()) return;
    const FileDoc* d = app.doc();
    if (d == nullptr) return;
    const auto rows = rowRects ();
    if (rows.empty()) return;

    SpectralShape::LineBar cursor;
    const bool haveCursor = lineEdit_.part == LinePart::none && lineHover_.part == LinePart::none
                            && lineCursorBar (cursor);
    const auto& shapes = d->spectralSel.shapes();
    const bool selectionHidden = app.isSelectionHidden();   // View > Hide Selection (issue #265)

    for (int ri = 0; ri < (int) rows.size(); ++ri)
    {
        const auto& row = rows[(size_t) ri];
        const juce::Graphics::ScopedSaveState save (g);
        // Inside the plot only (issue #252): the rows span the frequency axis
        // strip too, and a line going on past the view's start must not be
        // painted over the axis.
        if (!g.reduceClipRegion (row.getIntersection (plotRect()))) continue;
        const int rh = std::max (1, row.getHeight());
        auto yOf = [&] (double f) { return (float) (row.getY() + freqToY (f, rh)); };

        // The line through the points, then each bar with its three handles.
        auto drawBars = [&] (const std::vector<SpectralShape::LineBar>& bars, int shapeIndex, float alpha,
                             bool smooth = false)
        {
            if (bars.size() >= 2)
            {
                // Straight in linear frequency, or the curve of a smooth
                // line (issue #226), through points every few pixels.
                juce::Path p;
                for (int i = 0; i + 1 < (int) bars.size(); ++i)
                {
                    const auto& a = bars[(size_t) i];
                    const auto& b = bars[(size_t) i + 1];
                    const int steps = linePathSteps (a, b, rh, smooth && bars.size() >= 3);
                    const auto samples = SpectralShape::lineSegmentSamples (bars, i, steps, smooth);
                    if (i == 0) p.startNewSubPath ((float) timeToX (a.t), yOf (a.f));
                    for (size_t k = 1; k < samples.size(); ++k)
                        p.lineTo ((float) timeToX (samples[k].t), yOf (samples[k].f));
                }
                g.setColour (juce::Colours::black.withAlpha (0.5f * alpha));
                g.strokePath (p, juce::PathStrokeType (3.0f));
                g.setColour (juce::Colours::white.withAlpha (alpha));
                g.strokePath (p, juce::PathStrokeType (1.2f));
            }
            for (int bi = 0; bi < (int) bars.size(); ++bi)
            {
                const auto& b = bars[(size_t) bi];
                if (b.t < viewStart || b.t > viewEnd) continue;
                const float x = (float) timeToX (b.t);
                const float yc = yOf (b.f), yTop = yOf (b.hi), yBot = yOf (b.lo);
                const bool hot = (lineHover_.shape == shapeIndex && lineHover_.bar == bi)
                                 || (lineEdit_.shape == shapeIndex && lineEdit_.bar == bi);
                const auto hotPart = lineEdit_.part != LinePart::none ? lineEdit_.part : lineHover_.part;
                // Issue #201: the point's oval (as wide as its bar is tall
                // when it was placed or resized), what it selects around it.
                if (b.w > 0.0)
                {
                    juce::Path oval;
                    const auto pts = SpectralShape::lineBarOval (b, 48);
                    for (size_t k = 0; k < pts.size(); ++k)
                    {
                        const float ox = (float) timeToX (pts[k].first), oy = yOf (pts[k].second);
                        if (k == 0) oval.startNewSubPath (ox, oy); else oval.lineTo (ox, oy);
                    }
                    oval.closeSubPath();
                    g.setColour (juce::Colours::black.withAlpha (0.35f * alpha));
                    g.strokePath (oval, juce::PathStrokeType (2.5f));
                    g.setColour (juce::Colour::fromRGB (255, 214, 64).withAlpha (0.8f * alpha));
                    g.strokePath (oval, juce::PathStrokeType (1.0f));
                }
                // The bar, with a dark edge so it shows on any colour map.
                g.setColour (juce::Colours::black.withAlpha (0.6f * alpha));
                g.fillRect (x - 2.0f, std::min (yTop, yBot) - 1.0f, 4.0f, std::abs (yBot - yTop) + 2.0f);
                g.setColour (juce::Colour::fromRGB (255, 214, 64).withAlpha (alpha));
                g.fillRect (x - 1.0f, std::min (yTop, yBot), 2.0f, std::abs (yBot - yTop));
                // Its ends: short caps.
                for (const auto& [y, part] : { std::pair<float, LinePart> { yTop, LinePart::top },
                                               std::pair<float, LinePart> { yBot, LinePart::bottom } })
                {
                    const float w = (hot && hotPart == part) ? 7.0f : 5.0f;
                    g.setColour (juce::Colours::black.withAlpha (0.6f * alpha));
                    g.fillRect (x - w - 1.0f, y - 2.0f, 2.0f * w + 2.0f, 4.0f);
                    g.setColour (juce::Colour::fromRGB (255, 214, 64).withAlpha (alpha));
                    g.fillRect (x - w, y - 1.0f, 2.0f * w, 2.0f);
                }
                // Its point.
                const float r = (hot && hotPart == LinePart::centre) ? 5.0f : 3.5f;
                g.setColour (juce::Colours::white.withAlpha (alpha));
                g.fillEllipse (x - r, yc - r, 2.0f * r, 2.0f * r);
                g.setColour (juce::Colours::black.withAlpha (alpha));
                g.drawEllipse (x - r, yc - r, 2.0f * r, 2.0f * r, 1.0f);
            }
        };

        // A new line that will replace the selection hides the old ones at
        // once (issue #199); one that adds or subtracts shows them faded.
        // View > Hide Selection (issue #265) leaves them out.
        if ((lineDraft_.empty() || !selectionGestureReplaces()) && !selectionHidden)
            for (int si = 0; si < (int) shapes.size(); ++si)
                if (shapes[(size_t) si].kind == SpectralShape::Kind::Line)
                    drawBars (shapes[(size_t) si].bars, si, lineDraft_.empty() ? 1.0f : 0.5f,
                              shapes[(size_t) si].smooth);

        const auto& ins = lineInsertHover_;
        const bool insertHere = lineDraft_.empty() && ins.shape >= 0 && ins.shape < (int) shapes.size()
                                && shapes[(size_t) ins.shape].kind == SpectralShape::Kind::Line
                                && ins.seg >= 0 && ins.seg + 1 < (int) shapes[(size_t) ins.shape].bars.size()
                                && ri == rowIndexAtY (lineMouseY_);
        if (!lineDraft_.empty())
        {
            auto bars = lineDraft_;
            if (haveCursor) bars.push_back (cursor);
            drawBars (bars, -2, 1.0f, app.smoothLine ());
        }
        else if (insertHere)
        {
            // Shift near a line (issue #199): the point a click adds there.
            const auto& shape = shapes[(size_t) ins.shape];
            drawBars ({ SpectralShape::lineBarOnPath (shape.bars, ins.seg, ins.u, shape.smooth) }, -3, 0.7f);
        }
        else if (haveCursor && ri == rowIndexAtY (lineMouseY_))
            drawBars ({ cursor }, -2, 0.6f);   // where the next click starts a line
    }
}

// ------------------------------------- the Music Sheet's notes (the #227 review)

juce::Rectangle<float> SpectralView::musicNoteBox (int noteId, int rowIndex) const
{
    const FileDoc* d = app.doc();
    const auto rows = rowRects();
    if (d == nullptr || rowIndex < 0 || rowIndex >= (int) rows.size()) return {};
    const auto* n = d->musicSheet.find (noteId);
    const int ch = rowIndex < (int) channels.size() ? channels[(size_t) rowIndex] : -1;
    if (n == nullptr || ! sc::music::draw::noteInRow (d->musicSheet, *n, ch)) return {};
    return sc::music::draw::overlayNoteBox (*n, rows[(size_t) rowIndex],
                                            [this] (double t) { return (float) timeToX (t); },
                                            [this] (double f, const juce::Rectangle<int>& row)
                                            { return (float) row.getY() + freqToY (f, row.getHeight()); });
}

float SpectralView::autotuneTargetY (int noteId, double t, int rowIndex) const
{
    const FileDoc* d = app.doc();
    const auto* line = app.autotuneShown() ? app.autotuneLine (noteId) : nullptr;
    const auto rows = rowRects();
    if (d == nullptr || line == nullptr || rowIndex < 0 || rowIndex >= (int) rows.size()) return -1.0f;
    const auto* n = d->musicSheet.find (noteId);
    const int ch = rowIndex < (int) channels.size() ? channels[(size_t) rowIndex] : -1;
    if (n == nullptr || ! sc::music::draw::noteInRow (d->musicSheet, *n, ch)) return -1.0f;
    const double f = line->target.at (t);
    if (f <= 0.0) return -1.0f;
    const auto& r = rows[(size_t) rowIndex];
    return (float) r.getY() + freqToY (f, r.getHeight());
}

double SpectralView::musicFreqInRow (int y, int rowIndex) const
{
    const auto rows = rowRects();
    if (rowIndex < 0 || rowIndex >= (int) rows.size()) return freqAtY (y);
    const auto& r = rows[(size_t) rowIndex];
    const int yc = juce::jlimit (r.getY(), r.getBottom(), y);
    return yToFreq ((float) (yc - r.getY()), r.getHeight());
}

SpectralView::MusicEdit SpectralView::musicEditAt (juce::Point<int> p, juce::ModifierKeys mods, int* noteId) const
{
    if (noteId != nullptr) *noteId = 0;
    const FileDoc* d = app.doc();
    if (! app.moveTool || d == nullptr || ! app.musicOverlayShown || ! app.musicOverlayShown()
        || ! plotRect().contains (p))
        return MusicEdit::none;
    const int ri = rowIndexAtY (p.y);
    if (ri < 0) return MusicEdit::none;
    const double t = xToTime (p.x);
    // The Autotune's green lines first (Alt goes to the note's pitch).
    if (app.autotuneShown() && ! mods.isAltDown())
    {
        int best = 0;
        float bestD = 6.0f;
        for (const auto& l : app.autotune.lines)
        {
            if (t < l.start || t > l.end) continue;
            const float y = autotuneTargetY (l.noteId, t, ri);
            if (y < 0.0f) continue;
            const float dist = std::abs (y - (float) p.y);
            if (dist < bestD) { bestD = dist; best = l.noteId; }
        }
        if (best != 0)
        {
            if (noteId != nullptr) *noteId = best;
            return MusicEdit::tune;
        }
    }
    // The notes, the one drawn last (on top) first.
    const auto& notes = d->musicSheet.notes;
    for (size_t i = notes.size(); i-- > 0;)
    {
        const auto box = musicNoteBox (notes[i].id, ri);
        if (box.isEmpty() || ! box.expanded (3.0f, 3.0f).contains (p.toFloat())) continue;
        if (noteId != nullptr) *noteId = notes[i].id;
        if (mods.isAltDown()) return MusicEdit::pitch;
        if (box.getWidth() >= 14.0f)
        {
            if (std::abs ((float) p.x - box.getX()) <= 5.0f) return MusicEdit::start;
            if (std::abs ((float) p.x - box.getRight()) <= 5.0f) return MusicEdit::end;
        }
        return MusicEdit::move;
    }
    return MusicEdit::none;
}

int SpectralView::musicNoteAt (juce::Point<int> p) const
{
    const FileDoc* d = app.doc();
    if (d == nullptr || ! app.musicOverlayShown || ! app.musicOverlayShown() || ! plotRect().contains (p)) return 0;
    const int ri = rowIndexAtY (p.y);
    if (ri < 0) return 0;
    const auto& notes = d->musicSheet.notes;
    for (size_t i = notes.size(); i-- > 0;)   // the one drawn last (on top) first
    {
        const auto box = musicNoteBox (notes[i].id, ri);
        if (! box.isEmpty() && box.expanded (2.0f, 2.0f).contains (p.toFloat())) return notes[i].id;
    }
    return 0;
}

namespace
{
    /** Redraws the green line between two mouse points (frequencies in a log scale). */
    void paintTarget (Application::AutotuneLine& l, double ta, double fa, double tb, double fb)
    {
        auto& c = l.target;
        if (c.hz.empty() || ! (c.step > 0.0) || fa <= 0.0 || fb <= 0.0) return;
        if (tb < ta) { std::swap (ta, tb); std::swap (fa, fb); }
        const long last = (long) c.hz.size() - 1;
        // Every point the mouse went over, both ends included.
        const long i0 = (long) std::floor ((ta - c.t0) / c.step + 1e-9), i1 = (long) std::ceil ((tb - c.t0) / c.step - 1e-9);
        for (long i = std::max (0L, i0); i <= std::min (last, i1); ++i)
        {
            const double t = c.timeOf ((size_t) i);
            const double k = tb > ta ? std::clamp ((t - ta) / (tb - ta), 0.0, 1.0) : 1.0;
            c.hz[(size_t) i] = (float) std::exp (std::log (fa) + k * (std::log (fb) - std::log (fa)));
        }
    }
}

bool SpectralView::musicMouseDown (const juce::MouseEvent& e)
{
    int id = 0;
    const auto mode = musicEditAt (e.getPosition(), e.mods, &id);
    FileDoc* d = app.doc();
    const auto* n = d != nullptr ? d->musicSheet.find (id) : nullptr;
    if (mode == MusicEdit::none || n == nullptr) return false;
    musicDrag_ = {};
    musicDrag_.mode = mode;
    musicDrag_.noteId = id;
    musicDrag_.orig = *n;
    musicDrag_.row = rowIndexAtY (e.y);
    musicDrag_.pressT = musicDrag_.lastT = xToTime (e.x);
    musicDrag_.pressF = musicDrag_.lastF = musicFreqInRow (e.y, musicDrag_.row);
    if (mode == MusicEdit::tune)
    {
        if (auto* l = app.autotuneLine (id))
        {
            paintTarget (*l, musicDrag_.pressT, musicDrag_.pressF, musicDrag_.pressT, musicDrag_.pressF);
            l->custom = true;
        }
        repaint();
        return true;
    }
    if (app.musicSelectedNote != id)
    {
        app.musicSelectedNote = id;
        app.musicSelectedBar = INT_MIN;
        if (app.onMusicSheetChanged) app.onMusicSheetChanged();
    }
    return true;
}

void SpectralView::musicMouseDrag (const juce::MouseEvent& e)
{
    auto& md = musicDrag_;
    FileDoc* d = app.doc();
    if (d == nullptr) return;
    if (! md.moved && std::abs (e.getDistanceFromDragStartX()) < 2 && std::abs (e.getDistanceFromDragStartY()) < 2)
        return;
    md.moved = true;
    const double t = xToTime (e.x);
    const double f = musicFreqInRow (e.y, md.row);
    if (md.mode == MusicEdit::tune)
    {
        if (auto* l = app.autotuneLine (md.noteId))
        {
            const double tc = std::clamp (t, l->start, l->end);
            paintTarget (*l, std::clamp (md.lastT, l->start, l->end), md.lastF, tc, f);
            l->custom = true;
        }
        md.lastT = t;
        md.lastF = f;
        repaint();
        return;
    }
    auto* n = d->musicSheet.find (md.noteId);
    if (n == nullptr) return;
    // The times are free by default; with Shift held, rounded to the panel's
    // Round to value (Max's third round on PR #227 reversed it). The pitch
    // always moves by semitones (his fourth round). A drag in the middle of a
    // note moves it in time and in pitch; Alt moves only its pitch (issue #233).
    const bool free = ! e.mods.isShiftDown();
    // Whole semitones between the press and the mouse; a note left on its own
    // pitch keeps the frequency it was measured at.
    auto applyPitch = [&] (const sc::music::Note& from)
    {
        const double semis = 12.0 * std::log2 (std::max (1.0, f) / std::max (1.0, md.pressF));
        const int k = (int) std::lround (semis);
        n->midi = std::clamp (from.midi + k, 0, 127);
        n->hz = n->midi == from.midi ? from.hz : 0.0;
    };
    const sc::music::BarMap map (d->musicSheet.tempo);
    const double g = sc::music::gridQuarters (d->musicSheet.analysis.roundTo);
    auto snap = [&] (double secs) { return map.timeOfQuarter (std::round (map.quarterAt (secs) / g) * g); };
    const auto& o = md.orig;
    switch (md.mode)
    {
        case MusicEdit::move:
        {
            const double dt = t - md.pressT;
            if (free)
            {
                const double a = std::max (0.0, o.start + dt);
                n->start = a;
                n->end = a + o.length();
            }
            else
            {
                const double lenQ = std::max (g, std::round ((map.quarterAt (o.end) - map.quarterAt (o.start)) / g) * g);
                double qa = std::round (map.quarterAt (o.start + dt) / g) * g;
                if (map.timeOfQuarter (qa) < 0.0) qa = std::ceil (map.quarterAt (0.0) / g - 1e-9) * g;
                n->start = map.timeOfQuarter (qa);
                n->end = map.timeOfQuarter (qa + lenQ);
            }
            applyPitch (o);   // issue #233: the pitch follows too
            break;
        }
        case MusicEdit::start:
        {
            const double limit = free ? o.end - 0.01 : map.timeOfQuarter (map.quarterAt (o.end) - g);
            n->start = std::max (0.0, std::min (free ? t : snap (t), limit));
            n->end = o.end;
            break;
        }
        case MusicEdit::end:
        {
            const double limit = free ? o.start + 0.01 : map.timeOfQuarter (map.quarterAt (o.start) + g);
            n->start = o.start;
            n->end = std::max (free ? t : snap (t), limit);
            break;
        }
        case MusicEdit::pitch:
            // Alt: the pitch alone, locked to semitones, Shift or not.
            applyPitch (o);
            break;
        case MusicEdit::tune:
        case MusicEdit::none:
            break;
    }
    d->musicSheet.sort();
    app.musicSheetChanged();
}

void SpectralView::musicMouseUp (const juce::MouseEvent&)
{
    const auto md = musicDrag_;
    musicDrag_ = {};
    if (md.mode == MusicEdit::tune)
    {
        if (app.onMusicSheetChanged) app.onMusicSheetChanged();
        return;
    }
    if (! md.moved) app.selectMusicNote (md.noteId);   // a click: the playhead goes to the note
}

void SpectralView::drawAutotuneLines (juce::Graphics& g)
{
    const FileDoc* d = app.doc();
    if (d == nullptr || ! app.autotuneShown() || ! app.musicOverlayShown || ! app.musicOverlayShown()) return;
    const auto rows = rowRects();
    const auto pr = plotRect();
    const double v0 = getViewStart(), v1 = getViewEnd();
    for (size_t ri = 0; ri < rows.size(); ++ri)
    {
        const auto clip = rows[ri].getIntersection (pr);
        if (clip.isEmpty()) continue;
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (clip);
        const int ch = ri < channels.size() ? channels[ri] : -1;
        const auto& row = rows[ri];
        auto pathOf = [&] (const sc::pitchfix::Curve& c)
        {
            juce::Path p;
            bool pen = false;
            for (size_t i = 0; i < c.hz.size(); ++i)
            {
                if (c.hz[i] <= 0.0f) { pen = false; continue; }
                const float x = (float) timeToX (c.timeOf (i));
                const float y = (float) row.getY() + freqToY (c.hz[i], row.getHeight());
                if (pen) p.lineTo (x, y);
                else p.startNewSubPath (x, y);
                pen = true;
            }
            return p;
        };
        for (const auto& l : app.autotune.lines)
        {
            const auto* n = d->musicSheet.find (l.noteId);
            if (n == nullptr || ! sc::music::draw::noteInRow (d->musicSheet, *n, ch) || l.end < v0 || l.start > v1) continue;
            // A dark edge under each line keeps it visible on the note's band and on bright spectra.
            const auto yellow = pathOf (l.measured), green = pathOf (l.target);
            const float gw = l.custom ? 2.4f : 1.8f;
            g.setColour (juce::Colours::black.withAlpha (0.65f));
            g.strokePath (yellow, juce::PathStrokeType (3.6f));
            g.strokePath (green, juce::PathStrokeType (gw + 2.0f));
            g.setColour (juce::Colour (0xffffee00));   // yellow: the pitch measured
            g.strokePath (yellow, juce::PathStrokeType (1.6f));
            g.setColour (juce::Colour (0xff30e060));   // green: the correction
            g.strokePath (green, juce::PathStrokeType (gw));
            if (! app.autotune.shaping.identity())
            {
                // what Apply gives through Strength / Speed / Tolerance: dashed, lighter (each
                // pitched run dashed on its own: JUCE's dashing would join the runs)
                const auto rc = app.autotuneResult (l);
                const float dash[] = { 5.0f, 4.0f };
                for (size_t i = 0; i < rc.hz.size();)
                {
                    if (rc.hz[i] <= 0.0f) { ++i; continue; }
                    juce::Path run, dashed;
                    for (bool first = true; i < rc.hz.size() && rc.hz[i] > 0.0f; ++i, first = false)
                    {
                        const float x = (float) timeToX (rc.timeOf (i));
                        const float y = (float) row.getY() + freqToY (rc.hz[i], row.getHeight());
                        if (first) run.startNewSubPath (x, y);
                        else run.lineTo (x, y);
                    }
                    juce::PathStrokeType (1.4f).createDashedStroke (dashed, run, dash, 2);
                    g.setColour (juce::Colours::black.withAlpha (0.6f));
                    g.strokePath (run, juce::PathStrokeType (3.0f));
                    g.setColour (juce::Colour (0xffb8ffc8));
                    g.fillPath (dashed);
                }
            }
        }
    }
}
