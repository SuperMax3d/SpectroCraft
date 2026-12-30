#pragma once
// SpectroCraft - Main window
#include <JuceHeader.h>
#include "Application.h"
#include <optional>
#include "Recorder.h"   // sc::rec::DeviceInfo for the recording dialog helpers
#include "WaveformView.h"
#include "SpectralView.h"
#include "ScrollBars.h"
#include "TablesTrack.h"
#include "Panels.h"
#include "ScaleForm.h"   // ScaleFormPanel::PickAction in handleScalePick
#include "Docking.h"   // Adobe-style docking workspace (panel groups, floating windows)
#include "MainToolbar.h"   // the toolbar in the menu bar row (issue #43)
#include "BlindSeparationWindow.h"   // Effects > Blind Source Separation (issue #68)
#include "ReverbWindow.h"            // Effects > Reverberation Analysis
#include "DirectionalityWindow.h"    // Effects > Directionality Extractor (issue #185)
#include "PanControlWindow.h"        // Window > Stereo Pan Control (issues #247, #285)
#include "ConfigurationPanel.h"      // Window > Configuration (issue #234)
#include "CoherenceWindow.h"         // Effects > Coherence Extractor (issue #236)
#include "HelpPanel.h"               // Help > Help: topics, tutorials, subtitles (issue #238)
#include <memory>
#include <algorithm>
#include <atomic>
#include <thread>

#include "WorkProgress.h"
#include "RelinkDialog.h"        // File > Session > Relink Data Files (issue #301)
#include "ContentAwareTimeScale.h"
#include "control/UiBridge.h"   // AI control: what commands may ask of this window
#include "ModelPanel.h"
#include "MusicSheetPanel.h"
#include "IssuesPanel.h"   // Window > Issues (issue #258)
#include "ReportPanel.h"   // Window > Report (issue #311)
#include "MusicTrack.h"
#include "FileInfoPanel.h"   // WAV text metadata (issue #67)
#include "MarkersFolder.h"   // folder-wide marker search panel (#93)
#include "MusicRemixPanel.h"   // Time Stretch's Smart Music Remix (#317)
#include "MenuPress.h"       // right-click on a File > Open Recent / Loaded Files item (#188)
#include "KeyBindings.h"         // the user's own keyboard shortcuts (#189)
#include "KeyBindingsEditor.h"   // Window > Keyboard Shortcuts... (#189)

class StemSeparationWindow;   // defined in StemSeparation.h
class VideoWindow;            // defined in VideoWindow.h
class VideoDockHost;          // defined in VideoWindow.h
class SuperResolutionWindow;  // defined in SuperResolution.h
class GenerateAudioWindow;    // defined in GenerateAudio.h
class SoundMapViewer;         // the Sound Map panel, defined in SoundMapPanel.h

namespace sc { namespace update { struct ReleaseInfo; struct AssetInfo; } }   // docs/updates.md

/** Content of the "Content Aware Time Scale" dialog: a mode drop-down
    (Time Stretch / Reduce Gaps / Export Variation) plus the fields for the
    selected mode. The
    whole block is one custom component so rows can be shown/hidden per mode.
    A background analysis thread feeds setAnalysis() for the live preview. */
class CatTimeScalePanel : public juce::Component,
                          private juce::Timer
{
public:
    enum class Mode { TimeStretch, ReduceGaps, ExportVariation };

    explicit CatTimeScalePanel (double refDurationSecs);
    ~CatTimeScalePanel() override;   // joins the analysis worker, deletes the rows

    /** Starts a worker that runs fn() off the UI thread and then delivers its
        result via setAnalysis(). Only the first call starts a worker. The
        destructor waits for fn() to return, so fn() never reads application
        state after the dialog is gone (edit applied, document closed); a
        delivery still queued then is skipped. */
    void startAnalysis (std::function<void(sc::cat::Analysis&, bool&, juce::String&)> fn);

    /** Delivers a finished analysis (call on the message thread). ok=false
        shows err in the status line instead of a preview. */
    void setAnalysis (sc::cat::Analysis a, bool ok, const juce::String& err = {});

    Mode getMode() const { return mode_; }
    double getSpeedFactor () const;   // parsed from the visible fields (> 0)
    double getPercentile () const;    // clamped to [0, 100]
    bool markOnly() const { return markOnly_ != nullptr && markOnly_->getToggleState(); }
    /** "Mark as collapsible sections instead of deleting" (issue #316): on and
        possible (Reduce Gaps, or a Time Stretch that shortens). */
    bool markSections() const { return sections_ != nullptr && sections_->isVisible() && sections_->isEnabled() && sections_->getToggleState(); }
    /** The range's analysis for the edit to use again (none yet: numFrames 0). */
    sc::cat::Analysis takeAnalysis() { return analysisOk_ ? std::move (analysis_) : sc::cat::Analysis(); }
    bool exportVariation() const { return mode_ == Mode::ExportVariation; }

    juce::ComboBox* modeCombo() const { return modeCombo_; }   // unit tests
    // Row visibility (unit tests): per-mode visibility is tracked on the rows.
    bool durationRowVisible()   const;
    bool factorRowVisible()     const;
    bool percentileRowVisible() const;
    bool markOnlyVisible()      const;
    juce::ToggleButton* sectionsButton() const { return sections_; }   // unit tests
    juce::String getResultText() const { return resultLabel_->getText(); }   // unit tests

private:
    void setMode (Mode m);
    void syncFromDuration ();
    void syncFromFactor ();
    void refreshResult ();
    void timerCallback() override;   // the cuts of the duration typed, once typing pauses

    Mode mode_ = Mode::TimeStretch;
    double refDur_ = 1.0;
    bool durationTyped_ = false;   // the duration field was edited last, not the factor
    sc::cat::Analysis analysis_;
    bool analysisOk_ = false;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>> (true);
    std::thread worker_;   // analysis thread, joined by the destructor

    juce::Label* modeLabel_ = nullptr;
    juce::ComboBox* modeCombo_ = nullptr;
    class LabeledField* durRow_ = nullptr;   // defined in MainWindow.cpp
    class LabeledField* facRow_ = nullptr;
    class LabeledField* pctRow_ = nullptr;
    juce::TextButton* markOnly_ = nullptr;
    juce::ToggleButton* sections_ = nullptr;
    juce::Label* resultLabel_ = nullptr;
};

class ScaleFormPanel;   // the Scale form (include/ScaleForm.h)

class MainWindow : public juce::DocumentWindow,
                   private juce::KeyListener,
                   public juce::MenuBarModel,
                   public juce::Timer,
                   public juce::FileDragAndDropTarget,
                   public sc::control::UiBridge
{
public:
    MainWindow (Application& app, const juce::String& name);
    ~MainWindow();

    // Text shown by Help > About SpectroCraft: version, project licence and the
    // licences of all third-party components (JUCE, SoXR, OpenVINO runtime,
    // Intel's Audacity-plugin DSP port, whisper.cpp, model weights).
    static juce::String buildAboutText();

    void resized() override;
    void closeButtonPressed() override;
    void userTriedToCloseWindow() override;   // native-title-bar X button
    void timerCallback() override; // animates the playhead while playing
    void visibilityChanged() override; // applies the window icon once the HWND exists

    // Drag & drop audio files onto the window (FileDragAndDropTarget)
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray& files, int x, int y) override;
    void fileDragExit (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

    // MenuBarModel interface
    juce::StringArray getMenuBarNames() override;
    juce::PopupMenu getMenuForIndex (int menuIndex, const juce::String& menuName) override;
    void menuItemSelected (int menuItemID, int topLevelMenuIndex) override;

    // KeyListener
    bool keyPressed (const juce::KeyPress& key, juce::Component* originatingComponent) override;

    // The open Stem Separation window, if any (null when closed).
    StemSeparationWindow* stemSepWindow() const { return stemWin_.get (); }

    // The open Super Resolution window, if any (null when closed).
    SuperResolutionWindow* superResWindow() const { return superResWin_.get (); }
    GenerateAudioWindow* generateWindow() const { return generateWin_.get (); }
    GenerateAudioWindow* speechWindow() const { return speechWin_.get (); }   // Effects > Generate Speech (issue #238)

    // Help > Help (issue #238): the panel, the subtitles, what a tutorial step
    // does and where its targets are ("menu:File", "button:play", "tool:marquee",
    // "view:waveform", "view:spectrogram", "time:<s>", "spec:<s>:<Hz>", "panel:<id>").
    sc::help::HelpPanel* helpPanel() const noexcept { return helpPanel_.get(); }
    sc::help::SubtitleOverlay* subtitleOverlay() const noexcept { return subtitles_.get(); }
    void setTutorialOpensMenus (bool b) noexcept { tutorialOpensMenus_ = b; }
    juce::Point<float> tutorialTarget (const juce::String& target);
    void performTutorialStep (const sc::help::Step& step);
    /** Help > Help: opens the panel (floating the first time) or closes it. */
    void toggleHelpPanel();
    /** F1: opens the Help panel, or brings it to the front. */
    void showHelpPanel();

    /** Opens (or activates) a file; large files go to the async path. `done`,
        when set, hears whether the file ended up open and active. */
    void openFile (const juce::File& file, std::function<void (bool)> done = nullptr);
    void openFileWithProgress (const juce::File& file,   // background load + progress dialog
                               std::function<void (bool)> done = nullptr);
    /** CSV files dropped on the window become tables of the active document,
        one after the other. A large one (kCsvProgressBytes and up) is read
        and parsed on a worker thread behind a progress dialog with Cancel
        (issue #14); a small one imports at once. */
    void importCsvTables (std::vector<juce::File> files);
    static constexpr juce::int64 kCsvProgressBytes = 2 * 1024 * 1024;
    /** Background save + progress dialog. onDone (message thread, when the
        window is still alive) gets true once the audio and the metadata are on disk. */
    void runSaveAsync (const juce::File& file, bool saveAs, std::function<void (bool)> onDone = {});
    /** Files dropped on the tracks of an open file join its session where
        they were dropped (issue #21): the track under the mouse, from the
        time under it. False when (x, y) is not on a view's tracks. */
    bool dropFilesOnTracks (const std::vector<juce::File>& files, int x, int y);
    void exportSpectralAsync (const juce::File& file,
                              const SpectralView::SpectralExportOptions& opts = {});
                                                          // background PNG render + dialog
    void handleExportSpectral();                            // File > Spectrogram > Save As... / Ctrl+Shift+E
    void takeSpectrogramSnapshot();                         // File > Spectrogram > Take snapshot
    void refreshSpectrogram();                              // Spectral Controls > Refresh / F5: clear the tile cache and force a full re-render
    void toggleHarmonicMarkers();                           // Spectral Controls > "Show harmonics" / Ctrl+H
    void toggleHideSelection();                             // View > Hide Selection / Ctrl+Shift+H (issue #265)
    void installConfigViewOptions();                        // Window > Configuration > View (issue #260)
    ConfigurationPanel* configurationPanel() { return configPanel_.get(); }
    /** Timestamped snapshot path next to the WAV: <name>_snapshot_<yyyy-mm-dd>_<hh-mm-ss>.png,
        with a numeric suffix if that exact file already exists. `when` is
        injectable for unit tests (defaults to now). */
    static juce::File makeSnapshotPath (const juce::File& wav, const juce::Time* when = nullptr);
    void handleFileOpen();
    void handleFileSave();
    void handleFileSaveAs();
    /** File > Save as Session... (issue #301), and its save: the extension is
        added when it was not typed. */
    void handleFileSaveAsSession (std::function<void (bool)> onDone = {});
    void saveSessionTo (const juce::File& chosen, std::function<void (bool)> onDone = {});
    /** File > Session (issue #301): Bundle Data Files (asks for a session file
        first when the document is not one), Relink Data Files (with one file
        picked: Locate File...) and Mixdown. */
    void handleBundleDataFiles();
    void showRelinkDialog (const juce::File& picked = {});
    std::unique_ptr<sc::session::RelinkView> createRelinkView (const juce::File& picked = {});
    void handleMixdown();
    /** Tests get the Relink Data Files view instead of its window, and answer
        the Mixdown dialog. */
    std::function<void (sc::session::RelinkView&)> relinkViewForTests;
    std::function<juce::File (const juce::File& suggested)> mixdownFileForTests;
    /** ... and Bundle's question about the videos (1 yes, 2 no, 0 cancel). */
    std::function<int (const juce::String& question)> bundleVideosForTests;
    /** Tests answer the Save as Session dialog (given its suggestion) here. */
    std::function<juce::File (const juce::File& suggested)> sessionFileForTests;
    void handleSaveMetadataOnly();
    void handleCloseAll();
    /** Ctrl+W / Ctrl+F4 / File > Close: closes the active document, asking
        first when it has unsaved changes ("Save changes?" Yes / No / Cancel,
        issue #105). Returns true if the document was closed before returning
        (Yes closes it once its save has finished). */
    bool handleCloseFile();

    // ---- Unsaved changes (issue #105) -------------------------------------
    enum class SaveChoice { save, discard, cancel };
    /** "File: <name> has unsaved changes. Save changes?" Yes / No / Cancel. */
    SaveChoice askSaveChanges (const juce::String& title, const juce::String& name);
    static juce::String unsavedQuestionText (const juce::String& name);
    /** The "Save changes?" window askSaveChanges runs: Yes (Return or Y,
        returns 1), No (N, returns 2), Cancel (Esc, returns 0) (issue #129). */
    std::unique_ptr<juce::AlertWindow> createSaveChangesDialog (const juce::String& title, const juce::String& name);
    /** Tests answer the question instead of the modal dialog (name -> choice). */
    std::function<SaveChoice (const juce::String&)> saveChoiceForTests;
    /** Tests: Shift released (the Shift+arrows / Shift+Home / Shift+End anchor
        forgotten, as the timer does when Shift is not held). */
    void resetShiftAnchorForTests() { shiftAnchorTime = -1.0; }
    /** Saves `d` (activating it first). done (true) once it is on disk; done
        (false) when the save failed or Save As was cancelled. */
    void saveDocThen (FileDoc& d, std::function<void (bool)> done);
    /** Asks about each document of `docs` that still has unsaved changes, in
        turn: Yes saves it, No leaves it. Then calls proceed(). Cancel, or a
        save that fails, stops there without calling it. */
    void resolveUnsavedThen (std::vector<FileDoc*> docs, const juce::String& title,
                             std::function<void()> proceed);
    /** True while resolveUnsavedThen waits for a save (a second Close or
        Quit is ignored meanwhile). */
    bool resolvingUnsaved() const { return resolvingUnsaved_; }

    // ---- Files changed on disk (issue #70) -------------------------------
    /** Compares every document with what the disk watcher last saw (another
        program changed or deleted its file?) and shows the active one's state
        in the footer, in red. Runs after each background scan. */
    void checkDiskStates();
    /** A click on the footer's alert: for a modified file Save File / Reload
        File / Ignore, for a deleted one Save File / Close File (Discard
        changes) / Ignore. */
    void showDiskChangeDialog();
    enum DiskChoice { DiskIgnore = 0, DiskSave = 1, DiskReloadOrClose = 2 };
    /** Runs a choice of that dialog on the active document (the tests call it
        directly). Reload discards the unsaved changes without asking again. */
    void runDiskChoice (int choice);
    /** File > Reload File: asks first when the document has unsaved changes. */
    void handleReloadFile();
    sc::files::DiskWatcher* diskWatcherComp() const noexcept { return diskWatcher_.get(); }

    /** True while a background job is running (a progress dialog other than
        the "Preparing audio" wait is alive; its worker deletes it when done).
        Documents must not be closed or switched, nor the app quit, until then. */
    bool isBackgroundJobRunning() const;
    void showOpenFailed (const juce::File& file);   // "Open failed" message box
    void updateTitle();
    void setupViews();
    void activateDocUI();   // reset both views + sync panels after a doc switch

    // ---- Video window (include/VideoWindow.h) ----
    /** Points the Video window at the active document's video (creating
        the window the first time a document with a video is active) and
        refreshes the audio length it compares against. */
    void syncVideoWindow();
    /** Shows / hides the Video window (Window > Video). */
    void setVideoWindowVisible (bool visible);
    bool isVideoWindowVisible() const;
    VideoWindow* getVideoWindow() const noexcept { return videoWindow.get(); }
    /** Docks the picture into the left panel (a tab like Tables) or back
        into its own window. Docking keeps one decoder and one zoom/pan state. */
    void setVideoDocked (bool docked);
    bool isVideoDocked() const;
    VideoDockHost* getVideoDockHost() const noexcept { return videoDockHost.get(); }
    /** Document time the Video window shows now. */
    double videoTimeNow() const;
    /** Time under the mouse over a view, -1 when outside (tests). */
    double videoHoverTimeNow() const noexcept { return videoHoverTime; }
    juce::String statusBarFileName() const;   // name currently shown in the footer
    bool statusBarShowsDiagLog() const;        // footer "Diagnostic log" indicator
    // The status-bar tool indicator: active spectral selection tool name,
    // overridden by Clone & Multiply picking and Move/Scale gesture hints;
    // while a shape-drawing tool is active, holding SHIFT appends "Add
    // Selection", CTRL "Subtract Selection" and ALT what Alt does with the
    // tool (PR #203: "-> Ellipse", "-> Polygon", ...; live modifier state).
    juce::String currentModeText() const;
    // Pure part of the above: append the ALT meaning (when altMeaning is not
    // empty) and the SHIFT/CTRL selection-mode suffix.
    juce::String applyModifierHint (const juce::String& mode,
                                    bool shiftDown, bool ctrlDown,
                                    const juce::String& altMeaning = {}) const;
    // What holding Alt does with a selection tool (PR #203), empty when
    // nothing: Marquee -> an ellipse, Lasso -> a polygon, Paintbrush -> a
    // straight line from the last stroke's end.
    static juce::String altModifierMeaning (SpectralSelMode tool);
    bool timeScrollBarVisible() const { return timeBar != nullptr && timeBar->isVisible(); }
    bool waveformVisible() const { return showWaveformView; }      // View menu state
    bool spectrogramVisible() const { return showSpectralView; }
    juce::String waveformTooltip() const { return waveformView->getTooltip(); }
    juce::String spectralTooltip() const { return spectralView->getTooltip(); }
    double waveformTimeStart() const { return waveformView->getViewStart(); }
    double waveformTimeEnd()   const { return waveformView->getViewEnd(); }
    double waveformAmpHalf()   const { return waveformView->getVisibleAmpHalf(); }
    double spectralFreqMin()   const { return spectralView->getFreqMin(); }
    double spectralFreqMax()   const { return spectralView->getFreqMax(); }
    SpectralView* spectralViewComp() { return spectralView.get (); }
    WaveformView* waveformViewComp() { return waveformView.get (); }
    SpectralControlsPanel* controlsPanelComp() { return controlsPanel.get (); }   // unit tests
    juce::Component* waveVScrollBarComp() { return waveVScroll.get (); }   // unit tests
    juce::Component* specVScrollBarComp() { return specVScroll.get (); }   // unit tests
    juce::Component* tablesTrackComp() { return tablesTrack.get (); }      // unit tests
    TablesPanel* tablesPanelComp() { return tablesPanel.get (); }          // unit tests
    MarkerListPanel* markersPanelComp() { return markersPanel.get (); }    // unit tests
    SelectionPanel* selectionPanelComp() { return selectionPanel.get (); } // unit tests
    /** F2 (issue #257): the list holding `focus` (the keyboard focus or one
        of its parts) edits its selected item in place, in its first column
        that can be edited, as a slow second click does (Markers,
        Transcription, Selection, Drawing and Tables lists). False when
        `focus` is in none of them or nothing there can be edited. */
    bool editListSelection (const juce::Component* focus);
    StatusBar* statusBarComp() { return statusBar.get (); }                // unit tests
    /** The Editor tab (dock panel id) showing a document, empty when none
        (unit tests). */
    juce::String editorTabOfDoc (int docId) const
    {
        const auto it = editorTabOfDoc_.find (docId);
        return it != editorTabOfDoc_.end() ? it->second : juce::String();
    }
    /** Whether an Editor tab (dock panel id) holds a picture of its document,
        shown while the tab is visible without the views (unit tests). */
    bool editorTabHasPicture (const juce::String& panelId) const;
    /** Whether tooltips can show (Help > Show Tooltips) (unit tests). */
    bool tooltipsActive() const noexcept { return tooltipWindow != nullptr; }
    juce::Component* tablesSepComp()   { return tablesSep.get (); }        // unit tests
    juce::Component* viewSplitterComp() { return splitter.get (); }        // unit tests
    /** Top/bottom insets (px) that keep a view's vertical scrollbar clear of its own time ruler strip. */
    static void vScrollInsetsForView (Application& app, juce::Component* view,
                                      int& topInset, int& botInset);
    void applyTimeWindow (double t0, double t1) override; // push one time window to BOTH views
    void refreshAfterEdit() override;   // clamp ranges, repaint waveform, re-render spectral image
    /** Applies a destructive edit (`edit` returns false and fills errOut on
        failure). If the active file is still being streamed from disk it must
        first be loaded into memory; that can take seconds for multi-GB files,
        so in that case the whole thing runs on a worker thread behind a
        progress dialog. On success refreshAfterEdit() is called; on failure an
        error message box is shown (unless the user cancelled). */
    /** onDone (optional) is called on the message thread with the success
        flag once the edit has finished - used by action replay to chain
        steps. */
    void runDestructiveEdit(std::function<bool(std::string*)> edit,
                            std::function<void(bool)> onDone = nullptr);
    void showEditError (const std::string& err);
    /** Menu/shortcut actions that have a control command run THROUGH the
        command registry (source "menu"): same code, refresh, recording,
        journal and history provenance as the API (lot 6). Shows the error
        (sync or when the job ends) unless `quiet`. effectId, when non-zero,
        becomes the "repeat last effect" id on success. Returns ok. */
    bool runMenuCommand (const juce::String& cmd, const juce::var& params = {}, int effectId = 0,
                         bool quiet = false);

    // Play request that first guarantees the lazy audio device init has
    // completed; shows a short progress dialog if it still needs to run.
    void playWithAudioInit();
    /** Transport > Stop, Ctrl+. and the toolbar's Stop: playback stops and
        the cursor shows where the engine went back to (the start), which is
        where Play starts next. */
    void stopPlayback();
    /** Home / End and the toolbar's Go to Start / Go to End: the playhead
        to the file's start or end, the view panned there at the same zoom. */
    void goToFileEdge (bool start);
    /** The toolbar's Rewind / Fast Forward (issue #138): the playhead a tenth
        of the visible span back or ahead (one sample at least), playing on
        from there; the view turns a page when it leaves the screen. */
    void stepPlayhead (bool forward);
    void refreshPanels();
    void zoomHorizontal (double factor);   // both views
    void updateScrollBars();               // keep scrollbars in sync with the views
    void zoomVerticalBoth (double factor); // waveform amplitude + spectral frequency
    void zoomToFit() override;
    void zoomToSelection() override;   // fit the current selection in both views
    void zoomOutFull() override;       // whole file + default vertical zooms in both views

    // ---- sc::control::UiBridge (AI control; never opens a modal dialog) ----
    void zoomVertical (double factor) override;
    bool setViewVisible (const juce::String& what, bool visible) override;
    bool isViewVisible (const juce::String& what) const override;
    juce::StringArray panelNames() const override;
    bool setPanelVisibleAt (int index, bool visible) override;
    bool isPanelOpenAt (int index) const override;
    void* beginJobDialog (const juce::String& title, const juce::String& status) override;
    void setJobProgress (void* handle, double progress, const juce::String& status) override;
    const std::atomic<bool>* jobCancelFlag (void* handle) const override;
    void endJobDialog (void* handle) override;
    void setControlClients (int count) override;
    void requestQuit (bool discardUnsaved) override;
    std::function<bool (const std::atomic<bool>*)> spectralExportJob (const juce::File& png, bool axes, bool markers,
                                                                      bool selections, bool drawings,
                                                                      bool filenameHeader) override;
    std::function<bool (const std::atomic<bool>*)> spectralExportJobFor (const juce::File& png, const ExportRequest& r,
                                                                         ExportLayout* layout) override;   // issue #266
    void frequencyAnalysisChanged() override;
    /** Window > Allow AI control toggled: Main.cpp starts/stops the server. */
    std::function<void (bool)> onControlToggled;
    /** Help > Diagnostic Log toggled (after the setting was
        saved): Main.cpp starts/stops the log (src/Diagnostics.cpp). */
    std::function<void (bool)> onDiagToggled;
    /** Turns the diagnostic log on (after explaining what it records, unless
        headless) or off, and persists the choice. */
    void toggleDiagnosticLog();
    /** A link showing the folder's path; a click opens the folder (created
        first) in the Finder / Explorer. */
    static std::unique_ptr<juce::HyperlinkButton> makeDiagFolderLink (const juce::File& folder);
    /** The dialog toggleDiagnosticLog() shows first: what is recorded, the
        folder link, Turn On / Cancel. The link outlives the window (the
        AlertWindow does not own its custom components). */
    struct DiagLogDialog
    {
        std::unique_ptr<juce::HyperlinkButton> link;   // declared first: destroyed last
        std::unique_ptr<juce::AlertWindow> window;
    };
    static DiagLogDialog makeDiagLogDialog (juce::Component* centreAround);
    static const juce::String kDiagLogDialogText;
    /** Help > Create Support Bundle...: lists the files, asks where to save
        the zip. writeSupportBundleTo() is the part without dialogs. */
    void showSupportBundleDialog();
    bool writeSupportBundleTo (const juce::File& zip, juce::String* error = nullptr);
    /** Help > Copy Diagnostic Summary: markdown (<= 30 KB) to the clipboard. */
    void copyDiagnosticSummary();
    /** "<Menu> > <item text>" of a menu bar item, for the diagnostic log. */
    juce::String menuItemDescription (int menuItemID, int topLevelMenuIndex);
    /** Status text of the control server for the menu tooltip / status bar. */
    int controlClients() const { return controlClients_; }
    /** Set by Main.cpp while the control server runs (journal polling). */
    bool controlServerRunning = false;

    // ------------------------------------------------------------------ updates
    // Help > Check for Updates (docs/updates.md): Windows, macOS and Linux.
    /** Fetch the latest GitHub release and compare it with this build. With
        automatic = true (the startup check) nothing newer, an unreachable
        GitHub or a declined version stays silent; only the diagnostic log may
        mention it. */
    void checkForUpdates (bool automatic = false);
    /** The startup check, when Help > Check for Updates at Startup is on:
        at most once a day, and never about a version already declined. */
    void maybeCheckForUpdatesAtStartup();
    /** Called after a start the updater asked for (--finish-update): reports
        what it did (update-result.json) and removes the files it left behind. */
    void reportFinishedUpdate();
    /** Restores, lifts and focuses the window after an update (issue #125:
        Windows may keep a window started from the background behind the
        others). */
    void bringToFrontAfterUpdate();
    /** True while a release lookup or an update job is in flight. */
    std::atomic<bool> updateCheckRunning { false };

private:
    /** The "a new version is available" dialog: [Update Now] starts the
        download, [Later] remembers the version so the startup check does not
        offer the same one again. */
    void offerUpdate (const sc::update::ReleaseInfo& rel, const juce::String& current,
                      bool automatic);
    /** Download, verify and stage the release, then start the updater and
        quit (docs/updates.md). */
    void startUpdate (const sc::update::ReleaseInfo& rel, const sc::update::AssetInfo& asset,
                      const sc::update::AssetInfo& manifestAsset,
                      const sc::update::AssetInfo& sigAsset);

public:
    void cycleViewVisibility (bool forward);  // F9: both -> waveform -> spectrogram
    juce::Component* activeListPanel() const;  // Markers/Transcription tab content, or nullptr
    void handleFind (bool openDialog);     // Ctrl+F / F3 in the active list panel
    void handleFindPrevious ();            // Ctrl+F3 in the active list panel
    void storeSelection ();                // Shift+F8: the Selection panel's Add Selection (issue #264)
    bool macroListSelection (const juce::Component* focus);   // Shift+F2: the text macro (issue #267)
    /** What a key does to the focused list (issues #257, #267, #279): F2
        edits its selected item, Shift+F2 runs the text macro on them. */
    enum class ListKey { none, edit, macro };
    static ListKey listKeyFor (const juce::KeyPress& key);
    /** Ctrl+F8 or the views' Create Issue (issue #258): a short popup asks
        the description and the severity (Medium by default); Submit makes
        the issue on the selection (or the playhead) and shows it in the
        Issues panel (opened if it was closed). Tests answer through
        createIssueAnswerForTests (nullopt = Cancel). */
    void createIssueFromUser ();
    std::function<std::optional<std::pair<juce::String, sc::issues::Severity>> ()> createIssueAnswerForTests;
    IssuesPanel* issuesPanel () { return issuesPanel_.get (); }
    void handleContextMenuAction (int id);  // right-click menu actions from either view
    /** Arms the spectrogram's reference-click flow for a scale calibration
        (Scale > Custom / Alternative Scale menu items). */
    void armRefClick (Application::RefClickTarget target);

    /* A Scale form crosshair button: work out an axis entry's offset / scale
       from the track - the playhead, a selection's ends, or a reference point
       the user is about to click in the waveform or spectrogram. */
    void handleScalePick (int entryIndex, ScaleFormPanel::PickAction action);
    void applyScaleReference (int entryIndex, double mainValue, double typedValue);
    int pendingScaleEntry = -1;   // the axis a reference click is being placed for
    /** Opens (or raises) the Scale form for the given axis kind
        (sc::axes::Kind): the dock panel "scale" (issue #307; a window that
        replaced the old Scale / Alternative Scale submenus until then). */
    void openScaleForm (int axisKind);
    /** Reveal the active document's file in the file browser. */
    void openActiveDocFolder();
    /** Issue #188: an item of File > Open Recent or File > Loaded Files
        right-clicked (or Ctrl+clicked on macOS) gets its own menu instead of
        running: Open / Activate and Open Containing Folder, for that file. */
    enum FileItemMenuIds { FileItemOpen = 1, FileItemFolder = 2, FileItemFavorite = 3 };   // Add as Favorite: #196
    juce::PopupMenu recentFileMenu (const juce::File& f) const;
    void runRecentFileMenuItem (const juce::File& f, int itemId);
    juce::PopupMenu loadedFileMenu (int docId) const;
    void runLoadedFileMenuItem (int docId, int itemId);
    /** Tests: when set, gets those menus instead of the screen. */
    std::function<void (const juce::PopupMenu&)> fileItemMenuForTests;

    /** Issue #196: File > Open Favorite, just under Open Recent. Its files,
        groups (submenus, "a/b" nests) and folders (a submenu of the folder's
        files, listed again at every start and when one of them has gone) come
        from app.favorites. A file's right-click menu: Open, Remove from
        Favorite, Change Group..., Add Folder..., Open Containing Folder; a
        group's or folder's (right-click, or a click on its title): Remove
        Group / Remove Folder, Open All (asks first above 10 files), and for a
        folder Change Group.... "Add as Favorite" is in the right-click menus of
        an Open Recent / Loaded Files item, an Editor tab and the Media panel. */
    enum FavoriteItemIds
    {
        FavOpen = 1, FavRemove, FavChangeGroup, FavAddFolder, FavContainingFolder,
        FavGroupRemove = 11, FavGroupOpenAll, FavGroupChange
    };
    /** What an Open Favorite menu item stands for. */
    struct FavoriteRef
    {
        sc::fav::Node::Kind kind = sc::fav::Node::Kind::File;
        juce::File path;      // File / Folder
        juce::File folder;    // a file listed by a folder: that folder
        juce::String group;   // Group: its path; File / Folder: the group it is in
    };
    /** The Open Favorite submenu (what the File menu shows); its item ids map
        to favoriteRefForId() until the next build. */
    juce::PopupMenu favoritesMenu();
    const FavoriteRef* favoriteRefForId (int menuItemId) const;
    /** A favorite file, group or folder's right-click menu (FavoriteItemIds). */
    juce::PopupMenu favoriteItemMenu (const FavoriteRef& r) const;
    void runFavoriteItemMenuItem (const FavoriteRef& r, int itemId);
    /** A favorite file picked in the menu: opens it; one gone from a folder
        lists that folder again. */
    void openFavorite (const FavoriteRef& r);
    /** Add as Favorite (top level); says in the status bar how many were added. */
    void addFavoriteFiles (const std::vector<juce::File>& files);
    /** Add Folder... (the chooser starts at `startAt`'s folder; the folder goes
        in `group`). */
    void chooseFavoriteFolder (const juce::File& startAt, const juce::String& group);
    void addFavoriteFolder (const juce::File& dir, const juce::String& group);
    /** Change Group...: asks for the group of a favorite file or folder. */
    void changeFavoriteGroup (const juce::File& path);
    /** Add Open Files... (issue #215, at the end of Open Favorite): asks for a
        group name, then makes every open document's file a favorite in that
        group. A file that already is a favorite moves to it, so the group's
        Open All opens them all again. Documents not saved to a file yet are
        left out. */
    void addOpenFilesToFavorites();
    /** The open documents' files that exist on disk, in Loaded Files order. */
    std::vector<juce::File> openDocumentFiles() const;
    /** The group dialog of Change Group and Add Open Files: a name (existing
        groups in a list), "a/b" for a sub-group, empty for the top of the
        menu. nullopt = Cancel. Tests answer through favoriteGroupForTests. */
    std::optional<juce::String> askFavoriteGroup (const juce::String& title, const juce::String& message,
                                                  const juce::String& current);
    /** Open All: every file of a group (sub-groups and folders included) or a
        folder, after a question above kFavoriteOpenAllAsk files. */
    void openAllFavorites (const std::vector<juce::File>& files);
    static constexpr int kFavoriteOpenAllAsk = 10;
    /** Lists the favorite folders again on a background thread (at start). */
    void refreshFavoriteFoldersAsync();
    /** Tests: the dialogs' answers. Group: nullopt = Cancel; folder: an empty
        File = Cancel; Open All: true = open them. */
    std::function<std::optional<juce::String> (const juce::String& current)> favoriteGroupForTests;
    std::function<juce::File (const juce::File& start)> favoriteFolderForTests;
    std::function<bool (int count)> favoriteOpenAllForTests;
    /** A notice in the status bar's mode text for a few seconds (the timer
        rewrites that text on every tick). */
    void showNotice (const juce::String& text);
    juce::String lastNoticeForTests() const { return notice_; }
    /** The app's last mouse press: tells a right-click on a menu item from a
        left one (#188). */
    sc::ui::MenuPressTracker& menuPresses() { return menuPresses_; }
    /** The document an Editor tab (dock panel id "editor" or "editor-N")
        shows; nullptr for any other panel. */
    FileDoc* docForEditorTab (const juce::String& panelId) const;
    /** A document tab's header menu item (Open Containing Folder, Scale...,
        Close; issue #109, #117): acts on that tab's document, which becomes
        the active one first. */
    void runPanelMenuItem (int itemId, const juce::String& panelId);
    /** Stores a Resample preset typed after its button's right-click Edit...
        (issue #103): rate = true for the sample-rate buttons, false for the
        channel ones; index 0 or 1. False (nothing stored) when invalid. */
    bool setResamplePreset (bool rate, int index, const juce::String& text);
    /** Footer "View:" / "Sel:" double-click (issue #110): selects the range
        the views show. */
    void selectViewedRange();
    /** Footer "Diagnostic log" double-click (issue #110): opens the current
        log in the default text editor. */
    void openDiagnosticLog();
    /** Which kind a "Add Axis" in the Scale form defaults to: the axis of the
        track whose context menu opened it. */
    int ctxScaleKind = 1;   // sc::axes::Kind
    /** The armed flow received its reference point: prompts for the value
        and applies the resulting scale. */
    void handleRefClickPlaced (double tSecs, double fHz);
    // ---- Docking workspace (include/Docking.h) ----------------------------
    // Every panel - the Editor (waveform + spectrogram) included - lives in a
    // panel group of the dock tree; panels are dragged between groups, docked
    // on any side, undocked into floating windows. Named workspaces keep
    // whole arrangements (Window > Workspaces and the bar right of the menu).
    sc::dock::DockManager& dockManager() noexcept { return *dock_; }
    sc::dock::Workspaces& workspaces() noexcept { return workspaces_; }
    juce::Component* editorPanelComp() const noexcept { return editorPanel_.get(); }
    sc::dock::WorkspaceBar* workspaceBarComp() const noexcept { return workspaceBar_.get(); }

    // ---- Toolbar (issues #43, #50): the menu bar row, right after the menus --
    sc::toolbar::Toolbar* toolbarComp() const noexcept { return toolbar_.get(); }
    sc::toolbar::Calculator* calculatorComp() const noexcept { return calculator_.get(); }
    /** A toolbar button: "undo", "redo", "tool.timeRange" ... "tool.move",
        "view.toggle", "marker.add", "draw.freehand" ... "draw.oval",
        "transport.play" ... "transport.end" (issue #138),
        "custom.1" .. "custom.9" (an empty one asks what it should do). */
    void runToolbarCommand (const juce::String& id);
    /** Runs custom shortcut `slot` (0-based); false when it is not defined
        or its command / script is gone (the user is told). */
    bool runCustomShortcut (int slot);
    /** Right-click on the toolbar (issue #50): on a custom button Edit /
        Remove it; on any button Hide it; always Add Custom Button, Manage
        Visible Buttons and Hide Toolbar. `id` = the button ("" = between).
        On Play, Loop and Play Spectral Selection come first (issue #251). */
    void showToolbarMenu (const juce::String& id);
    void fillToolbarMenu (const juce::String& id, juce::PopupMenu& m);
    void runToolbarMenuItem (const juce::String& id, int item);
    enum ToolbarMenuItems { TbEditCustom = 1, TbRemoveCustom, TbAddCustom, TbManage, TbHideButton, TbHideToolbar,
                            // Position submenu (issue #65): TbDockBase + Placement::Dock,
                            // TbAlignBase + Placement::Align.
                            TbDockBase = 100, TbAlignBase = 110,
                            // Play's menu (issue #251): the Transport menu's Loop and
                            // Play Spectral Selection.
                            TbLoop = 120, TbPlaySpectralSel };
    /** Where the toolbar sits (issue #65): the menu bar row, a row of its own
        (top / bottom) or a column (left / right), aligned at the start, the
        centre or the end; saved as "toolbar_placement". */
    sc::toolbar::Placement toolbarPlacement() const noexcept { return toolbarPlacement_; }
    void setToolbarPlacement (sc::toolbar::Placement p);
    /** A drag of the toolbar's grip at `windowPos` (this window's
        coordinates): shows where it would go (toolbarDragTarget, the hint's
        bounds); the drop moves it there. */
    void toolbarDragMoved (juce::Point<int> windowPos);
    void toolbarDragEnded (juce::Point<int> windowPos);
    std::optional<sc::toolbar::Placement> toolbarDragTarget() const { return toolbarDragTarget_; }
    juce::Rectangle<int> toolbarDropHintBounds() const;
    /** Add Custom Button: the form for the first free slot (1, then 2...);
        returns that slot, -1 when all nine are used. */
    int addCustomButton();
    /** Manage Visible Buttons: predetermined buttons and "calculator". */
    bool isToolbarButtonShown (const juce::String& id) const;
    void setToolbarButtonShown (const juce::String& id, bool shown);
    /** The Manage Visible Buttons list, wired to this window (the dialog
        shows it; the tests drive it directly). */
    std::unique_ptr<sc::toolbar::ManageButtons> createManageButtons();
    void showManageButtonsDialog();
    /** The dialog that defines custom shortcut `slot`. */
    void showCustomShortcutDialog (int slot);
    /** Stores custom shortcut `slot` (an undefined one clears it), saved in
        the settings. Returns "" when done, otherwise why not: its keyboard
        shortcut is already used ("Ctrl+H is already used by ..."). */
    juce::String setCustomShortcut (int slot, const sc::toolbar::CustomShortcut& s);
    /** What already uses the key (canonical form, sc::toolbar::canonical):
        a menu item ("Edit > Undo"), a key of the main window ("Add Marker"),
        another custom shortcut ("Shortcut 3"); "" when it is free. The custom
        slot `ignoreSlot` (the one being edited) does not count. */
    juce::String shortcutUsedBy (const juce::String& key, int ignoreSlot = -1,
                                 const juce::String& ignoreCommand = {});
    /** Issue #189: the user's own keyboard shortcuts for menu commands
        (Window > Keyboard Shortcuts...), checked in keyPressed before the
        app's own keys, shown in the menus, saved as "key_bindings". */
    const sc::keys::Bindings& userShortcuts() const noexcept { return keyBindings_; }
    /** Gives the menu command at path `command` the canonical `key` ("" takes
        its key away), saved in the settings. Returns "" when done, otherwise
        why not: the key is already used (shortcutUsedBy), or not a key. */
    juce::String setUserShortcut (const juce::String& command, const juce::String& key);
    /** The editor's rows: every menu command (not the names of the recent
        and loaded files) with the key its menu shows and the user's, then
        the bound commands the menus do not show now. */
    std::vector<sc::keys::Row> shortcutRows();
    /** The Keyboard Shortcuts editor, wired to this window (the dialog shows
        it; the tests drive it directly). */
    std::unique_ptr<sc::keys::ShortcutsEditor> createShortcutsEditor();
    void showKeyboardShortcutsDialog();
    /** Every command of the menu bar as its path ("Effects > Normalize"). */
    juce::StringArray menuCommandPaths();
    /** Runs the menu command at `path`; false when no enabled item has it. */
    bool runMenuCommandPath (const juce::String& path);
    bool isToolbarVisible() const noexcept { return toolbarVisible_; }
    void setToolbarVisible (bool on);
    /** View > Hide Title Bar (issue #52, Windows): the title bar merges into
        the menu bar row (app icon, menus, toolbar, workspaces, then the
        minimise / maximise / close buttons). The row's empty parts move and
        snap the window like a title bar; the icon opens the window menu.
        Remembered ("title_bar_hidden"), off by default. */
    static bool titleBarHidingSupported() noexcept;
    bool isTitleBarHidden() const noexcept { return titleBarHidden_; }
    /** How far the system frame reaches into the client (Windows, title bar
        hidden): 1 px left and right, none when maximised (issue #66). */
    static juce::BorderSize<int> extendedFrameFor (bool titleBarHidden, bool maximised);
    void setTitleBarHidden (bool hidden);
    /** The merged row's parts, in window coordinates (empty when shown):
        0 = the icon, 1 = minimise, 2 = maximise, 3 = close. */
    juce::Rectangle<int> captionPartBounds (int part) const;
    /** Window hit test: in the merged row, title-bar (caption) for its empty
        parts, the buttons, a top resize strip; client elsewhere. */
    WindowControlKind findControlAtPoint (juce::Point<float>) const override;
    juce::BorderSize<int> getBorderThickness() const override;
    /** Tabs of the group holding a panel, as shown (titles), empty if closed. */
    juce::StringArray panelGroupTitles (const juce::String& id) const;
    void saveDockLayout();                    // persist the arrangement now
    /** Applies a workspace: its current (modified) layout, else its saved one. */
    void switchWorkspace (const juce::String& id);
    void resetWorkspace();                    // Window > Workspaces > Reset to Saved Layout
    void saveWorkspaceChanges();              // ... > Save Changes to this Workspace
    juce::String saveWorkspaceAs (const juce::String& name);   // ... > Save as New Workspace (new id)
    bool deleteWorkspace (const juce::String& id);
    bool renameWorkspace (const juce::String& id, const juce::String& name);
    /** The built-in layout of a workspace id ("default", "editing", ...). */
    juce::var builtInWorkspaceLayout (const juce::String& id) const;
    /** ` (backtick): maximise / restore the panel group under the mouse
        (else the focused one). */
    void toggleMaximizePanelGroup();
    void setLeftPanelsVisible (bool visible); // View > Side Panels Visible: false = Editor maximised
    bool areLeftPanelsVisible() const;

    // Window menu + per-panel "Close Panel" support: open/close state of the
    // panels. `id` is one of files/fft/history/python/controls/markers/
    // transcription/selection/drawing/tables/actions/video (and "editor",
    // which cannot be closed).
    bool isPanelOpen (const juce::String& id) const;
    void setPanelVisible (const juce::String& id, bool visible);
    juce::Component* panelForId (const juce::String& id) const;   // unit tests
    /** The Music Sheet's dedicated track (issue #225; unit tests). */
    MusicTrackView* musicTrackView() const { return musicTrack.get(); }
    void showMarkersFolderPanel();   // Folder... button: detach into a floating window

    /** onApplied (optional) is called with the success flag once the effect
        has been applied - used by action replay to chain steps. */
    void showChangeGainDialog(std::function<void(bool)> onApplied = nullptr);
    /** Builds (but does not run modally) the Change Gain dialog. The caller
        owns and must delete it; used by showChangeGainDialog() and tests. */
    juce::AlertWindow* createGainDialog();
    /** The "a new version is available" dialog (Help > Check for Updates):
        the release notes in a read-only, scrollable field of fixed size, so
        long notes never make the window taller than the screen. The caller
        owns it (runModalLoop, then delete). */
    juce::AlertWindow* createUpdateOfferDialog (const sc::update::ReleaseInfo& rel,
                                                const juce::String& current,
                                                const juce::String& assetName,
                                                juce::int64 assetSize);
    static constexpr int kUpdateNotesW = 560, kUpdateNotesH = 280;

    // ---- Effects > Generate ... dialogs ----------------------------------
    void showGenerateSilenceDialog(std::function<void(bool)> onApplied = nullptr);
    void showGenerateNoiseDialog(std::function<void(bool)> onApplied = nullptr);
    void showGenerateToneDialog(std::function<void(bool)> onApplied = nullptr);
    /** The Generate dialogs with no file open (issue #181): asks for a new file
        first (the New File dialog, with a line saying why). True when a file is
        open, or was just made; `madeNew` tells which. */
    bool ensureFileForGenerator (const juce::String& what, bool& madeNew);
    /** Closes the empty file ensureFileForGenerator just made when the
        Generate dialog is then cancelled (madeNew), so Cancel leaves nothing. */
    void dropNewFileOnCancel (bool madeNew);
    /** Tests answer the modal New File and Generate dialogs instead of running
        them: given the dialog (its fields can be filled), returns the button's
        result (1 = OK, 2 = Cancel). */
    std::function<int (juce::AlertWindow&)> dialogAnswerForTests;
    /** Build (but do not run modally) the generation dialogs. The caller owns
        and must delete them; used by the show* functions and tests. */
    juce::AlertWindow* createGenerateSilenceDialog();
    juce::AlertWindow* createGenerateNoiseDialog();
    juce::AlertWindow* createGenerateToneDialog();

    // ---- Effects > Invert / Time Stretch... / Content Aware Time Scale... /
    //          Filter EQ... / Envelope... ---
    void showTimeStretchDialog(std::function<void(bool)> onApplied = nullptr);
    void applyMusicRemix (const Application::RemixOptions& options, bool markSections,   // that dialog's other mode (#317)
                          std::shared_ptr<const sc::remix::Analysis> analysis, std::function<void(bool)> onApplied);
    void showContentAwareTimeScaleDialog(std::function<void(bool)> onApplied = nullptr);
    void showFilterEqDialog(std::function<void(bool)> onApplied = nullptr);
    void showEnvelopeDialog(std::function<void(bool)> onApplied = nullptr);

    /** Ctrl+Shift+R: re-dispatches the previously run effect (one of the
        classic Effects-menu items). No-op until an effect has been run. */
    void repeatLastEffect();
    int getLastEffectId() const { return lastEffectId; }   // unit tests

    /** Actions panel: interactive replay of a recorded action on the current
        document. Steps run in order; prompt steps open their normal dialog,
        non-prompt steps apply the recorded values directly. */
    void runAction (int index);
    /** The Media panel's Run Action (issue #142): opens each file in turn (or
        activates it) and replays the action on it as runAction does. One
        message at the end; a step that fails or is cancelled stops there. */
    void runActionOnFiles (int index, std::vector<juce::File> files);
    /** The Media panel's Close (issue #142): closes these open files, asking
        about unsaved changes first as File > Close does. */
    void closeFiles (const std::vector<juce::File>& files);
    void continueReplay();                       // advance to the next step
    /** When set, action replay reports its end here (ok, message) instead of
        the modal "finished" / "stopped" message boxes. */
    std::function<void (bool, const juce::String&)> onReplayFinished;
    void stopReplay (const juce::String& why);  // abort with a status message
    bool isReplaying() const { return !replaySteps_.empty (); }
    /** Batch button: opens the batch-processing window for an action. */
    void showActionBatchWindow (int index);

    std::vector<sc::ActionStep> replaySteps_;   // active replay queue
    int replayPos_ = 0;
    juce::String replayName_;
    // runActionOnFiles (issue #142): the files still to do, the action, how
    // many are done, and the caller's own end-of-replay hook (restored after).
    std::vector<juce::File> fileActionQueue_;
    int fileActionIndex_ = -1;
    int fileActionDone_ = 0;
    juce::String fileActionName_;
    bool fileActionRunning_ = false;
    std::function<void (bool, const juce::String&)> fileActionOuterHook_;
    void runNextFileAction();
    void finishFileActions (bool ok, const juce::String& message);

    /** Alt+Shift+= / '+' and Alt+Shift+-: step the spectrogram's FFT size one
        power of two along the 256..65536 ladder. Auto mode switches to manual
        at one step away from its currently resolved size. */
    void stepFftSize (bool up);
    /** Build (but do not run modally) the Time Stretch, Filter EQ and
        Envelope dialogs. The caller owns and must delete them; used by the
        show* functions and tests. */
    juce::AlertWindow* createTimeStretchDialog();
    juce::AlertWindow* createContentAwareTimeScaleDialog();
    juce::AlertWindow* createFilterEqDialog();
    juce::AlertWindow* createEnvelopeDialog();

    /** Modal dialog to type the exact coordinates of one EQ curve point.
        Used by EqCurveEditor's onEditPoint (double-click). */
    void showEqPointDialog (class EqCurveEditor* editor, int index);

    /** Modal dialog to type the exact coordinates of one envelope curve point.
        Used by EnvCurveEditor's onEditPoint (double-click). */
    void showEnvPointDialog (class EnvCurveEditor* editor, int index);

    // ---- Alternative scale references + Go to Time -----------------------

    /** Builds (but does not run modally) the edit dialog for one alternative-
        scale reference: rename, edit both endpoint values, enable/disable,
        delete. The caller owns the returned window. */
    juce::AlertWindow* createAltRefEditDialog(bool isFreq, int index);

    /** Runs the alternative-reference edit dialog modally and applies its
        outcome to the session state (persisted with per-file metadata). */
    void showAltRefEditDialog(bool isFreq, int index);

    /** Applies an alternative-reference edit dialog's outcome to the session
        state. result: 1 = OK, 2 = cancel, 3 = delete. Returns true when the
        state changed (so the caller can persist + refresh). */
    static bool applyAltRefEditResult(Application& app, bool isFreq, int index,
                                      int result, const juce::String& nameText,
                                      const juce::String& mainText,
                                      const juce::String& altText, bool visible);

    /** Field layout of the Go to Time dialog: the main-axis field id plus one
        entry per enabled alternative time reference (index into
        Application::altTimeRefs + editor id), in display order. */
    struct GoToTimeFields
    {
        juce::String mainId;
        std::vector<std::pair<int, juce::String>> alts;
    };

    static GoToTimeFields computeGoToTimeFields(Application& app);

    /** Resolves which Go to Time field was filled in and converts it to
        seconds. altTexts must match the order of fields.alts. Returns false
        when no usable value was found. */
    static bool resolveGoToTime(Application& app, const GoToTimeFields& fields,
                                const juce::String& mainText,
                                const std::vector<juce::String>& altTexts,
                                double& outSecs);

    /** Builds (but does not run modally) the Go to Time dialog. The caller
        owns the returned window. */
    juce::AlertWindow* createGoToTimeDialog();

    /** Runs the Go to Time dialog modally and moves the playhead to the first
        non-empty, parseable field (main axis mode or an alternative time
        reference). Ctrl+G. */
    void showGoToTimeDialog();
    ScaleFormPanel* scaleFormPanel() const noexcept { return scalePanel_.get(); }
    /** Shows every channel in both views (View > All Channels; also the
        solo-off half of the Ctrl/Shift+click and Ctrl+Shift+N toggles). */
    void showEveryChannel();
    /** Effects > Split Spectral Selection Configuration / Shift+F12: modal
        window editing settings.splitConfig. Closing it saves the
        configuration without performing any split and marks the active
        document as configured (per-file-open state). @param willExecuteAfter
        true when closing the window is immediately followed by executing the
        split (the F12 flow), so the message can say so. */
    void showSplitConfigDialog (bool willExecuteAfter = false);

    /** Builds the split-configuration dialog; caller owns and must delete it;
        used by showSplitConfigDialog() and tests. @param willExecuteAfter as
        for showSplitConfigDialog(). */
    juce::AlertWindow* createSplitConfigDialog (bool willExecuteAfter = false);

    /** Effects > Split Spectral Selection Execute / F12: runs the configured
        split of the active spectral selection. The first time per file open
        it opens the configuration window; closing that window saves the
        configuration and then executes the split on the current selection. */
    void runSplitExecute();

    void showResampleDialog(std::function<void(bool)> onApplied = nullptr);
    /** Builds (but does not run modally) the Resample dialog. The caller owns
        and must delete it; used by showResampleDialog() and tests. */
    juce::AlertWindow* createResampleDialog();
    /** "New File" dialog: asks for channel count and sample rate, then calls
        Application::newFile(). `intro` replaces its first line (issue #181: why
        a file is asked for). Returns true when the new file was made. */
    bool showNewFileDialog (const juce::String& intro = {});
    /** Builds (but does not run modally) the New File dialog; the caller owns
        and must delete it. */
    juce::AlertWindow* createNewFileDialog (const juce::String& intro = {});
    /** The New File dialog's text: `intro` (or "Create a new empty audio
        file.") above its fields' labels. */
    static juce::String newFileDialogText (const juce::String& intro);
    /** Effects > Stem Separation... - opens (or brings to front) the
        non-modal window that drives the external stem-separation CLI. */
    void showStemSeparationWindow();
    /** Effects > Blind Source Separation... (issue #68): multi-channel files only. */
    void showBlindSeparationWindow();
    BlindSeparationWindow* blindSeparationWindow() const noexcept { return bssWin_.get(); }
    /** Effects > Directionality Extractor... (issue #185): stereo files only. */
    void showDirectionalityWindow();
    DirectionalityWindow* directionalityWindow() const noexcept { return dirWin_.get(); }
    /** Effects > Coherence Extractor... (issue #236): any file. */
    void showCoherenceWindow();
    CoherenceWindow* coherenceWindow() const noexcept { return cohWin_.get(); }
    /** Effects > Stereo Pan Control... (issue #247): stereo files only. */
    /** Window > Stereo Pan Control (issue #285; was a window under Effects):
        opens the dock panel "stereopan". */
    void showStereoPanControlPanel();
    // ---- Report panel (issue #311; include/ReportPanel.h) ----
    /** Opens the Report panel (it floats the first time). */
    void showReportPanel();
    ReportPanel* getReportPanel() const noexcept { return reportPanel_.get(); }
    /** A view of the active file as a report reference: its picture and what
        it takes to show it again (Insert in the panel, report.insertView). */
    bool captureReportView (sc::report::RefKind kind, sc::report::Block& out, juce::String& error) override;
    /** Update Picture: the reference's view shown again, then captured. */
    bool recaptureReportView (const sc::report::Reference& ref, sc::report::Block& out, juce::String& error);
    /** A double-click on a reference: its view, settings and selection back. */
    void showReportReference (const sc::report::Reference& ref) override;
    /** A double-click on a link: its place selected and brought into view. */
    void followReportLink (const sc::report::LinkTarget& target);
    void reportsChangedByControl (int reportId) override;
    sc::panctl::PanControlView* stereoPanControlPanel() const noexcept { return panCtlPanel_.get(); }
    /** Effects > Reverberation Analysis...: EDT, T20, T30, clarity per band from a recorded sweep or impulse. */
    void showReverbWindow();
    ReverbWindow* reverbWindow() const noexcept { return reverbWin_.get(); }
    /** File > Open Sound Map..., a dropped map ZIP: opens the Sound Map panel (issue #146; where it
        was, else floating) and `map` in it (a ZIP from the phone, a map's folder or its project.json);
        without one it asks for it unless a map is already shown or not `askForMap` (a dropped 3D
        model: the panel asks for the map it waits for). */
    void showSoundMapPanel (const juce::File& map = {}, bool askForMap = true);
    SoundMapViewer* soundMapPanel() const noexcept { return soundMapPanel_.get(); }
    /** Effects > Reverberation Analysis on `wav` once it is the active document (opened before; a
        large file loads in the background, so this waits up to attemptsLeft x 250 ms). */
    void analyseReverbTake (const juce::File& wav, int attemptsLeft = 240);
    /** Effects > Super Resolution... - opens (or brings to front) the
        non-modal window that drives the external super-resolution CLI. */
    void showSuperResolutionWindow();
    /** Effects > Generate AI... (issue #131): at most one window. */
    void showGenerateWindow();
    /** Effects > Generate Speech... (issue #238): text to speech through audio.cpp. */
    void showSpeechWindow();
    /** Background resample (+ optional channel remix) with a progress
        dialog. Empty remixWeights keeps the current channels. */
    /** onDone (optional) is called with the success flag when the resample
        finishes - used by action replay to chain steps. */
    void runResampleAsync (double newRate,
                           const std::vector<std::vector<double>>& remixWeights,
                           std::function<void(bool)> onDone = nullptr);

    /** Shift + drag & drop: popup offering how to merge the dropped files.
        Item ids: 1 = plain open, 2/3 = sequence into current/new file,
        4/5 = parallel into current/new file. The "into current file" items
        only exist when a document is loaded (public static so headless tests
        can check the menu contents). */
    static juce::PopupMenu buildMergeMenu (bool haveActiveDoc);

    /** Transport > Recording Options menu items (Unlimited / Loop Mode /
        Timed). Public static so headless tests can check them. */
    struct RecOptionMenuItem { int id = 0; juce::String text; bool checked = false; };
    static std::vector<RecOptionMenuItem> recordingOptionItems (const Application& app);

    /** Transport > Recording Device menu: one sub-menu per recorder plugin.
        Public static so headless tests can check it. */
    static juce::PopupMenu buildRecordingDeviceMenu (const Application& app);

    /** Channel combo items for the recording device dialog: explicit
        per-channel options ("All (N)", "Channel 1", ...) for fixed-width
        devices, or every count the device offers otherwise. Public static so
        headless tests can check it. */
    static juce::StringArray recChannelComboItems (const sc::rec::DeviceInfo& dev);

    /** One entry of a Recording Device sub-menu (plain data for tests). */
    struct RecDeviceMenuItem { int id = 0; juce::String text; bool checked = false; };

    /** The device-level items for the plugin at `pluginIndex` (same IDs and
        texts as its sub-menu). Public static so headless tests can check it. */
    static std::vector<RecDeviceMenuItem> recordingDeviceItems (const Application& app,
                                                                int pluginIndex);
    static juce::PopupMenu buildRecordingDeviceItems (const Application& app, int pluginIndex);

    /** Transport > Playback Device (issue #64): "System Default", then each
        output device; a chosen device that is not connected is listed,
        disabled, so the user sees why the default plays. Public static so
        headless tests can check it. */
    struct PlaybackDeviceMenuItem { int id = 0; juce::String text; bool enabled = true; bool checked = false; };
    static std::vector<PlaybackDeviceMenuItem> playbackDeviceItems (const juce::StringArray& names,
                                                                    const juce::String& preferred);

    void handleStartStopRecording();
    void handleRecDevicePick (int id);
    /** File Open dialog wildcard: every extension the engine can open as
        audio (native formats + video containers when built with FFmpeg).
        Public static so headless tests can check it. */
    static juce::String openAudioWildcard();
    void showMergeMenu (const std::vector<juce::File>& files);
    /** Background merge with a progress dialog. intoCurrent merges into the
        active document; otherwise a new document is created from the result. */
    void runMergeFilesAsync (const std::vector<juce::File>& files, sc::MergeMode mode,
                             bool intoCurrent);
#if defined(SC_ENABLE_AI) && SC_ENABLE_AI
    /** Builds (but does not run modally) the Noise Suppression dialog. The caller
        owns and must delete it; used by showNoiseSuppressDialog() and tests. */
    juce::AlertWindow* createNoiseSuppressDialog();
    void showNoiseSuppressDialog(std::function<void(bool)> onApplied = nullptr);
    // devicePref: "auto" | "CPU" | "GPU" | "NPU" - resolved against the
    // available OpenVINO devices on the worker thread before processing.
    // copyNoise: append one new track per processed channel holding only the
    // estimated noise (original - enhanced) over the selection range.
    /** onDone (optional) is called with the success flag when the run
        finishes - used by action replay to chain steps. */
    void runNoiseSuppressAsync (const std::string& modelId, const std::string& devicePref,
                                float attenLimDb = 0.f, bool df3PostFilter = false,
                                bool autoDownload = true, bool copyNoise = false,
                                std::function<void(bool)> onDone = nullptr);

    /** Builds (but does not run modally) the Transcription dialog. The caller
        owns and must delete it; used by showTranscribeDialog() and tests. */
    juce::AlertWindow* createTranscribeDialog();
    void showTranscribeDialog(std::function<void(bool)> onApplied = nullptr);
    void runTranscriptionAsync (const std::string& modelId, const std::string& language,
                                bool translate, bool fast, bool autoDownload = true,
                                std::function<void(bool)> onDone = nullptr);

    /** Builds (but does not run modally) the Transcribe Folder options dialog.
        The caller owns and must delete it; used by showTranscribeFolderDialog(). */
    juce::AlertWindow* createTranscribeFolderDialog (const juce::File& folder);
    void showTranscribeFolderDialog();   // FileChooser -> options dialog -> async run
    void runBatchTranscribeAsync (const juce::File& folder, const std::string& modelId,
                                  const std::string& language, bool translate,
                                  bool fast, bool skipExisting, int channel,
                                  bool autoDownload);
#endif

    /** Runs the Python script `script` with exactly this editor text on a
        background thread with a progress dialog. The selection is processed,
        or the whole file when nothing is selected; the result replaces that
        range in place (undoable). */
    /** onDone (optional) is called with the success flag when the script
        finishes - used by action replay to chain steps. */
    void runPythonScriptAsync (const juce::File& script, const juce::String& scriptText,
                               std::function<void(bool)> onDone = nullptr);

    void handleSplitterDrag (const juce::MouseEvent& e);      // waveform/spectral divider
    /** The divider dragged to `ratio` of the views' area (0 = top): sets the
        split, or hides / shows a view past the snap point (issue #89). */
    void applySplitterRatio (double ratio);
    double splitterRatio() const { return splitRatio; }
    /** Issue #173: which views are shown (both / waveform only / spectrogram
        only) and the divider's ratio, kept in the settings store
        ("view_layout", "view_split_ratio") and read back at startup.
        flush=false only updates the store in memory (while the divider is
        dragged; its release writes the file). */
    void saveViewLayout (bool flush = true);
    void restoreViewLayout();
    void handleTablesSepDrag (const juce::MouseEvent& e);     // dedicated tables track divider
    const char* panelIdFor (juce::Component*) const;          // stable id for a panel component
    struct LeftPanelEntry { const char* id; juce::String name; bool defaultTop; };
    std::vector<LeftPanelEntry> leftPanelEntries() const;     // canonical order, AI-conditional
    // Issue #261: the Window menu lists the panels by name; the indices into
    // the canonical list (the menu ids) in that order.
    static std::vector<size_t> panelMenuOrder (const std::vector<LeftPanelEntry>& entries);
    void syncSharedState();   // push app state into views + panels
    void updateAutoFftLabel();   // keep the "Auto (N)" FFT-size combo label in sync

    enum MenuIDs
    {
        FileNew = 999, FileOpen = 1000, FileClose, FileCloseAll, FileSave, FileSaveAs,
        FileExportSpectral, FileSnapshot, ExpAxes, ExpMarkers, ExpSelections, ExpDrawings, FileQuit,
        ExpFilenameHeader,   // after FileQuit: the existing ids keep their values
        FileReload,          // File > Reload File (issue #70)
        FileOpenSoundMap,    // File > Open Sound Map... (a phone's sound map in 3D)
        FileTransformToSession,   // File > Transform to Session (issue #296)
        FileSaveAsSession,        // File > Save as Session... (issue #301)
        SessionBundleFiles, SessionRelinkFiles, SessionMixdown,   // File > Session (issue #301)
        EditUndo = 2000, EditRedo, EditCut, EditCopy, EditPaste, EditDelete,
        EditTrimSelection,
        EditSelectAll, EditSnapToZeroCrossings, EditCopyToNewFile, EditPasteMix,
        EditPasteToNewChannels,
        // Selection > Move (V; drawings, session files - issues #41, #21), View > Show File Borders.
        SelectionMoveFiles = 2100, ViewShowFileBorders,
        ViewShowToolbar = 2110,   // View > Toolbar (issue #43)
        ViewHideTitleBar = 2111,  // View > Hide Title Bar (issue #52, Windows)
        ViewMarkerIndicators = 2112,      // View > Marker Indicators (issue #154)
        ViewTranscriptIndicators = 2113,  // View > Transcription Indicators (issue #154)
        ViewHideSelection = 2120,         // View > Hide Selection (issue #265)
        ViewZoomIn = 3000, ViewZoomOut, ViewZoomFit, ViewZoomToSelection, ViewZoomOutFull,
        ViewVerticalZoomIn,
        ViewVerticalZoomOut, ViewShowWaveform, ViewShowSpectral, ViewShowAllChannels,
        ViewShowLeftPanels,   // hide/show the whole left panel column
        ViewAxisOnRight,      // vertical axis on the right of both track views
        ViewRulerAtBottom,    // time ruler at the bottom of both track views
        ViewShowAmpGrid,      // horizontal amplitude grid lines in the waveform tracks
        ViewShowFreqGrid,     // horizontal frequency grid lines in the spectrogram tracks
        ViewShowThirdOctGrid, // 1/3 octave band borders + centre labels in the spectrogram
        ViewShowDedTrackGrid, // horizontal value grid lines in the dedicated tables track
        ViewColourMap,
        SelectionToolTimeRange = 3500, SelectionToolMarquee, SelectionToolLasso,
        SelectionToolPaintbrush, SelectionClear, SelectionBrushSmaller,
        SelectionBrushLarger, SelectionToolLine,   // Line: issue #179
        SelectionBrushInPercent,   // Selection > Size in Percentage (PR #203), persisted
        SelectionSmoothLine,       // Selection > Smooth Line (issue #226), persisted
        TransportPlay = 4000, TransportStop, TransportPause, TransportLoop,
        TransportPlaySpectralSel,
        TransportRecord,          // start/stop recording (plugin-based capture; Shift+F10)
        RecOptUnlimited = 4100,   // Recording Options submenu
        RecOptLoop,
        RecOptTimed,
        RecOptNewFile,            // Record into a New File (issue #237; off: into the open file)
        // Transport > Playback Device (issue #64): the default, a disabled
        // placeholder, then PlaybackDeviceBase + index of the output device.
        PlaybackDeviceDefault = 4300, PlaybackDeviceNone = 4301,
        PlaybackDeviceBase = 4310, PlaybackDeviceEnd = 4400,
        RecNoDeviceItem = 4200,   // disabled "(no devices)" / "(no recorder plugins found)" placeholders (ID 0 is reserved by PopupMenu)
        ToolsSilence = 5000, ToolsFadeIn, ToolsFadeOut, ToolsNormalize, ToolsChangeGain, ToolsReverse,
        ToolsInvert,           // Effects > Invert (spectral sel / time sel / whole file)
        ToolsTimeStretch,      // Effects > Time Stretch... (SoundTouch tempo change)
        ToolsCatTimeScale,     // Effects > Content Aware Time Scale... (STFT gap analysis)
        ToolsFilterEq,         // Effects > Filter EQ... (FFT curve equaliser)
        ToolsEnvelope,         // Effects > Envelope... (amplitude-over-time curve)
        ToolsResample,
        ToolsStemSeparate,   // AI stem separation via the audio.cpp CLI tool
        ToolsSuperResolve,   // AI super resolution (FlashSR / AudioSR) via the audio.cpp CLI tool
        ToolsSplitSpectralSelCfg,   // configure the split: input -> destination channels (Shift+F12)
        ToolsSplitSpectralSelExec,  // execute the configured split of the active spectral selection (F12)
        ToolsGenSilence,           // Effects > Generate Silence...
        ToolsGenNoise,             // Effects > Generate Noise...
        ToolsGenTone,              // Effects > Generate Tone...
        ToolsBlindSeparation = 5100,   // Effects > Blind Source Separation... (issue #68)
        ToolsReverberation = 5101,     // Effects > Reverberation Analysis...
        ToolsGenerateAi = 5102,        // Effects > Generate AI... (issue #131, audio.cpp CLI)
        ToolsGenerateSpeech = 5105,    // Effects > Generate Speech... (issue #238, audio.cpp CLI)
        ToolsDirectionality = 5103,    // Effects > Directionality Extractor... (issue #185, stereo only)
        ToolsCoherence = 5104,         // Effects > Coherence Extractor... (issue #236)
        ActionsRunSelected = 6800, // Actions > Run Selected Action (Ctrl+Shift+P)
        ActionsBatch = 6801,       // Actions > Batch...
#if defined(SC_ENABLE_AI) && SC_ENABLE_AI
        ToolsNoiseSuppress,   // AI noise suppression (built with -DSPECTRO_ENABLE_AI=ON)
#endif
        WindowPanelBase = 6500,   // Window menu: per-panel open/close toggles
        WindowAllowMultiple = 6700,   // Window menu: "Allow multiple instances" toggle
        WindowAllowControl = 6701,    // Window menu: "Allow AI control (localhost)" toggle
        WindowVideo = 6702,           // Window menu: open the Video panel / hide the picture
        WindowKeyboardShortcuts = 6703, // Window > Keyboard Shortcuts... (issue #189)
        HelpDiagLog = 6704,           // Help menu: "Diagnostic Log" toggle
        WindowWorkspaceBase = 6600,   // Window > Workspaces: switch to workspace i (up to 48)
        WindowWsReset = 6650,         // Window > Workspaces > Reset to Saved Layout
        WindowWsSaveChanges = 6651,   // ... > Save Changes to this Workspace
        WindowWsSaveAs = 6652,        // ... > Save as New Workspace...
        WindowWsRename = 6653,        // ... > Rename Workspace...
        WindowWsDelete = 6654,        // ... > Delete Workspace
        WindowMaximizeGroup = 6655,   // Window > Maximize Panel Group (backquote key)
        HelpAbout = 6000,
        HelpShowHelp = 6016,          // Help > Help: the Help panel (issue #238)
        HelpOpenDiagFolder = 6010,    // Help > Open Diagnostic Log Folder
        HelpCopyDiagSummary = 6011,   // Help > Copy Diagnostic Summary
        HelpSupportBundle = 6012,     // Help > Create Support Bundle...
        HelpCheckUpdates = 6013,      // Help > Check for Updates...
        HelpCheckUpdatesAtStartup = 6014, // ... submenu: also check at startup
        HelpShowTooltips = 6015,      // Help > Show Tooltips (issue #12)
        MetaEmbedded = 7500, MetaExternal, MetaSaveOnly,   // File > Metadata submenu
        ChannelBase = 8000,    // per-channel visibility toggles: ChannelBase + index
        RecentBase = 9000,     // File > Open Recent items: RecentBase + index
        // File > Loaded Files: the documents that are open in this session
        // (what the Files panel used to be). DocBase + index, then three items
        // for the active document.
        DocBase = 9100, DocEnd = 9140,
        DocClose = 9141, DocFolder = 9142, DocScaleForm = 9143,
        DocFavorite = 9144,   // Add as Favorite, the active document (issue #196)
        // The same actions from a document tab's header menu (right-click on
        // an Editor tab or its menu button): ids clear of the docking ids,
        // which are small integers (issue #109; Close, issue #117).
        PanelFolderId = 9200, PanelScaleId = 9201, PanelCloseId = 9202,
        PanelFavoriteId = 9203,   // Add as Favorite (issue #196)
        // File > Open Recent > Clear Recent Files. It was 9100, DocBase's
        // value: the Loaded Files branch took it, so the list never cleared (#188).
        ClearRecent = 9090,
        // File > Open Favorite (issue #196): Add Folder... and Add Open
        // Files... (issue #215) at its end, the "(No favorites)" placeholder,
        // then one id per item (files, groups, folders) from FavMenuBase,
        // mapped by favoriteRefForId.
        FavMenuAddFolder = 9091, FavMenuNone = 9092, FavMenuAddOpenFiles = 9093,
        FavMenuBase = 2000000, FavMenuEnd = 2200000,
        // Recording Device submenu: RecDeviceBase + pluginIndex*1000 + deviceIndex.
        // Kept above every other ID but Open Favorite's: with the old base (4500) the second
        // plugin's devices (5500+) fell outside the routed range and a third
        // plugin's first device (6500) was WindowPanelBase.
        RecDeviceBase = 10000,
        RecDeviceEnd  = RecDeviceBase + 1000 * 1000   // up to 1000 plugins x 1000 devices
    };

private:
    Application& app;
    // The Playback Device menu's names when it was last built: a pick maps its
    // index back to the same name even if a device was plugged in since.
    juce::StringArray playbackMenuNames_;
    // Issue #70: checks the open files on disk in the background.
    std::unique_ptr<sc::files::DiskWatcher> diskWatcher_;
    juce::Array<juce::File> diskWatchList_;
    void updateDiskWatchList();    // the documents' files, when they change
    void refreshDiskAlert();       // the footer, from the active document's state

    sc::ui::MenuPressTracker menuPresses_;   // issue #188
    std::vector<FavoriteRef> favoriteRefs_;  // issue #196: Open Favorite's items, id - FavMenuBase
    juce::String notice_;                    // showNotice
    juce::uint32 noticeUntil_ = 0;
    void addFavoriteNodes (juce::PopupMenu& menu, const sc::fav::Node& n);
    void showFileItemMenu (const juce::PopupMenu& m, std::function<void (int)> run);

    juce::MenuBarComponent menuBar;
    std::unique_ptr<WaveformView> waveformView;
    std::unique_ptr<SpectralView> spectralView;
    std::unique_ptr<ViewSplitter> splitter;   // draggable divider between the views
    double splitRatio = 0.55;                 // fraction of main area used by waveform
    juce::Rectangle<int> splitMainArea_;      // the views' area in the Editor panel (layoutEditor)
    int tablesSepAnchorY = 0;                 // strip top (Editor panel coords) for the drag handler
    double tablesSepRefH = 1.0;               // reference height for tablesTrackRatio
    bool showWaveformView = true, showSpectralView = true;  // View menu visibility
    ColourMap lastSyncedColourMap;            // to detect colour-map changes
    Settings lastSyncedSettings;              // baseline for the settings-save trigger
    double shiftAnchorTime = -1.0;           // Shift+arrow / Shift+Home / Shift+End selection anchor (-1 = inactive)
    bool timeStretchRemixes_ = false;        // the Time Stretch dialog's last mode, for the next time
    MusicRemixPanel::Choices musicRemixChoices_;
    int lastEffectId = 0;                    // last run classic effect (Ctrl+Shift+F repeat); 0 = none yet
    juce::String autoFftLabel_;              // cached "Auto (N)" combo label text
    bool iconApplied = false;                 // window icon set once HWND is available
    bool audioInitKickedOff = false;          // lazy device init started (timer-driven)
    bool timerSawPlaying_ = false;            // the last tick saw playback running (issue #251)
    sc::WorkProgressDialog* audioInitDialog = nullptr;   // open while waiting for init

    // Left-side panels
    std::unique_ptr<FFTAnalysisView> fftPanel;

    // Video window: created on first use, see syncVideoWindow(). The dock host
    // is the left-panel tab that holds the view while docked.
    std::unique_ptr<VideoWindow> videoWindow;
    std::unique_ptr<VideoDockHost> videoDockHost;
    double videoHoverTime = -1.0;      // time under the mouse, -1 = not over a view
    juce::File videoDismissedFor;      // closed by the user while showing this file
    std::shared_ptr<AudioEngine::SoloAudio> videoSoloCache;   // decoded solo track audio (reused across offset changes)
    juce::File videoSoloCacheFor;                          // which file it belongs to
    void ensureVideoWindow();          // creates + wires the window once
    /** Adds a video file as a new track of the active document (or opens it
        as a document when none is open). Used for drops on the video area. */
    void addVideoTrackFromFile (const juce::File& f);

    // Video track context-menu actions (ids from VideoTracksPanel).
    void handleVideoTrackMenu (int id, int idx);
    void showVideoAlignDialog (int idx);      // manual time offset
    void showVideoAdjustDialog (int idx);     // live contrast/brightness dialog
    void startVideoAutoSync (int idx);        // background NCC job -> sets the offset
    void copyVideoAudioToChannels (int idx);  // decode video audio into new channels
    void addVideoTrackFromPicker();           // File > ... picker, adds a track at 0
    void removeVideoTrack (int idx);
    void toggleVideoSolo (int idx);
    /** Recomputes the engine's solo playback from the active document's
        video tracks (decodes the soloed track's own audio). Called on doc
        switch and after any offset/solo change. */
    void refreshVideoSolo();
    std::unique_ptr<SpectralControlsPanel> controlsPanel;
    std::unique_ptr<MarkerListPanel> markersPanel;
    std::unique_ptr<MarkerFolderPanel> markersFolderPanel;   // folder-wide marker search (#93); closed by default, floats on demand
#if defined(SC_ENABLE_AI) && SC_ENABLE_AI
    std::unique_ptr<TranscriptionPanel> transcriptionPanel;   // Whisper segments (Phase 3)
#endif
    std::unique_ptr<SelectionPanel> selectionPanel;           // named selections + clone & multiply
    std::unique_ptr<DrawingPanel> drawingPanel;               // spectrogram drawings (bottom group)
    std::unique_ptr<FileInfoPanel> fileInfoPanel;             // WAV text metadata (issue #67); closed by default
    std::unique_ptr<SoundMapViewer> soundMapPanel_;           // a phone's sound map in 3D (issue #146); closed by default
    std::unique_ptr<ModelPanel> modelPanel;                   // sound model (issue #40); closed by default
    std::unique_ptr<MusicSheetPanel> musicPanel;              // music sheet (issue #225); closed by default
    std::unique_ptr<sc::help::HelpPanel> helpPanel_;          // Help > Help (issue #238); closed by default
    std::unique_ptr<sc::help::SubtitleOverlay> subtitles_;    // the tutorials' subtitles and pointer, on top
    bool tutorialOpensMenus_ = true;                          // tests: no real popup menus
    std::unique_ptr<ConfigurationPanel> configPanel_;         // Window > Configuration (issue #234); closed by default
    std::unique_ptr<IssuesPanel> issuesPanel_;                // Window > Issues (issue #258); closed by default
    std::unique_ptr<ReportPanel> reportPanel_;                // Window > Report (issue #311); closed by default
    void submitIssue (const juce::String& description, sc::issues::Severity severity);
    // The Music Sheet's dedicated track (issue #225) above the data views, with its separator.
    std::unique_ptr<MusicTrackView> musicTrack;
    std::unique_ptr<ViewSplitter> musicSep;
    int musicTrackH_ = -1;            // dragged height; -1 = the track's preferred one
    double musicSepAnchorY_ = 0.0;    // the track's top in Editor coordinates (the drag)
    /** True when the active file's sheet asks for its dedicated track. */
    bool musicTrackWanted() const;   // shown: chosen and the file has notes (issue #233)
    bool musicTrackChosen() const;   // View > Dedicated Track on, a file open
    std::unique_ptr<TablesPanel> tablesPanel;                 // imported CSV tables (top group)
    std::unique_ptr<HistoryPanel> historyPanel;
    std::unique_ptr<ActionsPanel> actionsPanel;              // recorded actions (top group)
    std::unique_ptr<PythonPanel> pythonPanel;                 // user Python scripts (top group)

    // Effects > Stem Separation window (at most one open at a time).
    std::unique_ptr<StemSeparationWindow> stemWin_;
    std::unique_ptr<BlindSeparationWindow> bssWin_;   // Effects > Blind Source Separation (issue #68)
    std::unique_ptr<DirectionalityWindow> dirWin_;    // Effects > Directionality Extractor (issue #185)
    std::unique_ptr<CoherenceWindow> cohWin_;         // Effects > Coherence Extractor (issue #236)
    std::unique_ptr<ScaleFormPanel> scalePanel_;   // Window > Scale, the Scale... menu items (issue #307)
    std::unique_ptr<sc::panctl::PanControlView> panCtlPanel_;   // Window > Stereo Pan Control (issues #247, #285)
    std::unique_ptr<ReverbWindow> reverbWin_;         // Effects > Reverberation Analysis

    // Effects > Super Resolution window (at most one open at a time).
    std::unique_ptr<SuperResolutionWindow> superResWin_;
    std::unique_ptr<GenerateAudioWindow> generateWin_;
    std::unique_ptr<GenerateAudioWindow> speechWin_;   // Effects > Generate Speech (issue #238)


    // Zoom/pan scrollbars: time bar at the bottom, one vertical
    // scrollbar per view on its right edge.
    std::unique_ptr<TimeScrollBar> timeBar;
    std::unique_ptr<ValueScrollBar> waveVScroll, specVScroll;
    // Sessions (issue #21): one bar for the whole stack of channel rows, shown
    // while the active document is a session. Its thumb is the window of
    // channels shown; an edge drag shows more or fewer of them (taller rows).
    std::unique_ptr<ValueScrollBar> sessionVScroll;
    bool sessionBarWanted() const;
public:
    ValueScrollBar* sessionScrollBar() const noexcept { return sessionVScroll.get(); }   // tests
    /** The wheel over the session bar (issue #48), like dragging its bottom
        edge: `steps` > 0 shows that many rows fewer (taller), < 0 more. The
        top row stays while it can. */
    void zoomSessionRows (int steps);
    float sessionWheelAccum_ = 0.0f;
private:

    // Dedicated tables track (Tables panel mode 2): a strip above the data
    // views with its own separator + vertical scrollbar.
    std::unique_ptr<TablesTrackView> tablesTrack;
    std::unique_ptr<ViewSplitter> tablesSep;
    std::unique_ptr<ValueScrollBar> tablesVScroll;
    double tablesTrackRatio = 0.18;   // fraction of the main area height

    // Status bar at the very bottom: mouse probe + selection/playhead times.
    std::unique_ptr<StatusBar> statusBar;
    bool resolvingUnsaved_ = false;   // issue #105: a save-then-close is under way

    // Single app-wide tooltip window (JUCE shows tooltips for any component
    // implementing juce::TooltipClient once this exists).
    std::unique_ptr<juce::TooltipWindow> tooltipWindow;   // null while Help > Show Tooltips is off
    void applyTooltipsSetting();   // tooltipWindow <- app.settings.showTooltips

    int controlClients_ = 0;                  // AI control clients connected (status bar)

    // ---- Docking workspace -------------------------------------------------
    // Declared last: destroyed first, while the panel contents they show
    // (owned above) still exist.
    void layoutEditor();                      // place the views inside the Editor panel
    void handlePanelOpenChanged (const juce::String& id, bool open);
    void repaintTracks();                     // waveform, spectrogram and Tables track
    void applyDockLayout (const juce::var& layout);
    juce::var legacyLeftLayout() const;       // arrangement saved by the old two-group column
    std::vector<sc::dock::Workspaces::Entry> builtInWorkspaces() const;
    void buildWorkspaceMenu (juce::PopupMenu& m, const juce::String& clickedId);
    void handleWorkspaceCommand (int menuId, const juce::String& clickedId = {});
    void activeWindowStatusChanged() override;   // floating panel windows stay above this one

    sc::dock::Workspaces workspaces_;
    std::unique_ptr<juce::Component> editorPanel_;          // waveform + spectrogram + scrollbars
    // One Editor tab per open document, titled with its file name. The
    // permanent "editor" panel holds one document ("Editor" when none is
    // open); every other document gets an "editor-<FileDoc::id>" panel in the
    // same group. They all share editorPanel_ (the views), which moves into
    // the active document's tab. Declared before dock_: destroyed after it.
    std::map<juce::String, std::unique_ptr<juce::Component>> editorSlots_;   // panel id -> tab content
    std::map<int, juce::String> editorTabOfDoc_;                             // FileDoc::id -> panel id
    void syncEditorTabs();             // tabs <- open documents; views -> the active one's tab
    void snapshotEditorIntoItsTab();   // the active document's tab keeps a picture of the views
    void refreshEditorTabTitles();     // tab titles <- file names (cheap: after Save As...)
    void activateDocById (int docId);  // a document's tab was clicked
    std::unique_ptr<sc::dock::WorkspaceBar> workspaceBar_;  // right of the menu bar
    std::unique_ptr<sc::toolbar::Toolbar> toolbar_;           // left of the workspace bar (issue #43)
    bool toolbarVisible_ = true;
    // Issue #65: where the toolbar sits; the background of its own row or
    // column; the hint a grip drag shows; the menu row (workspace bar left
    // out) and the area between the menus and the status bar, as last laid
    // out: where the drop zones are.
    sc::toolbar::Placement toolbarPlacement_;
    std::unique_ptr<juce::Component> toolbarStrip_, toolbarDropHint_;
    std::optional<sc::toolbar::Placement> toolbarDragTarget_;
    juce::Rectangle<int> toolbarMenuRow_, toolbarContentArea_;
    /** Lays the toolbar and the calculator out for `p`: their bounds, and
        the strip of its own a row or column takes out of `content`. */
    struct ToolbarLayout { juce::Rectangle<int> bar, calc, strip; };
    ToolbarLayout toolbarLayoutFor (sc::toolbar::Placement p, juce::Rectangle<int> content) const;
    void layoutToolbar (juce::Rectangle<int>& content);
    std::unique_ptr<sc::toolbar::Calculator> calculator_;   // right of the toolbar (issue #50)
    void saveToolbarHidden();                 // "toolbar_hidden": the hidden buttons, "calculator" included
    bool titleBarHidden_ = false;             // View > Hide Title Bar (issue #52)
    void updateExtendedFrame();               // issue #66: see extendedFrameFor
    void* extendedFrameHwnd_ = nullptr;       // the window and state last applied
    bool extendedFrameMaximised_ = false;
    static constexpr int kCaptionButtonW = 46;   // the window buttons of the merged row
    class CaptionPart;                        // the icon and the window buttons of the merged row
    std::unique_ptr<CaptionPart> captionIcon_, captionMin_, captionMax_, captionClose_;
    juce::Rectangle<int> menuRowBounds_;      // the menu bar row, window coordinates
    int menuNamesRight_ = 0;                  // x where the menu names end
    // The document and rate refreshAfterEdit last saw: an undo or redo of a
    // Resample (issue #127) changes the rate, which the FFT panel and the
    // title follow.
    int rateSeenDoc_ = -1;
    double rateSeen_ = 0.0;
    sc::keys::Bindings keyBindings_;          // issue #189: the user's own shortcuts
    /** Shows the user's keys at the right of their menu items (#189). */
    void showUserKeysIn (juce::PopupMenu& m, const juce::String& path) const;
    bool sendingCustomKeys_ = false;          // a custom shortcut sends its keys: no custom dispatch
    juce::uint32 toolbarRefreshedAt_ = 0;     // the timer refreshes the toolbar a few times a second
    void refreshToolbar();
    std::unique_ptr<sc::dock::DockManager> dock_;
    // Set first thing in the destructor. Destroying a top-level window
    // (floating panel, tool window) makes Windows activate this one while
    // its members are already gone, and MSVC's unique_ptr keeps the stale
    // pointer after destruction: activeWindowStatusChanged must not use dock_.
    bool tearingDown_ = false;
    bool dockLayoutDirty_ = false;            // save pending (debounced in the timer)
    juce::uint32 dockLayoutDirtyAt_ = 0;
    bool dockLoading_ = false;                // applying a layout: no persistence / video side effects
    bool videoHideQuietly_ = false;           // Window > Video hides the picture: closing its tab must not pop its own window
    bool floatersHiddenForMinimise_ = false;  // floating panel windows hidden with this one
    juce::String workspaceMenuTarget_;        // workspace right-clicked in the bar


    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
};
