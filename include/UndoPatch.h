#pragma once
// SpectroCraft - Undo/redo patch record
#include <JuceHeader.h>   // juce::String (action name shown in the History tab)
#include "MarkerManager.h"       // Marker (side state for time-changing edits)
#include "AxisScale.h"           // sc::axes::Entry (the Scale form: axis edits)
#include "SavedSelections.h"     // SavedSpectralSelection (same)
#include "SpectralSelection.h"   // SpectralSelection (active spectral selection)
#include "DrawingItem.h"         // DrawingItem (user drawings on the spectrogram)
#include "ScttChunk.h"           // ScttSegment (transcription segments)
#include "Tables.h"              // sc::tables::TableData (same)
#include "Session.h"             // sc::session::Session (files of a session, issue #21)
#include "MusicSheet.h"          // sc::music::Sheet (notes and bar lines, issue #225)
#include "IssueTracker.h"        // sc::issues::Place (issues' places, issue #258)
#include "Report.h"              // sc::report::Place (reports' places, issue #311)
#include "CollapsibleSections.h" // sc::csec::SectionList (collapsible sections, issue #283)
#include <vector>
#include <array>
#include <cstdint>
#include <memory>

// Lightweight copy of an FFT snapshot slot's metadata (no curve data): enough
// to restore a stored frequency analysis after undo/redo, where the curve is
// recomputed from the restored audio.
struct SnapshotMeta
{
    double t0 = 0.0, t1 = 0.0;   // analysed time segment of the source file
    int n = 0;                   // FFT size (n == 0 => slot empty)
    bool shown = false;          // overlay visibility at capture time
    std::vector<int> chans;      // visible channels at store time
};

// Before/after state of one snapshot slot for a patch. `changed` is false when
// the edit did not touch this slot (both metas are then meaningless).
struct SnapshotSlotChange
{
    bool changed = false;
    SnapshotMeta before, after;
};

// Lightweight copy of a curve-snapshot slot's metadata (no series data):
// enough to restore a stored Freq/Amp-vs-Time or Amp-vs-Freq curve after
// undo/redo, where the series is recomputed from the restored audio.
struct CurveSnapshotMeta
{
    double t0 = 0.0, t1 = 0.0;   // analysed time segment of the source file
    int mode = -1;               // axis mode at store time (3..5); -1 => slot empty
    int track = 0;               // 0=Max, 1=Total (at store time)
    int smooth = 0;              // smoothing window in points: 0/3/5 (at store time)
    bool shown = false;
    std::vector<int> chans;      // visible channels at store time
};

// Before/after state of one curve-snapshot slot for a patch.
struct CurveSlotChange
{
    bool changed = false;
    CurveSnapshotMeta before, after;
};

struct Patch
{
    int64_t oldStart = 0;   // region replaced in the old buffer [oldStart, oldEnd)
    int64_t oldEnd = 0;
    std::vector<std::vector<float>> oldData;  // per-channel data that was removed (for undo)
    std::vector<std::vector<float>> newData;  // per-channel data that was inserted (for redo)
    int64_t lengthDelta = 0;                  // newTotal - oldTotal
    /** A same-length edit kept as ONE version (undo memory): undo and redo
        swap oldData with the buffer's [oldStart, oldEnd) instead of storing
        both the old and the new samples. oldData then holds, for each
        channel of swapChannels, the version that is not in the buffer (the
        old samples while the step is done, the new ones once it is undone);
        newData stays empty and channels the edit left alone are not stored. */
    bool inPlace = false;
    std::vector<int> swapChannels;

    /** A whole-file step that changes the rate, the channel count or the
        length (Resample, issue #127), also kept as ONE version: swapBuffer is
        the whole file that is not in the engine (the old one while the step
        is done, the new one once it is undone), with its channel count,
        frames per channel and rate. Undo and redo exchange it with the
        engine's buffer without copying samples. oldData / newData stay
        empty. */
    bool wholeSwap = false;
    std::shared_ptr<juce::AudioBuffer<float>> swapBuffer;
    int swapChans = 0;
    int64_t swapTotal = 0;
    double swapRate = 0.0;

    /** Bytes of audio the step holds (the undo history's memory budget). */
    int64_t audioBytes() const
    {
        int64_t b = 0;
        for (const auto& c : oldData) b += (int64_t) c.size() * (int64_t) sizeof (float);
        for (const auto& c : newData) b += (int64_t) c.size() * (int64_t) sizeof (float);
        if (swapBuffer != nullptr)
            b += (int64_t) swapBuffer->getNumChannels() * (int64_t) swapBuffer->getNumSamples() * (int64_t) sizeof (float);
        return b;
    }
    // Channel-count change carried by this patch (both zero => unchanged).
    // Used by edits that add or remove channels, e.g. "Paste to New
    // Channel(s)" adds the clipboard's channels: newData then has one entry
    // per channel of the NEW count and oldData covers only the OLD ones.
    int oldChans = 0;
    int newChans = 0;
    // Sample-rate change carried by this patch (both zero => unchanged).
    // Used by edits that replace the whole file at a different rate, e.g.
    // Super Resolution's "overwrite current file" output mode: newData is
    // stored at the NEW rate and oldData at the OLD one.
    double oldRate = 0.0;
    double newRate = 0.0;

    // Human-readable action name shown in the History tab, e.g. "Deleted samples".
    juce::String description;

    // Provenance (AI control journal, History tab details), set by
    // UndoManager::record: a per-document monotonic sequence number, the wall
    // clock time, the operation (command id or recorded step type), its
    // parameters (JSON, metadata only) and who asked ("menu", "api:<client>",
    // "cli").
    int64_t seq = 0;
    int64_t timestampMs = 0;
    // Order across all documents (UndoManager's global budget drops the
    // oldest step first; wall-clock milliseconds can tie).
    int64_t recordOrder = 0;
    juce::String opId;
    juce::var params;
    juce::String source;

    // Non-audio state affected by the edit. Deleting a time range also shifts
    // / trims / drops markers, stored frequency analyses (FFT snapshot slots)
    // and named spectral selections of that file; their before/after states
    // are recorded here so undo/redo restores them together with the audio.
    // hasSideState is false for edits that only touch audio data.
    bool hasSideState = false;
    std::vector<Marker> oldMarkers, newMarkers;
    std::vector<SavedSpectralSelection> oldSavedSel, newSavedSel;

    // Time-anchored state for edits that insert / delete / shorten / stretch
    // timeline data (del, trim, paste, generate-insert, length-changing
    // Python scripts, overwrite-mode stem separation / super resolution):
    // playhead, selection, the active spectral selection, user drawings and
    // SCTT transcription segments. hasTimeAnchored is false for edits that do
    // not shift existing timeline content (appends at the end, same-length
    // effects, ...).
    bool hasTimeAnchored = false;
    double oldPlayhead = 0.0, newPlayhead = 0.0;
    juce::Range<double> oldSel { 0, 0 }, newSel { 0, 0 };
    SpectralSelection oldSpecSel, newSpecSel;
    std::vector<DrawingItem> oldDrawings, newDrawings;
    // A drawing moved or resized in the spectrogram: only the drawings change
    // (no audio, no playhead or selection), restored on undo/redo.
    bool hasDrawingState = false;
    std::vector<ScttSegment> oldScttSegs, newScttSegs;
    // Parameter tables: their sample rows are warped by the same edits
    // (stretch / delete / insert), so undo/redo must restore them too.
    std::vector<sc::tables::TableData> oldTables, newTables;
    // The music sheet's notes and bar lines (issue #225), warped by the same edits.
    sc::music::Sheet oldMusic, newMusic;
    // The issues' places (issue #258), warped by the same edits; only the
    // places come back (a description or a comment changed since stays).
    std::vector<sc::issues::Place> oldIssuePlaces, newIssuePlaces;
    // The collapsible sections (issue #283), moved by the same edits like the markers.
    sc::csec::SectionList oldSections, newSections;
    // The places of the reports' references and links (issue #311), warped by
    // the same edits; only the places come back (the reports' text stays).
    std::vector<sc::report::Place> oldReportPlaces, newReportPlaces;
    static constexpr int kSnapshotSlots = 8;
    std::array<SnapshotSlotChange, kSnapshotSlots> snapshotSlots {};
    // Same for the curve snapshots stored in the Freq/Amp analysis modes.
    std::array<CurveSlotChange, kSnapshotSlots> curveSlots {};

    // Axis entries before/after an edit made in the Scale form. Such an edit
    // changes no audio at all: oldData/newData stay empty and only the axis
    // state moves, which is what makes the step undoable from the History tab.
    bool hasAxisState = false;
    std::vector<sc::axes::Entry> oldAxes, newAxes;

    // Session layout before/after the step (issue #21): adding, moving or
    // removing a file, and every time-changing edit (which warps the files'
    // offsets). Restored with the audio on undo/redo.
    bool hasSessionState = false;
    sc::session::Session oldSession, newSession;

    /** Undone and redone together with the step recorded before it (one
        user action recorded as two steps: an edit of one copy of a session
        file, then the update of its other copies). */
    bool chainedToPrevious = false;
};
