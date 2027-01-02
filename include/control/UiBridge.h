#pragma once
// SpectroCraft - AI control: what a command may ask of the open window.
//
// Implemented by MainWindow; nullptr in the --json CLI and in unit tests.
// Rule: no command ever calls menuItemSelected, runModalLoop, a FileChooser or
// showEditError - the bridge only exposes non-blocking UI operations.
#include <JuceHeader.h>
#include "Report.h"
#include "Settings.h"
#include <atomic>
#include <functional>

namespace sc::control {

class UiBridge
{
public:
    virtual ~UiBridge() = default;

    /** After a mutating command: purge tile caches, resync views/panels. */
    virtual void refreshAfterEdit() = 0;
    /** Sets both views' time window. */
    virtual void applyTimeWindow (double t0, double t1) = 0;
    virtual void zoomToSelection() = 0;
    virtual void zoomToFit() = 0;
    virtual void zoomOutFull() = 0;
    /** Vertical zoom of both views (factor > 1 zooms in). */
    virtual void zoomVertical (double factor) = 0;
    /** Shows/hides the waveform, the spectrogram or the left panels. */
    virtual bool setViewVisible (const juce::String& what, bool visible) = 0;
    virtual bool isViewVisible (const juce::String& what) const = 0;
    /** Window > panels (index into the panel list). */
    virtual juce::StringArray panelNames() const = 0;
    virtual bool setPanelVisibleAt (int index, bool visible) = 0;
    virtual bool isPanelOpenAt (int index) const = 0;

    /** Non-blocking progress dialog for a job (same as the menus use, so the
        app's own "busy" checks see it). Returns an opaque handle. */
    virtual void* beginJobDialog (const juce::String& title, const juce::String& status) = 0;
    virtual void setJobProgress (void* handle, double progress, const juce::String& status) = 0;
    /** Set when the user presses Cancel in that dialog; valid until endJobDialog. */
    virtual const std::atomic<bool>* jobCancelFlag (void* handle) const = 0;
    virtual void endJobDialog (void* handle) = 0;

    /** Status bar indicator: number of connected control clients. */
    virtual void setControlClients (int count) = 0;

    /** Quits the application unless a background job runs or (without
        discardUnsaved) a document has unsaved work - re-checked here, at
        quit time, not only when the command was accepted. */
    virtual void requestQuit (bool discardUnsaved) = 0;

    /** Issue #207: a job that writes the spectrogram as the window shows it
        (its time and frequency window) with the chosen overlays, to run on
        any thread; empty when there is nothing to export. */
    virtual std::function<bool (const std::atomic<bool>*)> spectralExportJob (const juce::File& png, bool axes, bool markers,
                                                                              bool selections, bool drawings, bool filenameHeader)
    {
        juce::ignoreUnused (png, axes, markers, selections, drawings, filenameHeader);
        return {};
    }
    /** Issue #266: the same with the plot's size, a frequency window and
        scale of its own (0 / negative: as the view), and what was drawn
        (the image, the plot inside it, the time and frequency window) in
        `layout` so pixels map to seconds and Hz. */
    struct ExportRequest
    {
        bool axes = false, markers = false, selections = false, drawings = false, filenameHeader = false;
        int plotWidth = 0, plotHeight = 0;
        double lowHz = -1.0, highHz = -1.0;
        int logScale = -1;   // -1 as the view, 0 linear, 1 logarithmic, 2 mel
    };
    struct ExportLayout
    {
        int imageWidth = 0, imageHeight = 0, plotX = 0, plotY = 0, plotWidth = 0, plotHeight = 0;
        double start = 0.0, end = 0.0, lowHz = 0.0, highHz = 0.0;
        bool logFrequency = false;
        FreqScale freqScale = FreqScale::Log;
        bool invalidRange = false;
    };
    virtual std::function<bool (const std::atomic<bool>*)> spectralExportJobFor (const juce::File& png, const ExportRequest& r,
                                                                                 ExportLayout* layout)
    {
        juce::ignoreUnused (layout);
        return spectralExportJob (png, r.axes, r.markers, r.selections, r.drawings, r.filenameHeader);
    }
    /** Issue #207: the Frequency Analysis panel re-reads its settings. */
    virtual void frequencyAnalysisChanged() {}

    /** Issue #311: a view of the active file as a report reference (the
        Report panel's Insert): its picture and what shows it again. */
    virtual bool captureReportView (sc::report::RefKind kind, sc::report::Block& out, juce::String& error)
    {
        juce::ignoreUnused (kind, out);
        error = "needs the open window";
        return false;
    }
    /** Issue #311: a reference's view, settings and selection shown again. */
    virtual void showReportReference (const sc::report::Reference& ref) { juce::ignoreUnused (ref); }
    /** Issue #311: a command changed the active file's reports; `reportId` > 0
        is shown in the panel (and the panel opened). */
    virtual void reportsChangedByControl (int reportId) { juce::ignoreUnused (reportId); }
};

} // namespace sc::control
