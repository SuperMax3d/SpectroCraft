#pragma once
// SpectroCraft - Spectral view component (renders engine tiles + overlays)
#include <JuceHeader.h>
#include "SessionOverlay.h"
#include "Application.h"
#include "SpectralEngine.h"
#include "Settings.h"
#include "MarkerManager.h"
#include "SelectionGain.h"   // the volume slider on a selection (issue #162)
#include "SelectionEdit.h"   // the Move tool's drags on a spectral selection (issue #245)
#include "TablesTrack.h"   // sc::tables::CursorLabel (table value readouts, issue #155)
#include "WheelGestures.h"  // wheel / trackpad gestures (issue #211)
#include "CollapsibleSectionsView.h"   // collapsible sections on the time ruler (issue #283)
#include <array>
#include <optional>
#include <utility>
#include <vector>
#include <functional>

/** Overlays to bake into an exported spectrogram PNG (File -> Spectrogram).
    All off by default: a plain export is just the spectral plot, exactly as
    before these options existed. */
struct SpectralExportOptions
{
    bool axes = false;        // include frequency + time axes around the plot
    bool markers = false;     // draw marker lines and titles
    bool selections = false;  // draw time selection band + spectral selection shapes
    bool drawings = false;    // draw user drawings (text / arrows / rectangles / freehand)
    bool filenameHeader = false;  // the file name on top + a frame on the sides without an axis
    // export.spectrogram (issue #266): the plot's size in pixels and its
    // frequency window / scale instead of the view's (0 / negative: the view's).
    int plotWidth = 0, plotHeight = 0;
    double lowHz = -1.0, highHz = -1.0;
    int logScale = -1;            // -1: as the view; 0: linear; 1: logarithmic; 2: mel
};

// What an export drew (issue #266): the image, the plot inside it and the
// time / frequency window the plot spans, to map pixels to seconds and Hz.
struct SpectralExportLayout
{
    int imageWidth = 0, imageHeight = 0;
    int plotX = 0, plotY = 0, plotWidth = 0, plotHeight = 0;
    double start = 0.0, end = 0.0, lowHz = 0.0, highHz = 0.0;
    bool logFrequency = false;
    FreqScale freqScale = FreqScale::Log;
    bool invalidRange = false;
};

class SpectralView : public juce::Component,
                      public juce::SettableTooltipClient
{
public:
    // Declared at namespace scope (below the includes) so that `= {}` default
    // arguments inside this class compile on clang/GCC too: a nested struct with
    // default member initialisers is incomplete until the enclosing class ends.
    using SpectralExportOptions = ::SpectralExportOptions;

    explicit SpectralView (Application& app);
    ~SpectralView();

    void paint (juce::Graphics& g) override;
    /** The channel labels explain their click (mute / solo); elsewhere the
        settable tooltip (normally none). */
    juce::String getTooltip() override;
    void resized() override;

    // Mouse interaction: left-drag = select, middle-drag = pan BOTH axes
    // (time horizontally, frequency vertically; half cursor speed, same feel
    // as dragging the axis strips),
    // right-drag = box-zoom (drag on the track -> BOTH axes: time from the
    // box's x span + frequency from its y span; drag starting on the left
    // frequency axis -> vertical only; drag starting on the top time ruler
    // -> horizontal only), plain right-click = context menu,
    // wheel over the plot = time zoom at cursor, Shift+wheel / trackpad swipe =
    // time pan, wheel over the frequency axis = frequency-range zoom,
    // Shift+wheel / trackpad swipe there = frequency pan, pinch = zoom (#211),
    // double-click = fit whole file. Clicking moves the playhead.
    /** Session files (issue #21): outlines and names, and the Move (V) drag. */
    void paintOverChildren (juce::Graphics& g) override;
    /** This view's rows, plot and time axis, for the session overlay. */
    sc::session::ViewGeometry sessionGeometry() const;
    /** Issue #296: after a session drag released past the plot's edge, the
        window widens to show where file `clip` ended up (past: -1 / +1). */
    void revealSessionDrop (int clip, int past);

    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;   // status-bar probe
    void mouseExit (const juce::MouseEvent&) override;     // clears the probe
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void mouseMagnify (const juce::MouseEvent& e, float scaleFactor) override;   // trackpad pinch (#211)
    void mouseDoubleClick (const juce::MouseEvent& e) override;

    // Called by MainWindow after shared state changes
    void setViewRange (double t0, double t1) { setWindow (t0, t1); }
    void setVisibleChannels (const std::vector<int>& ch)
    {
        if (ch != channels)
        {
            // Row indices of a drag-selection no longer refer to the same
            // channels: fall back to an all-rows rectangle.
            app.selectionRow = -1;
            channels = ch;
            imageDirty = true;
            repaint();
        }
    }
    /** Stereo pan colours (issue #97): the one row shown (channel 0) is
        drawn from channels 0 and 1 together. MainWindow sets it with the
        visible channels. */
    void setStereoPan (bool on)
    {
        if (on != stereoPan_) { stereoPan_ = on; imageDirty = true; repaint(); }
    }
    bool stereoPan() const { return stereoPan_; }
    void setSelection (juce::Range<double> s)
    {
        if (s != selection) { selection = s; repaint(); }
    }
    // The spectral selection lives in the active doc (app.doc()->spectralSel);
    // call this after committing/clearing shapes so overlays refresh.
    void setSpectralSelectionChanged() { repaint(); }
    void setPlayhead (double t)
    {
        if (t == playhead) return;
        // Only the playhead line moves: repaint the old and new columns, not
        // the whole view (called at 30 Hz during playback).
        repaintPlayheadColumn (timeToX (playhead));
        playhead = t;
        repaintPlayheadColumn (timeToX (playhead));
    }
    // Repaints the full-height strip around the playhead line drawn at x
    // ((int) x or lround (x), 1 px wide).
    void repaintPlayheadColumn (double x)
    {
        if (!std::isfinite (x)) { repaint(); return; }
        const int xi = (int) std::floor (std::clamp (x, -4.0, (double) getWidth() + 4.0));
        repaint (xi - 2, 0, 5, getHeight());
    }
    double getPlayhead() const { return playhead; }
    void setMarkers (const std::vector<Marker>* m)
    {
        if (m != markerList) { markerList = m; repaint(); }
    }
    void setSettings (const Settings& s)
    {
        if (s != settings_)
        {
            const FreqScale prev = settings_.freqScale();
            const FreqScale next = s.freqScale();
            settings_ = s;
            bool rangeChanged = false;
            if (prev != next)
            {
                const double rate = app.audioEngine().sampleRate();
                const double nyq = rate > 0.0 ? rate * 0.5 : (double) s.maxFrequency;
                const double defLo = std::max (1.0, (double) s.minFrequency);
                const double defHi = nyq > 0.0 ? std::min (nyq, (double) s.maxFrequency) : (double) s.maxFrequency;
                const double oldMin = freqMin, oldMax = freqMax;
                if (next == FreqScale::Mel)
                {
                    const bool atDefaultFull = (std::abs (oldMin - defLo) <= 1e-6
                                                || (prev == FreqScale::Linear && oldMin <= 1.0 + 1e-6))
                                            && std::abs (oldMax - defHi) <= 1e-6;
                    if (atDefaultFull)
                    {
                        freqMin = 0.0;
                        if (nyq > 0.0)
                            freqMax = nyq;
                    }
                    else if (oldMin <= 1.0 + 1e-6)
                    {
                        freqMin = 0.0;
                    }
                }
                else if (prev == FreqScale::Mel)
                {
                    if (freqMin < 1.0)
                        freqMin = lowHzAfterMel (next, freqMax, defLo, 1.0);
                    if (freqMax <= freqMin)
                        freqMax = std::min (nyq > 0.0 ? nyq : (double) s.maxFrequency,
                                            std::max (freqMin * 1.02, freqMin + 1.0));
                    if (oldMin < 1.0 && nyq > 0.0 && std::abs (oldMax - nyq) <= 1e-6 && defHi > freqMin)
                        freqMax = defHi;
                }
                rangeChanged = (freqMin != oldMin || freqMax != oldMax);
            }
            imageDirty = true;
            repaint();
            if (rangeChanged && onFrequencyRangeChanged)
                onFrequencyRangeChanged (freqMin, freqMax);
        }
    }

    // Force a full spectral re-render (e.g. after the colour map changed,
    // which is not part of Settings).
    void invalidateImage() { imageDirty = true; repaint(); }
    // True while the spectral image needs a full re-render (vs overlay-only
    // repaint); cleared by paint() once fresh tiles have been computed.
    bool isImageDirty() const { return imageDirty; }

    // Keyboard-shortcut helpers (applied by MainWindow to both views).
    void zoomHorizontalAtCenter (double factor);   // <1 zoom in, >1 zoom out
    void zoomFrequencyBy (double factor);          // vertical zoom of the freq axis
    void fitAll();

    // Reset the frequency axis to the settings defaults (20 Hz .. 20 kHz clamped to Nyquist).
    void resetFrequencyRange();

    // Current local frequency-axis limits (for the vertical scrollbar).
    double getFreqMin() const { return freqMin; }
    double getFreqMax() const { return freqMax; }
    // True when the frequency axis is logarithmic (the vertical scrollbar
    // must then map log(Hz) too: ValueScrollBar::setLogarithmic).
    bool isLogFrequency() const { return settings_.freqScale() == FreqScale::Log; }
    FreqScale getFreqScale() const { return settings_.freqScale(); }
    /** The Spectral Controls' settings the view renders with (unit tests). */
    const Settings& renderSettings() const { return settings_; }

    // Effective FFT size for the current zoom levels: in auto mode this is
    // recomputed from the time window + frequency axis + plot width and row
    // height, otherwise it is just settings_.fftSize. (Also used by unit tests.)
    int effectiveFftSizeForRender (int widthPx, int rowHeightPx) const
    { return effectiveSettingsForRender (settings_, widthPx, rowHeightPx).fftSize; }

    /** The FFT size Auto mode would resolve to at the current zoom levels,
        using the first channel row's height. Used by the Spectral Controls
        panel's "Auto (N)" combo label and the Alt+Shift +/- shortcuts. */
    int autoFftSizeForCurrentZoom() const;

    /** The three sizes Multi-resolution uses at the current frequency zoom
        (issue #22) and time zoom (issue #210), with the first channel row's
        height, for the "Multi-resolution (x-y-z)" labels. */
    std::array<int, 3> multiResSizesForCurrentZoom() const;
    int firstRowHeight() const;   // the first channel row's height on screen

    /** The right-click menu of the plot at (clickT, clickF): zoom, the
        spectral selection's actions (Move / Scale when on it; Table from
        Spectral Selection, Select Harmonics and Store Harmonics as Group,
        issue #219, when there is one), edit, Scale..., and the FFT Size
        submenu when onFreqAxis. Shown by the right button's mouseUp. */
    static juce::PopupMenu contextMenuFor (Application& app, double clickT, double clickF,
                                           bool onFreqAxis, int autoFftSize,
                                           const std::array<int, 3>& multiResSizes,
                                           int sessionClip, int sessionLane);

    // Renders one frame into `img` using the view's current state (unit tests).
    bool renderSpectralContentForTest (juce::Image& img, const Settings& rs)
    { return renderSpectralContent (img, rs); }
    // Set the frequency axis directly (called by the vertical scrollbar).
    void setFrequencyRange (double lo, double hi);

    // ---- New-drawing creation (Drawing panel / t,a,r,d shortcuts) ---------
    /** Arms a drawing tool for one of the kinds. A left click inside the plot
        places a Text item; Arrow/Rectangle/Oval/Freehand are made by dragging.
        The tool stays for the next drawings (issue #202) until Esc or another
        tool is chosen (a selection tool or Move: Application::toolChoices). */
    void startPendingDraw (DrawingItem::Kind k);
    void cancelPendingDraw();
    /** A drawing tool is armed (and no tool has been chosen since). */
    bool isPendingDraw() const { return havePendingDraw_ && pendingDrawChoice_ == app.toolChoices; }
    bool isDrawingNew() const { return drawingNew_; }
    DrawingItem::Kind pendingDrawKind() const { return pendingDraw_; }

    // ---- Line selection tool (Selection > Line, G; issues #179, #201) ------
    // Each click places a point with a vertical bar whose half-height is the
    // brush size ([ / ]) of the point's frequency, and as wide on screen as
    // the bar is tall (issue #201); a double-click (or a click on the last
    // point, or Enter) ends the line. The selection is the stroke of these
    // round points along the line. With no line being placed, the bars of the
    // finished lines show handles: drag a bar's end up or down to change it,
    // its centre point to move the point (the bar keeps its proportions).
    /** Points placed so far in the line being made (0 = none). */
    int lineDraftPoints() const noexcept { return (int) lineDraft_.size(); }
    bool isLineDrafting() const noexcept { return ! lineDraft_.empty(); }
    /** Ends the line being placed: two points or more become a Line shape in
        the selection (Shift at the first click adds, Ctrl subtracts); fewer
        select nothing (a plain one clears the selection, like a click with
        the other tools). False when no line was being placed. */
    bool finishLineDraft();
    /** Drops the line being placed. False when there was none. */
    bool cancelLineDraft();

    enum class LinePart { none, centre, top, bottom };
    struct LineHit { int shape = -1, bar = -1; LinePart part = LinePart::none; };
    /** The handle of a finished Line's bar under p (the selection's Line
        shapes, mapped through the channel row under p): its centre point or
        one of its ends. part == none when there is none. */
    LineHit lineHandleAt (juce::Point<int> p) const;
    /** Handles are this many pixels around their point. */
    static constexpr int kLineHandlePx = 6;

    // Issue #199: with no line being placed, Shift+click near a finished
    // line adds a point on it there (the press goes on dragging the new
    // point), Ctrl+click on a point removes it, and Shift while dragging a
    // bar's end scales every bar of that line by the same factor.
    struct LineSegHit { int shape = -1, seg = -1; double u = 0.0; };
    /** The segment of a finished Line (between its bars seg and seg + 1)
        within kLineNearPx of p, and where along it (u, 0..1) p is closest;
        shape == -1 when none is that close. */
    LineSegHit lineSegmentAt (juce::Point<int> p) const;
    static constexpr int kLineNearPx = 8;
    /** How many steps the white line through a Line's points takes from bar
        a to bar b on screen (drawLineBars() and lineSegmentAt() share it):
        one every 4 pixels across when straight, more along a curve (issue
        #226: curved = a smooth line of three points or more). */
    int linePathSteps (const SpectralShape::LineBar& a, const SpectralShape::LineBar& b,
                       int rowHeight, bool curved) const;

    // ---- Polygon lasso (Lasso tool + Alt, issue #199) --------------------
    // Alt+click with the Lasso tool starts a polygon: each click places a
    // corner, joined by straight lines (in linear frequency, as the Line
    // tool's edges); a double-click, a click on the first or the last
    // corner, or Enter ends it. Nothing is filled until it ends.
    int polygonDraftPoints() const noexcept { return (int) polyDraft_.size(); }
    bool isPolygonDrafting() const noexcept { return ! polyDraft_.empty(); }
    /** Ends the polygon being placed: three corners or more become a Polygon
        shape (Shift at the first click adds, Ctrl subtracts); fewer select
        nothing (a plain one clears the selection). False when none. */
    bool finishPolygonDraft();
    /** Drops the polygon being placed. False when there was none. */
    bool cancelPolygonDraft();

    /** Issue #205: the pointer of the tool in use at p (the plot, a file
        open; elsewhere the normal one): Time Range an "I" bar, Rectangle and
        Lasso a cross, Paintbrush and Line the hollow outline of what a click
        selects there (the brush's size), Move four arrows, the Text drawing
        tool the text cursor, another drawing tool a cross. `badge` (issue
        #199, selectionBadgeAt): +1 puts a "+" on it, -1 a "-". */
    juce::MouseCursor toolCursorAt (juce::Point<int> p, int badge);
    /** The hollow outline the Paintbrush or the Line tool shows around p, in
        pixels relative to p (empty for the other tools, or outside a row). */
    juce::Path toolOutlineAt (juce::Point<int> p) const;
    /** +1 when a click at p would add to the selection ("+" cursor), -1 when
        it would subtract ("-"), 0 otherwise. */
    int selectionBadgeAt (juce::Point<int> p, juce::ModifierKeys mods) const;
    void modifierKeysChanged (const juce::ModifierKeys& mods) override;

    // Arrowhead geometry shared by the renderer and the unit tests: returns
    // the two barb endpoints for an arrow whose tip is at (x0, y0) and tail
    // at (x1, y1). Each barb sits `headLen` pixels behind the tip.
    static std::array<std::pair<float, float>, 2> arrowHeadBarbs (float x0, float y0,
                                                                 float x1, float y1,
                                                                 double headLen);

    // ---- Text drawings typed on the spectrogram (the #202 review) ----
    // With the Text tool a click puts a caret there and the text is typed in
    // place, drawn as it will stay (no dialog); a click on an existing text
    // edits that one instead, the caret where it was clicked. With Move, a
    // double-click on a text edits it. Enter, or a click elsewhere, keeps the
    // text; Esc drops what was typed.
    /** Starts typing. item = -1: a new text anchored at (t, f); otherwise the
        active document's Text drawing `item` (t and f unused). `at` is the
        clicked pixel: its channel row is the one typed in, and for an
        existing text the caret goes to the character there. An edit already
        open is kept first. False when there is nothing to edit. */
    bool beginTextEdit (int item, double t, double f, juce::Point<int> at);
    /** Ends the typing. commit: a new text with something in it is added; an
        existing one takes the new text (one undo step, "Edit Text"), and is
        deleted when emptied. Otherwise nothing changes. False when no text
        was being typed. */
    bool endTextEdit (bool commit);
    bool isEditingText() const noexcept { return textEditActive_; }
    /** The drawing being edited (-1: a new text, or no typing). */
    int textEditItem() const noexcept { return textEditActive_ ? textEditItem_ : -1; }
    /** The in-place editor (null before the first text); tests type into it. */
    juce::TextEditor* textEditor() noexcept { return textEdit_.get(); }
    /** Left indent of the editor's text, in pixels: the editor starts this
        far left of the anchor so the caret is never clipped. */
    static constexpr int kTextEditIndent = 2;
    /** A Text drawing's lines (one at least; a final line break gives an
        empty last line). */
    static juce::StringArray textLines (const juce::String& text);
    /** The distance between two lines of a Text drawing: the font's height,
        as the in-place editor spaces them. */
    static float textLineStep (float textSize);
    /** Where a text is drawn on screen, its anchor at (x, anchorY): as wide
        as its widest line (minWidth at least), its lines below the first. */
    static juce::Rectangle<float> textScreenBox (float x, float anchorY, const juce::String& text,
                                                 float textSize, float minWidth = 0.0f);
    // Fired when an Arrow/Rectangle/Freehand drag finished with a valid item.
    std::function<void(DrawingItem item)> onDrawingCreated;

    /** Approximate data-space extent of `text` rendered at textSizePx with its
        baseline anchor at pixel (px, py): used for a Text item's bounding box
        so clicking it in the Drawing panel can fit it into view. */
    void estimateTextExtent (int px, int py, const juce::String& text,
                             float textSizePx, double& outT1, double& outF1) const;

    /** Render the current spectral view to a PNG file. With default options
        only the spectral plot area is written; `opts` can additionally bake
        in the axes and/or the markers / selections / drawings overlays.
        If cancel points at an atomic set to true, rendering stops early and
        false is returned without writing any file.
        Safe to call from a worker thread: the state snapshot is then taken
        on the message thread (prefer preparePngExport() there). */
    bool saveAsPng (const juce::File& file,
                   const std::atomic<bool>* cancel = nullptr,
                   const SpectralExportOptions& opts = {});

    /** Background export, phase 1 - call on the MESSAGE thread. Captures the
        view state (channels, time/frequency window, settings, audio engine)
        and composes the requested overlays now; the returned job renders the
        spectral content, composites and writes the PNG without touching this
        component, so it may run on any thread (it returns false when
        cancelled or on failure). Returns an empty function when there is
        nothing to export. */
    using PngExportJob = std::function<bool (const std::atomic<bool>* cancel)>;
    PngExportJob preparePngExport (const juce::File& file,
                                   const SpectralExportOptions& opts = {},
                                   SpectralExportLayout* layout = nullptr);

    // Notify MainWindow that the time window changed: (newStart, newEnd).
    // MainWindow applies it to BOTH views so they always show the same range.
    std::function<void(double t0, double t1)> onChange;
    // Notified when the local frequency range changes (wheel / keys / reset).
    std::function<void(double lo, double hi)> onFrequencyRangeChanged;
    // Right-click context menu action selected (ContextMenuIDs); handled by MainWindow.
    std::function<void(int)> onContextAction;
    // Status-bar probe: cursor time + frequency + level under the mouse
    // (empty string clears it).
    std::function<void(const juce::String&)> onCursorInfo;
    /** Document time under the mouse while it is over the plot (moving or
        dragging), -1 once it leaves: the Video window follows it. */
    std::function<void(double)> onHoverTime;
    // Armed scale calibration (Scale / Alternative Scale menu): fires when the
    // user places the reference point in the plot.
    std::function<void(double, double)> onRefClickPlaced;

    // Tables panel alignment flow: while set, a left click inside this view is
    // consumed as an alignment reference point and reported with its time and
    // the clicked frequency as a fitted value ([-1,+1]) twice: tied to the
    // frequencies ([0, Nyquist]) and against the track's height (the view's
    // range) - the parameter's "Tied to frequencies" picks one (issue #155).
    std::function<void(double tSecs, double tiedValue, double heightValue)> onAlignClick;
    /** The alignment points clicked so far here (time, Hz), drawn with the
        round orange indicator while onAlignClick is set (issue #155). */
    std::vector<std::pair<double, double>> alignMarks;

    /** Issue #162: the small volume slider on the selection. Releasing a drag
        of it reports the chosen gain (MainWindow applies it with soft edges,
        Application::applySoftSelectionGain). */
    std::function<void (double gainDb)> onSelectionGain;
    /** Where the small slider is drawn (empty when there is none). */
    juce::Rectangle<int> selectionGainHandle() const;
    const sc::selgain::Drag& selectionGainDrag() const { return gainDrag_; }

    /** Issue #245: with Move (V), the part of the spectral selection under p
        (inside: a drag moves it; a time / frequency edge: a drag stretches
        it). Part::none without Move, a spectral selection or off the plot. */
    sc::seledit::Hit selectionEditAt (juce::Point<int> p) const;
    /** True while such a drag is under way. */
    bool selectionEditActive() const noexcept { return selEditActive_; }
    /** Esc during the drag: the selection goes back to where it was. True
        when a drag was cancelled. */
    bool cancelSelectionEdit();

    /** When both views are stacked the spectrogram hides its own time ruler
        (the waveform's top ruler covers it). */
    void setShowOwnTimeRuler (bool show);
    bool showsOwnTimeRuler() const { return showOwnTimeRuler; }

    /** While the waveform is stacked above, the spectrogram draws only the
        marker delimiter lines (no bracket line, no titles); a lone
        spectrogram draws the full overlay. */
    void setShowMarkerTitles (bool show)
    {
        if (show != showMarkerTitles) { showMarkerTitles = show; repaint(); }
    }
    bool showsMarkerTitles() const { return showMarkerTitles; }

    /** Reserves `px` pixels below the top time ruler for the dedicated tables
        track (MainWindow places it there when the ruler is at the top). */
    void setTablesTopInset (int px)
    {
        const int v = std::max (0, px);
        if (v != tablesTopInset) { tablesTopInset = v; dirty = true; imageDirty = true; repaint(); }
    }
    // While an export is composing its offscreen image, rulerH()/plotRect()
    // address the EXPORT layout instead of the live component bounds. The live
    // height is the whole ruler stack: the normal ruler plus one narrower
    // strip per extra visible time axis.
    int rulerH() const
    {
        return haveExportLayout_ ? exportRulerH_
                                 : (showOwnTimeRuler ? app.rulerStackHeight() : 0);
    }

    double getViewStart() const { return viewStart; }
    double getViewEnd() const { return viewEnd; }
    // Time <-> x skip the collapsed sections (issue #283, app.timeFold()).
    double xToTime (int x) const;
    double timeToX (double t) const;
    /** The time window's shown length: its collapsed sections taken out. */
    double shownSpan() const;
    /** Collapsible sections (issue #283): the main ruler strip they show on
        (empty while this view draws no ruler) and their icons there. A click
        on an icon collapses / expands its section, a right-click shows the
        icon's menu (sc::csec::view::menuFor). */
    juce::Rectangle<int> sectionStrip() const;
    std::vector<sc::csec::view::Item> sectionItems() const;

    /** The strip kept under the top time ruler for the dedicated tracks (Music
        Sheet, Tables; setTablesTopInset): 0 unless this view draws the ruler at
        the top, and never in an export. */
    int topTracksInset() const;
    /** The y the top ruler stack hangs from: the top of that strip, the plot's
        top without one. Issue #295: the stack was drawn just above the plot,
        under the tracks, and its own band at the top stayed black. */
    int rulerAnchorTop() const;
    /** The main time ruler's labels as last drawn, left to right (tests). */
    const juce::StringArray& rulerLabels() const noexcept { return rulerLabels_; }

    // Axis/ruler placement (View menu): the frequency axis sits on the left by
    // default and can be moved to the right; the time ruler sits at the top
    // by default and can be moved to the bottom. Both apply to both tracks.
    bool axisOnRight() const { return app.settings.trackAxisOnRight; }
    bool rulerAtBottom() const { return app.settings.trackRulerAtBottom; }

    /** Horizontal space reserved for the vertical axes: shared with the
        waveform and the dedicated tables track (the widest one wins). */
    int axisW() const { return app.axisStripWidth(); }
    // Hit tests for the two chrome strips (full component height/width).
    bool onAxisX (int x) const
    {
        const int w = axisW();
        return axisOnRight() ? x >= getWidth() - w : x < w;
    }
    /** The channel whose number label (axis strip, row centre) is at p, -1
        when none. A click there mutes/unmutes the channel's playback;
        Ctrl+click (Cmd+click on macOS) solos it. */
    int channelAtLabel (juce::Point<int> p) const;
    bool onRulerY (int y) const
    {
        if (!showOwnTimeRuler) return false;   // stacked: the waveform's ruler covers it
        const int h = rulerH();
        return rulerAtBottom() ? y >= getHeight() - h : y < h;
    }
    float freqToY (double freq, int height) const;
    double yToFreq (float y, int height) const;
    /** Issue #201: the half-width in seconds that makes something lo..hi Hz
        tall as wide as it is tall on screen (row `row`'s height, the current
        zoom): the round brush and the Line points. */
    double roundHalfWidth (double lo, double hi, int row) const;
    // Absolute frequency at a screen y position (mapped through the channel row
    // containing it; nearest row when between rows).
    double freqAtY (int y) const;
    // Index of the channel row containing y (nearest row when between rows),
    // -1 when there is none.
    int rowIndexAtY (int y) const;
    // freqAtY() for a spectral-tool drag: the cursor is clamped to the row
    // the gesture started in (toolRow), so a lasso, marquee or brush stroke
    // stops at that row's edge instead of continuing in another channel's
    // row (issue #26).
    double toolFreqAtY (int y) const;

public:
    static constexpr int kRulerH = 24;   // top time ruler height
    // Export with "Save Filename header" (#30): the band holding the file
    // name on top, and the frame on each side that has no axis.
    static constexpr int kExportHeaderH = 20;
    static constexpr int kExportFrame = 6;

    /** Frequency-axis label for a real frequency: plain Hz/kHz when `factor`
        is 1, otherwise the scaled value (custom units are unitless). */
    static juce::String formatFreqAxisLabel (double fHz, double factor);
    /** A frequency-axis tick label for a DISPLAYED value (a nice value of the
        axis' unit): every digit it carries is shown, so the label reads what
        its line points at (issue #54). plainHz: "1.25 kHz" / "500 Hz";
        otherwise the plain number of the custom unit. */
    static juce::String formatFreqTickLabel (double displayed, bool plainHz);

    // The preferred 1/3 octave centre frequencies inside [fMin, fMax] Hz,
    // ascending: {1, 1.25, 1.6, 2, 2.5, 3.15, 4, 5, 6.3, 8} x 10^m.
    static std::vector<double> thirdOctaveCentres (double fMin, double fMax);

    // On-screen y position of the band label for a 1/3-octave band whose centre
    // sits at `yc` between borders [topY, botY], inside row `row`. The label
    // (`labH` px tall) is centred on the returned value; when its centre would
    // collide with the channel label (L/R or "N") it is nudged just clear of it.
    // Returns nullopt if no position fits between the borders/row edges.
    static std::optional<float> thirdOctaveLabelY (float yc, float topY, float botY,
                                                   const juce::Rectangle<int>& row,
                                                   bool hasChanLabel, float labH);

    // Plot area (below the top time ruler, starting at kLeftAxisWidth so it
    // aligns with the waveform view).
    juce::Rectangle<int> plotRect() const;

    /** Channel rows in absolute view coordinates: full component width (so
        axis drags can hit-test them too), positioned inside the plot area.
        Public so headless unit tests can verify the shared row layout. */
    std::vector<juce::Rectangle<int>> rowRects() const;

    // Full canvas size used by the drawing code: normally the component's own
    // bounds, but the export layout while saveAsPng() is composing.
    int layoutWidth()  const { return haveExportLayout_ ? (axisW() + exportLayout_.getWidth())  : getWidth(); }
    int layoutHeight() const { return haveExportLayout_ ? (exportLayout_.getHeight() + exportRulerH_) : getHeight(); }

    // Overlay pieces, split so an export can bake in a subset of them.
    void drawTimeSelectionOverlay (juce::Graphics& g);
    // hideCommittedShapes: View > Hide Selection (issue #265), the live preview only.
    void drawSpectralShapesOverlay (juce::Graphics& g, bool includeLivePreview, bool hideCommittedShapes = false);
    // withTitles: the bracket line and titles too (a lone spectrogram, and
    // every export); false = delimiter lines only (stacked below the
    // waveform, which carries the titles).
    void drawMarkersOverlay (juce::Graphics& g, bool withTitles, bool forExport);
    // showMuteState: muted channels' labels in red (live view; exports
    // never carry the mute state).
    void drawChannelLabels (juce::Graphics& g, bool showMuteState = true);
    // Where a channel's label is drawn for a row centred at centreY (right
    // edge of the axis strip, next to the plot).
    juce::Rectangle<int> channelLabelBounds (int ch, int centreY) const;
    juce::String channelLabel (int ch) const;
    void drawTablesOverlay (juce::Graphics& g);

    // Hover value labels for the table overlay curves (spectrogram mode):
    // raw parameter values of curves near the cursor, like the dedicated
    // track's hover readout.
    using TableHoverLabel = sc::tables::CursorLabel;
    void collectTableHoverLabels (int mouseX, int mouseY);
    void drawTableHoverLabels (juce::Graphics& g);

    // The Music Sheet's notes edited with the Move tool while they are drawn
    // over the spectrogram (the #227 review): a drag in a note moves it in
    // time and in pitch (issue #233), on an edge moves its start or end (the
    // times rounded to the panel's Round to while Shift is held), Alt+drag
    // changes only its pitch; the pitch always moves by whole semitones. While
    // the Autotune lines are shown, a drag that starts on a green line redraws it.
    enum class MusicEdit { none, move, start, end, pitch, tune };
    /** What a Move press at p does with these modifiers, and on which note. */
    MusicEdit musicEditAt (juce::Point<int> p, juce::ModifierKeys mods, int* noteId = nullptr) const;
    /** Where a note's band is drawn in a row (tests): empty when not drawn there. */
    juce::Rectangle<float> musicNoteBox (int noteId, int rowIndex) const;
    /** The Music Sheet note drawn under p (while the overlay is shown), 0 when none:
        a selection tool's click picks it (Max's comment on PR #227). */
    int musicNoteAt (juce::Point<int> p) const;
    /** The y of the Autotune's green line of a note at time t in a row (tests), -1 when none. */
    float autotuneTargetY (int noteId, double t, int rowIndex) const;

private:
    struct MusicDrag
    {
        MusicEdit mode = MusicEdit::none;
        int noteId = 0;
        sc::music::Note orig;
        double pressT = 0.0, pressF = 0.0, lastT = 0.0, lastF = 0.0;
        int row = -1;   // the row pressed: the frequencies are read in it
        bool moved = false;
    } musicDrag_;
    double musicFreqInRow (int y, int rowIndex) const;
    bool musicMouseDown (const juce::MouseEvent& e);
    void musicMouseDrag (const juce::MouseEvent& e);
    void musicMouseUp (const juce::MouseEvent& e);
    /** The Autotune's measured (yellow) and corrected (green) pitch lines. */
    void drawAutotuneLines (juce::Graphics& g);

    // Video window: reports the time under the mouse through onHoverTime
    // (inside the plot while moving; clamped to it while dragging).
    void reportHoverTime (const juce::MouseEvent& e, bool dragging);
    Application& app;   // audio data read live via app.audioEngine() (active doc)
    sc::session::MoveGesture sessionMove_;   // Selection > Move drag
    sc::session::TrimGesture sessionTrim_;   // ... or an edge of a file: trims it (Shift: repeats it, #273)
    sc::session::LoopGesture sessionLoop_;   // ... or a repeated file's indicator: its repeated length (#273)

    // New-drawing creation state (armed by startPendingDraw()).
    bool havePendingDraw_ = false;
    int pendingDrawChoice_ = 0;    // app.toolChoices when it was armed (issue #202)
    DrawingItem::Kind pendingDraw_ = DrawingItem::Kind::Text;
    bool drawingNew_ = false;      // a new Arrow/Rectangle/Freehand drag is live
    int drawStartX_ = 0, drawStartY_ = 0;
    double drawStartT_ = 0.0, drawStartF_ = 0.0;
    int drawEndX_ = 0, drawEndY_ = 0;   // live end point (pixels)
    int lastFreeX_ = 0, lastFreeY_ = 0;  // freehand decimation in pixels
    std::vector<std::pair<double, double>> freePts_;   // (tSecs, fHz) path

    // Editing drawings (selected in the Drawing panel or by a click here):
    // their box carries four corner handles - drag one to resize, drag inside
    // the box to move. Worked out in the pixels of one channel row, then
    // mapped back to time x frequency; kept inside the spectrogram.
    enum class DrawEdit { none, move, resize };
    DrawEdit drawEdit_ = DrawEdit::none;
    int drawEditHandle_ = -1;                // 0 top-left, 1 top-right, 2 bottom-right, 3 bottom-left
    juce::Rectangle<int> drawEditRow_;       // the channel row the gesture maps through
    juce::Point<int> drawEditGrab_;
    juce::Rectangle<float> drawEditBox_;     // the selection's box when the gesture started
    std::vector<int> drawEditItems_;
    std::vector<DrawingItem> drawEditOrig_, drawEditLive_;
    bool drawEditMoved_ = false;
    void beginDrawingEdit (DrawEdit mode, int handle, juce::Rectangle<int> row, juce::Point<int> p);

    // The text typed in place (beginTextEdit): a transparent editor shows the
    // caret and the selected characters; drawDrawings draws the text itself.
    std::unique_ptr<juce::TextEditor> textEdit_;
    bool textEditActive_ = false;
    int textEditItem_ = -1;          // the drawing edited, -1 for a new text
    DrawingItem textEditOrig_;       // that drawing as it was (a new one: its anchor and style)
    int textEditDocId_ = -1;         // the document it belongs to (FileDoc::id)
    int textEditRow_ = 0;            // index of the channel row it is typed in
    /** Puts the editor over the text (from paint and after each change). */
    void placeTextEdit();
    /** The edited drawing's index now (the list may have moved), -1. */
    int textEditTarget() const;
    std::vector<DrawingItem> transformedDrawings (juce::Point<int> p) const;
public:
    /** The channel row containing y (empty when none). */
    juce::Rectangle<int> rowAt (int y) const;
    /** A drawing's box on screen, in channel row `row`. */
    juce::Rectangle<float> drawingScreenBox (const DrawingItem& it, const juce::Rectangle<int>& row) const;
    /** The box of the selected drawings in `row` (the live ones during a
        move or resize); empty without a selection. */
    juce::Rectangle<float> selectionScreenBox (const juce::Rectangle<int>& row) const;
    /** The top-most visible drawing whose stroke (or text) is under p, -1. */
    int drawingHit (juce::Point<int> p, const juce::Rectangle<int>& row) const;
    /** The corner handle of the selection's box under p (0..3), or -1. */
    int drawingHandleAt (juce::Point<int> p, const juce::Rectangle<int>& row) const;
    bool isEditingDrawing() const noexcept { return drawEdit_ != DrawEdit::none; }
private:

    bool showOwnTimeRuler = true;
    bool showMarkerTitles = true;   // false while the waveform is stacked above
    int tablesTopInset = 0;   // reserved strip below the top ruler (tables track)
    // Offscreen export layout: when set, plotRect()/rulerH()/layoutWidth() /
    // layoutHeight() address this rectangle instead of the component bounds.
    // Only ever set on the message thread, for the duration of one
    // preparePngExport() call.
    bool haveExportLayout_ = false;
    juce::Rectangle<int> exportLayout_;
    int exportRulerH_ = 0;   // time-ruler strip of the export canvas (0 = no axes)
    SpectralEngine& spectral;
    double viewStart = 0, viewEnd = 10;
    double freqMin = 20.0, freqMax = 20000.0;   // local frequency axis limits
    std::vector<int> channels;
    bool stereoPan_ = false;   // issue #97
    juce::Range<double> selection{ 0, 0 };
    sc::selgain::Drag gainDrag_;   // the volume slider being dragged (issue #162)
    bool gainHover_ = false;
    int sectionHover_ = -1;   // the collapsible section whose icon is under the mouse (issue #283)
    // Issue #245: the Move tool's drag of the spectral selection.
    sc::seledit::Drag selEdit_;
    bool selEditActive_ = false;
    bool selEditMoved_ = false;   // left the press point (else a click: the playhead)
    int selEditRow_ = -1;         // the channel row it started in
    bool selectionEditMouseDown (const juce::MouseEvent& e);
    void selectionEditMouseDrag (const juce::MouseEvent& e);
    void selectionEditMouseUp (const juce::MouseEvent& e);
    double playhead = 0;
    const std::vector<Marker>* markerList = nullptr;
    bool dirty = true;
    bool imageDirty = true; // spectral image needs recomputation (vs overlay-only repaint)

    Settings settings_;

    // Interaction state
    enum class DragMode { None, Select, Pan, TimePan, VPan, ZoomDrag,
                          Marquee, Lasso, Paint, LineDrag,
                          LineEdit };   // a finished Line's bar handle (#179)
    DragMode dragMode = DragMode::None;
    int dragStartX = 0;
    int dragStartY = 0;
    double dragStartTime = 0.0;
    int panLastX = 0;   // last delivered cursor x during time panning
    int panLastY = 0;   // last delivered cursor y during frequency-axis panning
    juce::Rectangle<int> zoomRect;   // right-drag box-zoom rubber band
    bool haveZoomRect = false;

    // Spectral-tool drag state (committed to app.doc()->spectralSel on mouseUp).
    // Plain drag replaces the selection, SHIFT adds, CTRL subtracts.
    bool toolSubtract = false;
    bool toolReplace = true;
    double liveT0 = 0, liveT1 = 0, liveF0 = 0, liveF1 = 0;   // marquee (t,f) space
    std::vector<std::pair<double, double>> lassoPts;        // (tSecs, fHz)
    std::vector<std::pair<double, double>> strokePts;       // paintbrush path
    int toolRow = -1;                                       // channel row of the gesture
    // Rectangle / Lasso (issue #186): set once the pointer leaves the press point by more
    // than kToolClickSlopPx. A gesture that never does is a click: it moves the playhead
    // like the Time Range tool instead of committing a shape.
    bool toolMoved = false;
    static constexpr int kToolClickSlopPx = 3;

    // Paintbrush straight-line mode (ALT+click): a line from the last stroke's
    // end point (the anchor) to the current cursor position. The anchor is set
    // by every paint mouse-up (freehand drag or ALT+click line).
    bool haveLineAnchor = false;
    double lineAnchorT = 0.0, lineAnchorF = 0.0;
    double lineEndT = 0.0, lineEndF = 0.0;   // live end point while LineDrag
    int probeX = -1, probeY = -1;   // last cursor position (status-bar probe / brush)

    // Line tool (issue #179): the points placed so far, the channel row the
    // line is drawn in, the mouse (for the bar that follows it), and the bar
    // handle being dragged (its bar when the drag started).
    std::vector<SpectralShape::LineBar> lineDraft_;
    int lineRow_ = -1;
    bool lineSubtract_ = false, lineReplace_ = true;   // Ctrl / no Shift at the first click
    int lineMouseX_ = -1, lineMouseY_ = -1;
    LineHit lineEdit_, lineHover_;
    SpectralShape::LineBar lineEditStart_;
    std::vector<SpectralShape::LineBar> lineEditStartBars_;   // the whole line (Shift scales them all, #199)
    double lineEditGrabT_ = 0.0, lineEditGrabF_ = 0.0;
    LineSegHit lineInsertHover_;   // Shift near a line: where a click adds a point (#199)
    void lineMouseDown (const juce::MouseEvent& e);
    void lineEditDrag (const juce::MouseEvent& e);
    void updateLineInsertHover (juce::Point<int> p, juce::ModifierKeys mods);

    // Polygon lasso (issue #199): the corners placed so far, the channel row,
    // the add / subtract mode of the first click and the mouse (the edge
    // that follows it).
    std::vector<std::pair<double, double>> polyDraft_;
    int polyRow_ = -1;
    bool polySubtract_ = false, polyReplace_ = true;
    int polyMouseX_ = -1, polyMouseY_ = -1;
    bool swallowDoubleClick_ = false;   // a double-click's second press ended a polygon
    void polygonMouseDown (const juce::MouseEvent& e);
    /** The open path of the freehand lasso being drawn and the polygon being
        placed: no fill until they end (issue #199). */
    void drawLassoDrafts (juce::Graphics& g);

    // Alt with the Rectangle tool draws an ellipse (issue #199): at the press
    // and on every drag step.
    bool marqueeEllipse_ = false;

    /** A selection is being drawn or edited (a tool drag, a line or polygon
        being placed). */
    bool selectionGestureLive() const;
    /** That gesture will replace the selection (no Shift, no Ctrl): the
        previous one is no longer drawn (issue #199). */
    bool selectionGestureReplaces() const;
    void updateMouseCursor (juce::Point<int> p, juce::ModifierKeys mods);
    /** The brush's outline around (px, py) in view pixels (issue #201's
        round brush: an ellipse in linear frequency). */
    juce::Path brushOutline (int px, int py) const;
    /** The bar the next click would place (the mouse in the line's row);
        false when the mouse is outside the plot. */
    bool lineCursorBar (SpectralShape::LineBar& out) const;
    /** Issue #201: row `row`'s height and the seconds per pixel. */
    std::pair<int, double> roundScale (int row) const;
    /** Line bar b with its width set from its height (issue #201). */
    SpectralShape::LineBar roundLineBar (SpectralShape::LineBar b, int row) const;
    /** The round brush's half-width in seconds at each of pts (issue #201),
        painted in row toolRow at the current brush size. */
    std::vector<double> brushTimeRadii (const std::vector<std::pair<double, double>>& pts) const;
    /** The line being placed as a shape: its points plus, with withCursor,
        the bar under the mouse. kind stays Rect (nothing) below two bars. */
    SpectralShape lineDraftShape (bool withCursor) const;
    void syncLineDraftExtent();
    /** The finished Lines' bars with their handles and the line being placed
        (with the Line tool only). */
    void drawLineBars (juce::Graphics& g);

    // Harmonic markers (Spectral Controls panel): last mouseMove position while the
    // feature is active (-1 = mouse outside). Small white circles are drawn at the
    // harmonics of the frequency under the cursor - no lines.
    int harmMouseX = -1, harmMouseY = -1;
    // Model panel picking (issue #40): the mouse, for the guide.
    int modelMouseX = -1, modelMouseY = -1;
    void drawModelPickGuide (juce::Graphics& g);

    // Table overlay hover labels (spectrogram mode): collected on mouseMove,
    // cleared on mouseExit. tblHoverPos is the cursor position in view coords.
    juce::Point<float> tblHoverPos { -1.0f, -1.0f };
    std::vector<TableHoverLabel> tblHoverLabels;

    // Per-pixel boolean raster of the spectral selection (1 byte per view
    // pixel), rebuilt on every paint so subtractive shapes render as holes.
    std::vector<uint8_t> selMask;

    // Cached rendered image
    juce::Image cachedImage;
    bool haveImage = false;
    int imgW = 0, imgH = 0;
    double imgT0 = -1, imgT1 = -1;
    std::vector<std::pair<double, double>> imgGaps;   // the collapsed sections it was drawn with (issue #283)
    // Sample count at last render: a growing doc (recording) or in-place edit
    // must force a re-render even when the time window did not move.
    int64_t imgContentVer = -1;   // engine content version at last render

    // Single path for all time-window changes: updates state and notifies
    // MainWindow with the new range.
    void setWindow (double t0, double t1);

    // Renders the spectral content (one row per visible channel with dark
    // gaps) into an ARGB image of size w×h. Used by paint() and saveAsPng().
    // Returns false if cancelled mid-render.
    bool renderSpectralContent (juce::Image& img, const Settings& rs,
                                const std::atomic<bool>* cancel = nullptr);

    // The view state renderSpectralContent() reads, captured by value so an
    // export can render on a worker thread without touching the component.
    struct RenderSnapshot
    {
        std::vector<int> channels;
        bool stereoPan = false;             // one row: channels 0 + 1 (issue #97)
        double t0 = 0.0, t1 = 0.0;          // time window
        // Issue #283: the window's visible parts (real time) and their share
        // of the width; empty = all of [t0, t1] (no collapsed section in it).
        struct Piece { double t0 = 0.0, t1 = 0.0, f0 = 0.0, f1 = 1.0; };
        std::vector<Piece> pieces;
        double shownSpan = 0.0;             // the window's shown length (t1 - t0 without a fold)
        double fMin = 20.0, fMax = 20000.0; // frequency-axis limits
        double sampleRate = 0.0;
    };
    RenderSnapshot makeRenderSnapshot() const;
    static Settings effectiveSettingsFor (const Settings& base, int widthPx, int rowHeightPx,
                                          const RenderSnapshot& s);
    static bool renderSpectralRows (SpectralEngine& spectral, AudioEngine& audio,
                                    const RenderSnapshot& s, juce::Image& img,
                                    const Settings& rs, const std::atomic<bool>* cancel);

    // Resolves the settings to use when rendering one channel row: starts from
    // `base`, applies this view's live frequency-axis limits (which may have
    // been zoomed/panned since the panel last sent its settings), and in auto
    // mode replaces fftSize with chooseFftSize() for the current zoom levels
    // (multi-resolution: sets multiResTimeScale, issue #210).
    Settings effectiveSettingsForRender (const Settings& base, int widthPx, int rowHeightPx) const;

    void drawTimeRuler (juce::Graphics& g);
    juce::StringArray rulerLabels_;
    void drawFrequencyRuler (juce::Graphics& g);

    // 1/3 octave band overlay (View > Show 1/3 Octave Grid): thin white
    // dashed lines at each IEC 61260-1 band border plus the band's centre
    // frequency written in white between them, on the axis side of the plot.
    // Lines fade out as a band's on-screen height shrinks below ~12 px and
    // stop entirely below 5 px, so a fully zoomed-out view stays uncluttered.
    void drawThirdOctaveGrid (juce::Graphics& g);
    void drawOverlays (juce::Graphics& g);

    // Draws the active doc's drawings plus (optionally) the live in-progress
    // preview on every visible channel row. Exports pass false so only
    // committed items are baked into the image.
    void drawDrawings (juce::Graphics& g, bool includeLivePreview = true);

    // Mirror a live tool shape's time extent into the shared time selection.
    void syncToolTimeExtent (juce::Range<double> ext);

    // Move/Scale selection gesture helpers: SHIFT locks to the axis with the
    // larger screen-space delta from the reference point; updates push the
    // transformed session-start snapshot into the active doc live.
    Application::AxisLock axisLockForEvent (const juce::MouseEvent& e) const;
    void updateSelGestureFromEvent (const juce::MouseEvent& e);
    int64_t selGestLastClickMs = 0;   // guards mouseDoubleClick after a gesture click
    // Draws a spectral selection's shapes (plus an optional live preview
    // shape), evaluated together as one ordered boolean list in every channel
    // row. fillCol/edgeCol let the caller recolour - used for the amber
    // overlays of stored selections highlighted from the Selection panel.
    void drawSpectralShapes (juce::Graphics& g,
                             const std::vector<SpectralShape>& committedIn,
                             const SpectralShape* live,
                             juce::Colour fillCol,
                             juce::Colour edgeCol);
    void zoomAtX (int x, double factor);
    void panByTime (double dt);
    /** Half-speed vertical grab measured from the last delivered cursor y
        (panLastY advances), shared by the frequency-axis drag and the
        middle-drag. Log axes shift in log space. */
    void panFrequencyByCursorY (int y);
    void panFrequencyBy (double fraction);   // Shift + wheel / trackpad over the axis (#211)
    int wheelRowHeight (int y) const;        // the channel row at y (or the first), in pixels
    void applyWheelAction (const sc::wheel::Action& a, const juce::MouseEvent& e);
    void zoomFreqAtY (float y, double factor);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectralView)
};
