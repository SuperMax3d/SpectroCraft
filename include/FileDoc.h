#pragma once
// SpectroCraft - per-file document state
#include <JuceHeader.h>
#include "AudioEngine.h"
#include "MarkerManager.h"
#include "SavedSelections.h"
#include "ScaleCalibration.h"
#include "ScttChunk.h"
#include "BkdkChunk.h"
#include "FileMeta.h"
#include "UndoManager.h"
#include "Session.h"
#include "SoundModel.h"
#include "MusicSheet.h"
#include "IssueTracker.h"   // Window > Issues (issue #258)
#include "Report.h"         // Window > Report (issue #311)
#include "CollapsibleSections.h"   // collapsible sections on the time axis (issue #283)
#include "FileWatch.h"
#include "RiffInfo.h"

/** FileDoc::metaDirty: a bool that also counts how often it was set. Every
    assignment of true bumps a change counter, so an asynchronous save can
    take a snapshot before it starts and, when it completes, clear the flag
    only if nothing was modified meanwhile (clearIfUnchangedSince). Plain
    `metaDirty = true/false` and `if (metaDirty)` keep working unchanged. */
class MetaDirtyFlag
{
public:
    MetaDirtyFlag& operator= (bool v) noexcept
    {
        if (v) ++changes;
        dirty = v;
        return *this;
    }
    operator bool() const noexcept { return dirty; }

    /** Snapshot to take (message thread) before starting a background save. */
    uint64_t changeCount() const noexcept { return changes; }

    /** Clears the flag unless it was set again after `snapshot` was taken. */
    void clearIfUnchangedSince (uint64_t snapshot) noexcept
    {
        if (changes == snapshot) dirty = false;
    }

private:
    bool dirty = false;
    uint64_t changes = 0;
};

/** Everything that belongs to one loaded audio file: its audio data, markers,
    edit history and the UI cursor/selection. Multiple FileDocs can be open at
    once; Application keeps track of which one is active. */
class FileDoc
{
public:
    FileDoc();
    /** A document that takes over `reuseId` (File > Reload File keeps the
        document's id for the AI control's clients). */
    explicit FileDoc (int reuseId);

    /** Stable, process-unique document id (AI control protocol "doc"):
        never reused, unlike the index in Application::docs, which shifts
        when a document is closed. */
    const int id;

    juce::String name;                 // display name (file name)
    juce::File file;                   // full path
    /** The file on disk (issue #70): its stamp when the app last read or
        wrote it, a change the user chose to ignore (that exact stamp), and
        what the last check found (MainWindow::checkDiskStates). */
    sc::files::DiskStamp diskStamp;
    double diskStampAtMs = 0.0;        // when it was taken (sc::files::nowMs): older checks are stale
    std::optional<sc::files::DiskStamp> diskIgnored;
    sc::files::DiskState diskState = sc::files::DiskState::same;
    /** Movie whose picture the Video window shows for this document: the
        opened file when it may carry video (sc::isVideoPictureCandidate).
        Kept when the audio is saved under another name, so the picture
        still follows after "Save As" to WAV. */
    juce::File videoFile;
    AudioEngine engine;                // loaded audio (streaming or in-memory)
    MarkerManager markers;             // per-file marker list
    ::UndoManager undo;                // per-file edit history

    double playhead = 0.0;             // UI cursor position (seconds)
    juce::Range<double> selection { 0, 0 };   // time-range selection (mirrors the spectral one's extent)
    SpectralSelection spectralSel;     // per-file spectral (time x frequency) selection
    std::vector<int> visibleChannels;  // sorted channel indices to display

    // Time window remembered while this document is open (seconds): switching
    // away and back restores the zoom instead of fitting the whole file.
    // viewEnd < 0 means "never zoomed" -> full file on restore.
    double viewStart = 0.0;
    double viewEnd = -1.0;

    /** True once the user has opened "Split Spectral Selection Configuration"
        for this file. Per-file-open state: Execute uses the saved split
        configuration only after it was configured at least once per open;
        otherwise it opens the configuration window first (no split). */
    bool splitConfigured = false;
    ScaleCalibration scale;            // physical-unit calibration (Scale form, Amplitude column)
    /** The default unit that was saved with the file (issue #325, Configuration
        > View > "Save the default unit in the files"): the file's own from
        then on, so Undo and the Scale form's Cancel bring this one back.
        Without a unit: none was. */
    ScaleCalibration keptUnit;

    /** Axis entries of this file (the Scale form): time / amplitude / frequency
        axes with their units, offset, scale, visibility and order. The session's
        display state is derived from them (sc::axes::applyEntries), and they are
        persisted with the file's metadata bundle when its other fields do not
        say the same. Empty = axesFrom (scale). */
    std::vector<sc::axes::Entry> axes;
    /** The axes the file's other fields stand for: the calibration `s`, the
        alternative references and the custom frequency factor as entries, the
        built-in defaults without any. */
    std::vector<sc::axes::Entry> axesFrom (const ScaleCalibration& s) const;

    /** Raw payload of the source file's "bkdk" RIFF chunk, kept so WAV
        saves can preserve it byte-for-byte. Empty when the source had none.
        Loading a file with this chunk auto-calibrates `scale` to Pascal using
        each channel's Calibration field, when every channel has a readable
        one (see src/FileDoc.cpp). */
    std::string originalBkdkPayload;

    /** WAV text metadata (File Info panel, issue #67): the LIST/INFO fields
        and the DISP title, read from the file and written back by every WAV
        save (and by Save Metadata). Editing them marks the document dirty. */
    sc::riffinfo::Values riffInfo;

    // Named spectral selections (Selection panel). Persisted automatically with
    // the file's metadata bundle (embedded SCMD chunk or .meta.json sidecar).
    std::vector<SavedSpectralSelection> savedSelections;

    /** Adds a named selection and marks the document metadata-dirty (the
        list no longer matches what is on disk). */
    void addSavedSelection (SavedSpectralSelection s)
    {
        savedSelections.push_back (std::move (s));
        metaDirty = true;
    }

    // Spectrogram drawings (Drawing panel): text, arrow, rectangle, oval and free
    // annotations in time x frequency coordinates. Persisted with the file's
    // metadata bundle like the saved selections.
    std::vector<DrawingItem> drawings;

    /** Names and folded state of the drawing groups and of the stored
        selection groups (Drawing / Selection panel), saved with the items. */
    ItemGroupList drawingGroups, selectionGroups;
    /** The group of each drawing / stored selection, in list order (0 = none). */
    std::vector<int> drawingGroupIds() const
    {
        std::vector<int> g;
        g.reserve (drawings.size());
        for (const auto& d : drawings) g.push_back (d.group);
        return g;
    }
    std::vector<int> selectionGroupIds() const
    {
        std::vector<int> g;
        g.reserve (savedSelections.size());
        for (const auto& s : savedSelections) g.push_back (s.group);
        return g;
    }

    // Tables panel: imported CSV tables with per-parameter alignment plus the
    // display mode (sc::tables::kModeWaveform...kModePanelOnly). Persisted
    // with the file's metadata bundle. The default draws them only inside
    // the Tables panel (issue #25).
    std::vector<sc::tables::TableData> tables;
    int tablesMode = sc::tables::kModePanelOnly;

    // Model panel (issue #40): the sound model learned from this file,
    // persisted with its metadata bundle ("soundModel").
    sc::model::Model soundModel;
    // Music Sheet panel (issue #225): the notes found in this file (or added
    // by hand), its tempo map and the sheet's settings, persisted with its
    // metadata bundle ("musicSheet").
    sc::music::Sheet musicSheet;
    // Issues panel (issue #258): the file's issues and their discussions,
    // persisted with its metadata bundle ("issues").
    sc::issues::IssueList issues;
    // Collapsible sections on the time axis (issue #283), their collapsed
    // state included, persisted with the metadata bundle
    // ("collapsibleSections"); warped by the remapFor* edits like markers.
    sc::csec::SectionList sections;
    // Report panel (issue #311): the file's reports (any number), their
    // pictures included, persisted with the metadata bundle ("reports"); the
    // places of their references and links warped by the remapFor* edits.
    sc::report::ReportSet reports;
    /** The views' shown time (the collapsed sections taken out), rebuilt
        when `sections` changed since the last call. */
    const sc::csec::Fold& timeFold() const
    {
        if (foldFrom_ != sections) { foldFrom_ = sections; fold_ = sections.fold(); }
        return fold_;
    }
    /** Stored analysis plots written by the mobile app (issue #73), kept as
        JSON and carried through saves (metadata key "storedPlots"). */
    juce::var storedPlots;
    /** Where the recording was made, written by the mobile app's sound map
        (metadata key "soundMapPoint": map, point, x, y, z, ...), carried
        through saves. */
    juce::var soundMapPoint;
    /** The microphone compensation the mobile app attached to its recording
        (issue #80; metadata key "micCompensation"), carried through saves. */
    juce::var micCompensation;

    /** Replaces the table list (and optionally the display mode) and marks
        the document metadata-dirty. */
    void setTables (std::vector<sc::tables::TableData> t, int* newMode = nullptr)
    {
        tables = std::move (t);
        if (newMode != nullptr) tablesMode = *newMode;
        metaDirty = true;
    }

    // Video window tracks: movies attached to this document with their time
    // offset and per-video picture adjustments (persisted with the metadata
    // bundle). Empty = no explicit tracks; when `videoFile` is set it is then
    // shown as a single implicit track at offset 0. `selectedVideoTrack` is
    // transient UI state (-1 = follow the topmost available track).
    std::vector<sc::VideoTrackData> videoTracks;
    int selectedVideoTrack = -1;

    // Session (issue #21, experimental): other files placed on this
    // document's timeline. While active, `engine` holds the composite of
    // every file (see include/Session.h) and saves only the main file's
    // region (AudioEngine::setSaveRegion). `pendingSession` is the session
    // entry read from the metadata at load; Application turns it into the
    // composite once the referenced files are read.
    sc::session::Session session;
    juce::var pendingSession;
    /** Session files (issue #301): this document is a "<name>.json" file,
        which holds its metadata and refers to every WAV file. `file` and the
        engine's file are the session file; the main WAV is
        session.clips[0].file, written only when its audio changed. */
    bool isSessionFile () const { return sc::session::isSessionFile (file); }
    /** Audio of the session's files was left unwritten by the last save (not
        now, a missing or locked file): the document is still unsaved. */
    bool sessionAudioUnsaved = false;
    /** load() of a session file could not read the main WAV: the engine holds
        silence of its length (Application::openSessionOf marks the clip). */
    bool mainFileMissing = false;
    /** Writes the session file `target`: the metadata bundle with every file
        as a reference, no audio. False when it cannot be written. */
    bool writeSessionFile (const juce::File& target) const;
    /** Mixdown (issue #301): this document's metadata given to `o`, a flat file
        in `folder`: everything on the timeline, scales and File Info texts; not
        the session, nor what belongs to one recording (sound map point,
        microphone compensation, stored plots). */
    void copyMetadataTo (FileDoc& o, const juce::File& folder) const;
    /** A session of the main file alone covers the document again after an
        edit made outside the session's layouts: audio pasted or recorded past
        its end, channels added, or an undo past the moment it became a
        session file (issue #301). True when something changed. */
    bool fitLoneMainFile ();

    /** Points the engine's save region at the main file's own region while a
        session is active (whole content otherwise), and its playback routing
        at the session's tracks. Call after every change of `session`. */
    void applySessionSaveRegion ();
    /** contentVersion() at the last check of the session's linked copies
        (Application::syncLinkedSessionFiles). */
    int64_t linkCheckVersion = -1;
    /** numSamples() at that check: a change of length since is a cut or an
        insertion, not an edit in place (repeated files, issue #273). */
    int64_t linkCheckSamples = -1;

    /** Replaces the track list and marks the document metadata-dirty.
        `newSelection` (optional pointer) updates the transient selection. */
    void setVideoTracks (std::vector<sc::VideoTrackData> t, int* newSelection = nullptr)
    {
        videoTracks = std::move (t);
        if (selectedVideoTrack >= (int) videoTracks.size()) selectedVideoTrack = -1;
        if (newSelection != nullptr) selectedVideoTrack = *newSelection;
        metaDirty = true;
    }

    // Whisper transcription segments. Embedded mode: RIFF "SCTT" chunk inside
    // the WAV; external mode: the "transcription" key of .meta.json. Shown in
    // the Transcription panel, never in the Markers panel.
    ScttData sctt;
    void setTranscription (std::vector<ScttSegment> segs)
    {
        sctt.segments = std::move (segs);
        refreshScttJson ();
        metaDirty = true;   // transcription is per-file metadata
    }

    /** Sessions (issue #21): the main file moved by `dt` seconds from
        [a, b]. Everything time-anchored that touches that span - markers,
        saved and active spectral selections, drawings, tables, transcription
        segments - moves with it; the rest stays on the timeline. */
    void shiftTimeAnchoredTouching (double a, double b, double dt);

    /** Remap every time-anchored piece of this document's state after the
        range [a, b] seconds has been removed from the audio: markers,
        saved spectral selections and the active spectral selection are
        adjusted with their own adjustForDeletion; user drawings and SCTT
        segments are warped through W(t) = t (t<a), a (a<=t<b),
        t-(b-a) (t>=b); SCTT segments fully inside [a, b] are dropped.
        Called after the audio edit has been applied. */
    void remapForDeletion (double a, double b);

    /** Same for an insertion of len seconds at time a: W(t) = t (t<a),
        t+len (t>=a). Shapes straddling the insertion point are split.
        Called after the audio edit has been applied. */
    void remapForInsertion (double a, double lenSecs);

    /** Same for stretching [a, bOld] seconds to [a, bNew]: W(t) = t (t<a),
        a+(t-a)*(bNew-a)/(bOld-a) inside the range, t+(bNew-bOld) after it.
        Called after the audio edit has been applied. */
    void remapForStretch (double a, double bOld, double bNew);

    // ---- Unified metadata storage -----------------------------------------
    // Where this file's metadata bundle lives. Detected on load: an existing
    // .meta.json (or legacy sidecar) means external, embedded RIFF chunks mean
    // embedded; a WAV without any, and a new document, take defaultMetaMode()
    // (issue #119), any other format is external.
    sc::MetaMode metaMode = defaultMetaMode();

    /** The mode of new documents and of WAV files opened without metadata:
        the user's choice in File > Metadata with no file open (issue #119),
        embedded until then. Process-wide; Application sets it from the
        settings. */
    static void setDefaultMetaMode (sc::MetaMode m) noexcept;
    static sc::MetaMode defaultMetaMode() noexcept;

    /** True when this document's non-audio state (markers, saved selections,
        calibrations, analysis settings, transcription) differs from what is
        on disk. Set by the mutation entry points; cleared whenever the
        metadata is written to disk (Save / Save As / Save Metadata /
        storage-mode switch). load() ends with it false. A background save
        must not clear it with a plain `= false` (an edit made while it ran
        would be marked clean): snapshot metaDirty.changeCount() before the
        save and call metaDirty.clearIfUnchangedSince() when it completes. */
    MetaDirtyFlag metaDirty;

    // Per-file copies of the session-wide display state, persisted with the
    // bundle (restored into the session when this doc becomes active).
    sc::FreqAnalysisState freqAnalysis;   // Frequency Analysis panel settings
    sc::AltRefState altRef;               // axis reference calibrations

    // True when the loaded file actually carried these categories in its
    // metadata. When false, Application inherits the current session state
    // so opening a fresh file does not reset the user's display settings.
    bool haveStoredFreqAnalysis = false;
    bool haveStoredAltRef       = false;

    /** Serialises the current bundle WITHOUT transcription - exactly the
        payload of an embedded SCMD chunk. Empty string when there is nothing
        worth embedding (the chunk is then omitted). */
    std::string buildScmdJson () const;

    /** Serialises the full bundle INCLUDING transcription - the contents of
        the external .meta.json sidecar. */
    std::string buildMetaJson () const;

    /** Applies a parsed bundle to this document (markers, selections, scale,
        reference calibrations, analysis settings, video tracks and
        transcription). */
    void applyBundle (const sc::MetaBundle& b);

    /** Writes "<target>.meta.json" with the current full bundle. Returns false
        when target is empty or the file cannot be written. */
    bool writeMetaSidecar (const juce::File& target) const;

    /** Loads audio + all metadata (unified detection: .meta.json > legacy
        sidecars > embedded RIFF chunks). onProgress (optional) receives 0..1
        as the load advances; safe to call from a background thread. If cancel
        points at an atomic set to true, loading stops at a checkpoint and
        false is returned with no state committed to this doc. */
    bool load (const juce::File& f, std::function<void(float)> onProgress = nullptr,
               const std::atomic<bool>* cancel = nullptr);

private:
    /** load() of a session file (issue #301): the main WAV's audio (silence
        when it is missing) and the session's own metadata. */
    bool loadSessionFile (const juce::File& f, std::function<void(float)> onProgress, const std::atomic<bool>* cancel);
    /** The metadata bundle as it is now, with paths relative to `folder`. */
    sc::MetaBundle currentBundle (const juce::File& folder) const;
    std::string scttJson;              // serialized form for WAV saves (kept in sync)
    void refreshScttJson () { scttJson = sctt.empty () ? std::string() : scttToJson (sctt); }
    mutable sc::csec::SectionList foldFrom_;   // timeFold()'s cache (issue #283)
    mutable sc::csec::Fold fold_;

    JUCE_DECLARE_NON_COPYABLE (FileDoc)
};
