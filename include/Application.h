#pragma once
// SpectroCraft - Application state (owns documents, views, markers, undo)
#include <JuceHeader.h>
#include "ContentAwareTimeScale.h"
#include "MusicRemix.h"
#include "Settings.h"
#include "AudioEngine.h"
#include "SpectralEngine.h"
#include "MarkerManager.h"
#include "MergeFiles.h"
#include "UndoManager.h"
#include "FileDoc.h"
#include "StemSeparation.h"
#include "SignalGenerator.h"
#include "Actions.h"
#include "TrackIndicators.h"   // sc::ind::StoredRange (storedCurveRanges)
#include "Favorites.h"         // File > Open Favorite (issue #196)
#include "HarmonicSelect.h"    // Select Harmonics (issue #219)
#include "PitchCorrect.h"      // the Music Sheet's Autotune (the #227 review)
#include "RecordTake.h"        // recording into the open file (issue #237)
#include "PanControl.h"        // Effects > Stereo Pan Control (issue #247)
#include <vector>
#include <memory>
#include <functional>
#include <optional>
#include <atomic>
#include <mutex>
#include <thread>
#include <condition_variable>

namespace sc::control { class ControlState; }   // AI control (include/control/ControlState.h)

// Result of a batch folder transcription run (see Application::batchTranscribeFolder).
struct BatchTranscribeSummary
{
    int total = 0;      // WAV files found in the folder tree
    int done = 0;       // transcribed + SCTT chunk written
    int skipped = 0;    // already had an SCTT chunk (skipExisting mode)
    int failed = 0;     // load/inference/write problems
    std::vector<std::string> failures;   // "<file name>: <error>", in run order
};

class Application : public juce::Timer
{
public:
    // recentStorePath: optional override for the persisted recent-files store
    // (unit tests point it at a temp file; empty = default app-data location).
    explicit Application (const juce::File& recentStorePath = {});
    ~Application();

    // When on, Applications created without an explicit store use a fresh
    // per-run temp store instead of the user's real settings file. Always on
    // in SpectroCraftTests; SpectroCraft --run-unit-tests turns it on too, so
    // both executables run the suite against the same isolated settings.
    static void useIsolatedSettingsStore (bool on);
    /** The per-process temp settings store used when isolation is on. */
    static juce::File isolatedSettingsStoreFile();
    /** Deletes the isolated store (no-op when isolation is off): the next
        Application starts from default settings. */
    static void resetIsolatedSettingsStore();

    // All loaded files. The active document is what the views and panels show.
    std::vector<std::unique_ptr<FileDoc>> docs;
    int activeDocIndex = -1;

    // Fallback objects used while no file is loaded. Every code path guards on
    // isFileLoaded(), so these are never actually edited or played.
    AudioEngine emptyEngine;
    MarkerManager emptyMarkers;
    ::UndoManager emptyUndo;
    ScaleCalibration emptyScale;        // uncalibrated fallback (no file loaded)

    SpectralEngine spectralEngine;   // shared across files (cache cleared on switch)

    // Real-time output: a player callback streaming from the active engine,
    // attached to an AudioDeviceManager. Declared after all engines so it is
    // destroyed before them, and in this order so the manager stops the device
    // before the player is destroyed.
    juce::AudioSourcePlayer sourcePlayer;
    std::unique_ptr<juce::AudioDeviceManager> audioDevice;

    Settings settings;
    /** The spectrogram's colour map for the active file (what the engine,
        the views and the legend use). It follows the user's choices below:
        set by chooseColourMap, by activate() and, when the active file's
        channel count changes, by syncColourMapToFile. */
    ColourMap colourMap = ColourMap::Classic;

    /** Issue #293: the remembered colour map choices, saved between sessions
        (settings keys `colour_map` / `colour_map_stereo`, by name).
        colourMapForAll is the map of every file (never a Stereo Pan map);
        stereoPanMap, when set, the Stereo Pan map stereo files take instead. */
    ColourMap colourMapForAll = ColourMap::Classic;
    std::optional<ColourMap> stereoPanMap;
    /** The map a file of `numChannels` channels is drawn with (0: no file). */
    ColourMap colourMapFor (int numChannels) const
    {
        return numChannels == 2 && stereoPanMap ? *stereoPanMap : colourMapForAll;
    }
    /** The user picked `m` in Spectral Controls > Color Map. A Stereo Pan map
        becomes the stereo files' map; any other map (Coherence included) the
        map of the files of every other channel count, and of the stereo ones
        too when it was picked on a stereo file. Saves the choice. */
    void chooseColourMap (ColourMap m);
    /** Spectral Controls > Reset: Classic for every file, no Stereo Pan. */
    void resetColourMapChoice();
    /** Sets colourMap for the active file when its channel count went over
        or under 2 since the last call (an edit, the last file closed). */
    void syncColourMapToFile();

    // Descriptions remembered between open/close cycles of the Stem Separation
    // window (see StemSeparationWindow::rememberDescs()). Anchors are absolute
    // document times; they are dropped on restore when they no longer fit the
    // current file's duration.
    std::vector<StemDescEntry> stemSepSavedDescs;

    // Spectral selection tools (Selection menu). The tool + brush size are app-
    // level (persist across document switches); the shapes themselves live in
    // FileDoc::spectralSel. playSpectralSel is auto-cleared when the active
    // spectral selection disappears.
    SpectralSelMode selMode = SpectralSelMode::TimeRange;
    // Paintbrush size as a percentage of the cursor's own frequency, on a
    // fixed doubling ladder (1/2/4/8/16/32 %). The radius at a stroke point is
    // pct * that point's frequency, so fine work stays possible at low
    // frequencies where an absolute Hz width was blocky.
    static constexpr double brushPctLadder [] = { 0.01, 0.02, 0.04, 0.08, 0.16, 0.32 };
    int brushSizeIndex = 2;   // default: 4 %

    double brushRadiusPct () const { return brushPctLadder [(size_t) brushSizeIndex]; }
    int brushPctValue () const { return (int) std::lround (brushRadiusPct () * 100.0); }
    void setBrushPct (double pct);   // snaps to the nearest ladder step

    // PR #203: with Selection > Size in Percentage off (the default,
    // settings.brushSizeInPercent), the brush and the Line bars have a fixed
    // half-height in Hz, on its own 1-2-5 ladder; [ / ] step the ladder of
    // the mode in use. Both sizes are kept, so switching back finds each one.
    static constexpr double brushHzLadder [] = { 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000 };
    int brushHzIndex = 3;   // default: 50 Hz

    bool brushSizeInPercent () const { return settings.brushSizeInPercent; }
    int brushHzValue () const { return (int) brushHzLadder [(size_t) brushHzIndex]; }
    void setBrushHz (double hz);   // snaps to the nearest ladder step
    /** The half-height in Hz the brush uses now: 0 in percentage mode (the
        brush is then brushRadiusPct() of the frequency). */
    double brushRadiusHz () const { return brushSizeInPercent () ? 0.0 : (double) brushHzValue (); }
    /** The brush size as the menus and the footer show it: "4%" or "50 Hz". */
    juce::String brushSizeText () const;
    /** Issue #226 (Selection > Smooth Line, settings.smoothLine, on for a new
        user): the Line tool's new lines are smooth curves through their
        points. */
    bool smoothLine () const { return settings.smoothLine; }
    /** Turns Smooth Line on or off (saved with the settings by the caller)
        and makes the active file's lines in the spectral selection follow,
        so the change shows at once. */
    void setSmoothLine (bool on);
    bool playSpectralSel = false;
    bool playToSelectionEnd_ = true;   // the last play() was a selection playback (issue #251)

    // Clone & Multiply interactive picking (Selection panel): the first click
    // sets the reference frequency, every following click adds clones at
    // (clicked freq / ref freq). App-level like selMode.
    bool clonePicking = false;
    bool haveClonePickRef = false;
    double clonePickRefF = 0.0;
    std::vector<std::pair<double, double>> clonePickPts;   // all picked points incl. the reference
    // Parallel to clonePickPts: the index in the doc's spectral selection where
    // each point's appended clone block starts (-1 when it added no shapes,
    // i.e. the reference point). Lets a re-click remove a point AND its clones.
    std::vector<int> clonePickShapeStarts;
    SpectralSelection clonePickBase;   // snapshot of the selection when picking started

    // Move/Scale selection gesture (spectral view right-click menu): the first
    // click sets a reference point, mouse movement previews the transform live,
    // the second click applies it and Esc/right-click cancels.
    enum class AxisLock { None, X, Y };   // SHIFT locks to one screen axis
    bool selGesturing = false;
    bool selGestScale = false;            // true = Scale gesture, false = Move
    bool haveSelGestRef = false;
    double selGestRefT = 0.0, selGestRefF = 0.0;
    SpectralSelection selGestBase;        // snapshot of the selection at start
    double selGestT0 = 0.0;               // Scale: the selection's start (fixed time, issue #159)

    // Current UI state - mirrors the active document (kept in sync on switch
    // and through setSelection()/setPlayhead()/toggleChannelVisible()).
    juce::Range<double> selection{ 0, 0 };
    // Visible row index where a drag-selection started (-1 = all rows): both
    // views clip their time-selection rectangle to that channel so dragging a
    // selection from one channel over another does not paint over the others.
    int selectionRow { -1 };
    double viewStart = 0, viewEnd = 10;   // canonical time window (follows the waveform view)

    // ---- Recording (plugin-based capture, see include/RecorderPlugin.h) ----
    struct RecordingState
    {
        bool active = false;
        juce::String pluginId, deviceId;   // selected device (persisted)
        int channels = 2;                  // output channel count of the recording doc
        int srcChannels = 0;               // source channels delivered by the plugin (0 = same as channels)
        int channelMode = 0;               // 0 = all source channels; k>=1 = only source channel k
        double rate = 48000.0;
        int bitDepth = 32;                 // negotiated at start
        int64_t framesRecorded = 0;
        bool followEnd = true;             // view follows the recording edge

        // Transport > Recording Options (persisted between sessions).
        enum class Mode { Unlimited, Loop, Timed };
        Mode mode = Mode::Unlimited;
        double durationSecs = 0.0;         // configured length for Loop/Timed (>0)
        int64_t loopCapFrames = 0;         // set at start: max doc length in frames (Loop)
        int64_t timedTargetFrames = 0;     // set at start: auto-stop after this many frames
        // Session start on the monotonic counter (getMillisecondCounterHiRes): the
        // computer's time of day can be set during a take (time synchronisation).
        double startedMs = 0.0;

        // Issue #237: a take goes into the open file, from the playhead, in
        // the file's channels and rate (Record into a New File: the old way).
        bool newFile = false;              // Recording Options > Record into a New File (persisted)
        bool intoFile = false;             // this session writes into an open document
        int64_t startFrame = 0;            // where the take starts in the document (frames)
        int64_t origLength = 0;            // the document's length when the take started
        double deviceRate = 0.0;           // what the device delivers (resampled to the file's rate)

        // Issue #299: how the take went (the diagnostic log's record.end).
        int64_t lostFrames = 0;            // device frames the plugin dropped (nobody read them in time)
        int64_t maxWaiting = 0;            // most device frames found waiting by a tick
    };
    RecordingState recording;

    /** Issue #299: while recording, drawing must not hold the take up. True on
        the ticks where the views keep the picture they have (RefreshPacer):
        what repaints on its own (the spectrogram, the analysis panels) then
        leaves the new audio for a later tick. Never true when not recording. */
    bool recordingViewsHeld() const { return recording.active && recViewsHeld_; }
    /** Tests: the clock of the recording ticks, in ms (empty: the real one). */
    std::function<double()> recordingClockForTests;

    /** Pulls up to `cap` frames of audio from the active plugin into the
        recording document, honouring a single-channel selection. Returns
        false when nothing was appended (ring empty or audio thread busy). */
    bool pullRecFrames (FileDoc* d, long long cap);

    /** Sets the recording mode (Transport > Recording Options). secs is only
        used for Loop/Timed and must be > 0 to take effect. Persisted. */
    void setRecordingMode (RecordingState::Mode m, double secs = 0.0);

    /** "10s" / "1:30" style menu label for a duration in seconds. */
    static juce::String formatRecDurationSecs (double secs);

    /** Starts capturing from the selected recorder plugin/device (Transport >
        Recording Device). Issue #237: into the active file, from the
        playhead, in its channels and rate (a take past the end lengthens it;
        stopping records one undo step); into a fresh in-memory document when
        no file is open or with Recording Options > Record into a New File. */
    bool startRecording (std::string* errOut);
    void stopRecording();
    FileDoc* recDoc() const { return recDoc_; }

    /** Follow-end state machine: when the window's right edge sits at the end
        of the data it slides to newDur keeping its width; otherwise the
        window is left exactly where the user put it. prevDur: the end of the
        data at the last step (negative: unknown); a window that was there is
        at the end however much came in since (issue #299). Pure function so
        tests can drive it directly. */
    static void stepRecordingWindow (double& t0, double& t1, bool& followEnd,
                                     double newDur, double prevDur = -1.0);
    static constexpr double kRecFollowMinWidthSecs = 5.0;

    void timerCallback() override;

    // Audio clipboard: app-level so content copied from one document can be
    // pasted into another (e.g. a freshly created "New File"). With a spectral
    // selection active at copy time, only the selected (t,f) content is stored.
    std::unique_ptr<juce::AudioBuffer<float>> clipboard;
    bool canPaste() const { return clipboard != nullptr && clipboard->getNumSamples() > 0; }
    void clearClipboard() { clipboard.reset(); }

    // UI cursor position in seconds (independent of transport: stays where you
    // clicked it; tracks playback while playing).
    double playhead = 0.0;

    // ---- Axis scale modes (the Scale form; per-file, see sc::axes) ----
    /** The document's axis entries: the source of truth of the Scale form.
        applyEntries() keeps the fields below in step with the primary entry of
        each kind, so the views keep reading the state they always used. */
    sc::axes::List axisEntries;
    TimeAxisMode timeAxisMode = TimeAxisMode::Time;
    double timeOffsetSecs = 0.0;   // displayed(t) = (t + offset) * scale
    double timeScaleFactor = 1.0;  // extra multiplier of the time axis
    int waveVScaleMode = 0;        // waveform vertical axis: 0=Wav Units, 1=dB, 2=Normalized
    int specFreqScaleMode = 0;     // spectrogram frequency axis: 0=Hz, 1=Custom
    double specFreqFactor = 1.0;   // displayed(f) = f * factor (Custom mode)
    int specFreqUnits = 0;         // 0=Hz, 1=% of Nyquist, 2=bare numbers

    // Alternative scale overlays (spectrogram right-click "Alternative Scale").
    // Any number of reference points per axis; each is a linear rescale
    // anchored at zero: the main-axis value at the clicked point defines the
    // unit, so alt(x) = x * (altValue / refMain).
    struct AltScaleRef
    {
        juce::String name;      // "Alt 1", ... - user-editable in the edit dialog
        bool enabled = true;    // shown in the cursor readout when true
        double refMain = 0.0;   // main-axis value at the reference point (s or Hz)
        double altValue = 0.0;  // alternative-axis value at that point
    };
    std::vector<AltScaleRef> altTimeRefs, altFreqRefs;

    /** Alternative-axis value of a reference for a main-axis value x.
        Returns NaN when the reference is unusable (zero anchor). */
    static double altScaleValue (const AltScaleRef& r, double x)
    {
        return std::abs (r.refMain) > 1e-9 ? x * r.altValue / r.refMain : std::nan ("");
    }

    /** Next free "Alt N" name for a reference list. */
    static juce::String nextAltName (const std::vector<AltScaleRef>& list)
    {
        int maxN = 0;
        for (const auto& r : list)
        {
            const auto t = r.name.trim();
            if (t.startsWithIgnoreCase ("Alt ") && t.length() > 4)
            {
                bool allDigits = true;
                for (int i = 4; i < t.length(); ++i)
                    if (t[i] < L'0' || t[i] > L'9') { allDigits = false; break; }
                if (allDigits) maxN = std::max (maxN, t.substring (4).getIntValue());
            }
        }
        return "Alt " + juce::String (maxN + 1);
    }

    // Armed reference-click flow: which calibration is waiting for a plot
    // click (the spectral view draws the circle once the point is placed).
    /* Which scale calibration a placed reference point belongs to. The two
       Axis* targets come from the Scale form's crosshair buttons: the value
       typed at the placed point becomes that axis entry's scale. */
    enum class RefClickTarget : int
    { None = 0, SpecFreqCustom, AltTime, AltFreq, WaveAmplitude, AxisFrequency };
    RefClickTarget refClickTarget = RefClickTarget::None;
    bool haveRefClickPt = false;
    double refClickT = 0.0, refClickF = 0.0;

    /** Displayed time value for the active time-axis mode:
        Time -> seconds, TimeOffset -> seconds + offset, Sample -> sample count.
        Every mode carries the entry's offset and scale. */
    double timeToDisplay (double t)
    {
        double v = t + timeOffsetSecs;
        switch (timeAxisMode)
        {
            case TimeAxisMode::Sample:
                return v * std::max (1.0, audioEngine().sampleRate());
            default:
                return v * (timeScaleFactor != 0.0 ? timeScaleFactor : 1.0);
        }
    }
    /** Inverse of timeToDisplay(): displayed value -> real seconds. */
    double displayToTime (double v)
    {
        double u = v;
        switch (timeAxisMode)
        {
            case TimeAxisMode::Sample:
                u = v / std::max (1.0, audioEngine().sampleRate());
                break;
            default:
                u = v / (timeScaleFactor != 0.0 ? timeScaleFactor : 1.0);
                break;
        }
        return u - timeOffsetSecs;
    }

    std::vector<int> visibleChannels;   // sorted list of visible channel indices (any subset)

    FileDoc* doc() const;               // active document, or nullptr
    AudioEngine& audioEngine();         // engine of the active doc (or empty fallback)
    MarkerManager& markers();           // markers of the active doc (or empty fallback)
    ::UndoManager& undo();              // edit history of the active doc (or empty fallback)
    const ScaleCalibration& scale() const;   // calibration of the active doc
    bool isDocLoaded (const FileDoc* d) const;

    int numDocs() const { return (int) docs.size(); }

    /** Creates a new empty in-memory document (no file path until Save As)
        with the given channel count and sample rate, and activates it.
        Returns false for invalid parameters. */
    bool newFile (int numChans, double sampleRate);

    /** "Copy to New File": copies the current time selection (or the whole
        file when nothing is selected) into a brand-new document that has
        exactly as many channels as are currently visible. With a spectral
        selection active only the selected (t,f) content is copied. The new
        document becomes active. */
    bool copyToNewFile (std::string* errOut = nullptr);

    /** Merges several files into one document (Shift + drag & drop). Every
        involved file is resampled to the highest sample rate among them.
        Both do heavy I/O and CPU work - call from a worker thread with a
        progress dialog, like loadFileAsync / runResampleAsync. On failure
        errOut receives the reason (empty when cancelled).

        mergeFilesIntoActiveDoc: merges into the currently active document.
          Sequence mode appends each file after the existing content; parallel
          mode adds every file's channels after the existing ones, zero-padded
          to the longest duration. Markers from all sources are preserved
          (shifted in sequence mode) and a region marker named after the
          original file is added around each dropped file in sequence mode.
          A sequence merge that does not change the sample rate is undoable;
          parallel merges and any merge that changes the rate replace the whole
          file and are NOT undoable (like Resample).

        "Open in ... in a new file" merges are done by the caller running
        sc::mergeFilesToResult() on a worker thread and then calling
        createDocFromMerged() on the message thread.

        createDocFromMerged: creates a brand-new document from an already-
        computed merge result (message thread only) and activates it. */
    bool mergeFilesIntoActiveDoc (const std::vector<juce::File>& files, sc::MergeMode mode,
                                  std::function<void(float)> onProgress = nullptr,
                                  const std::atomic<bool>* cancel = nullptr,
                                  std::string* errOut = nullptr);
    // suggestedName (optional) names the new document instead of the usual
    // "Untitled N"; collisions get a numeric suffix appended.
    bool createDocFromMerged (sc::MergeResult& r, std::string* errOut = nullptr,
                              const juce::String& suggestedName = {});

    /** Message-thread only. Applies a stem-separation result to the active document according to outputMode:
        1 = create a new document from it (the historical behaviour),
        2 = replace the current file's content with it (one undoable step; markers inside the extracted range keep their relative position, everything else is dropped with the old timeline),
        3 = append its tracks after the existing channels (one undoable step). */
    bool applyStemSeparationResult (sc::MergeResult& r, int outputMode, double extStartSecs,
                                    const juce::String& suggestedName, std::string* errOut,
                                    const juce::String& undoLabel = "Stem separation");

    /** Effects > Stereo Pan Control (issue #247): the range it looks at and
        moves - the time selection (a spectral selection's time span), or the
        whole file without one. */
    sc::panctl::Range panControlRange() const;
    /** Moves the active stereo file's sound over panControlRange() to the
        keyframes' places (sc::panctl::process; only the spectral selection's
        cells when there is one): one undo step "Stereo Pan Control". */
    bool applyStereoPanControl (const std::vector<sc::panctl::Keyframe>& keys, int fftSize, std::string* errOut);
    /** The Stereo Pan Control model's microphones: Settings::micSpacingCm apart (PR #290). */
    sc::panctl::Geometry panControlGeometry() const;

    /** Message-thread only. Applies a super-resolution result to the active
        document according to outputMode: 1 = create a new document from it,
        2 = replace the current file's content with it (one undoable step;
        the document takes on the result's sample rate and channel count -
        both SR families emit mono 48 kHz - and markers inside the extracted
        range keep their relative position), 3 = append its track after the
        existing channels over the extracted range (one undoable step; the
        caller must have resampled it to the document's rate first). */
    bool applySuperResolutionResult (sc::MergeResult& r, int outputMode, double extStartSecs,
                                     const juce::String& suggestedName, std::string* errOut);

    /** Message-thread only. Puts audio made by Effects > Generate AI (issue
        #131) where outputMode says: 1 = a new document (also when no file is
        open), 2 = inserted into the active document at the selection start
        (or the playhead), 3 = mixed into it there (a tail past the end
        extends the file). For 2 and 3 the audio is first brought to the
        document's rate and channel count (mono goes to every channel, a
        document of one channel gets the average, more channels than the
        result repeat its channels in turn); one undoable step named "Generate
        AI". The clipboard is left as it was. */
    bool applyGeneratedAudio (sc::MergeResult& r, int outputMode, const juce::String& suggestedName,
                              std::string* errOut);

    bool openFile (const juce::File& file);

    /** For a freshly loaded doc that carried no stored display state, copy
        the current session's Frequency Analysis + axis-calibration settings
        into it so activating the doc does not reset the user's view. */
    void inheritSessionMeta (FileDoc& d);

    /** Loads a file on a background thread (for large files). onProgress is
        called from the worker thread with 0..1; onDone runs on the message
        thread once the load finished (ok = success, doc activated).
        If cancel points at an atomic set to true, loading stops at a
        checkpoint and onDone(false) fires. */
    void loadFileAsync (const juce::File& file,
                        std::function<void(float)> onProgress,
                        std::function<void(bool)> onDone,
                        const std::atomic<bool>* cancel = nullptr);

    // Recently opened files, most recent first. Updated on every successful
    // openFile() and persisted across sessions in a PropertiesFile.
    static constexpr int kMaxRecentFiles = 10;
    std::vector<juce::File> recentFiles;
    std::unique_ptr<juce::PropertiesFile> recentStore;   // no default ctor, so heap-held
    void addRecentFile (const juce::File& file);   // move to front, dedupe, cap at 10
    /** File > Open Favorite (issue #196): files and folders kept at hand, in
        groups. Saved in the same store (key "favorites") by saveFavorites();
        MainWindow lists the folders' files at start. */
    sc::fav::Favorites favorites;
    void saveFavorites();
    // Persist the session settings (spectral log/linear + FFT size,
    // frequency-analysis axis mode + FFT size, zero-crossing snap) into the
    // same PropertiesFile as the recent-files list.
    void saveSettings();

    /** Recorded actions (Photoshop-style record/replay). Persisted in the
        recent-files store under the key "actions_json" so they survive a
        restart. */
    sc::ActionStore actions;

    /** Action-recorder state: while active, every recorded operation that is
        executed appends its step to actions[actionIndex]. */
    struct ActionRecorder { bool active = false; int actionIndex = -1; };
    ActionRecorder actionRec;

    /** Appends one step when recording is active (no-op otherwise). The step
        is persisted immediately. */
    void recordActionStep (const juce::String& type, const juce::var& params = {});

    /** Persists the action store to disk. */
    void saveActions();

    /** AI control state of this application: session journal, jobs, UI
        bridge (created on first use, stopped first by the destructor). */
    sc::control::ControlState& control();

    /** Saves document d to `file` (message thread, blocking): the audio plus
        its managed metadata (embedded chunks, or the .meta.json sidecar in
        external mode, consolidating the legacy sidecars). saveAs = true also
        moves the document's path/name to `file` and adds it to Open Recent.
        Non-WAV targets switch embedded metadata to external, as File > Save
        As does. Returns false with errOut set on failure; *metaWrittenOut
        (optional) tells whether the metadata reached the disk.
        beginSave / completeSave are the two message-thread halves around
        the engine's save, for callers that run the audio write on a worker. */
    bool saveDocument (FileDoc& d, const juce::File& file, bool saveAs,
                       std::string* errOut = nullptr, bool* metaWrittenOut = nullptr);
    /** The message of a save that failed: a FLAC's limits when they are the
        cause (issue #304), the folder / lock / disk otherwise. */
    static juce::String saveFailureText (const FileDoc& d, const juce::File& file);
    uint64_t beginSave (FileDoc& d, const juce::File& file);
    // A "<name>.json" target (issue #301) goes through the same calls:
    // beginSave writes the WAV files whose audio changed and makes the
    // document a session, the engine's save writes the session file.
    bool completeSave (FileDoc& d, const juce::File& file, bool saveAs, uint64_t metaSnapshot);

    // ---- Sessions (issue #21, experimental) --------------------------------
    // Other WAV files placed on a document's timeline, one after the other or
    // in parallel lanes; see include/Session.h for the model. Every change is
    // one undoable step (audio + layout together).

    /** Adds `files` to the active document's session in track `lane`, the
        first at `offset` samples and each next one right after the previous
        (a file that does not fit there takes the first free place after it).
        An empty track takes the first file's channel count; the files must
        have the track's channel count and the document's sample rate. One
        undoable step. This is what dropping files on the tracks does. */
    bool addSessionFilesAt (const std::vector<juce::File>& files, int lane, int64_t offset,
                            std::string* errOut = nullptr);
    /** addSessionFilesAt for one file: right after the last file of the main
        track (parallel = false) or in a new track at 0 (parallel = true). */
    bool addSessionFile (const juce::File& file, bool parallel, std::string* errOut = nullptr);
    /** Right-click > Add Track: a new empty track at the bottom with
        `channels` channels (it takes the first file dropped on it). */
    bool addSessionTrack (int channels, std::string* errOut = nullptr);
    /** Right-click > Remove Track: removes an empty track (not the main one). */
    bool removeSessionTrack (int lane, std::string* errOut = nullptr);
    /** File > Transform to Session (issue #296): the active file, alone,
        becomes a session - its border shows and, with Move, its edges trim it
        or (Shift) repeat it. The audio is unchanged; one undoable step. False
        when no file is open or it is a session already. */
    bool transformToSession (std::string* errOut = nullptr);
    /** True when File > Transform to Session can run on the active file. */
    bool canTransformToSession () const;
    /** Resample (issue #48): the channel count the Resample dialog converts
        from. A session's tracks are converted one by one, so it is their
        channel count when they all have the same, -1 when they differ (then
        only the sample rate can change); the file's channel count otherwise. */
    int resampleSourceChannels() const;
    /** The weights AudioEngine::resampleTo applies to the whole document for
        `perTrack` (rows: output channels, columns: the channels of one
        track): in a session, the same matrix for every track (block
        diagonal); `perTrack` itself otherwise. Empty stays empty (no channel
        change). */
    std::vector<std::vector<double>> resampleEngineWeights (const std::vector<std::vector<double>>& perTrack) const;
    /** After AudioEngine::resampleTo on a session document: every place
        scaled to the new rate, the hidden trims resampled and remixed with
        `perTrack`, each track's channel count updated. No-op without a
        session; false (with why) when the result does not match the tracks. */
    bool finishSessionResample (double fromRate, double toRate,
                                const std::vector<std::vector<double>>& perTrack, std::string* errOut = nullptr);
    /** Moves file `index` (1.. ; the main file stays at 0) to `lane` at
        `offset` samples. The lane must have the file's channel count (or be
        empty: it takes the file's) and the place must be free. A track left
        empty stays (Remove Track takes it away). */
    bool moveSessionFile (int index, int lane, int64_t offset, std::string* errOut = nullptr);
    /** Trims file `index` (the main one too since issue #273): its part on
        the timeline becomes [offset, offset + length), anywhere inside the
        whole file (and not before 0). What falls outside is hidden, not
        deleted: dragging the edge back out shows it again, and saving writes
        the whole file. One undoable step. Not for a repeated file. */
    bool trimSessionFile (int index, int64_t offset, int64_t length, std::string* errOut = nullptr);
    /** Issue #273 (Shift + drag of an edge with Move): file `index` (the main
        one too) covers [offset, offset + length), its visible part repeated
        end to end on its grid (the copy in place stays where it is). The
        range keeps at least one whole copy; back to one copy in place, the
        file no longer repeats. One undoable step; the file is not changed. */
    bool repeatSessionFile (int index, int64_t offset, int64_t length, std::string* errOut = nullptr);
    /** Issue #273 (the repeat indicator dragged): the repeated part of file
        `index` becomes `unitLength` samples of the file (from its visible
        start; more of the file shows, or less), laid again over the same
        range. One undoable step; the file is not changed. */
    bool setSessionLoopLength (int index, int64_t unitLength, std::string* errOut = nullptr);
    /** After a session layout change made from a view (move, trim, repeat):
        MainWindow refreshes as after an edit (the time window follows a
        shorter or longer session; issue #273). */
    std::function<void()> onSessionLayoutChanged;
    /** Takes file `index` out of the session; its own file is not touched.
        Its audio leaves the composite (unsaved edits made to it are lost). */
    bool removeSessionFile (int index, std::string* errOut = nullptr);
    /** View > Show File Borders: the files' outlines and names (an app
        setting, on by default and remembered). */
    void setSessionBordersVisible (bool visible);
    /** True when the borders are drawn: the setting is on and the active
        document has more than its own file (a referenced file or an extra
        track) - a plain file never shows one. */
    bool sessionBordersShown () const;
    /** Builds the composite of the session stored in d's metadata
        (d.pendingSession): reads the referenced files, skipping (and listing
        in *warnings) those that are missing, have another sample rate or do
        not fit their lane. A session file (issue #301) keeps the place of a
        file it cannot read (Clip::missing). Called when a document is opened. */
    bool openSessionOf (FileDoc& d, juce::StringArray* warnings = nullptr);
    /** The same file added several times stays identical (PR #24 review):
        after an edit changed one copy, the others take its content (each
        keeps its window of the file), recorded as a step chained to the edit
        so one undo takes both back. Called after content changes (the main
        window's sync, a save); true when copies were updated. */
    bool syncLinkedSessionFiles ();
    /** Writes back every referenced file whose region of the composite changed
        since it was loaded or last saved (the main file is written by the
        normal save, limited to its own region). Called by beginSave.
        `sessionFile`: the session file being saved (issue #301); the main
        file is then written here too, when its audio changed. */
    bool saveSessionFiles (FileDoc& d, std::string* errOut = nullptr, const juce::File& sessionFile = {});
    /** Adding a file at another sample rate or channel count converts to the
        higher of the two (new channels silent); this asks the user to
        confirm the conversions described (false cancels the add). Not set =
        go ahead (headless, AI control). */
    std::function<bool (const juce::String&)> onConfirmSessionConversion;
    /** The first save that has to write edited referenced files asks how:
        returns 2 = Save as Copies, 1 = Overwrite Originals, 0 = not now
        (asked again next time). The choice is remembered with the session.
        Not set = overwrite (headless, AI control). */
    std::function<int (const juce::StringArray& files)> onAskReferencedSaveMode;
    /** Called (message thread) when saving the referenced files of a session
        failed or was refused (the main file is still saved), or when a
        session action from a menu was refused. */
    std::function<void (const juce::String&)> onSessionSaveProblem;
    /** Warnings of the last session opened (files skipped), for the UI. */
    juce::StringArray lastSessionWarnings;
    /** Called (message thread) when files of a session being opened were skipped. */
    std::function<void (const juce::StringArray&)> onSessionOpenWarnings;
    // File > Session (issue #301, Max's review of PR #302).
    /** Relink Data Files: files of the session read from other places, each
        with its trims and repeats; every copy of a file follows. Missing files
        get their audio back, the others are replaced (unsaved edits of them
        too). All or none; one undoable step. The main file only in a session
        file. */
    bool relinkSessionFiles (const std::vector<sc::session::Relink>& changes, std::string* errOut = nullptr);
    /** Opens Relink Data Files with one file picked (Locate File...). */
    std::function<void (const juce::File& file)> onRelinkSessionFiles;
    /** Bundle Data Files: every WAV of the session file copied to a folder
        with its name beside it, and the session refers to the copies. Planned
        on the message thread, the files that were not edited copied on any
        thread, then finished on the message thread (edited files written, the
        references changed, the session file saved). */
    struct SessionBundle
    {
        struct Item { int clip = 0; juce::File from, to; bool edited = false; };   // clip -1: a video
        juce::File folder;
        std::vector<Item> items;       // files already in the folder are left out
        juce::StringArray missing;     // stay where they were
        bool foldersKept = false;
    };
    bool planSessionBundle (SessionBundle& out, std::string* errOut = nullptr, bool withVideos = false) const;
    /** The session's videos that Bundle Data Files would only take with
        `withVideos` (Max's answer on PR #302: the user is asked): on disk, not
        in the bundle's folder yet, and not copied as one of the sound files. */
    std::vector<juce::File> sessionVideosToBundle () const;
    /** While true, saving a session file leaves its WAV files alone and asks
        nothing: the bundle that follows writes the edited ones. */
    bool sessionAudioLater = false;
    /** progress (0..1) returns false to cancel. On failure or cancel, what it
        had copied is deleted and errOut says why (empty when cancelled). */
    static bool copySessionBundle (const SessionBundle& bundle, const std::function<bool (double)>& progress,
                                   std::string* errOut = nullptr);
    bool finishSessionBundle (const SessionBundle& bundle, std::string* errOut = nullptr);
    /** Mixdown: the tracks mixed (sc::session::mixGains) into one 32-bit float
        WAV, with the session's metadata (not the session itself). Reads `d`
        only: may run on a worker while a modal dialog blocks edits. */
    struct SessionMixdown { int channels = 0; double peak = 0.0; bool someMuted = false; };
    bool mixdownSession (const FileDoc& d, const juce::File& target, const std::function<bool (double)>& progress,
                         SessionMixdown* info = nullptr, std::string* errOut = nullptr) const;
    /** True when File > Save as Session... can run on the active file: a file
        is open and it is not a session file yet (issue #301). */
    bool canSaveAsSession () const;
    /** openSessionOf + the warnings, for the open paths. False when the
        document is a session file (issue #301) whose session could not be
        built: it must not open as its main file alone. */
    bool openSessionOfLoaded (FileDoc& d)
    {
        lastSessionWarnings.clear ();
        if (d.pendingSession.isObject ())
            openSessionOf (d, &lastSessionWarnings);
        if (!lastSessionWarnings.isEmpty () && onSessionOpenWarnings)
            onSessionOpenWarnings (lastSessionWarnings);
        return !d.isSessionFile () || d.session.active ();
    }
    /** Right-click on the tracks: Add Track, and Remove File / Remove Track
        for the referenced file / empty track under the mouse (clip / lane:
        what is under it, -1 for nothing). */
    void addSessionContextItems (juce::PopupMenu& m, int clipUnder, int laneUnder) const;
    /** Runs one of those items (a refusal goes to onSessionSaveProblem);
        false when `id` is not one of them. */
    bool runSessionContextItem (int id, int clipUnder, int laneUnder);
    /** Name of channel `ch` in the tracks and the status bar: "L" / "R" in a
        two-channel file, its number otherwise; in a session, by its place in
        its own track (two stereo tracks read L, R, L, R). */
    juce::String channelName (int ch) const;
    /** The footer's channel chips (issue #48): in a session, the channels
        that share a name form one chip (two stereo tracks: L = channels 0
        and 2, R = 1 and 3; a click toggles them together); otherwise one
        chip per channel. In channel order of each group's first channel. */
    std::vector<std::vector<int>> channelGroups() const;
    /** True while the Move tool is armed (Selection > Move, V; issue #41):
        the only tool that selects, moves and resizes drawings on the
        spectrogram (a click on one selects it; its handles resize it), and
        in a session a drag on a file moves that file. Choosing a selection
        tool (S, M, L, P) turns it off; those make selections only. */
    bool moveTool = false;
    /** Selection > Move (V): arms or puts down the Move tool. */
    void setMoveTool (bool on);
    /** Issue #202: counts the tools chosen (setSelectionTool, setMoveTool),
        so a drawing tool armed before the last choice knows it was put down. */
    int toolChoices = 0;

    // AI feature preferences, persisted in the same store (keys ai_*).
    bool aiAutoDownload = true;          // download missing models on first use
    std::string lastNsModelId = "denseunet";
    std::string lastTranscribeModelId = "whisper-base";
    std::string lastTranscribeLanguage = "auto";
    bool lastTranscribeTranslate = false;
    bool lastTranscribeFast = false;   // true = greedy decode (fast), false = beam search
    int lastTranscribeChannel = 1;     // batch transcription channel: 1-based, <=0 mixes all
    std::string aiDevicePref = "auto"; // "auto" | "CPU" | "GPU" | "NPU" - shared by NS + transcription
    void saveAiSettings();
    void removeRecentFile (const juce::File& file);// drop one entry and persist
    void clearRecentFiles();                        // empty the list and persist it

    void closeFile();                  // closes the ACTIVE document
    void closeDoc (int index);         // closes one specific loaded document
    /** File > Reload File (issue #70): reads document `index`'s file again
        from disk, discarding its unsaved changes and its edit history. The
        document keeps its place in the list, its id, its time window and its
        playhead (clamped to the new length). Returns false with errOut set,
        and leaves the document as it was, when the file cannot be read. */
    bool reloadDoc (int index, std::string* errOut = nullptr);
    void activate (int index);         // make a loaded document active
    void cycleActiveDoc (bool forward);// Ctrl+Tab / Ctrl+Shift+Tab
    // Copy the current UI state (playhead/selection/channels) into the active doc.
    void syncActiveDoc();
    // Re-sync track visibility with the engine's channel count after an
    // undo/redo (a step may have grown or shrunk the file, e.g. reverting a
    // mono->stereo split): show all tracks when the count changed.
    void syncVisibleChannelsToEngine (int chBefore);

    /** Copies the session's Frequency Analysis settings and axis reference
        calibrations into a document so they persist with that file
        (unified metadata). Call after any change to those settings. */
    void pushActiveDocMetaTo (FileDoc& d);
    void pushActiveDocMeta();   // same, for the active document

    // ---- Scale form: the document's axis entries -------------------------
    /** Replaces the active document's axis entries: applies them to the
        session (sc::axes::applyEntries), records one undoable step whose
        description the History tab shows, and marks the metadata dirty so the
        entries are written with the file. Without a document the entries are
        applied to the session only (no history, no persistence). */
    bool setAxisEntries (const sc::axes::List& next, const juce::String& description,
                         std::string* errOut = nullptr);
    /** Re-applies the current entries to the session state (after a document
        switch, an undo, or a channel-count change). */
    void applyAxisEntries();
    /** The entries of a document, or the built-in defaults when it has none. */
    static sc::axes::List axesOf (const FileDoc& d);

    /** Horizontal space every track reserves for its vertical axes: the widest
        one wins, the others get empty space (see sc::axes::axisStripWidth). */
    int axisStripWidth() const;
    /** Height of the time-ruler stack: the normal ruler plus one narrower
        strip per extra visible time axis. */
    int rulerStackHeight() const;

    /** Switches the active document's metadata storage mode and migrates the
        data on disk: external -> embedded inserts CUE/ADTL/SCTT/SCMD chunks
        into the WAV; embedded -> external writes .meta.json and removes those
        chunks (audio bytes are preserved either way). Returns false when the
        switch is impossible (e.g. embedding a non-WAV file) or I/O fails. */
    bool setActiveDocMetaMode (sc::MetaMode mode);
    /** Issue #119 (File > Metadata with no file open): where new documents,
        and files opened without any metadata, keep it from now on; saved in
        the settings. Files that already have metadata keep theirs. */
    void setDefaultMetaMode (sc::MetaMode mode);
    sc::MetaMode defaultMetaMode() const
    {
        return settings.metaExternalByDefault ? sc::MetaMode::External : sc::MetaMode::Embedded;
    }

    /** Writes the active document's metadata to disk in its CURRENT storage
        mode without touching the audio data: embedded mode surgically patches
        only the managed RIFF chunks; external mode rewrites the .meta.json
        sidecar. Returns false with errOut set when impossible or on I/O
        failure. On success the document is no longer metadata-dirty. */
    bool saveActiveDocMeta (std::string* errOut = nullptr);

    /** True when a document has unsaved audio edits OR its non-audio state
        (markers, saved selections, calibrations, transcription) differs from
        what is on disk. Used by the quit / Close All prompts. */
    bool docIsUnsaved (const FileDoc& d) const;
    std::vector<juce::String> unsavedDocNames() const;

    void selectAll();

    // ---- Spectral selection tools (Selection menu) ----
    /** Switch the active tool. Returning to Time Range clears any spectral
        selection on the active document. */
    void setSelectionTool (SpectralSelMode m);
    // Clear the active doc's spectral selection (+ play flag, engine mask).
    void clearSpectralSelection();
    // (Re)install the current playback mask on the active engine: a clone of
    // the doc's selection when Play Spectral Selection is on and non-empty.
    void pushSpectralMaskToEngine();
    // True when the active document has a spectral selection.
    bool hasSpectralSelection() const;

    /** Appends additive clones of the active spectral selection at each given
        frequency multiplier (the original stays in place; clone thickness is
        stretched by the same factor). Returns false and fills errOut when
        there is no selection or a multiplier is invalid. */
    bool cloneAndMultiplySelection (const std::vector<double>& multipliers,
                                    std::string* errOut = nullptr);

    // Parses "0.5, 2, 5" into positive multipliers; fills errOut on bad input.
    static std::vector<double> parseMultiplierList (const juce::String& text,
                                                    std::string* errOut);

    /** Replaces the active doc's spectral selection with a copy of `sel`
        (Selection panel "Recall"). */
    void setSpectralSelectionFrom (const SpectralSelection& sel);

    // ---- Harmonics of a selected partial (issue #219) ----
    /** The other harmonics of the partial `sel` selects in the active
        document (its visible channels mixed): sc::harmonics::find with
        `opts` (up to Nyquist unless opts.maxFreqHz says otherwise). */
    sc::harmonics::Result findHarmonics (const SpectralSelection& sel, const sc::harmonics::Options& opts) const;
    /** The spectrogram's half-width in seconds that makes a Line bar from lo
        to hi Hz round on screen (SpectralView::roundHalfWidth; set by
        MainWindow): the harmonics' Line ends are round. */
    std::function<double (double lo, double hi)> roundLineHalfWidth;
    /** The same with harmonicOptions. */
    sc::harmonics::Result findHarmonics (const SpectralSelection& sel) const
    { return findHarmonics (sel, harmonicOptions); }
    /** "Select Harmonics" without the dialog: the live spectral selection
        becomes `from` plus every harmonic found. False (errOut says why)
        when none is found; summaryOut gets sc::harmonics::summaryOf. */
    bool selectHarmonics (const SpectralSelection& from, std::string* errOut = nullptr,
                          juce::String* summaryOut = nullptr);
    /** "Store Harmonics as Group" without the dialog: findHarmonics, then
        storeHarmonics. Returns the group's id, 0 (errOut says why) when no
        other harmonic is found. */
    int storeHarmonicsAsGroup (const SpectralSelection& from, const juce::String& baseName,
                               std::string* errOut = nullptr, juce::String* summaryOut = nullptr,
                               const std::vector<int>& originals = {}, int intoGroup = 0);
    /** Stores a search's harmonics, one stored selection each ("H3 660 Hz",
        its comment from sc::harmonics::commentOf), in one group, the initial
        selection included:
        - originals empty (the spectrogram's live selection): `from` is stored
          too, as the selected harmonic;
        - otherwise the stored selections `originals` (indices) are the
          initial selection: they move into the group as they are, and the
          harmonics below / above them are inserted just before / after them,
          so the group lists them by order.
        The group is `intoGroup` when non-zero (its name kept), else a new one
        named "Harmonics of <baseName>" (of the fundamental when baseName is
        empty). Returns the group's id; 0 when `r` found nothing. */
    int storeHarmonics (const SpectralSelection& from, const sc::harmonics::Result& r,
                        const juce::String& baseName, const std::vector<int>& originals = {},
                        int intoGroup = 0);
    /** The search's settings: the dialog's remembered choice (settings key
        "harmonic_options", loaded by loadSettings). */
    sc::harmonics::Options harmonicOptions;
    /** Saves harmonicOptions under "harmonic_options". */
    void rememberHarmonicOptions();

    // ---- Move/Scale selection gesture (spectral view right-click menu) ----
    /** Starts a Move or Scale gesture on the active doc's spectral selection.
        No-op when there is no document or no selection. */
    void startSelGesture (bool scale);
    /** First click sets the reference point; a later click applies the
        preview under the cursor and ends the gesture. Returns false when not
        gesturing. `lock` is honoured on the applying click only. */
    bool selGestureClick (double tSecs, double fHz, AxisLock lock);
    /** Live preview: transforms the session-start snapshot about the reference
        point and installs it as the current selection (time extent mirrored,
        playback mask re-installed, UI notified). No-op until the reference is
        set. */
    void updateSelGesture (double tSecs, double fHz, AxisLock lock);
    /** Cancels the gesture, restoring the session-start selection. Returns
        true when a gesture was active. */
    bool cancelSelGesture ();
    /** The Scale gesture's factors (time, frequency) for the mouse at (tSecs,
        fHz) with the reference at (refT, refF) on a selection starting at t0
        (issue #159): the reference lands on the mouse, frequencies scale
        about 0 Hz and times about t0; `lock` keeps one axis at 1; each factor
        is clamped to [0.02, 50]. */
    static std::pair<double, double> scaleGestureFactors (double t0, double refT, double refF,
                                                          double tSecs, double fHz, AxisLock lock);
    bool isSelGesturing () const { return selGesturing; }
    bool haveSelGestureRef () const { return selGesturing && haveSelGestRef; }
    bool selGestureIsScale () const { return selGestScale; }
    double selGestureRefT () const { return selGestRefT; }
    double selGestureRefF () const { return selGestRefF; }

    // Make sure both views' shared time window includes [t0, t1]: no-op when
    // it is already fully visible; otherwise pans with the current span kept,
    // or zooms to the range exactly when it is at least as wide as the view.
    // Routed through onSetTimeWindow so MainWindow can push the result to
    // both views (and keep app.viewStart/viewEnd in sync).
    void ensureTimeRangeVisible (double t0, double t1);

    // ---- Spectrogram drawings (Drawing panel) -----------------------------
    /** Appends a drawing to the active document's list and marks its metadata
        dirty (the list persists with the file's unified metadata on Save). */
    void addDrawing (const DrawingItem& item);
    /** Removes the drawings at the given row indices (bottom-up safe) from the
        active document and marks its metadata dirty. One undo step
        ("Delete Drawing", issue #202). */
    void deleteSelectedDrawings (const std::vector<int>& rows);
    /** Applies an edited drawing's editable fields (text, comment, colour,
        width, text size) to the row; kind and geometry are unchanged. */
    void applyDrawingEdit (int row, const DrawingItem& updated);
    /** Text drawing `row` takes `text`, typed on the spectrogram (the #202
        review); its box's far corner becomes (t1, f1), at least its anchor.
        One undo step ("Edit Text"); an empty text deletes the drawing
        ("Delete Drawing"). Nothing when the text is the same. */
    void setDrawingText (int row, const juce::String& text, double t1, double f1);
    /** Pans/zooms both views so that [t0,t1] x [f0,f1] is visible with a 10%
        margin on every side (clamped to the file's duration and Nyquist). */
    void ensureDrawingVisible (double t0, double f0, double t1, double f1);

    /** Master switch for drawing rendering (session state): when off, all
        committed drawings are hidden from the spectrogram; live creation
        previews stay visible so new items can still be placed. */
    bool showAllDrawings = true;
    void setShowAllDrawings (bool on);

    /** Toggles one item's per-element visibility (the eye icon in the
        Drawing panel list). The state persists with the file metadata. */
    void toggleDrawingHidden (int row);
    /** Shows or hides the drawings `items` (a group's eye). */
    void setDrawingsHidden (const std::vector<int>& items, bool hidden);

    /** Drawings selected in the Drawing panel or by a click in the
        spectrogram (indices into the active document's list), always whole
        groups. The spectrogram draws their box with four handles: drag a
        handle to resize, drag inside to move. */
    std::vector<int> selectedDrawings;
    /** Sets the selection, extended to every member of the groups it
        touches; calls onDrawingSelectionChanged when it changed. */
    void setDrawingSelection (std::vector<int> items);
    std::function<void()> onDrawingSelectionChanged;
    /** Drawing panel > Group: the drawings `items` (two or more) become one
        group (they are selected, moved and resized together). Ungroup frees
        every group the items belong to. */
    void groupDrawings (const std::vector<int>& items);
    void ungroupDrawings (const std::vector<int>& items);
    /** Drawing panel > Rename Group: an empty name goes back to "Group N". */
    void renameDrawingGroup (int groupId, const juce::String& name);
    /** Folds (collapsed) or unfolds group `groupId` in the Drawing panel
        list; groupId 0 = every group. The drawings stay on the spectrogram. */
    void setDrawingGroupCollapsed (int groupId, bool collapsed);

    /** Selection panel > Group (issue #39): the stored selections `items`
        (two or more) become one group, shown as one row with its members
        under it and recalled together. Ungroup frees every group the items
        belong to. Rename: an empty name goes back to "Group N". */
    void groupSavedSelections (const std::vector<int>& items);
    void ungroupSavedSelections (const std::vector<int>& items);
    void renameSelectionGroup (int groupId, const juce::String& name);
    /** Folds or unfolds group `groupId` (0 = every group) in the Selection panel. */
    void setSelectionGroupCollapsed (int groupId, bool collapsed);
    /** Called after the stored selections' groups changed (MainWindow
        refreshes the Selection panel). */
    std::function<void()> onSavedSelectionsChanged;

    // ---- Reports (issue #311; Window > Report) -----------------------------
    /** The Report panel re-reads the active document's reports (an edit by AI
        control, an undo that moved their places). */
    std::function<void()> onReportsChanged;
    /** After a change of `d`'s reports (the active document when null): its
        metadata is dirty; `notify` also calls onReportsChanged. */
    void reportsChanged (FileDoc* d = nullptr, bool notify = true);

    // ---- Issues (issue #258; Window > Issues) ------------------------------
    /** The Issues panel re-reads the active document's list. */
    std::function<void()> onIssuesChanged;
    /** Makes an issue on the selection (its time range and its spectral
        shapes) or, without one, at the playhead; returns its id (-1: no
        document). */
    int createIssue (const juce::String& description, sc::issues::Severity severity);
    /** After a change of the active document's issues: its metadata is dirty,
        the panel shows the change. */
    void issuesChanged();
    /** Selects an issue's place (its range and spectral shapes, or the
        playhead) and brings it into view like a stored selection
        (ensureTimeRangeVisible: the zoom stays, the views pan; only a place
        wider than the view zooms out, issue #277). False: no such issue. */
    bool focusIssue (int id);

    // ---- Collapsible sections on the time axis (issue #283) ----------------
    /** The active document's shown time: its collapsed sections taken out
        (empty without a document). The views map time to x through it. */
    const sc::csec::Fold& timeFold() const;
    /** A new (expanded) section on `range` (the time selection), merged with
        the sections it overlaps. Returns its index, -1: no document or a range
        too short. */
    int addCollapsibleSection (juce::Range<double> range);
    /** The same for many ranges at once, all collapsed when asked (issue #316).
        Returns how many were long enough to make a section. */
    int addCollapsibleSections (const std::vector<juce::Range<double>>& ranges, bool collapsed);
    /** Collapses or expands section `index` / every section, or removes one.
        The time window keeps its start and its shown length (seconds per
        pixel): a collapsed section's time is skipped, the next part slides in.
        False when nothing changed. */
    bool setSectionCollapsed (int index, bool collapsed);
    bool setAllSectionsCollapsed (bool collapsed);
    bool removeCollapsibleSection (int index);
    bool removeAllCollapsibleSections();
    /** Gives the active document's engine its collapsed sections: playback
        skips them (AudioEngine::setPlaybackSkips; PR #287). Called by play()
        and after a change of the sections, and while playing by MainWindow's
        timer (undo, edits and loads also move the sections). */
    void syncPlaybackSkips();
    /** After a change of the sections: MainWindow applies the time window
        (app.viewStart / viewEnd) and repaints the tracks. */
    std::function<void()> onSectionsChanged;
    /** A move or resize from the spectrogram: drawings `items` become
        `updated` (same order), kept inside the spectrogram (the file's
        duration, 0 to Nyquist). One undoable step. */
    void transformDrawings (const std::vector<int>& items, const std::vector<DrawingItem>& updated,
                            const juce::String& description);
    /** Moves a (time, frequency) point inside the spectrogram: [0, duration]
        x [0, Nyquist]. */
    std::pair<double, double> clampToSpectrogram (std::pair<double, double> tf) const;

    // ---- Tables (Tables panel) --------------------------------------------
    /** Imports CSV text as a new table on the active document (name = file
        name or "Clipboard") and notifies listeners. Returns false with an
        error message when the import fails. */
    bool addTableFromCsv (const juce::String& name, const juce::String& csvText,
                          std::string* errOut = nullptr);
    /** Second half of addTableFromCsv(): adds a table already imported
        (sc::tables::importTable, e.g. on a worker thread) to the document
        with this FileDoc::id - colours no other parameter uses, metadata
        dirty, onTablesChanged when it is the active one. False with a
        message when that document is no longer open. */
    bool addImportedTable (int docId, sc::tables::TableData&& table,
                           std::string* errOut = nullptr);
    /** Tables > Table from Spectral Selection (issue #15): what the Frequency
        Analysis panel's Freq vs Time mode copies (Absolute time, its Track and
        Smoothing settings, the spectral selection as the bin mask, the visible
        channels) over the spectral selection's time extent, imported as a new
        table without going through the panel or the clipboard. Returns false
        with a message when there is no spectral selection. */
    bool addTableFromSpectralSelection (std::string* errOut = nullptr);
    /** The tab-separated text behind addTableFromSpectralSelection(), empty
        (with a message) when there is nothing to analyse. */
    juce::String freqVsTimeCsv (std::string* errOut = nullptr) const;
    // ---- Model panel (issue #40): the active file's sound model --------------
    // Core: include/SoundModel.h; behaviour: docs/model-panel.md.
    /** The active document's model (nullptr when no file is open). */
    sc::model::Model* soundModel();
    /** Call after changing the model: marks the file's metadata dirty and
        fires onSoundModelChanged. */
    void soundModelChanged();
    std::function<void()> onSoundModelChanged;
    /** "Table.Param" for every parameter of the active file's tables. */
    juce::StringArray modelParameterNames() const;
    /** Parameter values of a document's tables at document times: "Table.Param",
        or a parameter name alone (first match); end values held outside.
        Reads the tables in place: use it at once, not after they change. */
    sc::model::ParamFn modelParamFn (const FileDoc& d) const;
    /** Parameter values of tables that are not attached to a document (CSV). */
    static sc::model::ParamFn modelParamFnFor (const std::vector<sc::tables::TableData>& tables);
    sc::model::Audio modelAudio (const FileDoc& d) const;
    sc::model::SelectionFn modelSelectionFn (const FileDoc& d) const;
    /** Analyses component `index` of the active model, or all of them (-1). */
    bool analyseModel (int index, juce::String* err = nullptr);
    /** Renders the model over the time selection into a new channel (one undo step). */
    bool renderModelSelection (juce::String* err = nullptr);
    /** New file: the simulation (channel 1) and the original (channel 2) of
        every range used for the analysis, back to back, with the markers and
        parameters of those ranges. */
    bool compareModel (juce::String* err = nullptr);
    /** New file: the model rendered from the parameters of a CSV file (the
        CSV becomes the new file's table). */
    bool renderModelCsv (const juce::File& csv, juce::String* err = nullptr);
    bool exportModel (const juce::File& target, juce::String* err = nullptr);
    bool importModel (const juce::File& source, juce::String* err = nullptr);
    /** The ranges Compare plays: every component's ranges, merged. */
    std::vector<sc::model::TimeRange> modelCompareRanges() const;

    /** Picking on the spectrogram for the Model panel: Fundamental = the next
        click sets the component's fundamental (snapped to the strongest peak
        nearby) at the parameter value of that time; Harmonics = clicks add or
        remove the harmonic nearest the mouse, with a guide while moving. */
    enum class ModelPick { none, fundamental, harmonics };
    ModelPick modelPick = ModelPick::none;
    juce::String modelPickId;   // component being picked for
    void startModelPick (ModelPick mode, const juce::String& componentId);
    void cancelModelPick();
    /** The harmonic order nearest (t, f) for the picked component, 0 when
        none (no fundamental there). */
    int modelPickOrderAt (double t, double fHz) const;
    /** A click at (t, f) while picking; true when it was used. */
    bool modelPickClick (double t, double fHz);
    std::function<void()> onModelPickChanged;

    // ---- Music Sheet panel (issue #225): the active file's notes -----------
    // Model: include/MusicSheet.h; drawing: include/MusicNotation.h; actions:
    // src/ApplicationMusic.cpp; behaviour: docs/music-sheet.md.
    /** The active document's sheet (nullptr when no file is open). */
    sc::music::Sheet* musicSheet();
    /** Call after changing the sheet: marks the file's metadata dirty and
        fires onMusicSheetChanged. */
    void musicSheetChanged();
    /** Set by MainWindow: the sheet, or the note / bar picked, changed
        (the panel, the track and the spectrogram's overlay follow). */
    std::function<void()> onMusicSheetChanged;
    /** The note and the bar picked in the sheet, the track or the panel
        (0 / INT_MIN: none); the spectrogram shows them highlighted. */
    int musicSelectedNote = 0;
    int musicSelectedBar = INT_MIN;
    /** More notes picked with Shift+click (the page, the track, the
        spectrogram; Max's comment on PR #227), besides musicSelectedNote. */
    std::vector<int> musicExtraNotes;
    /** Every picked note (musicSelectedNote first) that is still in the sheet. */
    std::vector<int> musicPickedNotes() const;
    /** Shift+click: adds the note to the pick (it becomes the one the panel's
        fields show), or takes it out when it was in. */
    void toggleMusicNote (int id);
    /** Deletes every picked note (Del in the panel, the track or on the
        spectrogram); returns how many went. */
    int deleteMusicNotes();
    /** Picks a note: the playhead goes to its start and the views show it
        (time, and the frequency when the spectrogram's axis does not). */
    void selectMusicNote (int id);
    /** Picks a bar (0 = bar 1): the playhead goes to its start and the views
        show it. */
    void selectMusicBar (int bar);
    /** Forgets the picked note and bar (another file, the notes replaced). */
    void clearMusicSelection();
    /** The band Detect searches: the override when Auto is off, else the
        spectral selection's band when there is one, else 50 - 2000 Hz. */
    std::pair<double, double> musicDetectionBand() const;
    /** The time range Detect analyses: the time selection, else the whole file. */
    juce::Range<double> musicDetectionSpan() const;
    /** The active file's visible channels mixed to mono, for the detection. */
    sc::music::Source musicSource (const FileDoc& d) const;
    /** Detects the notes of musicDetectionSpan() with the sheet's settings and
        replaces the notes that start in it. */
    bool detectMusicNotes (juce::String* err = nullptr, const std::function<bool (double)>& progress = {});
    /** Set by MainWindow: true while the notes are drawn over the spectrogram
        (the Music Sheet panel open or its track shown, and the panel's
        View > Spectrogram on). */
    std::function<bool()> musicOverlayShown;
    // Issue #258: whether the Issues panel is open (the views then offer
    // Create Issue in their right-click menu). Set by MainWindow.
    std::function<bool()> issuesPanelShown;
    /** The sources Detect reads: the visible channels mixed (track 0), or
        with Multi Track each visible channel on its own (track = channel). */
    std::vector<sc::music::TrackSource> musicSources (const FileDoc& d) const;
    /** One channel of the file, for Multi Track and the Autotune. */
    sc::music::Source musicChannelSource (const FileDoc& d, int channel) const;
    /** After a detection from `sources`: the tracks exist and know their channel. */
    void applyDetectedTracks (FileDoc& d, const std::vector<sc::music::TrackSource>& sources);
    /** Reads the View choices (the constructor). */
    void loadMusicPrefs();

    // The #227 review: the panel's View menu (the user's choice for every
    // file, settings key "music_view"), and the analysis / display settings
    // remembered from one file to the next ("music_settings").
    struct MusicView
    {
        bool track = false;      // View > Dedicated Track
        bool overlay = true;     // View > Spectrogram (the notes over it)
        bool panelDark = true;   // the panel's sheet in the app's colours (Print / PNG stay white)
        bool trackDark = true;   // the dedicated track's colours
        bool operator== (const MusicView& o) const
        {
            return track == o.track && overlay == o.overlay && panelDark == o.panelDark && trackDark == o.trackDark;
        }
    };
    MusicView musicView;
    /** Sets and saves the View choices; the panel, the track and the overlay follow. */
    void setMusicView (const MusicView& v);
    /** Remembers the active sheet's analysis and display settings for the
        files that have no sheet yet. */
    void rememberMusicSettings();
    /** A file without a saved sheet takes the remembered settings (called on
        activation; harmless on a sheet that has its own). */
    void seedMusicSheet (FileDoc& d);
    /** View > Reset Settings: the active sheet's analysis and display, the
        remembered ones and the View choices back to their defaults (the
        notes, the tempo, the texts and the tracks stay). */
    void resetMusicSettings();

    // The #227 review's Autotune: each note's measured pitch (yellow on the
    // spectrogram) and its correction (green, the note's own pitch unless
    // redrawn), then Apply shifts the audio. Headless DSP: include/PitchCorrect.h.
    struct AutotuneLine
    {
        int noteId = 0;
        double refHz = 0.0;             // where the pitch was searched (the note's first measure)
        double start = 0.0, end = 0.0;  // the note's span when measured
        int midi = 60;                  // the note's pitch the target follows
        sc::pitchfix::Curve measured, target;
        bool custom = false;            // the green line was redrawn by hand
    };
    struct Autotune
    {
        bool active = false;
        int docId = -1;
        double vibrato = 0.0;           // 0..1 of the measured wobble the green line keeps (Max's comment on PR #227)
        sc::pitchfix::Shaping shaping;  // Strength, Speed, Tolerance (Max's comment on PR #227)
        sc::pitchfix::Method method = sc::pitchfix::Method::soundTouch;   // the engine Apply shifts with
        std::vector<AutotuneLine> lines;
    };
    Autotune autotune;
    /** Measures the notes of the time selection (else all of them) and shows
        the lines; false with a message when there is no note to measure. */
    bool startAutotune (juce::String* err = nullptr);
    void stopAutotune();
    /** The lines are shown for the active file. */
    bool autotuneShown() const;
    AutotuneLine* autotuneLine (int noteId);
    /** The lines follow their notes: a moved note is measured again, a green
        line not redrawn follows its note's pitch. */
    void refreshAutotune();
    /** The green lines that were not redrawn keep this much (0..1) of the
        measured vibrato around their note's pitch (0: flat). */
    void setAutotuneVibrato (double amount);
    /** Strength, Speed and Tolerance (remembered with the Vibrato and the
        engine, settings key "music_autotune"); the lines' result follows. */
    void setAutotuneShaping (const sc::pitchfix::Shaping& shaping);
    /** The engine Apply shifts the pitch with (SoundTouch or PSOLA; remembered). */
    void setAutotuneMethod (sc::pitchfix::Method method);
    /** The pitch Apply gives for a line: its green line through the shaping
        (drawn dashed when that differs from the green line). */
    sc::pitchfix::Curve autotuneResult (const AutotuneLine& line) const;
    /** Every green line back to its note's pitch. */
    void resetAutotuneTargets();
    /** Shifts the audio under the lines (one undo step) and hides them. */
    bool applyAutotune (std::string* err = nullptr);
    /** Set by MainWindow: runs applyAutotune as an edit (streamed files are
        loaded first, the views refreshed). */
    std::function<void()> onApplyAutotune;

    // Max's comment on PR #227 (third round): a note made from the spectral
    // selection, and the sheet's notes played.
    /** The note a spectral selection stands for: its time extent, and the
        pitch of the strongest partial inside it (the median of the tracked
        frequency), the nearest semitone; false when there is no spectral
        selection or nothing to track in it. */
    bool musicNoteFromSelection (sc::music::Note& out, juce::String* err = nullptr) const;
    /** Adds a note (sounding pitch `midi`) on track `part`: picked, the views
        follow. Returns its id. */
    int addMusicNote (double start, double end, int midi, int part = 0);
    /** The spectrogram's Add Note: the spectral selection's note when there
        is one, else a note one beat long at (t, hz), its start rounded to
        Round to and its pitch to the nearest semitone. Returns its id (0: none). */
    int addMusicNoteAt (double t, double hz);
    /** Plays the sheet's notes (include/NoteSynth.h) from the playhead, or
        from the first note when the playhead is not among them, through the
        engine's solo audio: the transport runs as usual (the playhead moves,
        Space stops). False with a message when there is no note. */
    bool startMusicPlayback (juce::String* err = nullptr);
    void stopMusicPlayback();
    bool musicPlaybackActive() const { return musicPlayback_.active; }
    /** MainWindow's timer: the notes' playback ends when the transport
        stopped or passed the last note's release. */
    void updateMusicPlayback();
    /** Set by MainWindow: the notes' playback started or ended (the play
        buttons follow; the video's solo comes back). */
    std::function<void()> onMusicPlaybackChanged;

    /** The active document's tables (empty vector when no file is open). */
    std::vector<sc::tables::TableData>& activeTables();
    int  tablesMode() const;
    /** sc::tables::kModeWaveform...kModePanelOnly; Panel Only draws no
        overlay and no dedicated track (the panel's own plot still shows). */
    void setTablesMode (int mode);
    /** True when the dedicated track should be shown: mode == Dedicated and at
        least one parameter of a visible table is itself visible. */
    bool anyVisibleTableParam() const;

    // Interactive clone picking: first click = reference frequency, each later
    // click adds clones at (clicked freq / ref freq). Esc or the panel button
    // ends the session; switching/closing documents does too.
    void startClonePick();
    void endClonePick();
    bool isClonePicking() const { return clonePicking; }

    double clonePickRefFreq() const { return clonePickRefF; }
    bool hasClonePickRef() const { return haveClonePickRef; }
    const std::vector<std::pair<double, double>>& clonePickPoints() const { return clonePickPts; }
    // Called by the spectral view on a left click while picking. Returns false
    // when nothing happened (no selection / bad frequency). When dtTolSecs /
    // dfTolHz are positive and the click lands within them of an already-picked
    // point, that point is REMOVED instead (with the shapes its pick added).
    bool clonePickClick (double tSecs, double fHz,
                         double dtTolSecs = 0.0, double dfTolHz = 0.0);
    void removeClonePickPoint (int index);

    // Paintbrush size step: one ladder step up/down on the % ladder.
    void stepBrushRadius (bool larger);

    // Mirrors the active doc's spectral selection time extent into the shared
    // time selection, re-installs the playback mask and notifies the UI.
    void refreshSpectralSelectionUI();

    // snapEdges = true snaps both selection edges to the nearest zero crossing
    // of the first visible channel when settings.snapToZeroCrossings is ON.
    // Used by the views' drag-to-select so cuts land on silent points.
    void setSelection (juce::Range<double> s, bool snapEdges = false);
    // View > Hide Selection (issue #265): the time and spectral selections
    // stay (edits and Play still use them) but the views do not draw them
    // until another selection is made: any change of either selection, or
    // of the active document, shows them again.
    void setSelectionHidden (bool hidden);
    bool isSelectionHidden() const;
    bool hasAnySelection() const;   // a time range or a spectral selection
    // Destructive operations return false and fill errOut when they cannot be
    // performed (e.g. a streamed file could not be loaded into memory).
    bool cut(std::string* errOut = nullptr);
    void copy();   // read-only; works on streamed files too
    bool paste(std::string* errOut = nullptr);
    /** Like paste, but adds the clipboard to the existing content at the
        paste position instead of inserting it (overlap is summed; a
        clipboard tail past EOF extends the file). */
    bool pasteMix(std::string* errOut = nullptr);
    /** Pastes the clipboard into brand-new channels appended to the file:
        the file gains one channel per clipboard channel, each containing
        that clipboard channel at the selection start (or playhead) and
        silence elsewhere. Undo restores the old channel count. */
    bool pasteToNewChannels(std::string* errOut = nullptr);
    bool del(std::string* errOut = nullptr);
    /** Trim Selection: keep only the selected time range, deleting everything
        before and after it in a single undoable step. */
    bool trimSelection(std::string* errOut = nullptr);
    bool silence(std::string* errOut = nullptr);
    bool fadeIn(std::string* errOut = nullptr);
    bool fadeOut(std::string* errOut = nullptr);
    bool normalize(std::string* errOut = nullptr);
    bool reverse(std::string* errOut = nullptr);
    // Multiply the selection by 10^(gainDb/20) on the visible channels.
    bool changeGain (float gainDb, std::string* errOut = nullptr);

    /** Boost or cut the current selection (spectral selection when present,
        otherwise the time selection) by `gainDb`, shaped as an envelope: the
        gain eases in over the first 25% of the range, holds, and eases back
        to 0 over the last 25% (sc::env::rampedGainDbAt). One undoable step.
        Returns false when there is no selection to shape. */
    bool boostSelectionGain (double gainDb, std::string* errOut = nullptr);

    /** Issue #162 (the small slider on a selection): changes the current
        selection's level by `gainDb` with soft edges, as if the selection were
        blurred. A spectral selection when there is one: its edges fade over
        10% of its length (10 ms .. 200 ms) and 10% of its height (two FFT bins
        .. 300 Hz) - SpectralMask::applySoftMaskedGain. Otherwise the time
        selection on the visible channels: each edge fades over 10% of its
        length (5 .. 100 ms, at most the whole length), centred on the edge
        (softTimeWeight). One undoable step; |gainDb| < 0.05 changes nothing.
        Returns false when there is no selection. */
    bool applySoftSelectionGain (double gainDb, std::string* errOut = nullptr);
    /** The time selection's weight at t (0..1) for applySoftSelectionGain: a
        raised cosine across `transition` seconds centred on each edge. */
    static double softTimeWeight (double t, double t0, double t1, double transition);
    /** The fade width applySoftSelectionGain uses for a time selection of
        `lengthSecs`. */
    static double softTimeTransition (double lengthSecs);

    /** Write a single sample's amplitude (waveform sample-dot drag). One
        undoable step; no-op (returns true) when the value is unchanged. */
    bool setSampleValue (int channel, int64_t sampleIndex, float value,
                         std::string* errOut = nullptr);

    /** Invert: negates every sample in the active spectral selection region,
        or in the time selection if there is one, or over the whole file when
        nothing is selected. One undoable step. */
    bool invertSelection (std::string* errOut = nullptr);

    /** Time Stretch (Audacity's Change Tempo): pitch-preserving tempo change
        of the time selection, or of the whole file when nothing is selected.
        percentChange uses Audacity semantics (+ faster / - slower). The file
        length changes; markers, saved spectral selections and FFT snapshots
        are warped through onTimeWarped. One undoable step restores
        both content and length. A spectral selection is ignored (this is a
        time-domain edit). */
    bool timeStretch (float percentChange, std::string* errOut = nullptr);

    // ---- Content Aware Time Scale (src/ApplicationTimeScale.cpp, issue #316) ----
    // All of it works on the time selection, or on the whole file without one;
    // a spectral selection is ignored (these are time-domain edits). `known`
    // may give the range's analysis when it was already made (the dialog's).

    /** The analysis alone, for the dialog's live preview. Returns false when
        the range is too short or too large to analyse in memory. */
    bool catAnalyzeActiveRange (sc::cat::Analysis& out);

    /** The effect: changes the duration by removing or repeating the segments
        whose joins are heard the least.
        reduceGaps: delete every run of gaps whose change is below `percentile`
        (0-100) of all gaps. Otherwise go to 1 / `speedFactor` of the duration
        (> 1 = shorter, < 1 = longer), to the sample wherever the sound allows.
        One undoable step; markers and everything else tied to the timeline
        stay on the audio they belong to. */
    bool contentAwareTimeScale (bool reduceGaps, double percentile, double speedFactor,
                                std::string* errOut = nullptr, const sc::cat::Analysis* known = nullptr);

    /** The same cuts marked as collapsed collapsible sections instead: the
        views and playback skip them, the audio stays. Returns how many were
        made, -1 on error (errOut set), also when speedFactor would lengthen.
        Like any section, not an undo step. */
    int contentAwareMarkSections (bool reduceGaps, double percentile, double speedFactor,
                                  std::string* errOut = nullptr, const sc::cat::Analysis* known = nullptr);

    /** "Mark only": one region marker per run of gaps Reduce Gaps would
        remove, the audio left untouched. Returns the number of markers added,
        or -1 on error (errOut set). Like manual markers, not an undo step. */
    int contentAwareMarkRemovals (double percentile, std::string* errOut = nullptr);

    /** "Export Variation": how much the sound changes at each moment, as a new
        table ("CAT Variation", numbered when one already exists) with one row
        per gap at its centre: "Variation" (frame-to-frame change, normalised
        to [0, 1] over the range) and "Change Index" (0-100, sc::cat::
        changeIndex over windowSecs: comparable between ranges and files). Not
        an undo step. Returns false on error (errOut set). */
    bool contentAwareExportVariation (std::string* errOut = nullptr, double windowSecs = 0.25);

    // ---- Smart Music Remix (Time Stretch's other mode, issue #317) ----
    // Same range and same rules as above. The engine is include/MusicRemix.h.

    struct RemixOptions
    {
        double seconds = 0.0;          // the duration asked for
        sc::remix::Settings settings;
        bool exact = false;            // the rest by a slight tempo change (kMaxRemixTempo at most)
    };
    static constexpr double kMaxRemixTempo = 8.0;   // per cent
    /** From the params of a musicRemix step (src/Actions.cpp). */
    static RemixOptions remixOptionsFrom (const juce::var& params);

    /** What the remix would do, for a live preview: plan() and the tempo change
        that `exact` adds. */
    struct RemixPreview
    {
        sc::remix::Plan plan;
        double seconds = 0.0;          // the result's duration
        double tempoPercent = 0.0;     // + faster
        bool possible = false;         // false: nothing would change, or `exact` is out of reach
    };
    static RemixPreview previewRemix (const sc::remix::Analysis& a, const RemixOptions& options);

    /** Seconds of the time selection, or of the file without one. */
    double editedRangeSeconds ();

    /** The analysis alone, for the dialog. False (errOut set) when the range is
        too short, or too long. */
    bool remixAnalyzeActiveRange (sc::remix::Analysis& out, std::string* errOut = nullptr);

    /** Another duration for a piece of music by leaving out or playing again
        whole passages between places that sound alike. One undoable step;
        everything tied to the timeline stays on the audio it belongs to. */
    bool musicRemix (const RemixOptions& options, std::string* errOut = nullptr, const sc::remix::Analysis* known = nullptr);

    /** The passages left out marked as collapsed collapsible sections instead.
        Returns how many, -1 on error (a longer duration leaves nothing out). */
    int musicRemixMarkSections (const RemixOptions& options, std::string* errOut = nullptr,
                                const sc::remix::Analysis* known = nullptr);

    // Snapshot of the time-anchored state taken before an edit that inserts /
    // deletes / shortens / stretches timeline data: playhead and selection
    // (Application members) plus the active document's spectral selection,
    // user drawings, SCTT transcription segments and parameter tables. The
    // table rows are warped by the same edits as the audio, so they travel in
    // this snapshot too. commitTimeAnchoredToPatch stores both this snapshot
    // and the post-edit state into p so undo/redo can restore them together
    // with the audio.
    struct TimeAnchoredState
    {
        double playhead = 0.0;
        juce::Range<double> selection { 0, 0 };
        SpectralSelection spectralSel;
        std::vector<DrawingItem> drawings;
        std::vector<ScttSegment> scttSegments;
        std::vector<sc::tables::TableData> tables;
        sc::music::Sheet music;         // issue #225
        sc::session::Session session;   // issue #21
        std::vector<sc::issues::Place> issuePlaces;   // issue #258
        sc::csec::SectionList sections;               // issue #283
        std::vector<sc::report::Place> reportPlaces;  // issue #311
    };

    TimeAnchoredState captureTimeAnchored () const;
    void commitTimeAnchoredToPatch (const TimeAnchoredState& before, Patch& p);
    /** The end of an edit that changed the duration of a range: everything tied
        to the timeline follows `warp`, `editedNow` (the range's new place) is
        selected, and the edit's undo step (recorded since undoDepthBefore)
        takes both states. */
    void followTimeWarp (FileDoc& d, const sc::TimeWarp& warp, juce::Range<double> editedNow,
                         const TimeAnchoredState& before, std::vector<Marker> markersBefore,
                         std::vector<SavedSpectralSelection> savedSelBefore, size_t undoDepthBefore);
    /** Replaces the range by audio of another length, with everything tied to the
        timeline following (seconds from the range's start, old -> new and back).
        One undo step called `label`. */
    bool replaceRangeAndFollow (juce::Range<int64_t> range, const std::vector<std::vector<float>>& newData,
                                const juce::String& label, std::function<double (double)> forward,
                                std::function<double (double)> inverse, std::string* errOut);
    /** Sessions: after a layout change that moved the main file (moved, or
        pushed by a file inserted in front of it), what touches it follows it
        and the last undo step records that too. */
    void followMainFile (FileDoc& d, const sc::session::Clip& mainBefore,
                         const TimeAnchoredState& anchoredBefore,
                         const std::vector<Marker>& markersBefore,
                         const std::vector<SavedSpectralSelection>& savedSelBefore);

    /** Filter EQ: FFT-based zero-phase curve equaliser on the active spectral
        selection region, or on the time selection if there is one, or over
        the whole file when nothing is selected. pts must be sorted by
        ascending frequency; a flat curve is a no-op. One undoable step. */
    bool applyFilterEq (const std::vector<sc::eq::EqPoint>& pts,
                        std::string* errOut = nullptr);

    /** Envelope: per-sample amplitude curve over time on the active spectral
        selection region, or on the time selection if there is one, or over
        the whole file when nothing is selected. The curve's time axis starts
        at 0 seconds at the target range start; pts must be sorted by
        ascending time and a flat curve is a no-op. One undoable step. */
    bool applyEnvelope (const std::vector<sc::env::EnvPoint>& pts,
                        std::string* errOut = nullptr);

    /** Effects > Generate ...: replaces the active spectral selection region,
        or the time selection if there is one; with neither present it inserts
        durationSecs of generated signal at the playhead. Each call is a
        single undoable step. */
    bool generateSilence (double durationSecs, std::string* errOut = nullptr);
    bool generateNoise (sc::NoiseType type, float intensity,
                        double durationSecs, std::string* errOut = nullptr);
    bool generateTone (const std::vector<sc::ToneSpec>& tones, sc::WaveShape shape,
                       double durationSecs, std::string* errOut = nullptr);

    /** Executes the configured "Split Spectral Selection" (F12): for every
        input -> destination pair in settings.splitConfig, the selected band
        content is extracted from the input channel with a trapezoidal
        frequency blend (25% ramps top and bottom, 50% intact middle) and the
        estimated per-frame noise floor subtracted; it is then mixed into the
        destination channel - an existing channel mixes in place, a number
        above the current count creates a new channel on first use. The input
        channels keep everything outside the selection and get synthetic noise
        at the estimated floor level inside it, so that original + extracted ~=
        the pre-edit signal with no sharp spectral edge. Pairs are applied in
        configured order; one undoable step (new channels and rewritten
        originals together). Returns false with *errOut set when there is no
        selection or no usable configuration. */
    bool splitSpectralSelectionConfigured (std::string* errOut = nullptr);
#if defined(SC_ENABLE_AI) && SC_ENABLE_AI
    // BLOCKING — call from a worker thread. Applies AI noise suppression
    // (denseunet or DeepFilterNet2/3, selected by modelId) to the current
    // selection on the visible channels. attenLimDb / df3PostFilter only apply
    // to the DeepFilterNet models. Returns false and fills errOut on failure/
    // cancellation; nothing is modified in that case.
    // autoDownload = false: never download; fail with a manual-install hint
    // when the model is not already present.
    /** copyNoise: when true, one new channel is appended per processed
        (visible) channel holding only the estimated noise — original minus
        enhanced — over the selection range; the enhanced signal stays in the
        existing channels. One undoable step covers both changes. */
    bool noiseSuppress (const std::string& modelId, const std::string& device,
                        float attenLimDb = 0.f, bool df3PostFilter = false,
                        std::function<bool(float)> onProgress = nullptr,
                        std::string* errOut = nullptr,
                        bool autoDownload = true, bool copyNoise = false);

    // BLOCKING — call from a worker thread. Transcribes the WHOLE file with
    // Whisper (modelId selects the model; language "auto" or a BCP-47 code;
    // translate = true converts to English). Segments are stored in the active
    // document's SCTT data. Returns false and fills errOut on failure.
    // fast = true uses greedy decoding (~2x faster than beam search, slightly
    // lower accuracy); false keeps the default beam size of 5.
    // Runs on CPU via the prebuilt whisper.cpp b5454 binaries (no device choice).
    bool transcribe (const std::string& modelId, const std::string& language,
                     bool translate, bool fast,
                     std::function<bool(float)> onProgress = nullptr,
                     std::string* errOut = nullptr,
                     bool autoDownload = true);

    // Strict integer text for a batch-transcription channel option: an
    // optional sign followed by at most 9 digits. "0" and negative values are
    // valid — they mean "mix all channels".
    static bool parseChannelText (const juce::String& text, int& out);

    // Picks the channels a batch transcription should analyse for one file:
    // channel <= 0 mixes every channel together; channel >= 1 selects that
    // single (1-based) channel. Returns false with errOut set when the number
    // is out of range for the file.
    static bool pickBatchChannels (int numFileChans, int channel,
                                   std::vector<int>& outChans, std::string& errOut);

    // BLOCKING — call from a worker thread. Transcribes every .wav file in
    // `folder` (recursively) WITHOUT opening it in the editor: each file is
    // loaded headlessly, reduced to mono (see pickBatchChannels for which
    // channels are mixed), transcribed with Whisper, and its SCTT chunk
    // replaced in place on disk (all other RIFF chunks preserved).
    // skipExisting = true leaves files that already carry an SCTT chunk alone.
    // channel: 1-based channel number to analyse; <= 0 mixes all channels.
    // onProgress reports overall 0..1; onStatus is called before each file;
    // cancelOut, when set, stops the run after the current file. Returns false
    // (and fills errOut) only for setup failures such as "no WAV files found";
    // per-file problems are tallied in summaryOut instead.
    bool batchTranscribeFolder (const juce::File& folder,
                                const std::string& modelId,
                                const std::string& language, bool translate,
                                bool fast, bool skipExisting, int channel = 1,
                                std::function<bool(float)> onProgress = nullptr,
                                std::function<void(const juce::String&)> onStatus = nullptr,
                                std::atomic<bool>* cancelOut = nullptr,
                                BatchTranscribeSummary* summaryOut = nullptr,
                                std::string* errOut = nullptr,
                                bool autoDownload = true,
                                sc::MetaSaveTarget metaTarget = sc::MetaSaveTarget::Auto);
#endif

    // BLOCKING — call from a worker thread. Runs the Python script `script`
    // (whose on-disk text is first replaced by `scriptText`) against the
    // current selection, or the whole file when nothing is selected.
    // pythonCmd is the interpreter command found by sc::py::findPython
    // (e.g. "python" or "py -3"). The script receives a float32 WAV of the
    // range plus a metadata JSON and writes back an output WAV with the same
    // rate/channels/length (the result replaces that range in place and is
    // undoable) and/or a result.json (markers, text, measures, tables: see
    // sc::py::resultContractText; out.wav is optional when result.json
    // exists). onProgress reports 0..1 (excluding the final mipmap rebuild)
    // and returning false cancels (killing the child's process tree). A
    // sc::py::ScopedScriptRunCapture on the calling thread imposes its
    // RunOptions (timeout) and receives the run report (SHA-256, exit code,
    // outputs, result.json).
    bool runPythonScript (const juce::File& script, const juce::String& scriptText,
                          const std::string& pythonCmd,
                          std::function<bool(float)> onProgress = nullptr,
                          std::string* errOut = nullptr);

    void undoStep(); void redoStep();
    // Batched variants used by the History tab: apply up to n patches in one
    // go with a single mipmap rebuild at the end (fast for long jumps).
    void undoSteps (int n); void redoSteps (int n);

    // Lazy audio device initialisation. The expensive WASAPI enumeration/open
    // is deferred out of the startup path: startAudioInitAsync() runs it on a
    // worker thread (kicked off right after the window appears, and/or by the
    // first play request); ensureAudioReady() blocks until it has completed.
    bool audioDeviceReady() const;
    void startAudioInitAsync();
    /** True when the real output device must stay closed: the environment
        variable SC_NO_AUDIO_DEVICE is set (to anything but "0"), or the build
        defines SC_NO_AUDIO_DEVICE. The init then completes at once without a
        device (audioDeviceReady() turns true; play() is silent). Tests that
        need a real device skip when this is true. */
    static bool audioOutputDisabled();
    bool ensureAudioReady (int timeoutMs = -1);

    // Transport > Playback Device (issue #64). The names are the output
    // devices of the current device type (Windows Audio, CoreAudio, ALSA...),
    // empty while the output is not ready or disabled (SC_NO_AUDIO_DEVICE).
    juce::StringArray playbackDeviceNames() const;
    /** Name of the output device now open ("" when none). */
    juce::String currentPlaybackDeviceName() const;
    /** Chooses the output: a device name, or "" for the system default.
        Saves the choice, waits for the audio init, then opens the device (the
        system default when that name is not connected). Returns false when
        the device could not be opened; the choice is saved either way. */
    bool setPlaybackDevice (const juce::String& name);
    /** The device a name stands for: `preferred` when it is in `available`,
        otherwise "" (the system default). Pure; used by the init and tests. */
    static juce::String resolvePlaybackDevice (const juce::String& preferred,
                                               const juce::StringArray& available);

    /** Starts playback from the playhead. Issue #251: with a time selection
        (also a spectral selection's time range) and Loop off, Play plays the
        selection: from the playhead when it is inside it, otherwise from its
        start, and it stops at its end. `selectionPlayback` false (AI control's
        transport.play {from}, Play Notes) plays from the playhead to the end
        of the file. */
    void play (bool selectionPlayback = true);
    void stop(); void pause();
    /** Issue #251: tells the engine where playback stops on its own: the end
        of the time selection when the playhead is inside it, Loop is off and
        the last play() was a selection playback; else nowhere. Called by
        play(), setSelection() and toggleLoop(), and while playing by
        MainWindow's timer (the selection also changes through undo, edits and
        other documents). */
    void syncPlayEnd();
    // Toggle looping. When enabling, the loop range is taken from the current
    // selection (or the whole file if there is no selection).
    void toggleLoop();
    void setPlayhead (double t);

    bool isChannelVisible (int ch) const;
    void toggleChannelVisible (int ch);

    /** Playback mute from a click on a channel number in the tracks: a plain
        click toggles channel ch; `solo` (Ctrl+click, Cmd+click on macOS)
        mutes every other channel and unmutes ch - or unmutes them all when
        ch was already the only channel playing. Hidden channels count like
        the others (they still play). Notifies onStateChange. */
    void clickChannelMute (int ch, bool solo);

    // Add a marker: region spanning the current selection if there is one,
    // otherwise a point marker at the cursor.
    int addMarkerAtCursor();

    // Set by MainWindow: called when panels change shared state (settings, markers,
    // channels) so the main views can be re-synced.
    std::function<void()> onStateChange;

    // Set by MainWindow: opens the Markers - Folder panel detached into a
    // floating window (the Markers panel's Folder... button); if it is already
    // floating, just brings it to the front.
    std::function<void()> onShowMarkersFolder;

    // Set by MainWindow: sets both views' time window to [t0, t1]. Used by
    // ensureTimeRangeVisible() when a panel asks for something to be shown.
    std::function<void(double, double)> onSetTimeWindow;

    // Set by MainWindow: sets the spectrogram's local frequency axis to
    // [lo, hi] (used by ensureDrawingVisible()).
    std::function<void(double, double)> onSetSpectralFreqRange;

    // Set by MainWindow: returns the spectrogram's current local frequency
    // axis as {lo, hi} ({0, 0} when there is no view). Lets
    // ensureDrawingVisible() skip an axis change that would be a no-op.
    std::function<std::pair<double, double>()> getSpectralFreqRange;

    // Set by MainWindow: arms a new-drawing mode of the given kind on the
    // spectrogram (Drawing panel context menu / t,a,r,d shortcuts).
    std::function<void(DrawingItem::Kind)> onArmNewDrawing;

    // Set by MainWindow: refreshes the Drawing panel after its list changed.
    std::function<void()> onDrawingsChanged;

    // Set by MainWindow: refreshes the Tables panel and re-lays out the main
    // area (the dedicated track appears/disappears with mode + visibility).
    std::function<void()> onTablesChanged;

    // Set by MainWindow: arms/disarms the click capture used by the Tables
    // panel's 1/2-point alignment. targetView 0 = waveform, 1 = spectrogram,
    // negative disarms both views.
    std::function<void(int)> onArmTableAlignClick;

    // Set by MainWindow: called whenever setPlayhead() moves the cursor, so both
    // views always show the same playhead position.
    std::function<void(double)> onPlayheadChanged;

    // Set by MainWindow: fired before a document is destroyed, so panels can
    // drop state that belongs to it (e.g. snapshots stored from that file).
    std::function<void(const FileDoc&)> onFileClosed;

    // Set by MainWindow (issue #171): the time segments of the Frequency
    // Analysis panel's stored curves that are shown and come from the active
    // file, drawn over the tracks in their buttons' colours
    // (sc::ind::storedRangesForView). Empty while the panel is closed.
    std::function<std::vector<sc::ind::StoredRange>()> storedCurveRanges;

    // Set by MainWindow: called right after [a, b] seconds were deleted from d
    // (the audio patch is already recorded). Lets shared UI state - the FFT
    // snapshot slots - record its before/after into the patch and adjust.
    // preserveExistingBefore: when one edit deletes two ranges (trim), the
    // second call must keep the original pre-deletion state recorded by the
    // first call instead of overwriting it.
    std::function<void(FileDoc*, double, double, Patch&, bool)> onTimeRangeDeleted;

    // Set by MainWindow: called after an edit changed the duration of a part of
    // d (Time Stretch, Content Aware Time Scale), so FFT snapshot slots can
    // follow and be re-recorded.
    std::function<void(FileDoc*, const sc::TimeWarp&, Patch&)> onTimeWarped;

    // Set by MainWindow: called after len seconds were inserted at time a in d
    // (paste, generate-insert, length-changing Python scripts), so FFT
    // snapshot slots can be shifted and re-recorded.
    std::function<void(FileDoc*, double, double, Patch&)> onTimeRangeInserted;

    // Set by MainWindow: called after an undo (!isRedo) or redo (isRedo)
    // applied a patch with side state to d, so shared UI state is restored too.
    std::function<void(FileDoc*, const Patch&, bool)> onPatchSideStateRestored;

    // Set by MainWindow: fired after open/switch/close so the UI can adapt
    // (reset views to the new file, push its state into every panel).
    std::function<void()> onActiveDocChanged;
    // Set by MainWindow: fired by activate() while the views still show the
    // document being left (before any state switches), so its Editor tab can
    // keep a picture of it.
    std::function<void()> onBeforeActiveDocChange;

private:
    // Session files (issue #301), see saveSessionFiles.
    void becomeSessionFile (FileDoc& d);
    void noteSessionFileSaved (FileDoc& d, int index, const juce::File& written, uint64_t hash, bool ownCopy);
    void noteMainFileSaved (FileDoc& d, const juce::File& written);
    /** Clip `index` differs from its file on disk. */
    static bool sessionFileEdited (const FileDoc& d, int index);
    bool writeSessionFileAs (FileDoc& d, int index, const juce::File& target);

    // View > Hide Selection (issue #265): what the selection was when it was
    // hidden (document, time range, shapes); a different one shows again.
    std::vector<double> selectionFingerprint() const;
    mutable bool selectionHidden_ = false;
    std::vector<double> hiddenFingerprint_;

    // The notes' playback (Max's comment on PR #227).
    struct MusicPlayback
    {
        bool active = false;
        int docId = -1;
        double end = 0.0;       // the last note's release end (s)
        bool wasLooping = false;
    } musicPlayback_;

    std::unique_ptr<sc::control::ControlState> control_;
    // Set first thing in the destructor: workers waiting for a message-thread
    // commit (AI ops, Python) give up instead of deadlocking while the
    // destructor joins the AI-control jobs.
    std::atomic<bool> destroying_ { false };

    // Lazy audio init state. audioInitThread is joined in the destructor so a
    // pending worker can never outlive the AudioDeviceManager it initialises.
    std::atomic<bool> audioInitStarted { false };
    std::atomic<bool> audioDeviceIsReady { false };
    mutable std::mutex audioInitLock;
    std::condition_variable audioInitCv;
    std::thread audioInitThread;
    // Opens the playback device `preferred` (issue #64), or the system default
    // when it is "" or not connected; returns JUCE's error text ("" = done).
    // Runs on the audio init worker, then on the message thread (play()'s
    // self-heal, setPlaybackDevice).
    juce::String openPlaybackDevice (const juce::String& preferred);

    // Recording session state (see startRecording/stopRecording).
    FileDoc* recDoc_ = nullptr;      // document being recorded into (validated on every tick)
    std::vector<float> recTmpBuf_;   // scratch for pulled frames
    // Issue #237: the take in the file's layout and rate, frames not written
    // yet (the audio thread was busy), and the samples the take overwrote
    // (one row per channel, from recording.startFrame: its undo step).
    sc::rec::StreamResampler recResampler_;
    std::vector<float> recPending_;
    std::vector<std::vector<float>> recSaved_;
    int64_t recSavedFrames_ = 0;
    // Issue #299: the views follow the take at the pace they can be drawn at.
    sc::rec::RefreshPacer recPacer_ { 1000.0 / kRecTicksPerSec };
    bool recViewsHeld_ = false;
    bool recNotDrawn_ = false;       // audio written since the views were last refreshed
    double recFollowEdge_ = 0.0;     // where the take was up to at the last window step (s)
    static constexpr int kRecTicksPerSec = 25;
    /** Where the take is up to in the document, in seconds. */
    double recordingEdge (const AudioEngine& eng) const;
    /** Writes `frames` frames (the document's layout) where the take is up
        to; false when the engine refused (the rest stays in recPending_). */
    bool writeRecFrames (FileDoc* d, const float* data, int64_t frames);

    void loadSettings();   // restore persisted session settings from recentStore
    /** The channel count colourMap was last set for (syncColourMapToFile,
        issue #293): 2 for a stereo file, 0 for any other or none, -1 before
        the first time. */
    int colourMapStereo_ = -1;
    /** Whether the active file has 2 channels (the Stereo Pan maps' files). */
    bool activeFileIsStereo();
    /** colourMap and the engine's map for the active file. */
    void applyColourMapForFile();

    // Restores the non-audio state recorded in a patch (see Patch::hasSideState).
    void restorePatchSideState (FileDoc* d, const Patch& p, bool isRedo);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Application)
};
