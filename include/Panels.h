#pragma once
// SpectroCraft - Left-side panels
#include <JuceHeader.h>
#include "Application.h"
#include "FilterEQ.h"
#include "Envelope.h"
#include "PythonScripts.h"
#include "Measures.h"   // headless spectrum / 1/3-octave / curve computations
#include "SplitterStyle.h"   // the shared 6 px separator bar with its 3-line grip
#include "CellEditor.h"      // edit a list cell in place (issue #94)
#include "LineRows.h"        // list entries on several rows (issue #161)
#include "ColumnWidths.h"    // resizable list columns, the last one filling the rest (issue #183)
#include "ListSearch.h"      // the Markers / Selection lists' search field (issues #262, #264)

#include <array>
#include <atomic>
#include <cmath>
#include <memory>

/** Formats seconds as M:SS.mmm (e.g. 0:04.536) */
juce::String formatTimeCode (double secs);

// ------------------------------------------------- Draggable view divider

/** Thin horizontal bar that lets the user drag to resize the waveform /
    spectral views against each other. Reports absolute mouse Y via onDrag.
*/
class ViewSplitter : public juce::Component,
                       public juce::SettableTooltipClient
{
public:
    ViewSplitter() = default;

    // false = horizontal bar between stacked views (up/down grip),
    // true  = vertical bar between side-by-side areas (left/right grip).
    bool vertical = false;

    std::function<void (const juce::MouseEvent&)> onDrag;
    std::function<void ()> onPress;     // optional: called on mouseDown, before onDrag
    std::function<void ()> onRelease;   // optional: called when the drag ends

    void paint (juce::Graphics& g) override
    {
        sc::ui::drawSplitterGrip (g, getLocalBounds().toFloat(), vertical);
    }

    // The resize arrow as soon as the mouse is over the bar, not only once
    // it is pressed: the cursor says what a press does.
    juce::MouseCursor getMouseCursor() override
    {
        return vertical ? juce::MouseCursor::LeftRightResizeCursor
                        : juce::MouseCursor::UpDownResizeCursor;
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (onPress) onPress ();
        if (onDrag) onDrag (e);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (onDrag) onDrag (e);
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (onRelease) onRelease ();
    }

private:
    JUCE_DECLARE_NON_COPYABLE (ViewSplitter)
};

// ---------------------------------------------------------------- Files panel

// Lists every loaded file with its actual properties. Double-clicking a row
// makes that file active (loads it into the views + marker list); right-click
// offers Activate/Close.
class FileListPanel : public juce::Component
{
public:
    explicit FileListPanel (Application& app);
    void paint (juce::Graphics& g) override;
    void resized() override;
    void refresh(); // call after file open/close

    // Set by MainWindow to trigger the Open dialog
    std::function<void()> onOpenRequested;

    /** "Scale…": open the Scale form for this document (the form replaced the
        old "Set Unit and Scale" dialog). Without it the panel falls back to
        that dialog, which the tests still exercise. */
    std::function<void(int docIndex)> onScaleRequested;

    // Right-click "Close Panel": set by MainWindow, invoked from this panel's
    // context menus. requestClose() is the testable entry point.
    std::function<void()> onCloseRequested;
    void requestClose() { if (onCloseRequested) onCloseRequested(); }

    /** Builds the "Set Unit and Scale" calibration dialog for one document.
        The caller owns and deletes the returned window (unit tests inspect it
        without running the modal loop). */
    juce::AlertWindow* createScaleDialog (FileDoc& d);

    /** Applies confirmed scale-dialog values to a document: unit None clears
        the calibration; equal per-channel values collapse into one shared
        full-scale value, differing ones are stored per channel. Returns false
        when any value is not positive (unit None always succeeds). */
    static bool applyScaleValues (FileDoc& d, ScaleCalibration::Unit unit,
                                  const std::vector<double>& vals);

    /** Closes document i (Close button / row menu): refuses while a background
        job runs and asks before discarding unsaved changes, like File > Close. */
    void closeDoc (int i);

    /** Row menu > "Set Unit and Scale...": runs createScaleDialog() modally
        (keyboard focus goes to the first full-scale field once the window is
        showing, or to the unit combo while the unit is None) and applies the
        confirmed values. Public for the unit tests. */
    void showScaleDialog (int row);

private:
    Application& app;
    juce::TextButton openBtn, closeBtn;
    int listScroll = 0;   // first visible row (mouse-wheel scrolling)

    static constexpr int kRowH = 32;      // two text lines per file entry
    static constexpr int kListTop = 34;   // button strip height above the list

    void mouseDown (const juce::MouseEvent& e) override;        // right-click = menu
    void mouseDoubleClick (const juce::MouseEvent& e) override; // activate the file
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override; // scroll

    juce::Rectangle<int> rowRect (int i) const;
    int rowAt (int x, int y) const;       // -1 when no row is under the point
    void activateDoc (int i);
    void showFileMenu (int row);
    void openContainingFolder (int row);

    JUCE_DECLARE_NON_COPYABLE (FileListPanel)
};

// ------------------------------------------------- History panel
// Lists every undo state of the ACTIVE file, oldest first:
//   row 0      = "Loaded <file name>" (the state right after opening),
//   rows 1..N  = one per recorded edit action ("Deleted samples", ...).
// The row matching the current state is highlighted; rows beyond it are
// dimmed (they can be redone). Clicking any row jumps straight to that
// state, undoing or redoing as many steps as needed in one go.
class HistoryPanel : public juce::Component
{
public:
    explicit HistoryPanel (Application& app);
    void paint (juce::Graphics& g) override;
    void refresh();   // rebuild the row list from the active doc's undo stacks

    // Set by MainWindow: called with a target STATE index (0 = right after
    // file load, N = end of history). The window undoes/redo-es to it.
    std::function<void(int)> onJumpToState;

    // Right-click "Close Panel": set by MainWindow. requestClose() is the
    // testable entry point.
    std::function<void()> onCloseRequested;
    void requestClose() { if (onCloseRequested) onCloseRequested(); }

    // Unit-test accessors.
    int numRows() const { return (int) rows_.size(); }
    juce::String rowText (int i) const { return rows_[(size_t) i].text; }
    /** "14:21:09  api:claude-code" for edits made through AI control; empty
        for the load row and for edits made in the window. */
    juce::String rowDetail (int i) const { return rows_[(size_t) i].detail; }
    bool rowIsFuture (int i) const { return rows_[(size_t) i].future; }
    int currentState() const { return currentState_; }

private:
    Application& app;
    struct Row { juce::String text; bool future = false; juce::String detail; };
    std::vector<Row> rows_;
    int currentState_ = 0;   // number of applied actions (== undo stack size)
    int scroll_ = 0;         // first visible row

    static constexpr int kHeaderH = 24;
    static constexpr int kRowH = 20;

    juce::Rectangle<int> listArea() const;
    juce::Rectangle<int> rowRect (int i) const;
    int rowAt (int x, int y) const;   // -1 when no row is under the point

    void mouseDown (const juce::MouseEvent& e) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    JUCE_DECLARE_NON_COPYABLE (HistoryPanel)
};

// ------------------------------------------------- Frequency Analysis panel
// The FFT size / window / axis here are INDEPENDENT of the spectrogram's
// settings: this panel analyses a short region around the selection or the
// playhead with its own parameters.

/** Snapshot overlay button (1..8).
    Its background always shows the colour of the curve it reproduces:
      - toggled ON  -> full curve colour + thick white border (most obvious),
      - OFF but a value is stored -> dimmed curve colour,
      - OFF and empty            -> very dark tint of the curve colour.
*/
// Note: juce::Button already implements SettableTooltipClient, so setTooltip()
// is available without adding the base class again.
class SnapshotButton : public juce::Button
{
public:
    // Needed for the value-initialised snapBtns[8] array. Defined out-of-line
    // because juce::Button's constructor takes no default argument.
    SnapshotButton();

    void setCurveColour (const juce::Colour& c) { col = c; repaint(); }

    // Whether this slot currently holds stored data (affects the look and
    // is kept in sync by FFTAnalysisView).
    void setStored (bool s)
    {
        if (stored != s) { stored = s; repaint(); }
    }
    bool isStored() const { return stored; }

    // Right-click on the button (Ctrl+click on macOS too): its context menu
    // (Re-store from Current Analysis / Select Data / Convert to Marker /
    // Clear / Clear All; issue #246).
    std::function<void()> onRightClick;

    void paintButton (juce::Graphics& g, bool shouldDrawButtonAsHighlighted,
                      bool /*shouldDrawButtonAsDown*/) override;
    void mouseDown (const juce::MouseEvent& e) override;

private:
    juce::Colour col = juce::Colours::grey;
    bool stored = false;
};

class FFTAnalysisView : public juce::Component
{
public:
    explicit FFTAnalysisView (Application& app);
    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent&) override;
    // Right-click = context menu / right-drag box zoom; left-drag on the
    // bottom Hz axis or right level axis pans that range; wheel zooms.
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

    // Right-click "Close Panel": set by MainWindow. requestClose() is the
    // testable entry point.
    std::function<void()> onCloseRequested;
    void requestClose() { if (onCloseRequested) onCloseRequested(); }

    // Called by MainWindow while playing: forces a recompute on state change
    // (during playback with no selection the panel tracks the cursor).
    void setFollowPlayhead (bool f);

    // Recompute the spectrum if the analysis region changed. Public so that
    // a single click in either view can refresh the panel immediately.
    void recomputeIfNeeded();

    /** Re-reads the per-file Frequency Analysis settings from app.settings
        into the panel's combos (called by MainWindow when switching to a
        document whose saved settings differ). No-op when nothing changed. */
    void resyncFromSettings();

    // Snapshot button semantics (also used by unit tests):
    //   - empty slot:  a click stores the currently analysed time segment
    //                  into slot i and shows its curve;
    //   - stored slot: a click only toggles the overlay on/off (the stored
    //                  value is NOT updated).
    // Issue #246: no modifier changes a click any more (Ctrl+click used to
    // re-store, Shift+click to clear); those are in the button's right-click
    // menu (snapshotMenuFor / runSnapshotMenuItem).
    void handleSnapshotClick (int i);
    // Curve-mode variant: the same semantics applied to curveSnaps[i] in
    // axis modes 3..5.
    void handleCurveSnapshotClick (int i);
    // Stores the current analysis into slot i of the current mode's store
    // (an empty slot's click, the menu's "Re-store from Current Analysis")
    // and shows it. False when nothing is analysed yet.
    bool storeSnapshot (int i);
    // Clears slot i of the current mode's store (the menu's "Clear").
    void clearSnapshot (int i);
    // The menu's "Select Data" (issue #246): makes slot i's source file active
    // and selects the time segment its curve was stored from again (the
    // playhead alone when it was stored from the cursor); a curve slot (modes
    // 3..5) also puts back the spectral selection that masked it (none when
    // there was none). False when the slot is empty or its file was closed.
    bool selectSnapshotData (int i);
    // The button's right-click menu (ids SnapMenu*) and what an item does.
    enum SnapMenuIds { SnapMenuRestore = 1, SnapMenuSelectData, SnapMenuMarker, SnapMenuClear, SnapMenuClearAll };
    juce::PopupMenu snapshotMenuFor (int i) const;
    void runSnapshotMenuItem (int i, int itemId);
    // True when slot i holds data for the CURRENT mode (classic store or
    // matching curve store).
    bool slotHasData (int i) const;
    // Update all eight buttons' stored/toggle/tooltip state for the current
    // mode (called after an axis-mode change).
    void refreshSnapshotButtonStates();
    // Recompute every curve slot whose settings generation is stale.
    void recomputeCurveSlots();

    // Local analysis parameters (unit tests + persistence wiring checks).
    int fftSize() const { return localN; }
    int axisMode() const { return axisMode_; }
    /** Unit > Frequency / Amplitude: an index into app.axisEntries, or -1 for
        Hz / the file's calibration (what the right-click menu sets). */
    void setFrequencyUnitEntry (int entryIndex) { freqUnitEntry_ = entryIndex; repaint(); }
    void setAmplitudeUnitEntry (int entryIndex) { ampUnitEntry_ = entryIndex; repaint(); }
    int frequencyUnitEntry() const { return freqUnitEntry_; }
    /** The frequency axis label of a tick at fHz, in the chosen unit: every
        digit the nice tick value carries ("1.25k", "12.5"). */
    juce::String freqTickLabel (double fHz) const;
    /** Amp vs Freq > Unit > Frequency > a table > a parameter (issue #158):
        the horizontal axis becomes that parameter's value at each frame's
        time instead of the frequency (sc::measures::curveOverValues over the
        frames of Amp vs Time). Chosen by name, so it follows every file that
        has a table and a parameter with these names; empty names go back to
        Hz. Choosing Hz or a Scale form axis in the same menu clears it. */
    void setFrequencyParameter (const juce::String& tableName, const juce::String& paramName);
    const juce::String& frequencyParameterTable() const { return xParamTable_; }
    const juce::String& frequencyParameterName() const { return xParamName_; }
    /** Amp vs Freq with a chosen parameter that the active file has. */
    bool parameterXAxis() const;
    /** The horizontal window's limits: [0, Nyquist], or the parameter's own
        range (padded) while parameterXAxis(). */
    void horizontalLimits (double& lo, double& hi) const;
    juce::ComboBox& fftSizeComboRef() { return fftSizeCombo; }
    juce::ComboBox& windowComboRef() { return windowCombo; }
    juce::ComboBox& axisComboRef() { return axisCombo; }
    // Row-2 snapshot buttons (unit tests for the dynamic row layout).
    juce::Button& snapshotButtonForTest (int i) { return snapBtns[i]; }

    // Curve-mode options (axis modes 3..5):
    //   refTime: 0 = Relative (time axis starts at the selection),
    //            1 = Absolute (file time scale).
    //   smoothing window in frames: 0 = None, or 3/5/7/9/11.
    //   track: 0 = Max (strongest component), 1 = Total (sum / centroid),
    //          2 = Weighted (amplitude-weighted average frequency; level like Total).
    int refTimeMode() const { return refTime_; }
    int smoothingWindow() const { return smooth_; }
    int trackMode() const { return track_; }
    juce::ComboBox& refTimeComboRef() { return refTimeCombo; }
    juce::ComboBox& smoothComboRef() { return smoothCombo; }
    juce::ComboBox& trackComboRef() { return trackCombo; }
    juce::ComboBox& levelComboRef() { return levelCombo; }   // Amp vs Time: Track / Z / A (issue #85)
    int levelMode() const { return levelMode_; }
    /** formatSpectralLevel, with "dB-A" / "dB(A)" when the Amp vs Time curve is
        A-weighted (issue #85). */
    juce::String curveLevelText (double relDb, int ch) const;

    // Stored-snapshot state (unit tests).
    double snapshotT0 (int i) const { return snapshots[i].t0; }
    double snapshotT1 (int i) const { return snapshots[i].t1; }
    int snapshotN (int i) const { return snapshots[i].n; }
    bool snapshotShown (int i) const { return snapshots[i].shown; }
    const std::vector<std::vector<float>>& snapshotMags (int i) const { return snapshots[i].mags; }

    // Issue #171: the curves' colours. Live channel c (0-based, up to 4 drawn):
    // the first one blue, the next ones darker shades of blue. Stored slot i
    // (0..7): its button's colour.
    static juce::Colour liveCurveColour (int c);
    static juce::Colour snapshotColour (int i);

    // Issue #171: the time segments of the stored curves the buttons show in
    // the current mode (toggled on, with data) that were stored from d, in slot
    // order, in their buttons' colours; MainWindow hands them to the tracks.
    std::vector<sc::ind::StoredRange> shownStoredRanges (const FileDoc* d) const;
    // Called after a button click, a cleared slot or an axis-mode change may
    // have changed shownStoredRanges (set by MainWindow: repaints the tracks).
    std::function<void()> onStoredCurvesChanged;

    // Snapshots are shared across all open files: each one remembers the file it
    // was stored from, so closing a file clears exactly its own entries.
    void clearSnapshotsFor (const FileDoc* d);
    // Clear slot i (same as Shift+click / Ctrl+click-clear).
    void clearSnapshotSlot (int i);
    // Create a region marker in the snapshot's source file spanning [t0, t1].
    bool convertSnapshotToMarker (int i);

    // Called after [a, b] seconds were removed from file d: shifts / trims /
    // clears every stored snapshot whose source is d and records the before/
    // after state of each touched slot into p.snapshotSlots for undo/redo.
    // preserveExistingBefore: when one edit deletes two ranges (trim), the
    // second call keeps the original pre-deletion state recorded by the first
    // call for slots touched by both deletions.
    void recordAndAdjustSnapshotsForDeletion (FileDoc* d, double a, double b,
                                              Patch& p, bool preserveExistingBefore = false);

    // Called after [a, bOld] seconds of file d were stretched to [a, bNew]:
    // warps every stored snapshot's time segment through the same W(t) used
    // for markers and records before/after state into p.snapshotSlots /
    // p.curveSlots. Curves are recomputed from the post-stretch source data.
    void recordAndAdjustSnapshotsForStretch (FileDoc* d, double a, double bOld,
                                             double bNew, Patch& p);

    // Called after len seconds were inserted at time a in file d: shifts every
    // stored snapshot's time segment right by len when it starts at/after a;
    // segments straddling the insertion point are trimmed to [t0, a]. Records
    // before/after state into p.snapshotSlots / p.curveSlots; curves are
    // recomputed from the post-insertion source data.
    void recordAndAdjustSnapshotsForInsertion (FileDoc* d, double a, double lenSecs,
                                               Patch& p);

    // Restores the snapshot slots recorded in patch p after an undo (!isRedo)
    // or redo (isRedo). Curves are recomputed from each slot's source file.
    void restoreSnapshotSlots (FileDoc* d, const Patch& p, bool isRedo);

    // Programmatic setting changes (same code path as the UI combos).
    void setFftSize (int n) { fftSizeCombo.setSelectedId (n, juce::sendNotificationSync); }
    void setWindowType (int t) { windowCombo.setSelectedId (t + 1, juce::sendNotificationSync); }

    // Accessors for unit tests.
    int getCachedN() const { return cachedN; }
    const std::vector<std::vector<float>>& getSpectrum() const { return mags; }
    int getAxisMode() const { return axisMode_; }
    const std::vector<std::vector<float>>& getThirdOctMags() const { return thirdOctMags; }

    // Channel whose calibration labels the shared level axis: the first
    // channel of the displayed live data (falls back to the first visible
    // channel, -1 = default full-scale value). Per-channel ("bkdk") full
    // scales differ, so channel 0's value is wrong when it is not displayed.
    int levelAxisChannel() const;

    // Centred moving-average smoothing of a series (window in points).
    static void smoothSeries (std::vector<float>& v, int window);

    // Live curve data for the new analysis modes (one entry per visible
    // channel, same order as app.visibleChannels). x holds seconds in the
    // time-based modes and Hz in Amp vs Freq mode.
    //   x      time (s) or frequency (Hz), per point
    //   ampDb  amplitude, dB rel. full scale (floor -160)
    //   freqHz tracked frequency per point (time modes); equals x in Amp vs Freq mode
    // Same struct as the measurement module's curves (sc::measures::CurveData).
    using CurveData = sc::measures::CurveData;
    const std::vector<CurveData>& getLiveCurves() const { return liveCurves; }

    // Curve snapshots (the 1..8 buttons in the new modes). Each slot stores
    // BOTH amplitude and frequency series at once, kept separate from the
    // classic FFT snapshot store.
    bool curveSnapShown (int i) const { return curveSnaps[i].mode >= 0; }
    int curveSnapMode (int i) const { return curveSnaps[i].mode; }
    double curveSnapshotT0 (int i) const { return curveSnaps[i].t0; }
    double curveSnapshotT1 (int i) const { return curveSnaps[i].t1; }
    const std::vector<CurveData>& curveSnapData (int i) const { return curveSnaps[i].data; }

    // Local display ranges (independent of the spectrogram's settings):
    // frequency window [fLo_, fHi_] and level window [dbBottom_, dbTop_].
    double getFreqLo() const { return fLo_; }
    double getFreqHi() const { return fHi_; }
    double getDbTop() const { return dbTop_; }
    double getDbBottom() const { return dbBottom_; }
    /** Sets both display windows (a Report reference shown again, issue
        #311); auto zoom-fit goes off. */
    void setDisplayRanges (double fLo, double fHi, double dbBottom, double dbTop)
    {
        if (fHi > fLo) { fLo_ = fLo; fHi_ = fHi; }
        if (dbTop > dbBottom) { dbBottom_ = dbBottom; dbTop_ = dbTop; }
        zoomFitAuto_ = false;
        repaint();
    }
    /** The graph with its axes, below the controls (a Report reference's picture). */
    juce::Rectangle<int> graphArea() const { return getLocalBounds().withTrimmedTop (topHeight()); }

    // "Zoom Fit" auto mode: while on, a new or changed time selection zoom-fits
    // both display ranges automatically (including every displayed stored
    // curve). Any manual range change turns it off; switching axis modes resets
    // it to on.
    bool zoomFitAuto() const { return zoomFitAuto_; }
    void setZoomFitAuto (bool on) { zoomFitAuto_ = on; }
    // Called by the pan / box-zoom / wheel handlers: user-driven range changes
    // disable auto zoom-fit.
    void userChangedDisplayRange() { zoomFitAuto_ = false; }

    // Horizontal view window of the time-based curve modes (absolute seconds,
    // always inside the analysed region [cachedT0, cachedT1]).
    double getCurveViewT0() const { return curveViewT0_; }
    double getCurveViewT1() const { return curveViewT1_; }

    // "Zoom Fit": fit the vertical axis to every displayed curve (live + shown
    // stored, +10% margin) and the horizontal axis to the full extent of the
    // data.
    void resetDisplayRanges();
    // Fit only the vertical axis (dB level, or frequency in Freq vs Time mode).
    void fitVerticalRange();
    // Fit only the horizontal axis (analysed region, or the frequency range
    // covered by the plotted points).
    void fitHorizontalRange();
    // True when the live curve cache matches the current mode/region/settings
    // (same conditions recomputeCurve uses to skip its work).
    bool curveCacheValid() const;
    // True when the current mode's data cache holds numbers (used to defer
    // the post-mode-change zoom fit until fresh data exists).
    bool fitDataReady() const;

    // Public so headless unit tests can drive the zoom/copy paths directly.
    void copySpectrumToClipboard();
    void zoomFreqAtX (int x, double factor);
    // Zoom the horizontal time window around the cursor x position
    // (time-based curve modes); stays inside the analysed region.
    void zoomTimeAtX (int x, double factor);
    // Called after a resample: re-clamp the frequency window to the new
    // Nyquist and force stored snapshots to be recomputed at the new rate.
    void onSampleRateChanged();

    // Cursor readout text for position (x, y). When a curve passes within a
    // few pixels of the cursor, snapped is set and snapDotX/Y hold that point.
    juce::String buildCursorInfo (int x, int y, bool& snapped,
                                  float& snapDotX, float& snapDotY) const;
    // Curve-mode variant of the readout (modes 3-5).
    juce::String buildCurveCursorInfo (int x, int y, bool& snapped,
                                       float& snapDotX, float& snapDotY) const;

    /** 1/3 Octave (issue #156): the cursor line locks to the centre of the
        band under column x, with a small dot where it meets each band curve
        drawn (the live channels, then the shown stored curves), in that
        curve's colour. */
    struct BandCursor
    {
        int band = -1;            // index into bandCentres()
        double centreHz = 0.0;
        float x = 0.0f;           // the line's column: freqToX (centreHz)
        std::vector<std::pair<juce::Point<float>, juce::Colour>> dots;
    };
    /** False outside the plot, outside 1/3 Octave or without band data. */
    bool thirdOctaveCursor (int x, int y, BandCursor& out) const;
    /** The band containing f (or the one whose centre is nearest), -1 when
        there are no band values. */
    int thirdOctBandAt (double f) const;

    // "| Alt N=value" suffixes for every enabled alternative frequency
    // reference (app.altFreqRefs); empty when none are enabled. Appended to
    // the cursor readout wherever a frequency value is shown.
    static juce::String altFreqSuffix (Application& appIn, double freqHz);

    // Mapping helpers exposed for unit tests.
    float xToFreq (int x) const;
    double freqToX (double f) const;
    juce::Rectangle<int> plotBounds() const;
    float levelToY (double db) const;
    double yToLevel (float y) const;

    // Time-axis mapping for the curve modes: absolute seconds <-> pixel x.
    // Relative mode maps [cachedT0, cachedT1] onto the full plot width with a
    // zero origin at the selection start; Absolute uses file time directly.
    float timeToX (double tSecs) const;
    double xToTime (int x) const;
    // Vertical frequency mapping used by Freq vs Time mode.
    float freqToY (double fHz) const;
    double yToFreq (float y) const;

    // Half-speed incremental pan shared by the middle-drag and the axis
    // strips' left-drags (issue #278): the delta is
    // measured from the last delivered cursor position (panLastX/panLastY
    // advance), so an edge clamp never accumulates and reversing direction
    // responds immediately - the same scheme as the waveform/spectral views.
    void panHorizontalByCursorX (int x);
    void panVerticalByCursorY (int y);

    // Unit > Frequency / Unit > Amplitude (issue #54): which axis of the
    // Scale form the graphs' frequency and level labels use, as an index into
    // app.axisEntries; -1 = Hz / the file's own calibration.
    int freqUnitEntry_ = -1, ampUnitEntry_ = -1;
    juce::String xParamTable_, xParamName_;   // Amp vs Freq over a parameter (issue #158)
    juce::String cachedParamKey_;             // the parameter the live curves were made with
    /** The chosen parameter in d's tables (nullptr when d has none); its table
        goes to *tableOut. */
    const sc::tables::ParamData* xParamIn (const FileDoc* d, const sc::tables::TableData** tableOut) const;
    /** What the live curve cache depends on for the parameter ("" = Hz). */
    juce::String xParamKey (const FileDoc* d) const;
    /** The parameter curve of d's engine over [t0, t1] (issue #158). */
    void parameterCurve (const FileDoc* d, const AudioEngine& eng, const std::vector<int>& chans,
                         double t0, double t1, const SpectralSelection* mask,
                         std::vector<CurveData>& out) const;
    const sc::axes::Entry* freqUnitEntry() const;
    const sc::axes::Entry* ampUnitEntry() const;
    /** displayed = k * Hz for the chosen frequency unit (1 for Hz and in the
        1/3-octave mode, which keeps its band centres). */
    double freqUnitK() const;
    /** Issue #328: the ticks of an axis whose unit is Hz (1/3 Octave) or
        Musical Notes (fLo_..fHi_; pos: a frequency's place along it, labelGap:
        the pixels a label takes). False for another unit, and when too few are
        in view: the axis then ticks at nice values of Hz. */
    bool unitTicks (const std::function<float (double)>& pos, float labelGap, std::vector<double>& ticks) const;
    juce::String levelTickLabel (double relDb, int ch) const;

    // Grid/label helpers shared between the classic and curve modes.
    void buildFreqAxisTicks (std::vector<double>& freqTicks,
                             std::vector<std::pair<double, bool>>& subTicks,
                             bool& thirdOctFallback) const;
    void drawFreqXLabels (juce::Graphics& g, const juce::Rectangle<int>& plot, int axisB,
                          const std::vector<double>& freqTicks,
                          const std::vector<std::pair<double, bool>>& subTicks,
                          bool thirdOctFallback) const;
    // Grid + curves + labels for the curve analysis modes (3-5).
    void paintCurveModes (juce::Graphics& g);
    // Cursor readout strip and right-drag rubber band (shared by all modes).
    void paintCursorReadout (juce::Graphics& g, const juce::Rectangle<int>& plot) const;
    void paintZoomRubberBand (juce::Graphics& g, const juce::Rectangle<int>& plot) const;

    // Harmonic reference mode (right-click "Set Harmonic References"): the
    // reference frequency is treated as harmonic #N of a fundamental, and
    // harmonics 1..max(N, maxK) get delicate vertical lines wherever they are
    // inside the visible frequency window. The anchor follows the mouse X
    // position.
    bool harmonicRefActive() const { return harmonicRefActive_; }
    int harmonicN() const { return harmonicN_; }
    double harmonicAnchorF() const { return harmonicAnchorF_; }
    // Highest harmonic number displayed (the dialog's "Maximum harmonic
    // number to display", default 10). Lines are drawn for 1..max(N, maxK).
    int harmonicMaxK() const { return harmonicMaxK_; }
    void setHarmonicReference (int n, double anchorHz, int maxK = 10);
    void resetHarmonicReference();
    // Builds the "Set Harmonic References" dialog without running it modally
    // (shared by showSetHarmonicDialog and the unit tests). Caller owns it.
    juce::AlertWindow* createSetHarmonicDialog ();
    // TSV table of harmonics 1..N (header + one row each), CRLF line endings,
    // Excel-paste friendly. Empty when the mode is off or no spectrum exists.
    juce::String buildHarmonicsTable() const;

    // "Check Harmonic Ratio" cache: the live and stored curves divided by the
    // fundamental (lowest average frequency). freqHz holds the ratio values;
    // x / ampDb are unchanged. Rebuilt lazily when invalidated.
    struct HarmonicRatioCache
    {
        bool computed = false;         // up to date with the current curve data
        bool hasFundamental = false;   // a fundamental curve was found
        double fundAvgHz = 0.0;        // average frequency of the fundamental
        std::vector<CurveData> live;                    // per-channel ratio curves
        std::array<std::vector<CurveData>, 8> snaps {}; // per-slot (empty when unused)
    };

    // "Check Harmonic Ratio" mode (Freq vs Time only): every displayed curve
    // (the live one plus stored curves 1-8) is divided by the curve with the
    // lowest average frequency - the fundamental - and the vertical axis is
    // shown in ratio units ("1x", "2x", ...). Entering/leaving zoom-fits.
    bool harmonicRatioActive() const { return harmonicRatioActive_ && axisMode_ == 3; }
    // True when the ratio transformation is actually usable: a fundamental
    // curve was found. Falls back to plain Hz display otherwise.
    bool harmonicRatioUsable() const { refreshHarmonicCache();
                                       return harmonicRatioActive() && harmonicCache_.hasFundamental; }
    void setHarmonicRatioMode (bool on);
    // Clears all eight stored curves of the active store type: classic
    // snapshots in modes 0-2, curve snapshots in modes 3-5.
    void clearAllStoredCurves();
    // Average frequency of the current fundamental curve in Hz (0 = none).
    double harmonicFundamentalAvgHz() const { refreshHarmonicCache(); return harmonicCache_.fundAvgHz; }
    // The transformed (ratio) curves, for display and tests.
    const HarmonicRatioCache& harmonicCache() const { refreshHarmonicCache();
                                                      return harmonicCache_; }

    // Switch frequency-axis mode: 0 = "FFT Linear", 1 = "FFT Log",
    // 2 = "1/3 Octave", 3 = "Freq vs Time", 4 = "Amp vs Time",
    // 5 = "Amp vs Freq". sendNotificationSync so the change is applied
    // immediately (JUCE's default notification is async via AsyncUpdater).
    void setAxisMode (int m) { axisCombo.setSelectedId (m + 1, juce::sendNotificationSync); }

    // True for the time-based curve modes (Freq vs Time / Amp vs Time), where
    // the horizontal axis is time instead of frequency.
    bool isTimeAxisMode() const { return axisMode_ == 3 || axisMode_ == 4; }

    // Standard IEC 61260-1 1/3-octave centre frequencies (50 Hz .. 16 kHz).
    static const double* thirdOctCentres() noexcept;
    static int numThirdOctBands() noexcept;

    // Decade-based band centres of the dB-SPL pipeline: fc(i) = 1000 * 10^((i-30)/10)
    // for i = 17..43 (50.12 Hz .. 19952.6 Hz, 27 bands). Used when a Pascal
    // full-scale value is set and the view shows dB-SPL levels that match the
    // reference analyzer's 1/3-octave computation.
    static const double* thirdOptCentresRef() noexcept;
    static int numThirdOptBandsRef() noexcept;

    /** Reference-analyzer 1/3-octave band levels (the dB-SPL pipeline): fixed
        65536-point Hanning frames at 50% overlap, frame-averaged power spectrum,
        Butterworth bandpass weighting of order 2*`order`, and the classic +98.5 dB
        offset. Returns one value per band (27 bands) in this view's relative-dB
        level space: formatSpectralLevel() renders it as dB-SPL once a Pascal
        full-scale value is set, reproducing the reference analyzer's numbers.
        Implemented by sc::measures::thirdOctaveRefBands (include/Measures.h). */
    static std::vector<float> thirdOctBandsRef (const AudioEngine& eng, int ch,
                                                double t0, double t1, int order);

    // True when the 1/3-octave view runs the dB-SPL pipeline (Pascal-calibrated file).
    bool pascalThirdOct() const;

    // Centre frequencies / band count of the active 1/3-octave pipeline.
    const double* bandCentres() const;
    int numBands() const;

    // Fixed normalization floor for the stored magnitudes: independent of the
    // visible level window so zooming out never changes the curve data.
    static constexpr double kNormFloorDb = sc::measures::kNormFloorDb;

private:
    Application& app;
    juce::ComboBox fftSizeCombo, windowCombo, axisCombo;
    // Octave order of the dB-SPL bandpass (1/3-octave mode with Pascal scale).
    juce::ComboBox orderCombo;
    // Curve-mode options (visible only in the new analysis modes):
    juce::ComboBox refTimeCombo, smoothCombo, trackCombo;
    juce::ComboBox levelCombo;   // Amp vs Time level: Track / Z (flat) / A-weighted (issue #85)
    int levelMode_ = 0;          // sc::measures::LevelMode
    /** levelMode_ in Amp vs Time, else LevelTrack. */
    int curveLevelMode() const { return axisMode_ == 4 ? levelMode_ : 0; }

    SnapshotButton snapBtns[8];

    int localN = 2048;          // independent from the spectrogram's FFT size
    // Octave order of the dB-SPL bandpass (one of 1,2,3,4,5,10,20,30,40).
    int thirdOctOrder_ = 40;
    // Axis mode: 0 = "FFT Linear", 1 = "FFT Log" (default),
    // 2 = "1/3 Octave" (band plot, 50 Hz .. 16 kHz),
    // 3 = "Freq vs Time", 4 = "Amp vs Time", 5 = "Amp vs Freq".
    int axisMode_ = 1;
    bool followPlayhead_ = false;

    // Curve-mode options (persisted in app.settings):
    int refTime_ = 0;           // 0 = Relative, 1 = Absolute (time-based modes)
    int smooth_ = 0;            // smoothing window in frames: 0 / 3 / 5 / 7 / 9 / 11
    int track_ = 0;             // 0 = Max, 1 = Total, 2 = Weighted

    // Local display ranges: the frequency window and the level window are
    // independent of app.settings.dBRange and of the spectrogram view.
    double fLo_ = 20.0, fHi_ = 20000.0;   // visible frequency range (Hz)
    double dbTop_ = 0.0, dbBottom_ = -80.0; // visible level window (dB rel.)

    // Horizontal view window of the time-based curve modes (absolute seconds),
    // always clamped inside the analysed region [cachedT0, cachedT1].
    double curveViewT0_ = 0.0;
    double curveViewT1_ = 0.0;
    bool haveCurveView_ = false;

    // Interaction state for axis panning / box zooming.
    enum class DragMode { None, PanFreq, PanLevel, PanFreqV, PanTime, PanXY, ZoomDrag };
    // PanFreqV: vertical frequency panning in Freq vs Time mode.
    // PanXY: middle-drag, both axes at once (half cursor speed).
    DragMode dragMode = DragMode::None;
    int dragStartX = 0, dragStartY = 0;
    int panLastX = 0, panLastY = 0;   // last delivered cursor position while panning
    juce::Rectangle<int> zoomRect;
    bool haveZoomRect = false;

    struct Snapshot
    {
        double t0 = 0, t1 = 0;   // time segment of the file that was analysed
        int n = 0;               // FFT size used for the last computation
        int gen = -1;            // settings generation (FFT size + window type)
        bool shown = false;
        std::vector<std::vector<float>> mags;   // per channel, dB-normalized 0..1
        std::vector<std::vector<float>> bands;  // 1/3-octave conversion (per channel)
        bool dbSpl = false;                     // bands came from the dB-SPL pipeline
        FileDoc* source = nullptr;              // file this snapshot was stored from
        std::vector<int> chans;                 // visible channels at store time
    };
    Snapshot snapshots[8];      // stored curve overlays, shared across all files

    // Stored curves for the new analysis modes (modes 3..5). Kept in a
    // separate array from `snapshots`: saving a curve never touches the
    // classic FFT snapshot slots and vice versa. Each slot stores BOTH the
    // amplitude series and the frequency series captured at save time.
    struct CurveSnapshot
    {
        int mode = -1;          // axis mode it was stored in (3..5); -1 = empty
        double t0 = 0, t1 = 0;  // analysed time segment of the source file
        int gen = -1;           // settings generation at store time
        int track = 0;          // tracking option at store time (0=Max, 1=Total)
        int smooth = 0;         // smoothing window at store time (0/3/5)
        bool shown = false;
        std::vector<CurveData> data;   // per visible channel (same order)
        FileDoc* source = nullptr;
        std::vector<int> chans;
        // The source file's spectral selection at store time (it masked the
        // curves; empty = none): "Select Data" puts it back (issue #246).
        SpectralSelection mask;
    };
    CurveSnapshot curveSnaps[8];

    mutable HarmonicRatioCache harmonicCache_;
    bool harmonicRatioActive_ = false;   // the toggle itself (mode 3 only)

    // Cached spectrum data
    std::vector<std::vector<float>> mags;   // per channel, normalized 0..1 vs kNormFloorDb
    // Per-channel 1/3-octave band values in the view's relative-dB space (dB
    // below full scale), one entry per band. Only populated when axisMode_ == 2.
    std::vector<std::vector<float>> thirdOctMags;
    // Live curves for the new analysis modes (one per visible channel).
    std::vector<CurveData> liveCurves;
    int cachedCurveMode = -1;   // axis mode the live curves were computed in
    int cachedCurveTrack = 0;   // track option at compute time
    int cachedCurveSmooth = 0;  // smoothing window at compute time

    int cachedN = 0;
    double cachedT0 = -1, cachedT1 = -1;
    // The sample rate must match too: after a resample the same time region
    // maps to different samples (and the frequency axis moves), so a cache
    // hit on t0/t1 alone would draw stale curves.
    double cachedRate = -1.0;
    juce::File cachedFile;
    // Scale unit at compute time: switching between calibrated (Pascal) and
    // uncalibrated files changes the 1/3-octave pipeline, so it is part of the
    // live-cache key.
    int cachedScaleUnit_ = -1;
    bool cachedPascalMode_ = false;
    // Rest of the live-cache key: the exact channel list (a solo switch keeps
    // the count but changes the channels), the engine and its content version
    // (edits/recording on the same region), and for the curve modes the
    // spectral-selection mask.
    std::vector<int> cachedChans_;        // channels behind mags / thirdOctMags
    std::vector<int> cachedCurveChans_;   // channels behind liveCurves
    const AudioEngine* cachedEngine_ = nullptr;
    int64_t cachedContentVer_ = -1;
    uint64_t cachedMaskHash_ = 0;
    int64_t lastComputeMs = 0;
    bool lastComputeWasExpensive = false;   // multi-window averaging (throttle key)
    // Set by the axis-mode combo: fit both axes once the new mode's data has
    // been computed (the onChange fires before recomputeIfNeeded runs).
    bool fitPending_ = false;
    bool zoomFitAuto_ = true;                 // "Zoom Fit" check state
    double autoFitT0_ = -1.0, autoFitT1_ = -1.0;   // last auto-fitted region
    int cursorX = -1, cursorY = -1;

    // Rebuilds the harmonic-ratio cache from the current live/stored curves.
    void refreshHarmonicCache() const;
    void invalidateHarmonicCache() { harmonicCache_.computed = false; }

    // Harmonic reference mode state (see the public accessors above).
    bool harmonicRefActive_ = false;
    int harmonicN_ = 1;              // which harmonic number the anchor is
    double harmonicAnchorF_ = 0.0;   // Hz, follows the mouse while active
    int harmonicMaxK_ = 10;          // highest harmonic number to display

    // Bumped whenever the FFT size or window type changes: stored snapshots
    // remember the generation they were computed with and are recomputed from
    // their own time segment when it no longer matches.
    int settingsGen = 0;

    int axisWidth() const;   // right level-axis width (wider for linear V/g labels)

    // Zoom helpers for the local display ranges.
    void zoomFreqAtY (float y, double factor);
    void zoomLevelAtY (float y, double factor);
    void showContextMenu (bool onLevelAxis, bool onFreqAxis, int clickX);
    // Popup asking which harmonic number the clicked frequency is.
    void showSetHarmonicDialog (double clickFreqHz);
    void copyHarmonicsToClipboard();

    // Core averaging computation: analyse region [t0, t1] with windows of n
    // samples at the current window type; one magnitude vector per channel in
    // chans. Shared by the live spectrum and every stored snapshot (each from
    // its own source file's engine). Thin wrapper over
    // sc::measures::regionSpectrumNorm (the window type comes from the combo).
    // The curve modes call sc::measures::timeCurve / spectrumCurve directly.
    void computeRegionFrom (AudioEngine& eng, const std::vector<int>& chans,
                            double t0, double t1, int n,
                            std::vector<std::vector<float>>& outMags);

    // The actual cache refresh; recomputeIfNeeded() wraps it with the
    // deferred post-mode-change zoom fit.
    void doRecompute ();

    // Valid visible channels of the active engine, in display order: the
    // channel list behind the live caches (part of their keys).
    std::vector<int> liveChannels() const;
    // ENBW (in bins) of the current window type at FFT size n.
    double currentEnbwBins (int n) const;

    // Recompute the live curves for the current mode/track/smoothing over
    // region [t0, t1] (called from recomputeIfNeeded()).
    void recomputeCurve (double t0, double t1);

    // Top control area height: 52 px for the classic modes, 78 px when the
    // third option row (Smoothing / Track) is visible.
    // Classic modes and Amp vs Freq have two control rows (52 px); the
    // time-based curve modes add a Ref Time row on top (78 px).
    // Two control rows in the classic modes and Amp vs Freq, three in the
    // time-based curve modes (Ref Time row).
    int topHeight() const { return isTimeAxisMode() ? 78 : 52; }

    // Rebuild curve slot i from its source file using the parameters stored
    // in the slot itself. Clears the slot when the source is gone.
    void recomputeCurveSlot (int i);
    // Clear curve slot i (its button's menu, "Clear", in a curve mode).
    void clearCurveSlot (int i);
    // Live-analysis convenience wrapper: uses the active document.
    void computeRegion (double t0, double t1, int n,
                        std::vector<std::vector<float>>& outMags)
    {
        computeRegionFrom (app.audioEngine(), app.visibleChannels, t0, t1, n, outMags);
    }
    // Recompute all valid snapshots from their stored time segments using the
    // current FFT size / window type, then refresh their 1/3-octave bands.
    void recomputeSnapshots();
    // Rebuild one slot's curve from its source file at the current FFT size.
    void recomputeSnapshotSlot (int i);
    // Right-click context menu on snapshot button i (snapshotMenuFor).
    void showSnapshotMenu (int i);
    // Re-derive the 1/3-octave band values of every snapshot (cheap: no FFT).
    void refreshSnapshotBands();
    // Refresh button i's tooltip to describe its current stored state.
    void updateSnapshotTooltip (int i);
    // Calls onStoredCurvesChanged when set (issue #171).
    void storedCurvesChanged();

    JUCE_DECLARE_NON_COPYABLE (FFTAnalysisView)
};

// TextEditor that commits its content when Return is pressed (this JUCE build
// has no onReturnPressed member). Also used for focus-lost commits via the
// onFocusLost callback wired by the owner.
class LevelEdit : public juce::TextEditor
{
public:
    std::function<void()> onEnter;

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress (juce::KeyPress::returnKey))
        {
            if (onEnter != nullptr) onEnter ();
            return true;
        }
        return TextEditor::keyPressed (k);
    }
};

// ---------------------------------------------------- Generate Tone dialog helper

/** Editable list of (frequency Hz, amplitude) tone rows for the Generate Tone
    dialog. A fixed number of row slots is always visible (the component has a
    constant size, so its AlertWindow parent never needs re-laying out):
    each slot has a frequency editor, an amplitude editor and a Clear button;
    "Add Tone" fills the first empty slot with default values. Empty or
    invalid slots are ignored by getTones(). */
class ToneListEditor : public juce::Component
{
public:
    static constexpr int kMaxRows = 6;

    ToneListEditor();

    /** Fills the first empty slot with (freqHz, amp); no-op when all slots are
        filled. */
    void addRow (double freqHz, float amp);

    /** Number of rows that currently hold a valid tone (same set as
        getTones()). */
    int numRows() const;

    /** The frequency editor of the first row holding a valid tone; when none
        is valid, the first slot's editor. For grabbing keyboard focus. */
    juce::TextEditor* firstFreqEditor() const;

    /** Parsed tones in slot order; slots with an empty or non-positive /
        non-finite frequency are skipped. */
    std::vector<std::pair<double, double>> getTones() const;

    /** One editable (frequency, amplitude) row. Public so tests can reach the
        Clear button handler directly. */
    struct Row : public juce::Component
    {
        juce::TextEditor freq, amp;
        juce::TextButton clear;
        Row();
    };

private:
    void resized() override;

    static constexpr int kFreqW = 90, kAmpW = 70, kClearW = 58, kGap = 8,
                        kRowH = 26, kAddH = 26;
    static int width() { return kFreqW + kGap + kAmpW + kGap + kClearW; }
    static int height() { return kMaxRows * (kRowH + kGap) + kAddH - kGap; }

    std::vector<std::unique_ptr<Row>> rows;
    juce::TextButton addBtn;

    JUCE_DECLARE_NON_COPYABLE (ToneListEditor)
};

/** Interactive EQ curve editor for the Filter EQ effect.
    Log-frequency axis (20 Hz .. `freqHi`) x dB axis (-30..+30), Audacity's
    classic Filter Curve interaction:
      - click an existing point and drag to move it,
      - click empty space to add a new point (drag it immediately),
      - double-click a point to remove it.
    The curve is drawn as straight segments between the control points, which
    is exact because both axes are affine in (log10 f, dB). */
class EqCurveEditor : public juce::Component
{
public:
    static constexpr double kFreqLo = 20.0;   // Hz
    static constexpr double kDbMin = -30.0;
    static constexpr double kDbMax = 30.0;

    EqCurveEditor();

    /** Replaces the control points (kept sorted by ascending frequency). */
    void setPoints (std::vector<sc::eq::EqPoint> pts);

    /** The current control points, sorted by ascending frequency. */
    std::vector<sc::eq::EqPoint> getPoints() const;

    /** Sets point `index`'s coordinates (clamped to the visible axis); the
        list is re-sorted and same-frequency duplicates are merged. */
    void setPoint (int index, double freqHz, double gainDb);

    /** Sets the right edge of the frequency axis (the file's Nyquist). */
    void setFreqHi (double nyquistHz);

    /** Called when a point is double-clicked, with its index in getPoints()
        order. The host shows a dialog to type exact coordinates; if unset,
        double-clicking does nothing. */
    std::function<void(int)> onEditPoint;

    // Axis mapping and mouse entry points (public so tests can drive the
    // editor headlessly: compute a point's pixel position, click it).
    int freqToX (double f) const;
    double xToFreq (int x) const;
    int dbToY (double db) const;
    double yToDb (int y) const;

    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:

    /** Index of the control point within `maxDistPx` of p, else -1. */
    int findNearestPoint (const juce::Point<int>& p, int maxDistPx) const;

    void paint (juce::Graphics&) override;

    static constexpr int kLeftMargin = 42, kBottomMargin = 20, kTopMargin = 8,
                        kRightMargin = 8;

    std::vector<sc::eq::EqPoint> points_;   // sorted by ascending frequency
    double freqHi_ = 20000.0;
    int dragIndex_ = -1;                    // point being dragged, else -1
    bool pressAddedPoint_ = false;          // this mouse-down created a new point

    JUCE_DECLARE_NON_COPYABLE (EqCurveEditor)
};

/** Graphical editor for the Envelope effect: control points on a linear
    time axis (seconds, relative to the start of the target range) with a
    gain in dB. Same interaction model as EqCurveEditor; the horizontal axis
    is linear time instead of log frequency and its right edge follows the
    target duration via setTimeHi(). */
class EnvCurveEditor : public juce::Component
{
public:
    static constexpr double kDbMin = -30.0;
    static constexpr double kDbMax = 30.0;

    EnvCurveEditor();

    /** Replaces the control points (kept sorted by ascending time). */
    void setPoints (std::vector<sc::env::EnvPoint> pts);

    /** The current control points, sorted by ascending time. */
    std::vector<sc::env::EnvPoint> getPoints() const;

    /** Sets point `index`'s coordinates (clamped to the visible axis); the
        list is re-sorted and same-time duplicates are merged. */
    void setPoint (int index, double tSec, double gainDb);

    /** Sets the right edge of the time axis in seconds (the target range's
        duration). Points beyond it stay stored but draw off-axis until
        clamped by a later edit. */
    void setTimeHi (double secs);

    /** Called when a point is double-clicked, with its index in getPoints()
        order. The host shows a dialog to type exact coordinates; if unset,
        double-clicking does nothing. */
    std::function<void(int)> onEditPoint;

    // Axis mapping and mouse entry points (public so tests can drive the
    // editor headlessly: compute a point's pixel position, click it).
    int tToX (double t) const;
    double xToT (int x) const;
    int dbToY (double db) const;
    double yToDb (int y) const;

    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:

    /** Index of the control point within `maxDistPx` of p, else -1. */
    int findNearestPoint (const juce::Point<int>& p, int maxDistPx) const;

    void paint (juce::Graphics&) override;

    std::vector<sc::env::EnvPoint> points_;   // sorted by ascending time
    double timeHi_ = 1.0;                     // right edge of the axis, seconds
    int dragIndex_ = -1;                      // point being dragged, else -1
    bool pressAddedPoint_ = false;            // this mouse-down created a new point

    static constexpr int kLeftMargin = 42, kBottomMargin = 34, kTopMargin = 20,
                        kRightMargin = 8;   // top/bottom margins hold the unit captions

    JUCE_DECLARE_NON_COPYABLE (EnvCurveEditor)
};

// ---------------------------------------------------- Spectral Controls panel

class SpectralControlsPanel : public juce::Component
{
public:
    explicit SpectralControlsPanel (Application& app);
    void paint (juce::Graphics& g) override;
    void resized() override;
    void refresh(); // call after file open/close or settings change

    /** The three level labels drawn above the colour-map gradient:
        left = bottom of the level window, centre = middle, right = top.
        Values are absolute levels in the calibration's unit (linear V/g for
        volts/grams files). */
    static std::array<juce::String, 3> levelScaleLabels (double minDb, double maxDb,
                                                         const ScaleCalibration& sc)
    {
        // formatSpectralLevel() takes a RELATIVE level (dB below full scale) and
        // applies the calibration itself.
        return { ScaleCalibration::formatSpectralLevel (minDb, sc),
                 ScaleCalibration::formatSpectralLevel ((minDb + maxDb) * 0.5, sc),
                 ScaleCalibration::formatSpectralLevel (maxDb, sc) };
    }

    /** Inverse of formatSpectralLevel(): parses a level typed in the file's
        display unit ("-80 dB", "0.01 V", "94 dB-SPL") into relative dB below
        full scale. Returns false when the text is not a valid level. */
    static bool parseSpectralLevel (const juce::String& text, const ScaleCalibration& sc,
                                    double& outRelativeDb);

    // Commit helpers: apply a user-entered value to the settings and refresh
    // the controls. Return false when the value is rejected; the editors are
    // reverted to their canonical text in that case.
    bool applyDbRangeValue (double rangeDb);   // keeps the top edge fixed
    bool applyDbRangeText (const juce::String& text);
    bool applyDbMinText (const juce::String& text);
    bool applyDbMaxText (const juce::String& text);
    void syncLevelControls();                  // slider + editors + preview from settings

    // Refreshes the Linear/Logarithmic toggle button from settings.logFrequency
    // (used when the axis is switched via the spectrogram's frequency-axis
    // context menu instead of clicking the panel button).
    void syncLogToggle();

    // Harmonic marker controls (Spectral Controls panel, persisted between
    // sessions): two toggles plus typed fields whose values are clamped to
    // their ranges; false when rejected.
    bool applyHarmMaxText (const juce::String& text);     // 1..1000
    bool applyHarmNText (const juce::String& text);       // 1..1000
    void syncHarmControls();                              // toggles + editors from settings
    juce::String getHarmMaxText() const { return harmMaxEdit.getText(); }
    juce::String getHarmNText() const { return harmNEdit.getText(); }
    bool isShowHarmonicsOn() const { return showHarmonicsBtn.getToggleState(); }
    bool isShowNumbersOn()   const { return showNumbersBtn.getToggleState(); }

    // Set by MainWindow: resets the spectral view's frequency axis.
    std::function<void()> onResetFreq;

    // Set by MainWindow: forces a full recomputation of the spectrogram
    // (discards every cached tile and re-renders from the audio).
    std::function<void()> onRefresh;

    // Right-click "Close Panel": set by MainWindow. requestClose() is the
    // testable entry point.
    std::function<void()> onCloseRequested;
    void requestClose() { if (onCloseRequested) onCloseRequested(); }

    // Current dB-range slider position (tests).
    double getDbRangeSliderValue() const { return dBRangeSlider.getValue(); }
    juce::String getDbMinText() const { return dbMinEdit.getText(); }
    juce::String getDbMaxText() const { return dbMaxEdit.getText(); }

    // True when the FFT-size combo offers an item with this label (tests).
    bool hasFftSizeOption (const juce::String& label) const
    {
        for (int i = 0; i < fftSizeCombo.getNumItems(); ++i)
            if (fftSizeCombo.getItemText (i) == label) return true;
        return false;
    }

    /** Rebuilds the FFT-size combo's items, labelling the Auto entry with its
        currently resolved size (e.g. "Auto (4096)"); pass 0 for a plain
        "Auto" label. The current selection is preserved and no change
        messages are sent. */
    void rebuildFftSizeItems (int autoSize, std::array<int, 3> multiResSizes = { 0, 0, 0 });

    // Selects an FFT-size combo item without sending change messages.
    void setFftSizeSelection (int id);

    // FFT-size combo + auto-mode widgets (unit tests).
    static constexpr int kFftAutoId = -1;   // combo item id of the "Auto" entry
    static constexpr int kFftMultiResId = -2;   // "Multi-resolution" entry (issue #17)
    juce::ComboBox& fftSizeComboRef() { return fftSizeCombo; }

    // Readability (issue #69): the toggle and the two balance sliders
    // (percent), enabled only while the toggle is on; synced from settings.
    void syncReadabilityControls();
    juce::TextButton& readabilityBtnRef() { return readabilityBtn; }
    juce::Slider& freqBalanceSliderRef() { return freqBalanceSlider; }
    juce::Slider& timeBalanceSliderRef() { return timeBalanceSlider; }

    // The colour map box (unit tests, issue #128).
    juce::ComboBox& colourMapComboRef() { return colourMapCombo; }

    // Stereo Pan sensitivity (unit tests): the slider row is only visible
    // while a Stereo Pan map is shown on a stereo file.
    juce::Slider& panSensSliderRef() { return panSensSlider; }
    juce::Label& panSensLabRef() { return panSensLab; }
    void syncPanSensControls();
    // The Stereo Pan maps' time difference (Max on PR #290): the toggle
    // (Settings::panTimeDiff) and the microphones' spacing
    // (Settings::micSpacingCm, shared with Stereo Pan Control), same rows.
    juce::TextButton& panTimeBtnRef() { return panTimeBtn; }
    juce::Slider& micSpacingSliderRef() { return micSpacingSlider; }

    // Coherence sensitivity (issue #220; unit tests): the slider row is only
    // visible while the Coherence map is chosen. syncPanSensControls() syncs it.
    juce::Slider& cohSensSliderRef() { return cohSensSlider; }
    juce::Label& cohSensLabRef() { return cohSensLab; }
    // The coherence's own FFT size (Settings::cohFftSize; id 1 = the same as
    // the level, else the size), visible with the Coherence maps.
    juce::ComboBox& cohFftComboRef() { return cohFftCombo; }

    // Harmonic marker toggle buttons (unit tests).
    juce::TextButton& showHarmonicsBtnRef() { return showHarmonicsBtn; }
    juce::TextButton& showNumbersBtnRef()   { return showNumbersBtn; }

private:
    void mouseDown (const juce::MouseEvent&) override;   // right-click = Close Panel

    Application& app;
    juce::ComboBox colourMapCombo, fftSizeCombo;
    juce::Slider dBRangeSlider;
    LevelEdit dbRangeEdit, dbMinEdit, dbMaxEdit;
    LevelEdit harmMaxEdit, harmNEdit;                  // harmonic marker rows
    juce::TextButton logToggle;
    juce::TextButton showHarmonicsBtn, showNumbersBtn; // harmonic marker toggles
    juce::Label colourMapLab, dbRangeLab,
                harmMaxLab, harmNLab;
    juce::TextButton resetFreqBtn;
    juce::TextButton refreshBtn;
    juce::TextButton readabilityBtn;                     // issue #69 (display only)
    juce::Slider freqBalanceSlider, timeBalanceSlider;
    juce::Label freqBalanceLab, timeBalanceLab;
    juce::Slider panSensSlider;                          // Stereo Pan sensitivity
    juce::Label panSensLab;
    juce::TextButton panTimeBtn;                         // Stereo Pan: read the time difference too
    juce::Slider micSpacingSlider;                       // ... with the microphones this far apart
    juce::Slider cohSensSlider;                          // Coherence sensitivity (issue #220)
    juce::Label cohSensLab;
    juce::ComboBox cohFftCombo;                          // the coherence's FFT size (issue #220)
    juce::Label cohFftLab;

    class MapPreview : public juce::Component
    {
    public:
        explicit MapPreview (Application& a) : app (a) {}
        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds();
            const int labelH = 18;
            const auto grad = juce::Rectangle<int> (b.getX(), b.getY() + labelH,
                                                    b.getWidth(), std::max (1, b.getHeight() - labelH));

            // A Stereo Pan map on a file without 2 channels draws it with
            // Classic (issue #128): so does the legend.
            const bool stereo = app.audioEngine().isFileLoaded() && app.audioEngine().numChannels() == 2;
            if (isStereoPanMap (app.colourMap) && stereo)
                paintPanScales (g, grad);   // issue #97: level (grey) over pan (hues)
            else if (isCoherenceMap (app.colourMap))
                paintCoherenceScales (g, grad);   // issue #220: level (grey) over coherence (hues)
            else
            {
                // Colour-map gradient: left end = quietest (bottom of the dB range),
                // right end = full scale.
                const auto lut = buildColourLUT (isStereoPanMap (app.colourMap) ? ColourMap::Classic : app.colourMap);
                for (int x = 0; x < grad.getWidth(); ++x)
                {
                    const float t = (float) x / std::max (1, grad.getWidth() - 1);
                    const int i = (int) (t * 255.0f + 0.5f);
                    g.setColour (juce::Colour ((int) lut[i * 4], (int) lut[i * 4 + 1], (int) lut[i * 4 + 2]));
                    g.fillRect (grad.getX() + x, grad.getY(), 1, grad.getHeight());
                }
            }

            // Level scale above the gradient: absolute values in the active file's
            // unit (dB / dB-SPL / dBV / dB-g). The left and right ends are editable
            // LevelEdit fields laid out by SpectralControlsPanel::resized(); only
            // the centre label is drawn here. refresh() repaints this component,
            // so the labels follow both the level controls and Set Scale changes.
            const auto labs = levelScaleLabels ((double) app.settings.dbMinDb,
                                                (double) app.settings.dbMaxDb, app.scale());

            g.setFont (11.0f);
            g.setColour (juce::Colours::lightgrey);
            {
                const int tw = std::max (1, juce::GlyphArrangement::getStringWidthInt
                                                (g.getCurrentFont(), labs[1]));
                g.drawText (labs[1], b.getCentreX() - tw / 2, b.getY(), tw, labelH,
                           juce::Justification::centredLeft);
            }
        }
        /** The Stereo Pan maps' legend (issue #97): two thinner bars, the
            level from black to white over the pan from left to right in
            the map's hues. */
        void paintPanScales (juce::Graphics& g, juce::Rectangle<int> area);
        /** The Coherence maps' legend (issue #220): the level from black to
            white over the coherence, from noise (the pan's L colour) to
            coherent (its R colour) in the map's hues. */
        void paintCoherenceScales (juce::Graphics& g, juce::Rectangle<int> area);
    private:
        Application& app;
    };

    MapPreview preview;

    bool applyHarmInt (const juce::String& text, int& target, int lo, int hi);

    JUCE_DECLARE_NON_COPYABLE (SpectralControlsPanel)
};

// ---------------------------------------------------------- Markers panel

// Modal "Find" dialog shared by the Markers and Transcription panels. The box
// is pre-filled with lastNeedle; on OK, needle receives the trimmed query and
// true is returned (an empty query cancels the search).
bool showFindDialog (juce::Component* parent, const juce::String& title,
                     const juce::String& lastNeedle, juce::String& needle);

// Note: juce::Component already inherits from juce::MouseListener in JUCE 9,
// so overriding mouseDown() below is sufficient (no extra base needed).
class MarkerListPanel : public juce::Component
{
public:
    explicit MarkerListPanel (Application& app);
    void paint (juce::Graphics& g) override;
    void resized() override;
    void refresh(); // call after marker changes / file open/close

    // Right-click context menu actions (also used by unit tests).
    void copyAllMarkers();
    int pasteMarkersFromClipboard();

    // Right-click "Close Panel": set by MainWindow. requestClose() is the
    // testable entry point.
    std::function<void()> onCloseRequested;
    void requestClose() { if (onCloseRequested) onCloseRequested(); }

    // CSV export/import via file chooser.
    void exportMarkersCsv();
    int importMarkersCsv();   // returns how many markers were added

    // Programmatic row selection (normally done via the table UI).
    void selectRow (int row);

    // Time text under the active time-axis scale mode. Durations never carry
    // the Time Offset; Sample mode shows sample counts.
    juce::String markerTimeText (double t, bool duration) const;
    /** Parses a begin/end/length field: displayed value -> real seconds.
        Empty/invalid text yields 0 in displayed units (parseTimeCode parity)
        and sets *ok to false when ok is given. */
    double parseMarkerTime (const juce::String& s, bool duration, bool* ok = nullptr) const;

    // Double-click a row: selects it - which sets the time selection to the
    // marker's range and makes sure both views' time window includes it (+10%
    // margin). Also used by unit tests.
    void activateRow (int row);

    // Excel-style click handling: Shift+click selects the exact anchor..row
    // range (replacing any previous selection); plain clicks move the anchor;
    // Ctrl/Cmd+click toggles one row. Every resulting selection set becomes
    // the time selection and fits in view (via onSelectionSetChanged).
    void onRowClicked (int row, const juce::MouseEvent& e);
    // Removes every marker whose row is selected; refreshes + notifies.
    // The context menu's Delete Selected item and DEL in the list do this.
    void deleteSelected ();
    // DEL in the list with no row selected (and DEL on the tracks): deletes
    // the WAV data of the active selection - zeros a spectral selection, or
    // trims out a time range (app.del).
    void deleteAudioData ();
    // Set by MainWindow: runs the delete through its destructive-edit path
    // (streamed-file materialisation + view refresh). Unset (tests): app.del()
    // followed by app.onStateChange().
    std::function<void()> onDeleteAudioRequested;
    // Pans/zooms both views so that every selected marker is visible
    // (ensureTimeRangeVisible adds the usual 10% margin).
    void fitViewToSelected ();
    // First selected row (-1 when nothing is selected): the detail editors and
    // double-click activation follow it, while Delete Selected removes ALL
    // selected rows.
    int primaryRow() const;
    // Called on any selection change: re-syncs the detail editors, makes the
    // union of the selected markers the time selection and fits the view to it.
    void onSelectionSetChanged ();

    // Accessors for headless unit tests.
    int numSelectedRows() const { return table.getNumSelectedRows (); }
    std::vector<int> selectedRowIndices() const;
    juce::TableListBox& listTable() { return table; }
    sc::ui::FillLastColumn& listColumns() { return columns_; }   // issue #183
    juce::TextButton& addMarkerButton() { return addBtn; }
    // Issue #262 / #264: the search field after Add Marker (F8) keeps the
    // markers whose title or comment matches (the Media panel's operators).
    juce::TextEditor& searchField() { return searchEdit_; }
    void setSearchText (const juce::String& text);
    bool isMarkerShown (int marker) const;   // by the search field
    // Detail section layout (#42). Begin / End / Length sit on one line when
    // each box can still show "hh:mm:ss.xxxx", else Begin and End share a line
    // and Length takes the next, else one per line: timeRowCount() is 1, 2 or 3.
    int timeRowCount() const { return timeRows_; }
    int minTimeFieldWidth() const;
    // The Comments box is 4 lines tall by default. The bar between the
    // buttons and Begin (detailSplitter) trades the list's height for the
    // comment's, down to one line. setCommentHeight clamps to what fits;
    // resetCommentHeight goes back to 4 lines.
    int commentHeightForLines (int lines) const;
    int commentHeight() const { return commentEdit.getHeight(); }
    void setCommentHeight (int px);
    void resetCommentHeight();
    juce::Component& detailSplitter() { return splitter_; }
    // Issue #94: the double chevron after the search field hides the Begin / End /
    // Length / Title / Comments fields (the list takes their room); remembered.
    void setDetailsCollapsed (bool collapsed);
    bool detailsCollapsed() const { return detailsCollapsed_; }
    sc::ui::CollapseChevron& detailsToggle() { return detailsBtn_; }
    // Issue #94: a slow second click on a cell edits it in place (Title,
    // Begin, End, Comment).
    sc::ui::TableCellEditor& cellEditor() { return cellEdit_; }

    // Issue #161, right-click > Show multiple lines (remembered, on by
    // default): a marker whose title or comment has several lines takes one
    // list row per line. The panel's "row" API (selectRow, primaryRow,
    // selectedRowIndices, activateRow, onRowClicked) counts markers; the
    // table's rows are mapped through lineRows().
    void setShowMultipleLines (bool on);
    bool showMultipleLines() const { return app.settings.markersMultiLine; }
    const sc::ui::LineRows& lineRows() const { return lines_; }
    /** The right-click menu and its items. */
    enum ContextItem { ctxCopyAll = 1, ctxPaste = 2, ctxFind = 3, ctxExportCsv = 4, ctxImportCsv = 5,
                       ctxFit = 8, ctxDeleteSelected = 9, ctxMultiLine = 10 };
    juce::PopupMenu buildContextMenu();
    void runContextMenuItem (int itemId);

    // Find (Ctrl+F / F3 / Ctrl+F3): case-insensitive substring search over
    // marker titles and comments. The query/anchor state is independent of
    // the transcription panel's own search.
    void showFindDialog();
    bool findNext();
    bool findPrevious();
    void setFindQuery (const juce::String& q);
    const juce::String& getFindQuery() const { return searchNeedle; }

private:
    void mouseDown (const juce::MouseEvent&) override;
    void showMarkerContextMenu();
    bool findInDirection (int dir);

private:
    Application& app;

    class Model : public juce::TableListBoxModel
    {
    public:
        explicit Model (MarkerListPanel* owner);
        int getNumRows() override;
        void paintRowBackground (juce::Graphics& g, int rowNumber, int width, int height,
                                 bool selected) override;
        void paintCell (juce::Graphics& g, int rowNumber, int columnId, int width, int height,
                        bool selected) override;
        // Excel-style multi-selection: plain click = anchor + single select
        // (JUCE default), Ctrl/Cmd+click toggles one row (JUCE default),
        // Shift+click replaces the selection with the exact range from the
        // anchor to this row - handled by the panel, which also fits view.
        void cellClicked (int rowNumber, int columnId, const juce::MouseEvent&) override;
        void cellDoubleClicked (int rowNumber, int columnId, const juce::MouseEvent&) override;
        void selectedRowsChanged (int) override;
        // DEL deletes the audio of the active (marker-union) time selection.
        void deleteKeyPressed (int) override;

    private:
        MarkerListPanel* owner;
    };

    Model model { this };
    juce::TableListBox table { "", &model };
    sc::ui::TableCellEditor cellEdit_ { table };   // issue #94
    sc::ui::FillLastColumn columns_ { table };      // resizable columns, Comment fills the rest (#183)
    sc::ui::CollapseChevron detailsBtn_;           // issue #94
    bool detailsCollapsed_ = false;
    sc::ui::LineRows lines_;                       // table rows <-> markers (issue #161)
    /** Rebuilds lines_ from the markers (Model::getNumRows does it). */
    void rebuildLines();
    /** The Title field is multi-line while its text has line breaks (#263). */
    void fitTitleFieldTo (const juce::String& text);
    /** The table's rows of these markers. */
    juce::SparseSet<int> rowsOfMarkers (int first, int last) const;

    juce::TextButton addBtn;
    sc::ui::ListSearchField searchEdit_ { "Search titles and comments",
                                          "Show only the markers whose title or comment holds this text. "
                                          "&& (AND), || (OR), ! before a word (NOT); Esc clears it." };
    /** The search changed: the list keeps its selected markers that are still shown. */
    void applySearch();
    juce::TextEditor beginEdit, endEdit, lengthEdit, titleEdit, commentEdit;
    ViewSplitter splitter_;          // list | details, between the buttons and Begin
    int commentWanted_ = -1;         // Comments height the user dragged to (-1 = 4 lines)
    int commentAtPress_ = 0;         // Comments height when the bar was pressed
    int timeRows_ = 3;               // rows taken by Begin / End / Length
    struct LabelSlot { juce::String text; juce::Rectangle<int> area; };
    std::vector<LabelSlot> labels_;  // detail labels, placed by resized()
    int maxCommentHeight() const;    // tallest Comments box that leaves the list its minimum
    int selectedRow = -1;
    bool editing = false; // guard against feedback loops in text editors
    int anchorRow = -1;   // last plain-clicked row: the Shift+click range origin

    juce::String searchNeedle;   // current find query (empty = none)
    int searchAnchorRow = -1;    // row of the last found match (-1 = none)

    void updateDetails();

    // Detail editors: typing only marks the field pending; the edits are
    // applied together on Return / focus loss / before the selection moves.
    enum { kPendingBegin = 1, kPendingEnd = 2, kPendingLength = 4,
           kPendingTitle = 8, kPendingComment = 16 };
    int pendingEdits = 0;
    const FileDoc* detailsDoc = nullptr;   // doc whose markers the editors show
    void commitPendingEdits (bool followMarker = true);
    void applyBeginEnd (int id, bool beginDirty, bool endDirty);
    void applyLength (int id);
    void applyTitleComment (int id, bool title, bool comment);

    JUCE_DECLARE_NON_COPYABLE (MarkerListPanel)
};

#if defined(SC_ENABLE_AI) && SC_ENABLE_AI
// ------------------------------------------------- Transcription panel

/** Whisper transcription segments for the active file (Phase 3 of the AI plan).
    A read-only table of [start, end, text] rows plus a "Transcribe..." button
    (which opens the model/language dialog via onRunRequested) and a
    "Transcribe Folder..." button (batch transcription via
    onRunFolderRequested). Double-clicking a row jumps the playhead to its start and selects
    its range. Segments live in FileDoc::sctt and are saved into WAV files as
    an SCTT RIFF chunk — they never appear in the Markers panel.

    Searching is shortcut-driven (Ctrl+F / F3 / Ctrl+F3, or right-click >
    Find): there is no on-panel search box. The query/anchor state is
    independent of the markers panel's own search. */
class TranscriptionPanel : public juce::Component
{
public:
    explicit TranscriptionPanel (Application& app);
    void paint (juce::Graphics& g) override;
    void resized() override;
    void refresh();   // call after transcription changes / file open/close

    // Case-insensitive substring search over the segment texts. Selects and
    // scrolls to the next/previous match (wrapping around), jumps the
    // playhead there like a double-click, and returns false when no segment
    // matches at all.
    void showFindDialog();
    bool findNext();
    bool findPrevious();
    void setFindQuery (const juce::String& q);
    const juce::String& getFindQuery() const { return searchNeedle; }

    // Creates a marker spanning the segment's time range (point marker when
    // it has no length), titled with its text; the full text goes into the
    // marker comment. Persists the sidecar and refreshes all panels/views.
    void addMarkerForRow (int rowNumber);
    // The context menu's "Add as marker(s)": one marker per selected segment,
    // or just `fallbackRow` when nothing is selected. Returns how many were
    // added; persists the sidecar and refreshes all panels/views once.
    int addMarkersForSelection (int fallbackRow);

    // Right-click "Edit...": modal dialog editing start/end/text of the given
    // segment; commits through applySegmentEdit.
    void showEditDialog (int rowNumber);
    // Applies an edit to one segment (times in seconds). Returns false when
    // there is no document, the times are not finite or negative. Swaps
    // start/end when they arrive reversed. Persists and refreshes on success.
    bool applySegmentEdit (int rowNumber, double startSec, double endSec,
                           const juce::String& text);
    // Inserts a new empty segment at the selection start (or playhead) in
    // sorted order and selects it; returns the new row number (-1 = no doc).
    int addEntry();
    // Removes every selected row (the fallback row when nothing is selected),
    // persists and refreshes.
    void removeSelectedRows (int fallbackRow);

    // Excel-friendly clipboard exchange: a "Start\tEnd\tText" header plus one
    // tab-separated line per segment. Paste accepts the same layout (the
    // header row is optional) and inserts every parsed segment in sorted
    // order, then selects them all.
    void copySelectedRows();
    void copyAllRows();
    void pasteFromClipboard();

    // Jumps to a segment: moves the playhead, selects its time range and pans
    // both views so the whole selection is visible (with 10% breathing room,
    // like marker / stored-selection double-clicks). Used by double-clicks
    // and find jumps.
    void activateRow (int rowNumber);

    // Excel-style click handling for the segment table: plain click selects
    // one row, Ctrl/Cmd+click toggles a row, Shift+click selects exactly from
    // the anchor to the clicked row. Right-clicks are ignored here - they only
    // show the context menu and must never disturb an existing multi-selection.
    void onRowClicked (int row, const juce::MouseEvent& e);

    // Accessors for headless unit tests.
    int numSelectedRows() const { return table.getNumSelectedRows (); }
    std::vector<int> selectedRowIndices() const;
    juce::TableListBox& listTable() { return table; }
    sc::ui::TableCellEditor& cellEditor() { return cellEdit_; }

    // Set by MainWindow: opens the model/language dialog and starts the run.
    std::function<void()> onRunRequested;
    // Set by MainWindow: batch-transcribes every WAV in a chosen folder tree
    // (folder chooser + options dialog, files updated in place).
    std::function<void()> onRunFolderRequested;

    // Right-click "Close Panel": set by MainWindow. requestClose() is the
    // testable entry point.
    std::function<void()> onCloseRequested;
    void requestClose() { if (onCloseRequested) onCloseRequested(); }

private:
    Application& app;

    class Model : public juce::TableListBoxModel
    {
    public:
        explicit Model (TranscriptionPanel* owner);
        int getNumRows() override;
        void paintRowBackground (juce::Graphics& g, int rowNumber, int width, int height,
                                 bool selected) override;
        void paintCell (juce::Graphics& g, int rowNumber, int columnId, int width, int height,
                        bool selected) override;
        void cellClicked (int rowNumber, int columnId, const juce::MouseEvent&) override;
        void cellDoubleClicked (int rowNumber, int columnId, const juce::MouseEvent&) override;
        void selectedRowsChanged (int) override;
        // DEL with the list focused removes the selected segments (issue #94).
        void deleteKeyPressed (int) override;

    private:
        TranscriptionPanel* owner;
    };

    void mouseDown (const juce::MouseEvent&) override;   // right-click = Close Panel

    Model model { this };
    juce::TableListBox table { "", &model };
    sc::ui::TableCellEditor cellEdit_ { table };   // Start / End / Text in place (issue #94)

    juce::TextButton runBtn, folderBtn;

    void createMarkerForSegment (const ScttSegment& s);

    bool findInDirection (int dir);

    juce::String buildSegmentsTsv (const std::vector<int>& rows) const;

    juce::String searchNeedle;   // current find query (empty = none)
    int searchAnchorRow = -1;    // row of the last found match (-1 = none)
    int anchorRow = -1;          // Excel-style selection anchor for Shift+click

    JUCE_DECLARE_NON_COPYABLE (TranscriptionPanel)
};
#endif // SC_ENABLE_AI

// ------------------------------------------------- Selection panel

/** Named spectral selections (store / recall).

    - The table lists this file's saved selections (Name + Comment columns;
      no inline editing anywhere). Save stores the CURRENT selection under a
      name (auto-named "Selection 01", "Selection 02"...; with no spectral
      selection active a plain time range is stored as a full-height band).
    - Double-clicking a row recalls that entry as the live selection. Rows
      support Excel-style multi-selection: plain click selects one row (and
      sets the anchor), Ctrl/Cmd+click toggles a single row, Shift+click
      range-selects from the anchor to the clicked row; the union of all
      selected entries becomes the live mask and both views fit its time
      extent (+10%).
    - Right-click offers "Edit..." (name + comment dialog) and "Delete
      Selected" (removes list rows only). DEL deletes the AUDIO under the
      live selection instead (undoable); the Delete button removes selected
      rows.
    - The list persists automatically with the file's unified metadata
      (embedded SCMD chunk or .meta.json sidecar) on every Save. */
// Derives from FileDragAndDropTarget so .selections.json files can be
// dropped straight onto the panel (JUCE routes a drop to the nearest
// ancestor target under the cursor).
class SelectionPanel : public juce::Component,
                       public juce::FileDragAndDropTarget
{
public:
    explicit SelectionPanel (Application& app);
    void paint (juce::Graphics& g) override;
    void resized() override;
    void refresh();   // call after doc changes / selection or list changes

    // Store the current selection (time range in Time Range mode, live
    // spectral selection otherwise) under an auto-assigned name. Also used
    // by unit tests.
    void doSave();
    // Recall a stored selection: replaces the live spectral selection with it
    // and makes sure both views' time window includes its time range (+10%
    // margin). Also used by unit tests.
    void doRecall (int row);
    // Replaces the live spectral selection with the UNION of every selected
    // stored selection (shapes appended in row order) and fits the view to
    // their combined time range. Called on any table selection change.
    void recallSelected ();

    // Excel-style click handling: Shift+click selects the exact anchor..row
    // range; plain clicks move the anchor; Ctrl/Cmd+click toggles one row.
    // Every resulting selection set becomes the live spectral selection and
    // fits in view (via onSelectionSetChanged). Double-clicking any cell
    // recalls that row's stored selection.
    void onRowClicked (int row, const juce::MouseEvent& e);
    // Removes every stored selection whose row is selected; refreshes +
    // notifies. The Delete button, the context-menu item and DEL in the list
    // do this.
    void deleteSelected ();
    // DEL in the list with no row selected (and DEL on the tracks): deletes
    // the WAV data of the active selection - zeros a spectral selection, or
    // trims out a time range (app.del).
    void deleteAudioData ();
    // Set by MainWindow: runs the delete through its destructive-edit path
    // (streamed-file materialisation + view refresh). Unset (tests): app.del()
    // followed by app.onStateChange().
    std::function<void()> onDeleteAudioRequested;
    // Pans/zooms both views so that every selected stored selection's time
    // range is visible (ensureTimeRangeVisible adds the usual 10% margin).
    void fitViewToSelected ();
    // First selected row (-1 when nothing is selected): recall and Edit follow
    // it, while Delete Selected removes ALL selected rows.
    int primaryRow() const;
    // Called on any selection change: makes the union of the selected stored
    // selections the live spectral selection and fits the view to it.
    void onSelectionSetChanged ();

    // "Clone Harmonics by Numbers..." dialog (replaces the old inline
    // multiplier field + Apply button). Returns without doing anything when
    // there is no current spectral selection to clone.
    void showCloneNumbersDialog();
    // Toggles the interactive "Clone Harmonics by Mouse" pick mode on/off.
    void toggleClonePick ();
    /** Right-click "Select Harmonics..." / "Store Harmonics as Group..."
        (issue #219) on the selected stored selections (a group's row = its
        members): opens the settings dialog (include/HarmonicsDialog.h) on
        them. Their other harmonics join them in the live selection, or are
        stored one per harmonic in a group that holds them too: the group
        whose row is selected, else a new one they move into. False (a
        message says why) when no stored selection is selected. */
    bool harmonicsOfSelected (bool store);

    // Right-click "Edit...": dialog to rename the primary selected stored
    // selection and change its comment.
    void showEditDialog ();
    // Applies a new name/comment to the primary selected row (an empty name
    // keeps the old one). The Edit dialog commits through this; unit tests
    // call it directly.
    void applyNameComment (const juce::String& name, const juce::String& comment);
    // Next free auto-assigned store name: "Selection 01", "Selection 02", ...
    // (the smallest index not already used as a name).
    juce::String nextSelectionName() const;

    /** Groups (issue #39): one row of the list is a stored selection
        (item >= 0) or a group's own row (item = -1) followed by its members,
        indented - unless the group is collapsed (its arrow). Selecting a
        group's row recalls all its members. Without groups the rows are the
        stored selections in order. */
    using Row = sc::groups::Row;
    int numListRows() const { syncRows(); return (int) rows_.size(); }
    Row listRow (int row) const { syncRows(); return row >= 0 && row < (int) rows_.size() ? rows_[(size_t) row] : Row {}; }
    /** The stored selection a row shows (-1 for a group row). */
    int itemOfRow (int row) const { return listRow (row).item; }
    /** Issue #288: a stored selection whose name or comment has several lines
        takes one row per line (Row::line); the rows of the entry shown on
        `row`. The list selects and edits an entry as a whole. */
    juce::Range<int> entryRows (int row) const { syncRows(); return sc::groups::entryRows (rows_, row); }
    /** The group whose own row is `row` (0 when it is a selection's row). */
    int groupOfRow (int row) const { return listRow (row).item < 0 ? listRow (row).group : 0; }
    /** The stored selections the rows stand for: a group row is all its members. */
    std::vector<int> itemsOfRows (const std::vector<int>& rows) const;
    /** Right-click > Group / Ungroup the selected stored selections. */
    void groupSelected();
    void ungroupSelected();
    /** A group row's arrow: folds its selections away under it, or shows them. */
    void toggleCollapsed (int row);
    /** Right-click > Rename Group... (also a double-click on a group's name). */
    void showRenameGroupDialog (int groupId);
    /** The context menu for the current row selection, and running one of
        its items (tests use both). */
    juce::PopupMenu buildContextMenu();
    void runContextMenuItem (int id);

    // Issue #264: the button and the search field at the bottom.
    juce::TextButton& addSelectionButton() { return saveBtn; }
    juce::TextEditor& searchField() { return searchEdit_; }
    void setSearchText (const juce::String& text);
    /** Whether the search field shows stored selection `item`. */
    bool isItemShown (int item) const;

    // Accessors for headless unit tests.
    int numSelectedRows() const { return table.getNumSelectedRows (); }
    std::vector<int> selectedRowIndices() const;
    juce::TableListBox& listTable() { return table; }
    sc::ui::FillLastColumn& listColumns() { return columns_; }   // issue #183
    sc::ui::TableCellEditor& cellEditor() { return cellEdit_; }
    void simulateCellClick (int row, int columnId, const juce::MouseEvent& e)
    {
        model.cellClicked (row, columnId, e);
    }

    // Loads `f` into the active doc's saved-selection list (replacing it).
    // Returns false - leaving everything unchanged - when the file is missing,
    // not .json, or not a valid saved-selections document. Used by the
    // drag & drop import; the loaded list persists with the file's unified
    // metadata on the next Save.
    bool loadSelectionsFromFile (const juce::File& f);

    // Drag & drop of .selections.json files onto the panel (also used by unit tests).
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

    // Right-click "Close Panel": set by MainWindow. requestClose() is the
    // testable entry point.
    std::function<void()> onCloseRequested;
    void requestClose() { if (onCloseRequested) onCloseRequested(); }

private:
    Application& app;

    class Model : public juce::TableListBoxModel
    {
    public:
        explicit Model (SelectionPanel* owner);
        int getNumRows() override;
        void paintRowBackground (juce::Graphics& g, int rowNumber, int width, int height,
                                 bool selected) override;
        void paintCell (juce::Graphics& g, int rowNumber, int columnId, int width, int height,
                        bool selected) override;
        // Excel-style multi-selection: plain click = anchor + single select
        // (JUCE default), Ctrl/Cmd+click toggles one row (JUCE default),
        // Shift+click replaces the selection with the exact range from the
        // anchor to this row - handled by the panel, which also fits view.
        void cellClicked (int rowNumber, int columnId, const juce::MouseEvent&) override;
        // Double-clicking any cell recalls that row's stored selection.
        void cellDoubleClicked (int rowNumber, int columnId, const juce::MouseEvent&) override;
        void selectedRowsChanged (int) override;
        // DEL deletes the audio data of the active selection (app.del).
        void deleteKeyPressed (int) override;

    private:
        SelectionPanel* owner;
    };

    Model model { this };
    juce::TableListBox table { "", &model };
    sc::ui::TableCellEditor cellEdit_ { table };   // Name / Comment in place (issue #94)
    sc::ui::FillLastColumn columns_ { table };      // resizable columns, Comment fills the rest (#183)

    // Issue #264: Add Selection (Shift+F8) and the search field; Recall
    // (a click on a row recalls it) and Delete (DEL, right-click) are gone.
    juce::TextButton saveBtn;
    sc::ui::ListSearchField searchEdit_ { "Search names and comments",
                                          "Show only the stored selections whose name or comment holds this text "
                                          "(a group with them; a group whose name matches shows all its selections). "
                                          "&& (AND), || (OR), ! before a word (NOT); Esc clears it." };
    juce::Label savedLab;

    FileDoc* selListDoc = nullptr;   // doc whose list the current rows belong to
    int anchorRow = -1;              // last plain-clicked row: Shift+click origin
    // What each list row shows: rebuilt by refresh(), and whenever the
    // document's list changed without one (syncRows).
    mutable std::vector<Row> rows_;
    mutable const FileDoc* rowsDoc_ = nullptr;
    mutable std::vector<int> rowsKey_;   // the group of each item, then the folded groups
    std::vector<int> currentRowsKey() const;
    void rebuildRows() const;
    void syncRows() const;

    void mouseDown (const juce::MouseEvent&) override;
    void showLoadContextMenu();

    // Drag-over highlight feedback.
    void fileDragEnter (const juce::StringArray&, int, int) override;
    void fileDragExit (const juce::StringArray&) override;
    bool dragOver = false;

    void doDelete();

    JUCE_DECLARE_NON_COPYABLE (SelectionPanel)
};

// ---------------------------------------------------------------- Drawing panel

/** Small toggle button that paints a visibility eye icon. Used as the master
    show/hide switch at the top of the Drawing panel (shown = all visible). */
class EyeButton : public juce::Button
{
public:
    explicit EyeButton (const juce::String& name) : juce::Button (name) {}

    bool shown = true;   // what the icon depicts: are drawings currently visible?
    /** Optional Shift+left-click handler. When set, a shift-click is consumed
        here and does not trigger the normal button click. */
    std::function<void(const juce::MouseEvent&)> onShiftClick;

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (onShiftClick && e.mods.isLeftButtonDown() && e.mods.isShiftDown())
            onShiftClick (e);
        else
            juce::Button::mouseDown (e);
    }

    void paintButton (juce::Graphics& g, bool over, bool down) override;
};

/** Bottom tab listing the active file's spectrogram drawings: text, arrows,
    rectangles and freehand strokes. Each row carries a visibility eye icon;
    the top-left button is the master show/hide switch for all of them. New
    items are created from the context menu (or the t/a/r/d/o shortcuts) by
    clicking or dragging on the spectrogram itself. The list persists with
    the file's unified metadata, like the saved selections. */
class DrawingPanel : public juce::Component
{
public:
    explicit DrawingPanel (Application& app);
    ~DrawingPanel();

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Re-reads the active doc's drawing list into the table and syncs the
        master show/hide button state. */
    void refresh();

    // Excel-style multi-selection: plain click selects one row, Ctrl/Cmd
    // toggles a row, Shift range-selects from the anchor; every selection
    // change fits all selected drawings into view (10% margin each side).
    void onRowClicked (int row, const juce::MouseEvent& e);
    // The fit is deferred to the message loop so an eye-icon click can cancel
    // it: TableListBox auto-selects the clicked row BEFORE cellClicked runs,
    // which would otherwise move the view when only visibility was toggled.
    void scheduleFit();
    void cancelPendingFit();
    // Removes every drawing whose row is selected.
    void deleteSelected ();
    // Pans/zooms both views so that every selected drawing is visible with a
    // 10% margin on each side (ensureDrawingVisible applies the margin).
    void fitViewToSelected ();
    int primaryRow() const;

    // Right-click "Edit...": dialog for the row's text/comment, colour,
    // width and text size. Kind and geometry are unchanged.
    void showEditDialog (int row);
    // Applies an edited item's fields to the row (used by the Edit dialog;
    // unit tests call it directly).
    void applyDrawingEdit (int row, const DrawingItem& updated)
    {
        const int item = itemOfRow (row);
        if (item >= 0) app.applyDrawingEdit (item, updated);
    }

    /** One row of the list: a drawing (item >= 0), or a group's own row
        (item = -1) followed by its members, indented - unless the group is
        collapsed (its arrow), then the group's row stands for all of them.
        Without groups the rows are the drawings in order. */
    using Row = sc::groups::Row;
    int numListRows() const { return (int) rows_.size(); }
    Row listRow (int row) const { return row >= 0 && row < (int) rows_.size() ? rows_[(size_t) row] : Row {}; }
    /** The drawing a row shows (-1 for a group row). */
    int itemOfRow (int row) const;
    /** Issue #288: a drawing whose comment has several lines takes one row
        per line (Row::line); the rows of the entry shown on `row`. The list
        selects and edits an entry as a whole. */
    juce::Range<int> entryRows (int row) const { return sc::groups::entryRows (rows_, row); }
    /** The drawings the rows stand for: a group row is all its members. */
    std::vector<int> itemsOfRows (const std::vector<int>& rows) const;
    /** Group / Ungroup the selected drawings (right-click menu). */
    void groupSelected();
    void ungroupSelected();
    /** The group whose own row is `row` (0 when it is a drawing's row). */
    int groupOfRow (int row) const { return listRow (row).item < 0 ? listRow (row).group : 0; }
    /** A group row's arrow: folds its drawings away under it, or shows them. */
    void toggleCollapsed (int row);
    /** Right-click > Rename Group... (also a double-click on a group's row). */
    void showRenameGroupDialog (int groupId);
    /** Selects the rows of the app's drawing selection (made in the
        spectrogram), without moving the view. */
    void syncSelectionFromApp();

    // Accessors for headless unit tests.
    int numSelectedRows() const { return table.getNumSelectedRows (); }
    std::vector<int> selectedRowIndices() const;
    juce::TableListBox& listTable() { return table; }
    sc::ui::TableCellEditor& cellEditor() { return cellEdit_; }
    void simulateCellClick (int row, int columnId, const juce::MouseEvent& e)
    {
        model.cellClicked (row, columnId, e);
    }
    /** The context menu's items for the current row selection (tests). */
    juce::PopupMenu buildContextMenu();
    /** Runs one of the context menu's items (tests). */
    void runContextMenuItem (int id);

    // Right-click "Close Panel": set by MainWindow. requestClose() is the
    // testable entry point.
    std::function<void()> onCloseRequested;
    void requestClose() { if (onCloseRequested) onCloseRequested(); }

private:
    Application& app;

    class Model : public juce::TableListBoxModel
    {
    public:
        explicit Model (DrawingPanel* owner);
        int getNumRows() override;
        void paintRowBackground (juce::Graphics& g, int rowNumber, int width, int height,
                                 bool selected) override;
        // Column 1 draws the per-item visibility eye icon; clicking it
        // toggles that item's hidden state and cancels the pending view fit,
        // so the viewed range never changes.
        void paintCell (juce::Graphics& g, int rowNumber, int columnId, int width, int height,
                        bool selected) override;
        void cellClicked (int rowNumber, int columnId, const juce::MouseEvent&) override;
        // Double-click selects the row and fits it into view.
        void cellDoubleClicked (int rowNumber, int columnId, const juce::MouseEvent&) override;
        void selectedRowsChanged (int) override;
        // DEL with the list focused removes the selected drawings (issue #53).
        void deleteKeyPressed (int) override;

    private:
        DrawingPanel* owner;
    };

    Model model { this };
    juce::TableListBox table { "", &model };
    sc::ui::TableCellEditor cellEdit_ { table };   // Comment / group name in place (issue #94)

    // Top row: master visibility switch + the defaults for NEW drawings.
    EyeButton showAllBtn { "Show" };
    juce::TextButton colourBtn { "Colour" }, deleteBtn { "Delete Selected" };
    juce::Slider widthSlider, textSizeSlider;
    juce::Label widthLab, sizeLab;

    FileDoc* listDoc = nullptr;   // doc whose list the current rows belong to
    int anchorRow = -1;           // last plain-clicked row: Shift+click origin
    std::vector<Row> rows_;       // what each list row shows (rebuilt by refresh)
    bool syncingSelection_ = false;   // selecting rows for the app: no view fit, no echo
    void rebuildRows();

    // Deferred-fit bookkeeping lives in a shared object so pending callAsync
    // lambdas never read freed panel memory: each lambda holds its own
    // reference, and destruction flips alive=false (same-thread guarantee:
    // both run on the message thread).
    struct FitState { std::atomic<int> token { 0 }; bool alive = true; };
    std::shared_ptr<FitState> fitState_;

    void mouseDown (const juce::MouseEvent&) override;
    void showContextMenu (int row);
    void doDelete();
    void toggleShowAll();
    void showColourPicker (std::function<void(juce::Colour)> onPicked);

    JUCE_DECLARE_NON_COPYABLE (DrawingPanel)
};

/** Preview plot at the bottom of the Tables panel: shows one focused table's
    parameters on its own time axis, with the document playhead as a red
    line. A left click reports the clicked table time in seconds: the panel
    feeds it to a pending 1/2-point alignment, or moves the playhead there
    (dragging keeps moving it). */
class TablesPlotView : public juce::Component
{
public:
    explicit TablesPlotView (Application& appIn);

    std::function<void(double tTableSecs)> onPointClicked;
    /** Left-button drag: the table time now under the mouse. */
    std::function<void(double tTableSecs)> onPointDragged;
    /** A left-drag on the graph or its time axis selected a time range, in
        **document** seconds (this plot's alignment map applied). The owner
        applies it to the document, which draws the band here as well. Not
        used while a click-based alignment is in progress: those gestures keep
        consuming the plot's clicks and a drag still just scrubs. */
    std::function<void(juce::Range<double>)> onSelectTimeRange;
    /** Set by the TablesPanel while a click-based alignment needs this plot. */
    void setAlignmentPending (bool p) { alignmentPending_ = p; }
    /** The reference points chosen so far (table seconds): each is shown with
        a round orange indicator on the focused parameter's curve, or on a
        line through the plot for a whole table (issue #155). */
    void setAlignMarks (std::vector<double> tableTimes) { alignMarks_ = std::move (tableTimes); repaint(); }
    const std::vector<double>& alignMarks() const { return alignMarks_; }

    /** What the plot currently shows (tests, docs): the table-time window and
        the effective value range. With no pan/zoom these are the whole table
        and the auto-fitted value range. */
    std::pair<double, double> getViewTime() const;
    std::pair<double, double> getValueRange() const;
    /** Back to the whole table and the auto value range (double-click). */
    void resetView();

    void setFocusTableIndex (int idx);   // -1 = nothing to show
    /** The parameter whose own time alignment maps the playhead (the
        primary selected row); -1 = the table's alignment alone. */
    void setFocusParamIndex (int idx);
    int focusTableIndex() const { return focusIdx_; }
    int focusParamIndex() const { return focusParam_; }
    /** Plot column <-> table time; the same mapping draws the curves. */
    double xToTableTime (int x) const;
    float tableTimeToX (double tTableSecs) const;
    /** Value under a plot y, of the range currently drawn (unit tests). */
    double yToValue (float y) const;
    /** Duration of the focused table in seconds (0 when none). */
    double tableDuration() const;

    /** Document time <-> time of the focused table (docTime = offset +
        scale * tableTime, the table's alignment composed with the focused
        parameter's). Identity when nothing is focused. */
    double docToTableTime (double docSecs) const;
    double tableToDocTime (double tTableSecs) const;

    /** The document playhead (seconds): drawn as a red line where it falls
        inside the focused table. Repaints only when the line moves. */
    void setPlayhead (double docSecs);
    double getPlayhead() const { return playheadDoc_; }

    /** The shared time selection in document seconds, drawn as a blue band
        through the focused table's alignment map. Empty = no band. */
    void setSelection (const juce::Range<double>& s);
    /** Column of the playhead line, or -1 when it is not drawn. */
    int playheadX() const;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;   // reset the view
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMove (const juce::MouseEvent&) override;   // hover value readout
    void mouseExit (const juce::MouseEvent&) override;

private:
    Application& app;
    int focusIdx_ = -1;
    int focusParam_ = -1;
    double playheadDoc_ = -1.0;
    juce::Range<double> selectionDoc_;   // shared time selection (empty = none)
    int shownPlayheadX_ = -1;          // column computed at the last paint (change detection)
    bool pointGesture_ = false;        // a left-button press reported through onPointClicked
    bool alignmentPending_ = false;    // a click-based alignment owns the plot's clicks
    std::vector<double> alignMarks_;   // chosen reference points (table seconds, issue #155)

    // A left-drag that moved past this many pixels selects a time range
    // instead of scrubbing (the threshold the dedicated track uses too).
    static constexpr int kSelectDragPx = 4;
    bool selectDrag_ = false;
    int pressX_ = 0, pressY_ = 0;
    double pressTTab_ = 0.0;           // table time under the press

    // Middle-drag: pan both axes at half cursor speed, measured from the last
    // delivered position (the anchors advance, so a clamped edge never leaves
    // a dead zone to unwind) - the scheme the waveform/spectral views use.
    bool panDrag_ = false;
    int panLastX_ = 0, panLastY_ = 0;

    // Panned view: table-time window and value range. An empty window and
    // !haveVal_ mean "the whole table" / "the auto-fitted range", which is
    // what the plot shows until something is dragged.
    double viewT0_ = 0.0, viewT1_ = 0.0;
    double valLo_ = 0.0, valHi_ = 0.0;
    bool haveVal_ = false;

    /** Table-time window currently shown: {start, end} (whole table when none). */
    std::pair<double, double> viewWindow() const;
    /** Auto-fitted value range over the visible parameters (unpadded). */
    bool autoValueRange (double& lo, double& hi) const;
    void panViewByCursor (int x, int y);
    juce::Point<int> hoverPos_ {-1, -1};
    std::vector<std::pair<juce::String, juce::Colour>> hoverLabels_;
    juce::Rectangle<int> plotRect() const;   // curves area (time labels below)
    std::pair<double, double> focusTimeMap() const;   // {offset, scale}
    void collectHoverLabels (int x, int y);
};

/** The horizontal bar between the Tables panel's list and its preview
    plot: dragging it trades height between the two. */
class TablesSplitter : public juce::Component
{
public:
    TablesSplitter() = default;   // the non-copyable macro suppresses the implicit one
    /** Fired while dragging: vertical distance in pixels since mouseDown
        (positive = down = a shorter plot). */
    std::function<void (int)> onDrag;
    /** Fired on release (the panel persists the new height). */
    std::function<void()> onDragEnd;

    void paint (juce::Graphics& g) override;
    juce::MouseCursor getMouseCursor() override { return juce::MouseCursor::UpDownResizeCursor; }
    void mouseDown (const juce::MouseEvent& e) override { dragStartY_ = e.getScreenY(); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (onDrag != nullptr) onDrag (e.getScreenY() - dragStartY_);
    }
    void mouseUp (const juce::MouseEvent&) override { if (onDragEnd != nullptr) onDragEnd(); }

private:
    int dragStartY_ = 0;
    JUCE_DECLARE_NON_COPYABLE (TablesSplitter)
};

/** Modal colour picker for one table parameter's colour square. Shows the
    12 built-in swatches plus any user-defined custom colours: clicking a
    swatch selects it and reveals its RGB values (custom swatches are editable
    in place), New/Delete/Reset manage the custom list on the right, and OK
    applies the selection while Cancel discards everything - including palette
    edits made while the dialog was open. */
class TablesColourDialog : public juce::DocumentWindow
{
public:
    /** currentIdx = the parameter's colour index before opening; customs is
        seeded from the persisted user palette (settings.tableCustomColours). */
    explicit TablesColourDialog (const juce::String& title, int currentIdx,
                                 std::vector<juce::Colour> customs);

    /** Selected palette index when OK was pressed (-1 = cancelled). */
    int resultIndex() const { return result_; }
    /** The edited custom colour list to persist on OK (empty if none left). */
    const std::vector<juce::Colour>& resultCustoms() const { return customsResult_; }

    // Accessors for headless unit tests.
    int selectedSwatch() const { return selected_; }
    juce::Colour swatchColourAt (int i) const;
    void selectForTest (int idx);
    void newForTest ();
    void deleteForTest ();
    void resetForTest ();
    void setRgbForTest (int r, int g, int b);
    void okForTest ();      // same as clicking OK
    void cancelForTest ();  // same as clicking Cancel

private:
    class SwatchGrid : public juce::Component
    {
    public:
        explicit SwatchGrid (TablesColourDialog* ownerIn);
        std::function<void(int)> onSelect;   // clicked palette index
        int swatchAt (juce::Point<int> p) const;
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
    private:
        TablesColourDialog* owner_;
    };

    static constexpr int kCols   = 7;   // swatches per row
    static constexpr int kSwW    = 32, kSwH = 24;
    static constexpr int kPitchX = 36, kPitchY = 28;
    static constexpr int kMaxCustoms = 64;            // cap on user swatches

    std::vector<juce::Colour> colours_;   // working copy: defaults + customs
    int selected_ = 0;
    int result_ = -1;
    std::vector<juce::Colour> customsResult_;

    SwatchGrid grid_ { this };
    juce::TextButton newBtn_, deleteBtn_, resetBtn_;   // right-hand column
    juce::Label rLbl_, gLbl_, bLbl_;
    juce::TextEditor rEd_, gEd_, bEd_;   // RGB of the selected swatch (onTextChange -> rgbFieldChanged)
    juce::TextButton okBtn_, cancelBtn_;              // bottom row

    void layout();                       // recompute window size from swatch count
    void selectSwatch (int idx);         // syncs RGB fields + grid highlight
    void rgbFieldChanged ();             // parses the editors into the working colour
    void doNew();
    void doDelete();
    void doReset();
    void doOk();
    void doCancel();

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;   // Enter=OK, Escape=cancel
    void userTriedToCloseWindow() override { doCancel (); }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TablesColourDialog)
};

/** Left-column tab managing imported CSV tables. Each table is an indented
    list of its parameter columns; every row carries a visibility eye icon and
    each parameter row a colour square (single click cycles the palette -
    deferred until the double-click window passes; double-click opens the
    colour picker dialog with custom swatches, RGB editing and OK/Cancel).
    Tables themselves carry no colour. Tables are created by
    dropping CSV files on the app or via right-click "Paste to new table".
    The top row is the display-mode dropdown (Inside Table Panel Only - the
    default, nothing drawn outside the panel - / Overlay on Waveform /
    Overlay on Spectrogram / Dedicated track); the right-click menu shows or
    hides every table and parameter.

    Alignment: tables and parameters can be aligned in time against the
    waveform/spectrogram timeline - manually (offset + scale prompt) or by
    clicking reference points (1 point = shift, 2 points = shift + stretch).
    Parameters additionally carry value transforms (normalized/inverted/
    absolute before offset/scale). Everything persists with the file's
    metadata bundle. */
class TablesPanel : public juce::Component,
                   public juce::Timer   // single-click colour-cycle delay (see timerCallback)
{
public:
    explicit TablesPanel (Application& app);
    ~TablesPanel();

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Re-reads the active doc's table list into rows and syncs the header.
        Called after any change (import, removal, alignment, mode switch). */
    void refresh();

    // Excel-style multi-selection over mixed table/parameter rows: plain click
    // selects one row, Ctrl/Cmd toggles, Shift range-selects from the anchor.
    void onRowClicked (int row, const juce::MouseEvent& e);

    /** Comment column (issue #51): the note of a row's table or parameter,
        edited in place by a slow second click on the cell (issue #94), like
        the Name. */
    juce::String commentForRow (int row) const;
    void setCommentForRow (int row, const juce::String& text);
    /** A click on a Comment cell acts like a click on any other cell of the
        row (select, preview, right-click menu). */
    void commentCellClicked (int row, const juce::MouseEvent& e);
    /** The list's column widths, "w1,w2,w3,w4" (saved with the settings). */
    juce::String columnWidths() const;

    struct RowRef { int tableIdx = -1; int paramIdx = -1; };   // paramIdx<0 = the table itself
    RowRef rowRef (int row) const;
    bool isTableRow (int row) const;

    int primaryRow() const;
    std::vector<int> selectedRowIndices() const;
    /** (tableIdx, paramIdx) pairs for the current selection: parameter rows
        directly, and every parameter of a selected table row. Used by the
        dedicated track's Edit menu; empty when nothing is selected. */
    std::vector<std::pair<int, int>> selectedParamRows() const;
    int numSelectedRows() const { return table.getNumSelectedRows (); }

    // Context menu actions.
    void removeSelected();
    void downsamplePrimaryTable();
    void copySelection();
    void pasteToNewTable();
    /** "Table from Spectral Selection": Application::addTableFromSpectralSelection,
        then the new table is selected (errors go to the status line). */
    void tableFromSpectralSelection();
    /** Selects only the given table's row in the list and points the
        preview plot at it. */
    void selectTable (int tableIdx);
    void selectNewestTable();
    /** Colour picker dialog for one parameter (double-click on its square).
        Single clicks only cycle the palette - never open this. */
    void showColourPicker (int tableIdx, int paramIdx);

    /** Applies the pending single-click colour cycle now: the timer does this
        after JUCE's 400 ms double-click window has passed; unit tests call it
        directly instead of waiting for the timer. */
    void flushPendingColourCycle();

    // Shift+click visibility operations ("solo" semantics): showing only the
    // clicked parameter / table - or turning all visibility off again when that
    // state was already active. toggleAllVisibility (right-click Show All /
    // Hide All) shows every table and parameter, or hides them all.
    void soloParameter (int tableIdx, int paramIdx);
    void soloTable (int tableIdx);
    void toggleAllVisibility ();

    /** Rename the primary row's table / parameter via a prompt dialog. */
    void renamePrimaryTable ();
    void renamePrimaryParameter ();
    /** Manual alignment prompt. scopeParam < 0 = table-level (time only);
        >= 0 also offers the value transforms + offset/scale fields. */
    void showManualAlignDialog (int scopeTable, int scopeParam, int targetView = -1);
    // targetView: 0=Waveform overlay, 1=Spectrogram overlay, 2=Dedicated only
    // (-1 leaves the parameter's alignTarget unchanged: Align > Manual).
    /** Starts a click-based alignment: `numPoints` clicks on the preview plot
        followed by the same number in the target view (0=waveform,
        1=spectrogram, 3=either one: Align Data, time only). Two points also
        stretch. */
    void startPointAlign (int numPoints, int scopeTable, int scopeParam, int targetView);
    /** A table row's "Align Data" (issue #155): one reference point in the
        Tables graph, then the matching point in the waveform or the
        spectrogram; the table's time offset moves so the two meet (its time
        scale is kept). */
    void startAlignData (int tableIdx) { startPointAlign (1, tableIdx, -1, 3); }

    bool hasPendingAlignment() const { return havePending_; }
    void cancelPendingAlignment();
    /** What the footer shows while a click-based alignment waits (issue
        #155): "Select reference 2 points in the Tables panel->Graph", then
        "Now select the 2 corresponding points in Waveform" (or Spectrogram);
        empty when none waits. */
    juce::String alignmentHint() const;
    /** Clicks arriving from the preview plot / waveform / spectrogram while a
        click-based alignment is pending. The doc-side click carries the
        clicked height in the view's two value domains: tied to the data
        (amplitude / fitted [0, Nyquist]) and against the track's height;
        the parameter's Tied option picks the one its overlay uses (issue
        #155). fromView = the view clicked (0 waveform, 1 spectrogram). */
    void handlePlotClick (double tTableSecs);
    void handleDocClick (double tDocSecs, double tiedValue, double heightValue, int fromView = -1);

    /** Align > Waveform > Tied to samples / Spectrogram > Tied to frequencies
        (issue #155): target 0 / 1. */
    void setParamTied (int tableIdx, int paramIdx, int target, bool tied);
    /** "Set As Time Parameter" (issue #155): sc::tables::setTimeParameter;
        a refusal goes to the status line. Returns true when done. */
    bool setTimeParameter (int tableIdx, int paramIdx);

    /** Issue #160: folding a table hides its parameter rows. The selection
        follows its items; a hidden parameter's selection moves to its table. */
    void setTableCollapsed (int tableIdx, bool collapsed);
    void setAllTablesCollapsed (bool collapsed);
    bool isTableCollapsed (int tableIdx) const;
    /** The fold triangle's area in a Name cell of a table row (cell coordinates). */
    static constexpr int kFoldW = 16;

    /** The right-click menu for `row` (-1 = empty area) and its items. */
    enum ContextItem
    {
        ctxPaste = 1, ctxRemove = 2, ctxCopy = 3, ctxAutoAlign = 4, ctxRenameTable = 6,
        ctxRenameParam = 7, ctxDownsample = 8, ctxFromSpectral = 9, ctxShowHideAll = 10,
        ctxAlignManual = 21, ctxAlignWave2 = 23, ctxAlignSpec2 = 26,
        ctxTiedSamples = 28, ctxTiedFrequencies = 29, ctxSetTime = 30, ctxAlignData = 31,
        ctxExpandAll = 32, ctxCollapseAll = 33
    };
    juce::PopupMenu buildContextMenu (int row);
    void runContextMenuItem (int itemId);

    // Right-click context menu on rows.
    void mouseDown (const juce::MouseEvent&) override;

    std::function<void()> onCloseRequested;
    void requestClose() { if (onCloseRequested) onCloseRequested(); }

    // Accessors for headless unit tests.
    juce::TableListBox& listTable() { return table; }
    sc::ui::TableCellEditor& cellEditor() { return cellEdit_; }
    TablesPlotView& plotView() { return plot; }
    TablesSplitter& plotSplitter() { return splitter; }
    juce::ComboBox& displayModeCombo() { return modeCombo; }
    void simulateCellClick (int row, int columnId, const juce::MouseEvent& e)
    {
        model.cellClicked (row, columnId, e);
    }

private:
    Application& app;
    void hideEverything ();

    class Model : public juce::TableListBoxModel
    {
    public:
        explicit Model (TablesPanel* owner);
        int getNumRows() override;
        void paintRowBackground (juce::Graphics& g, int rowNumber, int width, int height,
                                 bool selected) override;
        // Column 1 = visibility eye icon, column 2 = colour square, column 3
        // = name (parameters indented), column 4 = comment.
        void paintCell (juce::Graphics& g, int rowNumber, int columnId, int width, int height,
                        bool selected) override;
        void cellClicked (int rowNumber, int columnId, const juce::MouseEvent&) override;
        void cellDoubleClicked (int rowNumber, int columnId, const juce::MouseEvent&) override;
        void selectedRowsChanged (int) override;
        // DEL with the list focused removes the selected tables and
        // parameters (issue #53).
        void deleteKeyPressed (int) override;

    private:
        TablesPanel* owner;
    };

    Model model { this };
    juce::TableListBox table { "", &model };
    sc::ui::TableCellEditor cellEdit_ { table };   // Name / Comment in place (issue #94)

    juce::ComboBox modeCombo;            // display mode: item id = sc::tables::kMode* + 1
    juce::Label statusLabel;             // pending-alignment hints + import errors
    TablesPlotView plot;
    TablesSplitter splitter;             // between the list and the plot (drag = heights)
    int plotHeight_ = -1;                // plot height chosen with the splitter (-1 = default)
    int splitDragBase_ = -1;             // plot height when the current drag started
    bool plotGestureSeeks_ = false;      // the current plot click/drag moves the playhead
    int effectivePlotHeight() const;     // plotHeight_ (or the default) within the limits
    /** Moves the playhead to a time of the focused table (plot click/drag). */
    void seekToTableTime (double tTableSecs);

    std::vector<RowRef> rows_;           // row index -> (table, param)
    FileDoc* listDoc = nullptr;          // doc whose tables the current rows belong to
    int anchorRow = -1;                  // last plain-clicked row: Shift+click origin

    struct PendingAlign
    {
        int numPoints = 0;
        int scopeTable = -1, scopeParam = -1;   // scopeParam<0 = table level
        int targetView = 0;                     // 0=waveform 1=spectrogram 3=either (time only)
        std::vector<double> tablePts, docPts, docVals;
    };
    PendingAlign pending_;
    bool havePending_ = false;

    // Colour-square single/double-click disambiguation: a single click arms
    // this timer; if a second click lands inside JUCE's double-click window
    // the pending cycle is cancelled and the picker opens instead. The Timer
    // base cancels itself on destruction, so no callback can outlive the panel.
    int pendingColourTable_ = -1;
    int pendingColourParam_ = -1;
    void timerCallback() override;

    void showContextMenu (int row);
    void updateStatus();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TablesPanel)
};

// ---------------------------------------------------------------- Status bar

// Thin strip at the bottom of the window: active file name + mouse probe info
// on the left, playhead and selection times on the right.
class StatusBar : public juce::Component,
                  public juce::TextEditor::Listener
{
public:
    // MSVC 2019 does not generate an implicit default constructor when a
    // deleted copy constructor is declared, so declare it explicitly.
    StatusBar();

    void paint (juce::Graphics& g) override;
    void resized() override;

    // Left side: free-form probe text from whichever view the cursor is over
    // (empty string clears it).
    void setMouseInfo (const juce::String& s)
    {
        if (s != mouseText) { mouseText = s; repaint(); }
    }
    /** Called when the user edits one of the selection fields below. The
        callback receives the new start/stop in seconds; MainWindow wires it
        to Application::setSelection. */
    std::function<void (double, double)> onSelectionEdited;

    /** Called when the user edits the playhead-position field below; the
        callback receives the new position in seconds. MainWindow wires it to
        Application::setPlayhead (which clamps it to the file). */
    std::function<void (double)> onPositionEdited;

    // Right side: editable selection range and playhead position.
    void setSelection (double t0, double t1);
    void setPlayhead (double t);
    /** The time range the views show (issue #107). With no selection the
        range fields read "View:" and show it, read-only; t1 <= t0 = no file. */
    void setViewRange (double t0, double t1);
    /** True while the range fields show the viewed range ("View:"), not a selection. */
    bool showsViewRange() const { return viewVisible_ && ! selVisible_; }
    /** The label in front of the range fields: "Sel:", "View:" or empty when hidden. */
    juce::String rangeLabelText() const;

    // Double-click shortcuts (issue #110), set by MainWindow.
    /** The "Sel:" / "View:" label: select what the views show. */
    std::function<void()> onRangeLabelDoubleClicked;
    /** The sample rate after the file name: open Edit > Resample. */
    std::function<void()> onSampleRateDoubleClicked;
    /** The "Diagnostic log" indicator: open the log in a text editor. */
    std::function<void()> onDiagLogDoubleClicked;
    /** Where each double-clickable item is drawn (empty when not shown). */
    juce::Rectangle<int> rangeLabelBounds() const;
    juce::Rectangle<int> sampleRateBounds() const;
    juce::Rectangle<int> diagLogBounds() const;
    void mouseDoubleClick (const juce::MouseEvent& e) override;

    /** Time-axis scale context for the footer fields + playhead readout:
        values are displayed/parsed in the active mode's units. */
    void setTimeContext (TimeAxisMode mode, double offsetSecs, double rate)
    {
        timeCtxMode = mode;
        timeCtxOffset = offsetSecs;
        timeCtxRate = std::max (1.0, rate);
        reformatField (startEdit);
        reformatField (stopEdit);
        reformatField (lenEdit);
        reformatField (posEdit);
    }

    // Current field texts (unit tests).
    juce::String getSelStartText() const { return startEdit.getText(); }
    juce::String getSelStopText()  const { return stopEdit.getText(); }
    juce::String getSelLenText()   const { return lenEdit.getText(); }
    bool selFieldsVisible() const { return startEdit.isVisible(); }
    juce::String getPosText()      const { return posEdit.getText(); }
    bool posFieldVisible()         const { return posEdit.isVisible(); }
    juce::String getPlayheadText() const { return playPart; }

    // The editable fields themselves (unit tests).
    juce::TextEditor& selStartField() { return startEdit; }
    juce::TextEditor& selStopField()  { return stopEdit; }
    juce::TextEditor& selLenField()   { return lenEdit; }
    juce::TextEditor& selPosField()   { return posEdit; }
    // Left side: name of the currently active file (empty when none is loaded).
    void setFileName (const juce::String& s)
    {
        if (s != fileName) { fileName = s; repaint(); }
    }
    juce::String getFileName() const { return fileName; }

    // Left side: the active file's actual sample rate, shown right after the
    // file name (empty when no file is loaded or the rate is unknown).
    void setSampleRate (double rate)
    {
        juce::String s;
        if (rate > 0.0 && std::isfinite (rate))
            s = (std::abs (rate - std::round (rate)) < 1e-9
                    ? juce::String ((int64_t) std::llround (rate))
                    : juce::String (rate, 3)) + " Hz";
        if (s != ratePart) { ratePart = s; repaint(); }
    }
    juce::String getSampleRateText() const { return ratePart; }

    // Left side: the active selection tool name (e.g. "Marquee", "Paintbrush
    // 200 Hz"); empty in Time Range mode.
    void setModeText (const juce::String& s)
    {
        if (s != modeText) { modeText = s; repaint(); }
    }
    juce::String getModeText() const { return modeText; }

    // AI control indicator ("AI control: 1 client"), empty when nobody is connected.
    void setControlText (const juce::String& s)
    {
        if (s != controlText_) { controlText_ = s; repaint(); }
    }
    juce::String getControlText() const { return controlText_; }

    // Diagnostic log indicator (Help > Diagnostic Log): a
    // small dot and "Diagnostic log" while the log is being written.
    void setDiagActive (bool on)
    {
        if (on != diagActive_) { diagActive_ = on; repaint(); }
    }
    bool diagActive() const { return diagActive_; }

    // Live recording indicator: while true, a solid red dot is drawn just
    // before the mode text. The dot is graphics, not a "\u25CF" character,
    // because that glyph is missing from some system fonts and corrupted
    // the footer layout on affected machines.
    void setRecording (bool on)
    {
        if (on != recActive_) { recActive_ = on; repaint(); }
    }
    bool recordingIndicator() const { return recActive_; }

    // Left side, after the sample rate: one number per channel of the active
    // file, labelled like the tracks ("L"/"R" for stereo). Hidden channels
    // (View > Channel N) are drawn dim, muted ones red. count 0 = no file.
    /** `names`: each chip's label (a session names channels by track: L, R,
        L, R); empty = "L"/"R" for two channels, numbers otherwise. */
    void setChannels (int count, const std::vector<int>& visible, const std::vector<bool>& muted,
                      std::vector<juce::String> names = {});
    /** A channel number was clicked: the channel and whether a solo modifier
        (Ctrl / Cmd / Shift) was held. MainWindow shows/hides that channel. */
    std::function<void (int ch, bool soloRequested)> onChannelClicked;
    /** The channel number at p, -1 when none (mouseDown, tests). */
    int channelChipAt (juce::Point<int> p) const;
    /** Where the channel numbers are drawn, one per channel that fits. */
    std::vector<juce::Rectangle<int>> channelChipRects() const;
    juce::String channelChipLabel (int ch) const;
    bool channelChipShown (int ch) const { return ch >= 0 && ch < (int) chanShown_.size() && chanShown_[(size_t) ch]; }
    bool channelChipMuted (int ch) const { return ch >= 0 && ch < (int) chanMuted_.size() && chanMuted_[(size_t) ch]; }

    // File reload from disk (issue #70): "File Modified On Disk" or "File
    // Deleted On Disk" in red, after the channel numbers ("" = nothing to
    // report). A click on it calls onDiskAlertClicked.
    void setDiskAlert (const juce::String& s)
    {
        if (s != diskAlert_) { diskAlert_ = s; repaint(); }
    }
    juce::String getDiskAlert() const { return diskAlert_; }
    /** Where the alert is drawn (empty when there is none or no room). */
    juce::Rectangle<int> diskAlertBounds() const;
    std::function<void()> onDiskAlertClicked;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;

    // TextEditor::Listener: normalise a field when it loses focus.
    void textEditorFocusLost (juce::TextEditor& ed) override;

private:
    // x where the channel numbers start: after the file name and the sample
    // rate, measured exactly as paint() lays them out.
    int fileAndRateEnd() const;
    /** Where paint() draws the left-side texts after the channel numbers and
        the disk alert (empty rectangles for what is not shown). */
    struct LeftItems
    {
        juce::Rectangle<int> rate, recDot, mode, control, diagDot, diag;
        int mouseX = 0;   // where the mouse probe text starts
    };
    LeftItems computeLeftItems() const;
    bool rangeFieldsShown() const { return rightFits_ && (selVisible_ || viewVisible_); }
    void syncRangeFields();
    int chanCount_ = 0;
    juce::String diskAlert_;   // issue #70
    std::vector<bool> chanShown_, chanMuted_;
    std::vector<juce::String> chanNames_;

    void applyFieldVisibility();
    void commitField (juce::TextEditor& ed);
    void reformatField (juce::TextEditor& ed);
    double fieldTime (const juce::TextEditor& ed) const;

    // Field text under the active time-axis scale. Durations (the length
    // field) never carry the Time Offset; Sample mode scales them linearly.
    juce::String formatFieldTime (double v, bool duration) const;
    bool parseFieldText (const juce::String& s, double& outSecs, bool duration) const;

    // Right-side layout: [Sel:] [start] [-] [stop] [(] [len] [)]  gap  [Pos:] [pos]
    struct RightLayout { int selLabelX, startX, dashX, stopX, openX, lenX,
                          closeX, posLabelX, posX; };
    RightLayout computeRightLayout (int width) const;

    juce::String mouseText, playPart, fileName, ratePart, modeText;
    juce::String controlText_;
    bool diagActive_ = false;  // diagnostic log indicator
    bool recActive_ = false;   // red dot before the mode text while recording
    bool selVisible_ = false, posVisible_ = false, rightFits_ = true;
    bool viewVisible_ = false;   // a viewed range is known (issue #107)
    double curStart = 0.0, curStop = 0.0, curPos = 0.0;
    double viewStart_ = 0.0, viewEnd_ = 0.0;

    // Time-axis scale context (set by MainWindow via setTimeContext).
    TimeAxisMode timeCtxMode = TimeAxisMode::Time;
    double timeCtxOffset = 0.0, timeCtxRate = 48000.0;

    juce::TextEditor startEdit, stopEdit, lenEdit, posEdit;

    JUCE_DECLARE_NON_COPYABLE (StatusBar)
};

// ------------------------------------------------- Python script panel

/** Top-group tab next to History. Lists the user's Python scripts (stored in
    %APPDATA%/SpectroCraft/python), lets you edit them and run one against the
    current selection (or the whole file when nothing is selected). The actual
    execution - temp files, interpreter launch, re-import - is orchestrated by
    MainWindow through onRunRequested. */
class PythonPanel : public juce::Component
{
public:
    explicit PythonPanel (Application& appIn,
                          const juce::File& folder = sc::py::scriptFolder());

    /** Rescans the script folder and reloads the current script's text. */
    void refreshScripts();

    /** Called by MainWindow to run `script` with exactly this editor text.
        Signature: (script file, script text). */
    std::function<void (const juce::File&, const juce::String&)> onRunRequested;

    // Right-click "Close Panel": set by MainWindow. requestClose() is the
    // testable entry point.
    std::function<void()> onCloseRequested;
    void requestClose() { if (onCloseRequested) onCloseRequested(); }

    // Right-click "Reset to original": only offered for the built-in example
    // scripts; replaces the file with its factory text after a confirm prompt.
    bool canResetCurrentScript() const;
    void resetCurrentScriptToOriginal();   // no prompt (used by tests)

    // Writes the editor text back to the current script file when it was
    // edited since the last load/save. Called before switching scripts and
    // before Add; MainWindow may call it on quit. Returns false (after
    // telling the user) when the file could not be written.
    bool saveCurrentScriptIfModified();

private:
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;   // right-click menu
    void loadCurrentScript();
    void showAddDialog();
    void confirmRemove();
    void requestRun();
    void confirmResetToOriginal();   // prompt, then resetCurrentScriptToOriginal()

    Application& app;
    juce::File scriptDir;
    std::vector<juce::File> scripts;
    int currentIdx = -1;
    juce::String loadedText;   // editor text as last loaded/saved (dirty check)

    juce::ComboBox scriptBox;
    juce::TextButton addBtn, removeBtn, runBtn;
    juce::TextEditor editor;

    JUCE_DECLARE_NON_COPYABLE (PythonPanel)
};

// ------------------------------------------------- Actions panel
// Photoshop-style recorded actions, next to the History tab.
//
//   [New] [Record] [Run] [Batch]
//   action list (multi-select; right-click = Remove Selected / Rename / Edit)
//
// Recording: while active, every effect/edit that is executed appends its
// step to the selected action (or a freshly named one when nothing is
// selected). Actions persist across restarts in the recent-files store.
class ActionsPanel : public juce::Component
{
public:
    explicit ActionsPanel (Application& app);

    void paint (juce::Graphics& g) override;
    void resized() override;

    // Selection state (indices into app.actions).
    std::vector<int> selection() const { return selected_; }
    int primaryIndex() const { return selected_.empty () ? -1 : selected_[(size_t) 0]; }
    bool isSelected (int i) const;
    void clearSelection();

    // Button handlers (also reachable from unit tests).
    void handleNew();      // prompt for a name, create an empty action
    void handleRecord();   // toggle recording on/off
    void handleRun();      // run the selected action via onRunRequested
    void handleBatch();    // open the batch window via onBatchRequested
    /** Right-click > Remove Selected, and DEL in the list (issue #94). */
    void removeSelected();

    /** Set by MainWindow: called with the index of the action to replay. */
    std::function<void(int)> onRunRequested;
    /** Set by MainWindow: opens the batch window for `index`. */
    std::function<void(int)> onBatchRequested;
    // Right-click "Close Panel": set by MainWindow. requestClose() is the
    // testable entry point.
    std::function<void()> onCloseRequested;
    void requestClose() { if (onCloseRequested) onCloseRequested(); }

    bool isRecording() const { return app.actionRec.active; }
    int recordingIndex() const { return app.actionRec.actionIndex; }
    int numActions() const { return app.actions.size (); }

    // Accessors for headless unit tests (same as the marker panel).
    juce::TableListBox& listTable() { return table; }
    int numSelectedRows() const { return table.getNumSelectedRows (); }

private:
    Application& app;
    std::vector<int> selected_;   // selected action indices (multi-select)
    int anchor_ = -1;             // shift-click range anchor

    juce::TextButton newBtn, recordBtn, runBtn, batchBtn;

    static constexpr int kHeaderH = 28;   // button row height

    class Model : public juce::TableListBoxModel
    {
    public:
        explicit Model (ActionsPanel* owner);
        int getNumRows() override;
        void paintRowBackground (juce::Graphics& g, int rowNumber, int width, int height,
                                 bool selected) override;
        void paintCell (juce::Graphics& g, int rowNumber, int columnId, int width, int height,
                        bool selected) override;
        // Excel-style multi-selection: plain click = anchor + single select
        // (JUCE default), Ctrl/Cmd+click toggles one row (JUCE default),
        // Shift+click replaces the selection with the exact range from the
        // anchor to this row - handled by the panel.
        void cellClicked (int rowNumber, int columnId, const juce::MouseEvent&) override;
        void selectedRowsChanged (int) override;
        // DEL with the list focused removes the selected actions (issue #94).
        void deleteKeyPressed (int) override;

    private:
        ActionsPanel* owner;
    };

    Model model { this };
    juce::TableListBox table { "", &model };   // same style as the marker list

    // Excel-style click handling for the table rows.
    void onRowClicked (int row, const juce::MouseEvent& e);
    void syncSelectionFromTable();
    void applySelectionToTable();

    void mouseDown (const juce::MouseEvent&) override;
    void showContextMenu ();

    JUCE_DECLARE_NON_COPYABLE (ActionsPanel)
};

// ------------------------------------------- Manual alignment dialog window
// Labeled rows (label left, text editor right) with a tooltip on every field
// explaining its purpose. Time fields are shared by all three display modes;
// the value offset/scale pairs are independent per mode.
class ManualAlignWindow : public juce::DocumentWindow
{
public:
    explicit ManualAlignWindow (const juce::String& title, const juce::String& message);

    /** Adds a labeled field row; returns its text editor. */
    juce::TextEditor* addRow (const juce::String& label,
                              const juce::String& tooltip,
                              const juce::String& initial);

    int numRows() const { return (int) rows_.size(); }
    juce::String rowText (int i) const;

    std::function<void()> onOk;             // fires before the modal loop exits
    std::function<void()> onCloseRequested; // window button / Escape

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;   // this JUCE build spells it with a D
    void userTriedToCloseWindow() override;

private:
    struct Row { juce::Label* label = nullptr; juce::TextEditor* editor = nullptr; };
    juce::Label msgLabel;
    juce::TextButton okBtn, cancelBtn;
    std::vector<Row> rows_;
};

// ------------------------------------------------- Action JSON edit window
// Large multi-line editor for the raw action JSON. OK validates the whole
// document (JSON syntax + known step types + per-type parameters) and reports
// every problem in an error area before closing; Cancel discards changes.
class ActionEditWindow : public juce::DocumentWindow
{
public:
    /** Edits actions[index] of the live store. */
    explicit ActionEditWindow (Application& app, int index);

    /** Called after a successful save so MainWindow can refresh the panel.
        Set by the creator; defaults to no-op. */
    std::function<void()> onSaved;
    /** Destructor hook: set by the creator to release ownership safely. */
    std::function<void()> onCloseRequested;

    void paint (juce::Graphics& g) override;
    void resized() override;

    // Unit-test accessors.
    juce::TextEditor* editorComp() { return &editor; }
    juce::Label* errorLabelComp() { return &errorLabel; }
    int actionIndex() const { return index_; }

private:
    void okClicked();
    void userTriedToCloseWindow() override;

    Application& app;
    int index_ = -1;
    juce::TextEditor editor;
    juce::Label errorLabel;
    juce::TextButton okBtn, cancelBtn;

    JUCE_DECLARE_NON_COPYABLE (ActionEditWindow)
};

// ------------------------------------------------- Action batch window
// Runs one action over a whole folder tree:
//   Input Folder:  [path] [...]
//   [x] Same output folder        (greys out the output field, mirrors input)
//   Output Folder: [path] [...]
//   [ ] Include subfolders
//   Input Formats: [*.wav; *.mp3]
//   Rename:        [%Filename%.wav]
//   [Run]  [Close]
class ActionBatchWindow : public juce::DocumentWindow
{
public:
    explicit ActionBatchWindow (Application& app, int actionIndex);

    /** Destructor hook: set by the creator to release ownership safely. */
    std::function<void()> onCloseRequested;

    void paint (juce::Graphics& g) override;
    void resized() override;

    // Unit-test accessors.
    juce::TextEditor* inputFieldComp() { return &inputField; }
    juce::TextEditor* outputFieldComp() { return &outputField; }
    juce::ToggleButton* sameOutBoxComp() { return &sameOutBox; }
    juce::ToggleButton* subfoldersBoxComp() { return &subfoldersBox; }
    juce::TextEditor* formatsFieldComp() { return &formatsField; }
    juce::TextEditor* renameFieldComp() { return &renameField; }
    juce::Label* statusLabelComp() { return &statusLabel; }

private:
    void sameOutToggled();
    void browseInput();
    void browseOutput();
    void runClicked();
    void tryClose();
    void userTriedToCloseWindow() override;

    Application& app;
    int actionIndex_ = -1;

    juce::Label inputLbl, outputLbl, formatsLbl, renameLbl, statusLabel;
    juce::TextEditor inputField, outputField, formatsField, renameField;
    juce::TextButton browseInBtn, browseOutBtn, runBtn, closeBtn;
    juce::ToggleButton sameOutBox, subfoldersBox;

    std::atomic<bool> running_ { false };   // guards the detached batch thread

    JUCE_DECLARE_NON_COPYABLE (ActionBatchWindow)
};
