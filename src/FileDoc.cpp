/**
 * SpectroCraft - per-file document state
 */

#include "FileDoc.h"
#include "VideoFrames.h"   // isVideoPictureCandidate
#include "Diagnostics.h"
#include <atomic>
#include <cmath>
#include <limits>

static int nextFileDocId ()
{
    static std::atomic<int> counter { 0 };
    return ++counter;   // documents may be built on worker threads (loadFileAsync)
}

static std::atomic<int>& defaultMetaModeStore ()
{
    static std::atomic<int> m { (int) sc::MetaMode::Embedded };
    return m;
}

void FileDoc::setDefaultMetaMode (sc::MetaMode m) noexcept { defaultMetaModeStore ().store ((int) m); }
sc::MetaMode FileDoc::defaultMetaMode () noexcept { return (sc::MetaMode) defaultMetaModeStore ().load (); }

FileDoc::FileDoc() : FileDoc (nextFileDocId ()) {}

FileDoc::FileDoc (int reuseId) : id (reuseId)
{
    // Wire this document's engine to its own undo history, marker list and
    // transcription data so edits are recorded per file and WAV saves embed
    // that file's markers (cue/adtl), segments (SCTT) and the unified bundle
    // (SCMD chunk) - or write a plain WAV in external mode.
    engine.setUndoManager (&undo);
    engine.setMarkersForSave (&markers.markers());
    engine.setScttForSave (&scttJson);
    engine.setMetaModeForSave (&metaMode);
    engine.setBkdkForSave (&originalBkdkPayload);   // preserve the source's bkdk chunk on WAV saves
    engine.setRiffInfoForSave ([this] () { return sc::riffinfo::buildInfoListPayload (riffInfo); },
                               [this] () { return sc::riffinfo::buildDispPayload (riffInfo); });
    engine.setScmdJsonForSave ([this] () { return buildScmdJson (); });
    engine.setSessionFileWriter ([this] (const juce::File& target) { return writeSessionFile (target); });
    markers.onChange = [this] { metaDirty = true; };
}

static double diagMb (juce::int64 bytes) { return std::round ((double) bytes / (1024.0 * 102.4)) / 10.0; }

bool FileDoc::load (const juce::File& f, std::function<void(float)> onProgress,
                    const std::atomic<bool>* cancel)
{
    if (sc::session::isSessionFile (f))
        return loadSessionFile (f, std::move (onProgress), cancel);   // issue #301

    // Diagnostic log: the path is written once here (doc.open), later events
    // refer to the document id.
    const double diagT0 = sc::diag::enabled() ? juce::Time::getMillisecondCounterHiRes() : 0.0;
    // The disk's stamp BEFORE reading (issue #70): a change made while the
    // file loads is reported afterwards rather than missed.
    const double stampAtMs = sc::files::nowMs();
    const auto stampAtLoad = sc::files::DiskStamp::of (f);
    if (!engine.loadFile (f, onProgress, cancel))
    {
        if (diagT0 > 0.0)
        {
            const bool cancelled = cancel != nullptr && cancel->load();
            sc::diag::event ("file.load", cancelled ? sc::diag::Level::info : sc::diag::Level::error,
                             { { "path", f.getFullPathName() }, { "ok", false }, { "cancelled", cancelled },
                               { "exists", f.existsAsFile() }, { "sizeMb", diagMb (f.getSize()) },
                               { "durMs", juce::roundToInt (juce::Time::getMillisecondCounterHiRes() - diagT0) } });
        }
        return false;
    }

    file = f;
    name = f.getFileName();
    videoFile = sc::isVideoPictureCandidate (f) ? f : juce::File();
    diskStamp = stampAtLoad;
    diskStampAtMs = stampAtMs;
    diskIgnored.reset();
    diskState = sc::files::DiskState::same;

    const bool embeds = sc::canEmbedMetadata (f);   // WAV, FLAC (issue #304)
    riffInfo = sc::riffinfo::readFromWav (f);   // File Info (issue #67); empty for other formats

    // ---- Detect where this file's metadata lives --------------------------
    // Priority: unified .meta.json > legacy sidecars (.markers.json /
    // .selections.json) > embedded RIFF chunks (WAV, FLAC). Other files can
    // only be external.
    const juce::File unified = sc::fileMetaSidecarPath (f);
    const juce::File legacyM  = juce::File (f.getFullPathName() + ".markers.json");
    const juce::File legacyS  = savedSelectionsSidecarPath (f);

    const bool haveUnified  = unified.existsAsFile ();
    const bool haveLegacyM  = legacyM.existsAsFile ();
    const bool haveLegacyS  = legacyS.existsAsFile ();
    const bool haveEmbedded = embeds && sc::wavHasMetadataChunks (f);

    if (haveUnified || haveLegacyM || haveLegacyS)
        metaMode = sc::MetaMode::External;
    else if (haveEmbedded)
        metaMode = sc::MetaMode::Embedded;
    else
        metaMode = embeds ? defaultMetaMode() : sc::MetaMode::External;   // issue #119

    // ---- Load each category from the best available source ----------------
    sc::MetaBundle unifiedB, scmdB;
    if (haveUnified)
        sc::parseBundle (unified.loadFileAsString (), unifiedB);   // corrupt = partial merge

    std::string scmdJson;
    if (embeds && readRiffChunkPayload (f, "SCMD", scmdJson))
        sc::parseBundle (scmdJson, scmdB);

    // Markers: unified > legacy sidecar > SCMD > cue/adtl.
    if (unifiedB.haveMarkers)
        markers.restore (unifiedB.markers);
    else if (!markers.loadSidecar (f))
    {
        if (scmdB.haveMarkers)
            markers.restore (scmdB.markers);
        else if (embeds)
            markers.loadFromWavFile (f, engine.sampleRate());
    }

    // Selections: unified > legacy sidecar > SCMD.
    savedSelections.clear ();
    selectionGroups = {};
    bool gotSelections = false;
    if (unifiedB.haveSelections)
    {
        savedSelections = unifiedB.selections;
        selectionGroups = unifiedB.selectionGroups;
        gotSelections = true;
    }
    else if (legacyS.existsAsFile () && deserialiseSavedSelections (legacyS.loadFileAsString (), savedSelections))
        gotSelections = true;

    if (!gotSelections && scmdB.haveSelections)
    {
        savedSelections = scmdB.selections;
        selectionGroups = scmdB.selectionGroups;
    }

    // Drawings: unified > SCMD (same precedence as the selections).
    drawings.clear ();
    drawingGroups = {};
    if (unifiedB.haveDrawings)
    {
        drawings = unifiedB.drawings;
        drawingGroups = unifiedB.drawingGroups;
    }
    else if (scmdB.haveDrawings)
    {
        drawings = scmdB.drawings;
        drawingGroups = scmdB.drawingGroups;
    }

    // Tables: unified > SCMD (same precedence as the drawings). The default
    // display mode draws them only inside the Tables panel.
    tables.clear ();
    tablesMode = sc::tables::kModePanelOnly;
    if (unifiedB.haveTables)
    {
        tables     = unifiedB.tables;
        tablesMode = unifiedB.tablesMode;
    }
    else if (scmdB.haveTables)
    {
        tables     = scmdB.tables;
        tablesMode = scmdB.tablesMode;
    }

    // Stored analysis plots (mobile app, issue #73): unified > SCMD.
    storedPlots = unifiedB.haveStoredPlots ? unifiedB.storedPlots : scmdB.storedPlots;
    soundMapPoint = unifiedB.haveSoundMapPoint ? unifiedB.soundMapPoint : scmdB.soundMapPoint;
    micCompensation = unifiedB.haveMicCompensation ? unifiedB.micCompensation : scmdB.micCompensation;

    // Sound model (Model panel): unified > SCMD.
    soundModel = {};
    {
        const juce::var& mv = unifiedB.haveSoundModel ? unifiedB.soundModel : scmdB.soundModel;
        if (mv.isObject())
            sc::model::Model::fromVar (mv, soundModel);
    }
    // Music sheet (issue #225): unified > SCMD.
    musicSheet = {};
    {
        const juce::var& mv = unifiedB.haveMusicSheet ? unifiedB.musicSheet : scmdB.musicSheet;
        if (mv.isObject())
            sc::music::Sheet::fromVar (mv, musicSheet);
    }

    // Issues (issue #258): unified > SCMD.
    issues = {};
    {
        const juce::var& iv = unifiedB.haveIssues ? unifiedB.issues : scmdB.issues;
        if (iv.isObject())
            sc::issues::IssueList::fromVar (iv, issues);
    }

    // Collapsible sections (issue #283): unified > SCMD.
    sections = {};
    {
        const juce::var& sv = unifiedB.haveSections ? unifiedB.sections : scmdB.sections;
        if (sv.isObject())
            sc::csec::SectionList::fromVar (sv, sections);
    }

    // Reports (issue #311): unified > SCMD.
    reports = {};
    {
        const juce::var& rv = unifiedB.haveReports ? unifiedB.reports : scmdB.reports;
        if (rv.isObject())
            sc::report::ReportSet::fromVar (rv, reports);
    }

    // Video tracks: unified > SCMD. A document opened from a video file has
    // no explicit list and falls back to its implicit `videoFile` track.
    if (unifiedB.haveVideoTracks)
        videoTracks = unifiedB.videoTracks;
    else if (scmdB.haveVideoTracks)
        videoTracks = scmdB.videoTracks;
    // A track recorded elsewhere (the mobile app) or a moved folder: find the
    // movie next to the audio by its relative path or name.
    sc::resolveVideoTracks (videoTracks, f.getParentDirectory());

    // Session (issue #21): unified > SCMD. Application builds the composite.
    session = sc::session::Session {};
    pendingSession = unifiedB.haveSession ? unifiedB.session
                     : (scmdB.haveSession ? scmdB.session : juce::var ());

    // Scale / reference calibrations / analysis settings: unified > SCMD.
    scale        = unifiedB.haveScale        ? unifiedB.scale
                   : (scmdB.haveScale        ? scmdB.scale        : ScaleCalibration {});
    altRef       = unifiedB.haveAltRef       ? unifiedB.altRef
                   : (scmdB.haveAltRef       ? scmdB.altRef       : sc::AltRefState {});
    freqAnalysis = unifiedB.haveFreqAnalysis ? unifiedB.freqAnalysis
                   : (scmdB.haveFreqAnalysis ? scmdB.freqAnalysis : sc::FreqAnalysisState {});
    haveStoredAltRef       = unifiedB.haveAltRef || scmdB.haveAltRef;
    haveStoredFreqAnalysis = unifiedB.haveFreqAnalysis || scmdB.haveFreqAnalysis;
    // The Scale form's axes, from where the scale comes from.
    axes = unifiedB.haveScale || unifiedB.haveAxes ? unifiedB.axes : scmdB.axes;

    keptUnit = ScaleCalibration {};

    // "bkdk" calibration chunk (if present): auto-calibrate to Pascal using
    // each channel's Calibration field. A single defined group applies to every
    // channel; the raw payload is kept so WAV saves preserve it byte-for-byte.
    // The calibration is applied only when EVERY channel has a readable value:
    // the 1.0 fallback would otherwise show dB-SPL figures for a fictitious
    // 1 Pa full scale, so the scale loaded from the metadata stays in place.
    originalBkdkPayload.clear();
    if (embeds)
    {
        std::string raw;
        if (readRiffChunkPayload (f, "bkdk", raw, false, true))
        {
            sc::BkdkData bk;
            if (sc::parseBkdkPayload (raw, bk))
            {
                originalBkdkPayload = raw;
                const int nch = engine.numChannels();
                std::vector<double> vals ((size_t) nch);
                bool allReadable = nch > 0;
                for (int i = 0; i < nch; ++i)
                {
                    vals[(size_t) i] = bk.calibrationFor (i);
                    allReadable = allReadable && bk.hasCalibrationFor (i);
                }

                if (allReadable)
                {
                    scale.unit = ScaleCalibration::Unit::Pascal;
                    scale.source = ScaleCalibration::Source::File;
                    bool same = true;
                    for (int i = 1; i < nch && same; ++i)
                        if (vals[(size_t) i] != vals[0]) same = false;
                    scale.fullScaleValue = vals.empty() ? 1.0 : vals[0];
                    scale.channelFullScale.clear();
                    if (!same && vals.size() > 1)
                        scale.channelFullScale = std::move (vals);
                }
            }
        }
    }

    if (!axes.empty ())
        sc::axes::completeStored (axes, scale);

    // Transcription: unified > SCTT chunk (legacy files may carry it embedded
    // even when other categories live in sidecars).
    sctt = ScttData {};
    if (unifiedB.haveTranscription)
        sctt = unifiedB.transcription;
    else if (embeds)
        readScttChunk (f, sctt);   // absent/corrupt chunks are ignored
    refreshScttJson ();

    playhead = 0.0;
    selection = { 0, 0 };
    visibleChannels.clear();
    for (int i = 0; i < engine.numChannels(); ++i)
        visibleChannels.push_back (i);
    undo.clear();

    // The restore() calls above fired the marker onChange hook while loading;
    // a freshly loaded document matches its own disk state, so start clean.
    metaDirty = false;

    if (diagT0 > 0.0)
    {
        const double ms = juce::Time::getMillisecondCounterHiRes() - diagT0;
        sc::diag::event ("doc.open", ms > 5000.0 ? sc::diag::Level::warn : sc::diag::Level::info,
                         { { "doc", id }, { "path", f.getFullPathName() },
                           { "fmt", f.getFileExtension().trimCharactersAtStart (".").toLowerCase() },
                           { "ch", engine.numChannels() }, { "sr", engine.sampleRate() },
                           { "durS", std::round (engine.duration() * 10.0) / 10.0 },
                           { "sizeMb", diagMb (f.getSize()) },
                           { "mode", juce::String (engine.fullyInMemory() ? "memory" : "stream") },
                           { "meta", juce::String (metaMode == sc::MetaMode::External ? "external" : "embedded") },
                           { "video", videoFile != juce::File() }, { "durMs", juce::roundToInt (ms) } });
    }
    return true;
}

std::vector<sc::axes::Entry> FileDoc::axesFrom (const ScaleCalibration& s) const
{
    sc::axes::Legacy lg;
    lg.scale = s;
    lg.specFreqScaleMode = altRef.freqScaleMode;
    lg.specFreqFactor    = altRef.freqFactor;
    for (const auto& r : altRef.altTimeRefs)
        lg.altTime.push_back ({ r.name, { r.refMain, r.altValue } });
    for (const auto& r : altRef.altFreqRefs)
        lg.altFreq.push_back ({ r.name, { r.refMain, r.altValue } });

    bool hadLegacy = false;
    auto migrated = sc::axes::migrateLegacy (lg, hadLegacy);
    if (hadLegacy) return migrated;
    auto built = sc::axes::defaults();
    for (auto& e : built)   // "no unit" may be the user's choice (issue #325)
        if (e.kind == sc::axes::Kind::Amplitude) e.source = s.source;
    return built;
}

sc::MetaBundle FileDoc::currentBundle (const juce::File& folder) const
{
    sc::MetaBundle b;
    b.markers      = markers.markers ();
    b.selections   = savedSelections;
    b.drawings     = drawings;
    b.selectionGroups = selectionGroups.liveSubset (selectionGroupIds ());
    b.drawingGroups   = drawingGroups.liveSubset (drawingGroupIds ());
    b.tables       = tables;
    b.tablesMode   = tablesMode;
    b.videoTracks  = videoTracks;
    // A document opened from a video file has one implicit track: materialise
    // it so saving as .wav keeps the reference and the video reappears on reopen.
    if (b.videoTracks.empty() && videoFile != juce::File())
        b.videoTracks.push_back ({ videoFile });
    sc::fillVideoRelativePaths (b.videoTracks, folder);
    b.scale        = scale;
    b.altRef       = altRef;
    b.axes         = sc::axes::toStore (axes, axesFrom (scale.source == ScaleCalibration::Source::Default ? ScaleCalibration {} : scale));
    b.freqAnalysis = freqAnalysis;
    if (session.active ())
        b.session = sc::session::toVar (session, folder);
    else if (pendingSession.isObject ())
        b.session = pendingSession;   // not opened as a session (files missing): keep the entry
    if (!soundModel.empty ())
        b.soundModel = soundModel.toVar ();
    if (!musicSheet.isDefault ())
        b.musicSheet = musicSheet.toVar ();
    if (!issues.empty ())
        b.issues = issues.toVar ();   // issue #258
    if (!sections.empty ())
        b.sections = sections.toVar ();   // issue #283
    if (!reports.empty ())
        b.reports = reports.toVar ();   // issue #311
    b.storedPlots = storedPlots;
    b.soundMapPoint = soundMapPoint;
    b.micCompensation = micCompensation;
    return b;
}

std::string FileDoc::buildScmdJson () const
{
    const auto b = currentBundle (engine.getFile ().getParentDirectory ());
    if (!b.hasContent ())
        return {};   // nothing worth embedding: omit the SCMD chunk entirely
    return sc::serialiseBundle (b, false);
}

std::string FileDoc::buildMetaJson () const
{
    auto b = currentBundle (engine.getFile ().getParentDirectory ());
    b.transcription = sctt;
    return sc::serialiseBundle (b, true);
}

// ---------------------------------------------------------------------------
// Session files (issue #301): "<name>.json"
// ---------------------------------------------------------------------------

bool FileDoc::writeSessionFile (const juce::File& target) const
{
    const juce::File folder = target.getParentDirectory ();
    auto b = currentBundle (folder);
    b.transcription = sctt;
    if (session.active ())
        b.session = sc::session::toVar (session, folder, engine.sampleRate ());
    juce::NamedValueSet header;
    header.set ("format", sc::session::kSessionFileFormat);
    header.set ("formatVersion", sc::session::kSessionFileVersion);
    if (!riffInfo.empty ())
    {
        auto* info = new juce::DynamicObject ();   // File Info's text fields
        for (const auto& [id, text] : riffInfo)
            if (text.isNotEmpty ())
                info->setProperty (id, text);
        header.set ("info", juce::var (info));
    }
    const std::string json = sc::serialiseBundle (b, true, &header);
    const sc::files::ScopedWrite own (target);          // never reported as a change on disk (issue #70)
    return target.replaceWithData (json.data (), json.size ());   // a temporary file, then swapped in
}

void FileDoc::copyMetadataTo (FileDoc& o, const juce::File& folder) const
{
    auto b = currentBundle (folder);
    b.session = juce::var ();
    b.transcription = sctt;
    b.haveVideoTracks = true;
    o.applyBundle (b);
    o.riffInfo = riffInfo;
    o.axes = axes;
}

bool FileDoc::loadSessionFile (const juce::File& f, std::function<void(float)> onProgress,
                               const std::atomic<bool>* cancel)
{
    const double stampAtMs = sc::files::nowMs ();
    const auto stampAtLoad = sc::files::DiskStamp::of (f);
    auto failed = [&] (const char* why)
    {
        if (sc::diag::enabled ())
            sc::diag::event ("file.load", sc::diag::Level::error,
                             { { "path", f.getFullPathName () }, { "ok", false }, { "exists", f.existsAsFile () },
                               { "why", juce::String (why) } });
        return false;
    };
    const juce::String text = f.loadFileAsString ();
    const juce::var root = juce::JSON::parse (text);
    sc::MetaBundle b;
    if (!root.isObject () || root.getProperty ("format", {}).toString () != sc::session::kSessionFileFormat
        || !sc::parseBundle (text, b))
        return failed ("not a session file");
    if ((int) root.getProperty ("formatVersion", 1) > sc::session::kSessionFileVersion)
        return failed ("written by a newer version");
    const auto main = sc::session::mainReferenceOf (b.session, f.getParentDirectory ());
    if (!main.valid)
        return failed ("no main file entry");

    // The main file's audio; silence of the same length when it cannot be
    // read (Application::openSessionOf marks it missing).
    mainFileMissing = !main.file.existsAsFile () || !engine.loadFile (main.file, onProgress, cancel);
    if (mainFileMissing)
    {
        if (cancel != nullptr && cancel->load ())
            return false;
        const int64_t len = std::max<int64_t> (1, main.wholeLength);
        if (len * main.channels > std::numeric_limits<int>::max ())
            return failed ("the main file is missing and too long to stand in for");
        const std::vector<std::vector<float>> silent ((size_t) main.channels, std::vector<float> ((size_t) len, 0.0f));
        if (!engine.initNew (main.channels, main.rate, &silent))
            return failed ("out of memory");
    }
    engine.setFile (f);

    file = f;
    name = f.getFileName ();
    videoFile = !mainFileMissing && sc::isVideoPictureCandidate (main.file) ? main.file : juce::File ();
    diskStamp = stampAtLoad;
    diskStampAtMs = stampAtMs;
    diskIgnored.reset ();
    diskState = sc::files::DiskState::same;
    metaMode = defaultMetaMode ();   // only used by a Save As to a WAV

    riffInfo.clear ();
    if (const auto* info = root.getProperty ("info", {}).getDynamicObject ())
        for (const auto& field : info->getProperties ())
            riffInfo[field.name.toString ()] = field.value.toString ();

    session = sc::session::Session {};
    pendingSession = juce::var ();
    storedPlots = soundMapPoint = micCompensation = juce::var ();
    videoTracks.clear ();
    originalBkdkPayload.clear ();   // stays in the main WAV, written back with it
    applyBundle (b);
    haveStoredAltRef = b.haveAltRef;
    haveStoredFreqAnalysis = b.haveFreqAnalysis;
    sc::resolveVideoTracks (videoTracks, f.getParentDirectory ());

    playhead = 0.0;
    selection = { 0, 0 };
    visibleChannels.clear ();
    for (int i = 0; i < engine.numChannels (); ++i)
        visibleChannels.push_back (i);
    undo.clear ();
    sessionAudioUnsaved = false;
    metaDirty = false;
    if (sc::diag::enabled ())
        sc::diag::event ("doc.open", sc::diag::Level::info,
                         { { "doc", id }, { "path", f.getFullPathName () }, { "fmt", "session" },
                           { "ch", engine.numChannels () }, { "sr", engine.sampleRate () },
                           { "durS", std::round (engine.duration () * 10.0) / 10.0 } });
    return true;
}

bool FileDoc::fitLoneMainFile ()
{
    if (!session.active () || session.clips.size () != 1 || session.numLanes () != 1)
        return false;
    auto& m = session.clips[0];
    const int ch = engine.numChannels ();
    const int64_t n = engine.numSamples ();
    if (m.repeats () || ch <= 0 || n <= 0)
        return false;
    const bool hidden = m.headLength > 0 || m.tailLength > 0;
    const int64_t offset = std::min (m.offset, n - 1);
    const int64_t length = m.tailLength > 0 ? m.length : n - offset;   // a trimmed end stays where it is
    if (length == m.length && offset == m.offset && session.laneChannels[0] == ch)
        return false;
    if (hidden && session.laneChannels[0] != ch)
        return false;   // its hidden parts have the former channels
    m.offset = offset;
    m.length = length;
    session.laneChannels[0] = ch;
    applySessionSaveRegion ();
    return true;
}

void FileDoc::applyBundle (const sc::MetaBundle& b)
{
    markers.restore (b.markers);
    savedSelections = b.selections;
    drawings        = b.drawings;
    selectionGroups = b.selectionGroups;
    drawingGroups   = b.drawingGroups;
    tables          = b.tables;
    tablesMode      = b.tablesMode;
    if (b.haveVideoTracks) videoTracks = b.videoTracks;   // absent key: keep current
    if (b.haveSession) pendingSession = b.session;          // opened by Application
    soundModel = {};
    if (b.soundModel.isObject ()) sc::model::Model::fromVar (b.soundModel, soundModel);
    musicSheet = {};
    if (b.musicSheet.isObject ()) sc::music::Sheet::fromVar (b.musicSheet, musicSheet);
    issues = {};
    if (b.issues.isObject ()) sc::issues::IssueList::fromVar (b.issues, issues);   // issue #258
    sections = {};
    if (b.sections.isObject ()) sc::csec::SectionList::fromVar (b.sections, sections);   // issue #283
    reports = {};
    if (b.reports.isObject ()) sc::report::ReportSet::fromVar (b.reports, reports);   // issue #311
    if (b.haveStoredPlots) storedPlots = b.storedPlots;
    if (b.haveSoundMapPoint) soundMapPoint = b.soundMapPoint;
    if (b.haveMicCompensation) micCompensation = b.micCompensation;
    scale           = b.scale;
    altRef          = b.altRef;
    axes            = b.axes;
    if (!axes.empty ()) sc::axes::completeStored (axes, scale);
    freqAnalysis    = b.freqAnalysis;
    sctt            = b.transcription;
    refreshScttJson ();
}

bool FileDoc::writeMetaSidecar (const juce::File& target) const
{
    if (target == juce::File ())
        return false;
    const std::string json = buildMetaJson ();
    const juce::File sidecar = sc::fileMetaSidecarPath (target);
    sidecar.deleteFile ();   // FileOutputStream appends to existing files!
    juce::FileOutputStream out (sidecar);
    if (out.failedToOpen ())
        return false;
    return out.write (json.data (), json.size());
}

// ---------------------------------------------------------------------------
// Time-anchored state remapping (insertion / deletion / stretch)
// ---------------------------------------------------------------------------

namespace
{
    // Monotonic time warp for a deletion of [a, b].
    double warpDeletion (double t, double a, double b)
    {
        if (t < a) return t;
        if (t >= b) return t - (b - a);
        return a;
    }

    // Monotonic time warp for an insertion of len seconds at time a.
    double warpInsertion (double t, double a, double len)
    {
        return t < a ? t : t + len;
    }

    // Monotonic time warp for stretching [a, bOld] to [a, bNew].
    double warpStretch (double t, double a, double bOld, double bNew)
    {
        if (t <= a) return t;
        if (t >= bOld) return t + (bNew - bOld);
        const double k = (bNew - a) / (bOld - a);
        return a + (t - a) * k;
    }

    template <typename WarpFn>
    void warpDrawings (std::vector<DrawingItem>& drawings, WarpFn&& W)
    {
        for (auto& dr : drawings)
        {
            dr.t0 = W (dr.t0);
            dr.t1 = W (dr.t1);
            for (auto& p : dr.points)
                p.first = W (p.first);
        }
    }

    template <typename WarpFn>
    void warpScttSegments (std::vector<ScttSegment>& segs, WarpFn&& W)
    {
        for (size_t i = 0; i < segs.size();)
        {
            const double s = segs[i].startSec, e = segs[i].endSec;
            if (W (e) <= W (s))   // collapsed to zero length: dropped
                segs.erase (segs.begin() + (long long) i);
            else
            {
                segs[i].startSec = W (s);
                segs[i].endSec = W (e);
                ++i;
            }
        }
    }

    // Issues (issue #258) follow an edit of the audio like the markers: a
    // range keeps its place (a deleted one shrinks to a point where it was).
    template <typename WarpFn>
    void warpIssues (sc::issues::IssueList& list, WarpFn&& W)
    {
        for (auto& i : list.items)
        {
            const bool point = i.isPoint();
            i.start = W (i.start);
            i.end = point ? -1.0 : std::max (i.start, W (i.end));
        }
    }

    /** The music sheet's notes and bar lines follow the timeline (issue #225):
        a note that collapses to nothing (inside a deleted range) is dropped. */
    template <typename WarpFn>
    void warpMusicSheet (sc::music::Sheet& sheet, WarpFn&& W)
    {
        if (sheet.notes.empty () && sheet.tempo.anchors.empty () && sheet.tempo.firstBar == 0.0)
            return;
        for (size_t i = 0; i < sheet.notes.size ();)
        {
            auto& n = sheet.notes[i];
            const double s = W (n.start), e = W (n.end);
            if (e <= s + 1e-6)
                sheet.notes.erase (sheet.notes.begin () + (long long) i);
            else
            {
                n.start = s;
                n.end = e;
                ++i;
            }
        }
        sheet.tempo.firstBar = W (sheet.tempo.firstBar);
        for (auto& a : sheet.tempo.anchors)
            a.second = W (a.second);
    }

    template <typename AdjustFn>
    void remapSpectralState (FileDoc& d, AdjustFn&& adjust)
    {
        for (auto& ss : d.savedSelections)
            adjust (ss.data);
        adjust (d.spectralSel);
    }
} // anonymous namespace

void FileDoc::applySessionSaveRegion ()
{
    std::vector<AudioEngine::ChannelRoute> routes;
    if (session.active () && !session.laneChannels.empty ())
    {
        // The main file's own audio (its copy at unitStart() when it repeats)
        // with its hidden start and end (issue #273).
        const auto& m = session.clips[0];
        engine.setSaveRegion (session.laneChannels[0], m.unitStart (), m.unitLength (), m.head, m.tail);
        // Playback by track (issue #21): two stereo tracks play L, R, L, R.
        for (int lane = 0; lane < session.numLanes (); ++lane)
            for (int i = 0; i < session.laneChannels[(size_t) lane]; ++i)
                routes.push_back ({ i, session.laneChannels[(size_t) lane] });
    }
    else
        engine.setSaveRegion (0, 0, 0);
    engine.setPlaybackRoutes (std::move (routes));
}

void FileDoc::shiftTimeAnchoredTouching (double a, double b, double dt)
{
    if (dt == 0.0 || !(b >= a))
        return;
    auto touches = [a, b] (double t0, double t1) { return std::max (t0, t1) >= a && std::min (t0, t1) <= b; };

    auto ms = markers.markers ();
    for (auto& m : ms)
        if (touches (m.start, m.end < 0.0 ? m.start : m.end))
        {
            m.start = std::max (0.0, m.start + dt);
            if (m.end >= 0.0) m.end = std::max (m.start, m.end + dt);
        }
    markers.restore (ms);

    auto moveSel = [&] (SpectralSelection& sel)
    {
        if (sel.empty ()) return;
        const auto ext = sel.timeExtent ();
        if (touches (ext.getStart (), ext.getEnd ()))
            sel = sel.translatedCopy (dt, 0.0);
    };
    for (auto& s : savedSelections) moveSel (s.data);
    moveSel (spectralSel);

    for (auto& dr : drawings)
    {
        if (dr.points.empty ()) continue;
        double t0 = dr.points.front ().first, t1 = t0;
        for (const auto& p : dr.points) { t0 = std::min (t0, p.first); t1 = std::max (t1, p.first); }
        if (touches (t0, t1))
            for (auto& p : dr.points) p.first += dt;
    }

    for (auto& tb : tables)
    {
        bool hit = false;
        for (const auto& p : tb.params)
            if (!p.values.empty ()
                && touches (tb.docTimeOfSample (p, 0), tb.docTimeOfSample (p, (int) p.values.size () - 1)))
                hit = true;
        if (hit) tb.offsetSecs += dt;   // the whole table follows the file
    }

    for (auto& seg : sctt.segments)
        if (touches (seg.startSec, seg.endSec))
        {
            seg.startSec = std::max (0.0, seg.startSec + dt);
            seg.endSec = std::max (seg.startSec, seg.endSec + dt);
        }
    metaDirty = true;
}

void FileDoc::remapForDeletion (double a, double b)
{
    if (!(b > a))
        return;
    if (session.active ())
    {
        const double r = engine.sampleRate ();
        sc::session::warpForDeletion (session, std::llround (a * r), std::llround (b * r));
        applySessionSaveRegion ();
    }

    markers.adjustForDeletion (a, b);
    remapSpectralState (*this, [&] (auto& sel) { sel.adjustForDeletion (a, b); });
    warpDrawings (drawings, [&](double t) { return warpDeletion (t, a, b); });
    warpMusicSheet (musicSheet, [&](double t) { return warpDeletion (t, a, b); });
    warpIssues (issues, [&](double t) { return warpDeletion (t, a, b); });   // issue #258
    sections.warp ([&](double t) { return warpDeletion (t, a, b); });   // issue #283
    sc::report::warp (reports, [&](double t) { return warpDeletion (t, a, b); });   // issue #311
    for (auto& tb : tables)
        sc::tables::warpTableForDeletion (tb, a, b);   // table curves follow the timeline

    // SCTT segments fully inside the deleted range are dropped; the rest are
    // warped (a segment straddling an edge is trimmed to it).
    auto W = [a, b] (double t) { return warpDeletion (t, a, b); };
    for (size_t i = 0; i < sctt.segments.size();)
    {
        const double s = sctt.segments[i].startSec, e = sctt.segments[i].endSec;
        if (s >= a && e <= b)   // fully contained: dropped
            sctt.segments.erase (sctt.segments.begin() + (long long) i);
        else
        {
            sctt.segments[i].startSec = W (s);
            sctt.segments[i].endSec = W (e);
            ++i;
        }
    }

    metaDirty = true;   // markers / selections / drawings / SCTT changed on disk
}

void FileDoc::remapForInsertion (double a, double lenSecs)
{
    if (!(lenSecs > 0.0))
        return;
    if (session.active ())
    {
        const double r = engine.sampleRate ();
        sc::session::warpForInsertion (session, std::llround (a * r), std::llround (lenSecs * r));
        applySessionSaveRegion ();
    }

    markers.adjustForInsertion (a, lenSecs);
    remapSpectralState (*this, [&] (auto& sel) { sel.adjustForInsertion (a, lenSecs); });
    warpDrawings (drawings, [&](double t) { return warpInsertion (t, a, lenSecs); });
    warpMusicSheet (musicSheet, [&](double t) { return warpInsertion (t, a, lenSecs); });
    warpIssues (issues, [&](double t) { return warpInsertion (t, a, lenSecs); });   // issue #258
    sections.warp ([&](double t) { return warpInsertion (t, a, lenSecs); });   // issue #283
    sc::report::warp (reports, [&](double t) { return warpInsertion (t, a, lenSecs); });   // issue #311
    for (auto& tb : tables)
        sc::tables::warpTableForInsertion (tb, a, lenSecs);   // table curves follow the timeline
    warpScttSegments (sctt.segments, [&](double t) { return warpInsertion (t, a, lenSecs); });

    metaDirty = true;
}

void FileDoc::remapForStretch (double a, double bOld, double bNew)
{
    if (!(bOld > a))
        return;
    if (session.active ())
    {
        const double r = engine.sampleRate ();
        sc::session::warpForStretch (session, std::llround (a * r), std::llround (bOld * r),
                                     std::llround (bNew * r));
        applySessionSaveRegion ();
    }

    markers.adjustForStretch (a, bOld, bNew);
    remapSpectralState (*this, [&] (auto& sel) { sel.adjustForStretch (a, bOld, bNew); });
    warpDrawings (drawings, [&](double t) { return warpStretch (t, a, bOld, bNew); });
    warpMusicSheet (musicSheet, [&](double t) { return warpStretch (t, a, bOld, bNew); });
    warpIssues (issues, [&](double t) { return warpStretch (t, a, bOld, bNew); });   // issue #258
    sections.warp ([&](double t) { return warpStretch (t, a, bOld, bNew); });   // issue #283
    sc::report::warp (reports, [&](double t) { return warpStretch (t, a, bOld, bNew); });   // issue #311
    for (auto& tb : tables)
        sc::tables::warpTableForStretch (tb, a, bOld, bNew);   // table curves follow the timeline
    warpScttSegments (sctt.segments, [&](double t) { return warpStretch (t, a, bOld, bNew); });

    metaDirty = true;
}
