#pragma once
// SpectroCraft - Waveform view component (own time window + vertical zoom,
// amplitude axis on the left or right, time ruler at the top or bottom)
#include <JuceHeader.h>
#include "SessionOverlay.h"
#include "Application.h"
#include "MarkerManager.h"
#include "SelectionGain.h"   // the volume slider on a selection (issue #162)
#include "TablesTrack.h"   // sc::tables::CursorLabel (table value readouts, issue #155)
#include "TimeFormat.h"   // time / ruler / scale-label text helpers (UI-free)
#include "WheelGestures.h"  // wheel / trackpad gestures (issue #211)
#include "CollapsibleSectionsView.h"   // collapsible sections on the time ruler (issue #283)
#include <vector>
#include <cstdint>
#include <functional>

class WaveformView : public juce::Component,
                      public juce::SettableTooltipClient
{
public:
    explicit WaveformView (Application& app);
    ~WaveformView();

    void paint (juce::Graphics&) override;
    /** The channel labels explain their click (mute / solo); elsewhere the
        settable tooltip (normally none). */
    juce::String getTooltip() override;
    void resized() override;

    // Mouse interaction: left-drag = select, middle-drag = pan BOTH axes
    // (time horizontally, amplitude vertically; half cursor speed, same feel
    // as dragging the axis strips), right-drag = box-zoom (drag on the track
    // -> BOTH axes: time from the box's x span + amplitude from its y span;
    // drag starting on the left amplitude axis -> vertical only; drag starting
    // on the top time ruler -> horizontal only), plain right-click = context
    // menu, wheel over the plot or time ruler = horizontal zoom at cursor,
    // Shift+wheel / trackpad swipe = time pan, wheel over the amplitude axis =
    // vertical zoom, Shift+wheel / trackpad swipe there = amplitude pan,
    // pinch = zoom (#211),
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

    // Reset the view to a time range (file open / fit).
    void setViewRange (double t0, double t1) { setWindow (t0, t1); }
    void setVerticalZoom (double z)
    {
        if (z != vZoom) { vZoom = z; dirty = true; repaint(); }
    }

    // Set the visible amplitude window directly: [lo, hi] in amplitude units
    // (the vertical scrollbar drives this). The centre becomes the offset and
    // the span sets the zoom.
    void setVerticalRange (double lo, double hi)
    {
        vOffset = std::clamp ((lo + hi) * 0.5, -2.0, 2.0);
        const double span = std::max (1e-6, hi - lo);
        setVerticalZoom (std::clamp (2.0 / (0.9 * span), 0.05, 64.0));
    }

    // Reset the vertical axis to full scale centred on zero.
    void resetVerticalZoom();

    // Pixels per unit amplitude for one row at the current zoom (tests).
    double rowAmpPx() const
    {
        const auto pr = plotRect();
        int visCount = 0;
        for (int ch = 0; ch < app.audioEngine().numChannels(); ++ch)
            if (ch < (int) chanVis.size() && chanVis[ch]) ++visCount;
        return std::max (1e-6, (double) channelRowHeight (pr.getHeight(), visCount) * 0.45
                         * (double) vZoom);
    }

    /** Dark separator between channel rows (same colour as the axis).
        Shared layout rule for paint, hit-testing and the amplitude axis; the
        spectral view uses an identical scheme. */
    static constexpr int kChannelRowGap = 5;
    static int channelRowHeight (int h, int nRows)
    {
        if (nRows <= 0 || h <= 0) return 0;
        const int gap = (nRows > 1) ? kChannelRowGap : 0;
        return std::max (1, (h - gap * (nRows - 1)) / nRows);
    }
    /** One rectangle per visible channel inside a w×h plot area: rows are
        separated by kChannelRowGap pixels of background colour. */
    static std::vector<juce::Rectangle<int>> channelRowRects (int w, int h, int nRows)
    {
        std::vector<juce::Rectangle<int>> rects;
        if (nRows <= 0 || h <= 0) return rects;
        const int gap = (nRows > 1) ? kChannelRowGap : 0;
        const int baseRowH = channelRowHeight (h, nRows);
        for (int r = 0; r < nRows; ++r)
        {
            const int y0 = r * (baseRowH + gap);
            // The last row absorbs any rounding remainder so the rows plus
            // gaps fill the area exactly.
            const int rh = (r == nRows - 1) ? std::max (baseRowH, h - y0)
                                            : baseRowH;
            rects.push_back ({ 0, y0, w, std::min (rh, h - y0) });
        }
        return rects;
    }
    void setSelection (juce::Range<double> s)
    {
        if (s != selection) { selection = s; dirty = true; repaint(); }
    }
    void setMarkers (const std::vector<Marker>* m)
    {
        if (m != markerList) { markerList = m; repaint(); }
    }
    void setPlayhead (double t)
    {
        if (t == playhead) return;
        // Only the playhead line moves: repaint the old and new columns, not
        // the whole view (called at 30 Hz during playback).
        repaintPlayheadColumn (timeToX (playhead));
        playhead = t;
        dirty = true;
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
    void setVisibleChannels (const std::vector<int>& chs);

    // Keyboard-shortcut helpers (applied by MainWindow to both views).
    void zoomHorizontalAtCenter (double factor);   // <1 zoom in, >1 zoom out
    void zoomVerticalBy (double factor);           // <1 zoom in, >1 zoom out
    void fitAll();

    // Visible half-amplitude at a row edge (for the vertical scrollbar):
    // 1.0 means full scale fits exactly in the row height.
    double getVisibleAmpHalf() const { return 1.0 / (0.9 * vZoom); }
    // Current vertical offset: the amplitude value sitting at each row's centre.
    double getVerticalOffset() const { return vOffset; }

    // Notify MainWindow that the time window changed: (newStart, newEnd).
    // MainWindow applies it to BOTH views so they always show the same range.
    std::function<void(double t0, double t1)> onChange;
    // Notified when the local vertical zoom changes (wheel / keys / fit).
    std::function<void()> onVerticalZoomChanged;
    /** The right-click menu: zoom, edit, Scale..., and Show Grid (issue #328)
        when onAmpAxis, the vertical axis. sessionClip / sessionLane: the
        session file and track under the mouse, -1 for none. */
    static juce::PopupMenu contextMenuFor (Application& app, bool onAmpAxis, int sessionClip = -1, int sessionLane = -1);
    // Right-click context menu action selected (ContextMenuIDs); handled by MainWindow.
    std::function<void(int)> onContextAction;
    // Status-bar probe: cursor time + amplitude under the mouse (empty clears).
    std::function<void(const juce::String&)> onCursorInfo;
    /** A sample-dot edit (setting one sample's amplitude) that the app refused:
        the reason goes here (status bar). */
    std::function<void(const juce::String&)> onEditError;
    /** Document time under the mouse while it is over the plot (moving or
        dragging), -1 once it leaves: the Video window follows it. */
    std::function<void(double)> onHoverTime;

    // Tables panel alignment flow: while set, a left click inside this view is
    // consumed as an alignment reference point and reported with its time and
    // the clicked height twice: as an amplitude (tied to the samples, it
    // follows the vertical zoom / pan) and as a fraction of the row's height
    // (the overlay's units when not tied) - the parameter's "Tied to
    // samples" picks one (issue #155).
    std::function<void(double tSecs, double tiedValue, double heightValue)> onAlignClick;
    /** The alignment points clicked so far here (time, amplitude), drawn with
        the round orange indicator while onAlignClick is set (issue #155). */
    std::vector<std::pair<double, double>> alignMarks;

    /** Issue #162: the small volume slider on the selection. Releasing a drag
        of it reports the chosen gain (MainWindow applies it with soft edges,
        Application::applySoftSelectionGain). */
    std::function<void (double gainDb)> onSelectionGain;
    /** Where the small slider is drawn (empty when there is none). */
    juce::Rectangle<int> selectionGainHandle() const;
    const sc::selgain::Drag& selectionGainDrag() const { return gainDrag_; }

    /* While app.refClickTarget is armed for an amplitude axis, a left click
       inside the plot places the reference point instead of seeking: it is
       reported as (time, clicked amplitude) so the Scale form can turn it into
       a scale factor. The same flow the spectrogram already has. */
    std::function<void(double tSecs, double value)> onRefClickPlaced;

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

    /** Which drawing path a zoom takes (see the thresholds at the top of
        WaveformView.cpp). Exposed so the tests can pin the zoom levels where
        the exact per-sample drawing takes over from the min/max mipmaps.
        @param samplesInView samples between the view's start and end
        @param plotWidth     plot width in pixels (the number of columns)
        @param finestFactor  factor of the mipmap level covering this zoom,
                             or -1 when no level covers it. */
    enum class RenderMode { Polyline, ExactColumns, Mipmap };
    static RenderMode chooseRenderMode (int64_t samplesInView, int plotWidth,
                                        int64_t finestFactor);

    // ---- Sample-level view (deep zoom) -------------------------------------------------
    // Below kSampleDotMaxSamples visible samples the waveform is drawn as one
    // dot per sample; a dot can be dragged to set that sample's amplitude and
    // the sample under the mouse is highlighted with its value.
    static constexpr int64_t kSampleDotMaxSamples = 60;
    /** True when the visible range is short enough to draw/edit single samples. */
    bool sampleDotsVisible() const;
    /** Sample index whose dot sits nearest to a pixel column (-1 when the view
        is not in sample-dot mode or the file is not loaded). */
    int64_t sampleIndexAtX (int x) const;
    /** Channel whose row contains an absolute y (-1 outside the plot). */
    int channelAtRowY (int y) const;
    /** x of a sample's dot - the same mapping the dots are drawn with, and the
        inverse of sampleIndexAtX() (-1 when the index is outside the view). */
    float sampleDotXFor (int64_t idx) const;
    /** Amplitude value at a pixel y inside a channel's row - the inverse of the
        mapping paintChannel() draws with (same as the cursor probe). */
    double ampValueAtY (int y, int ch) const;
    /** Value of a sample as it is currently drawn (the live drag preview while
        that sample is being dragged). False when out of range. */
    bool sampleValue (int ch, int64_t idx, double& out) const;
    /** Sample highlighted under the mouse / being dragged (-1 when none). */
    int64_t getHoveredSample() const { return hoverSampleIdx; }
    int getHoveredSampleChannel() const { return hoverSampleCh; }

    // Axis/ruler placement (View menu): the vertical axis sits on the left by
    // default and can be moved to the right; the time ruler sits at the top
    // by default and can be moved to the bottom. Both apply to both tracks.
    bool axisOnRight() const { return app.settings.trackAxisOnRight; }
    bool rulerAtBottom() const { return app.settings.trackRulerAtBottom; }
    // When both views are stacked only one of them draws the shared time
    // ruler: the top view when it is at the top, the bottom view (the
    // spectrogram) when it is at the bottom. The other hides its strip and
    // expands into that space.
    void setShowTimeRuler (bool show)
    {
        if (show != showTimeRuler) { showTimeRuler = show; repaint(); }
    }
    bool showsTimeRuler() const { return showTimeRuler; }
    // When both views are stacked, marker titles only appear on the
    // spectrogram; a lone waveform view keeps its own. The delimiter lines
    // stay in both.
    void setShowMarkerTitles (bool show)
    {
        if (show != showMarkerTitles) { showMarkerTitles = show; repaint(); }
    }
    bool showsMarkerTitles() const { return showMarkerTitles; }
    // Hit tests for the two chrome strips (full component height/width).
    /** Horizontal space reserved for the vertical axes: shared with the
        spectrogram and the dedicated tables track (the widest one wins). */
    int axisW() const { return app.axisStripWidth(); }
    /** Height of the time-ruler stack: the normal ruler plus one narrower
        strip per extra visible time axis. */
    int rulerH() const { return showTimeRuler ? app.rulerStackHeight() : 0; }

    bool onAxisX (int x) const
    {
        const int w = axisW();
        return axisOnRight() ? x >= getWidth() - w : x < w;
    }
    bool onRulerY (int y) const
    {
        if (!showTimeRuler) return false;
        const int h = rulerH();
        return rulerAtBottom() ? y >= getHeight() - h : y < h;
    }

    /** The channel whose number label (left of its row, "L"/"R" for stereo)
        is at p, -1 when none. A click there mutes/unmutes the channel's
        playback; Ctrl+click (Cmd+click on macOS) solos it. */
    int channelAtLabel (juce::Point<int> p) const;

    /** Label for the zero line (amplitude 0) per vertical scale mode:
        "-inf" in dB, "0.000" in Normalized, "0" in Wav Units / sample mode.
        Exposed for unit tests. */
    static juce::String zeroLineLabel (int waveVScaleMode);

    juce::Rectangle<int> plotRect() const
    {
        // The axis strip always takes axisW() of horizontal space and the
        // ruler stack rulerH() of vertical space; only their sides change with
        // the View menu choices. When the ruler is hidden (stacked dual view),
        // the plot fills the whole height.
        const int w = axisW();
        const int rh = showTimeRuler ? app.rulerStackHeight() : 0;
        const int x0 = axisOnRight() ? 0 : w;
        if (!showTimeRuler)
            return { x0, 0,
                     std::max (1, getWidth() - w),
                     std::max (1, getHeight()) };
        // When the ruler is at the top and a dedicated tables track sits
        // below it, that strip's height is reserved inside this view.
        const int inset = topTracksInset();
        const int ruY = rulerAtBottom() ? 0 : rh + inset;
        return { x0, ruY,
                 std::max (1, getWidth() - w),
                 std::max (1, getHeight() - rh - inset) };
    }

    /** The strip kept under the top time ruler for the dedicated tracks (Music
        Sheet, Tables; setTablesTopInset): 0 unless this view draws the ruler at
        the top. */
    int topTracksInset() const
    {
        return (!rulerAtBottom() && showTimeRuler) ? tablesTopInset : 0;
    }
    /** The y the top ruler stack hangs from: the top of that strip, the plot's
        top without one. Issue #295: the stack was drawn just above the plot,
        under the tracks, and its own band at the top stayed empty. */
    int rulerAnchorTop() const { return plotRect().getY() - topTracksInset(); }
    /** The main time ruler's labels as last drawn, left to right (tests). */
    const juce::StringArray& rulerLabels() const noexcept { return rulerLabels_; }

    /** Reserves `px` pixels below the top time ruler for the dedicated tables
        track (MainWindow places it there when the ruler is at the top). */
    void setTablesTopInset (int px)
    {
        const int v = std::max (0, px);
        if (v != tablesTopInset) { tablesTopInset = v; dirty = true; repaint(); }
    }

    static constexpr int kRulerH = 24;  // top time ruler height

private:
    // Video window: reports the time under the mouse through onHoverTime
    // (inside the plot while moving; clamped to it while dragging).
    void reportHoverTime (const juce::MouseEvent& e, bool dragging);
    // Absolute-coordinate row rectangles for the visible channels, spanning
    // the full component width so drags starting on the axis strip hit-test.
    std::vector<juce::Rectangle<int>> absRowRects() const;
    // Visible row index containing absolute y (-1 outside the plot); gaps map
    // to the row below, like the cursor probe.
    int rowAtY (int y) const;
    // Channel label text ("L"/"R" for stereo, else the 1-based number) and
    // where it is drawn for a row centred at centreY: the outer edge of the
    // axis strip, clear of the tick labels next to the plot.
    juce::String channelLabel (int ch) const;
    juce::Rectangle<int> channelLabelBounds (int ch, int centreY) const;

    Application& app;   // audio data read live via app.audioEngine() (active doc)
    sc::session::MoveGesture sessionMove_;   // Selection > Move drag
    sc::session::TrimGesture sessionTrim_;   // ... or an edge of a file: trims it (Shift: repeats it, #273)
    sc::session::LoopGesture sessionLoop_;   // ... or a repeated file's indicator: its repeated length (#273)
    bool showTimeRuler = true;   // stacked dual view: only one view draws it
    bool showMarkerTitles = true;   // suppressed while the spectrogram is stacked below
    double viewStart = 0, viewEnd = 10, vZoom = 1;
    double vOffset = 0;   // amplitude value at each row's centre (vertical pan)
    int tablesTopInset = 0;   // reserved strip below the top ruler (tables track)
    juce::Range<double> selection{ 0, 0 };
    sc::selgain::Drag gainDrag_;   // the volume slider being dragged (issue #162)
    bool gainHover_ = false;
    double playhead = 0;
    const std::vector<Marker>* markerList = nullptr;   // same overlay as the spectral view
    std::vector<uint8_t> chanVis;
    bool dirty = true;

    // Interaction state
    enum class DragMode { None, Select, Pan, VPan, TimePan, ZoomDrag, SampleEdit };
    DragMode dragMode = DragMode::None;
    int dragStartX = 0;
    int dragStartY = 0;
    double dragStartTime = 0.0;
    int panLastX = 0;   // last delivered cursor x during time panning
    int panLastY = 0;   // last delivered cursor y during vertical-axis panning
    juce::Rectangle<int> zoomRect;   // right-drag box-zoom rubber band
    bool haveZoomRect = false;

    // Sample-dot interaction (deep zoom, see kSampleDotMaxSamples).
    int64_t hoverSampleIdx = -1;   // sample under the cursor: larger hollow ring
    int sectionHover_ = -1;        // the collapsible section whose icon is under the mouse (issue #283)
    /** The window's visible parts (issue #283: around the collapsed sections),
        as sample ranges drawn over plot columns [x, x + w). One piece without
        a collapsed section in view: the whole window as before. */
    struct SamplePiece { int64_t s0 = 0, s1 = 0; int x = 0, w = 0; };
    std::vector<SamplePiece> samplePieces() const;
    int hoverSampleCh = -1;
    int64_t editSampleIdx = -1;    // sample being dragged
    int editSampleCh = -1;
    float editPreviewVal = 0.0f;   // live value while dragging (committed on mouseUp)
    float editOriginalVal = 0.0f;  // its value when the grab began (a no-move press is a seek)

    // Sample under the cursor, if any (dot mode only); updates the highlight.
    void updateHoverSample (int x, int y);
    // Draws the per-sample dots of one channel's visible range and the
    // highlighted sample's value readout.
    void paintSampleDots (juce::Graphics& g, int ch, int chanY, int chanH,
                          float center, float amp, const std::vector<float>& buf,
                          int64_t s0, int64_t s1);

    // Single path for all time-window changes: updates state and notifies
    // MainWindow with the new range.
    void setWindow (double t0, double t1)
    {
        if (t0 != viewStart || t1 != viewEnd)
        {
            viewStart = t0;
            viewEnd = t1;
            dirty = true;
            // The sample highlight follows a cursor position, not a window: a
            // zoom or a pan would leave it on a different sample.
            hoverSampleIdx = -1;
            hoverSampleCh = -1;
            repaint();
            if (onChange) onChange (viewStart, viewEnd);
        }
    }

    void paintChannel (juce::Graphics& g, int ch, int chanY, int chanH, float center, float amp);
    void paintChannelPiece (juce::Graphics& g, int ch, int chanY, int chanH, float center, float amp,
                            const SamplePiece& piece);
    void drawTablesOverlay (juce::Graphics& g);
    /** Table overlay readouts (issue #155): the raw values of the curves near
        the cursor, drawn next to it (sc::tables::drawCursorLabels). */
    void collectTableHoverLabels (int mouseX, int mouseY);
    std::vector<sc::tables::CursorLabel> tblHoverLabels;
    float tblHoverX = -1.0f;
    /** The y of overlay value v in a row centred at `center` of height rowH:
        tied to the samples (amplitude, with the vertical zoom / pan) or to
        the row's height (issue #155). */
    float overlayY (double v, bool tied, float center, float rowH) const;
    void drawRuler (juce::Graphics& g);
    juce::StringArray rulerLabels_;
    /** The amplitude grid lines alone, drawn BEFORE the waveforms so they sit
        behind the signal (the labels stay in drawAmplitudeAxis). */
    void drawAmplitudeGrid (juce::Graphics& g, const std::vector<juce::Rectangle<int>>& rows,
                            const std::vector<int>& rowChans);
    /** rowChans[r] = channel index displayed in row r (per-channel scales). */
    void drawAmplitudeAxis (juce::Graphics& g, const std::vector<juce::Rectangle<int>>& rows,
                            const std::vector<int>& rowChans);
    void zoomAtX (int x, double factor);
    void panByTime (double dt);
    /** Half-speed vertical grab measured from the last delivered cursor y
        (panLastY advances), shared by the axis drag and the middle-drag. */
    void panAmplitudeByCursorY (int y);
    void panAmplitudeBy (double fraction);   // Shift + wheel / trackpad over the axis (#211)
    int wheelRowHeight() const;              // one channel row's height, in pixels
    void applyWheelAction (const sc::wheel::Action& a, const juce::MouseEvent& e);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WaveformView)
};
