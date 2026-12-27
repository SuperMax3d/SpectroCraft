#include "MobileDocument.h"
#include "AxisScale.h"
#include <cmath>

namespace scm
{
MobileDocument::MobileDocument()
{
    updateTileBudget();
    spectroSettings.fftAuto = true;
    spectroSettings.logFrequency = true;
    spectroSettings.minFrequency = 20.0f;
    spectroSettings.maxFrequency = 20000.0f;
}

MobileDocument::~MobileDocument() = default;

void MobileDocument::updateTileBudget()
{
    // A phone has far less memory than a desktop: a smaller tile cache. Stereo
    // Pan draws from both channels' tiles, and the time difference's with Time
    // Diff.: with one channel's budget, a long window's tiles would push each
    // other out and be computed again for every picture (issue #313).
    const size_t sets = shownStereoPan() ? (pan.timeDiff ? 3 : 2) : 1;
    spectralEngine.setMaxCacheBytes (sets * ((size_t) 96 << 20));
}

void MobileDocument::setStereoPan (const StereoPan& p)
{
    pan = p.checked();
    spectroSettings.panSens = pan.sens;
    spectroSettings.panTimeDiff = pan.timeDiff;
    spectroSettings.micSpacingCm = pan.spacingCm;
    updateTileBudget();
}

juce::File MobileDocument::recordingsFolder()
{
    auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
   #if ! (JUCE_IOS || JUCE_ANDROID)
    // Desktop development builds: SC_MOBILE_RECORDINGS=<folder> keeps test
    // recordings out of the Documents folder.
    const auto custom = juce::SystemStats::getEnvironmentVariable ("SC_MOBILE_RECORDINGS", {});
    dir = custom.isNotEmpty() ? juce::File (custom) : dir.getChildFile ("SpectroCraft Mobile");
   #endif
    if (! dir.isDirectory()) dir.createDirectory();
    return dir;
}

juce::File MobileDocument::newRecordingFile()
{
    const auto stamp = juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S");
    return recordingsFolder().getNonexistentChildFile ("Recording " + stamp, ".wav", false);
}

bool MobileDocument::hasAudio() const noexcept
{
    return current != nullptr && current->engine.isFileLoaded();
}

double MobileDocument::duration() const noexcept
{
    return hasAudio() ? current->engine.duration() : 0.0;
}

double MobileDocument::sampleRate() const noexcept
{
    return hasAudio() ? current->engine.sampleRate() : 48000.0;
}

int MobileDocument::numChannels() const noexcept
{
    return hasAudio() ? current->engine.numChannels() : 0;
}

juce::File MobileDocument::file() const
{
    return current != nullptr ? current->file : juce::File();
}

juce::String MobileDocument::displayName() const
{
    if (current == nullptr) return "No file";
    if (current->file == juce::File())
        return planned != juce::File() ? planned.getFileNameWithoutExtension() : juce::String ("New recording");
    return current->file.getFileNameWithoutExtension();
}

bool MobileDocument::hasUnsavedChanges() const
{
    return current != nullptr && (current->engine.hasUnsavedChanges() || (bool) current->metaDirty);
}

void MobileDocument::adoptDocument (std::unique_ptr<FileDoc> d)
{
    if (onAboutToReplace) onAboutToReplace();
    current = std::move (d);
    planned = juce::File();
    spectralEngine.clearCache();
    updateTileBudget();
    sel = {};
    head = 0.0;
    headByHand = false;
    storedPlots.clear();
    if (current != nullptr)
        storedPlots.fromVar (current->storedPlots);
    if (onReplaced) onReplaced();
    changed();
}

bool MobileDocument::open (const juce::File& f, juce::String& error)
{
    auto d = std::make_unique<FileDoc>();
    // Recordings stay in memory so they can be edited; very long files stream.
    d->engine.setMaxInMemorySampleChannels ((int64_t) 48000 * 60 * 30 * 2);
    if (! d->load (f))
    {
        error = "Could not open " + f.getFileName() + ".";
        return false;
    }
    adoptDocument (std::move (d));
    return true;
}

bool MobileDocument::startNew (int channels, double rate)
{
    auto d = std::make_unique<FileDoc>();
    if (! d->engine.initNew (juce::jlimit (1, 8, channels), rate))
        return false;
    d->name = "New recording";
    adoptDocument (std::move (d));
    return true;
}

void MobileDocument::close()
{
    adoptDocument (nullptr);
}

bool MobileDocument::save (juce::String& error)
{
    if (! hasAudio()) { error = "Nothing to save."; return false; }
    const auto target = current->file != juce::File()
                         && current->file.getFileExtension().equalsIgnoreCase (".wav")
                            ? current->file
                            : planned != juce::File() ? planned : newRecordingFile();
    return saveAs (target, error);
}

bool MobileDocument::saveAs (const juce::File& f, juce::String& error)
{
    if (! hasAudio()) { error = "Nothing to save."; return false; }
    current->storedPlots = storedPlots.toVar();
    current->metaMode = sc::MetaMode::Embedded;
    if (! current->engine.saveFileAs (f))
    {
        error = "Could not write " + f.getFileName() + ".";
        return false;
    }
    const bool wasTake = isUnsavedTake();
    current->file = f;
    current->name = f.getFileName();
    current->metaDirty = false;
    if (wasTake)
    {
        planned = juce::File();
        clearRecovery();
    }
    changed();
    return true;
}

void MobileDocument::setSelection (juce::Range<double> r)
{
    const double d = duration();
    r = juce::Range<double> (juce::jlimit (0.0, d, r.getStart()), juce::jlimit (0.0, d, r.getEnd()));
    if (r == sel) return;
    sel = r;
    if (! sel.isEmpty()) headByHand = false;   // the selection is analysed now
    changed();
}

void MobileDocument::setPlayhead (double t, bool byHand)
{
    head = juce::jlimit (0.0, duration(), t);
    headByHand = byHand;
    if (hasAudio()) current->engine.setPosition (head);
    changed();
}

juce::Range<int64_t> MobileDocument::selectionSamples() const
{
    const double r = sampleRate();
    return { (int64_t) std::llround (sel.getStart() * r), (int64_t) std::llround (sel.getEnd() * r) };
}

bool MobileDocument::deleteSelection (juce::String& error)
{
    if (! hasAudio() || sel.isEmpty()) { error = "Select a time range first."; return false; }
    std::string err;
    auto& eng = current->engine;
    eng.stop();
    const size_t depthBefore = current->undo.depth();
    auto oldMarkers = current->markers.markers();
    auto oldSaved = current->savedSelections;
    if (! eng.ensureEditable (&err) || ! eng.deleteSamples (selectionSamples(), &err))
    {
        error = err.empty() ? juce::String ("Delete failed.") : juce::String (err);
        return false;
    }
    current->remapForDeletion (sel.getStart(), sel.getEnd());
    recordSideState (depthBefore, std::move (oldMarkers), std::move (oldSaved));
    sel = { sel.getStart(), sel.getStart() };
    head = juce::jlimit (0.0, duration(), sel.getStart());
    spectralEngine.clearCache();
    changed();
    return true;
}

bool MobileDocument::gainSelection (float db, juce::String& error)
{
    if (! hasAudio()) { error = "No audio."; return false; }
    auto& eng = current->engine;
    const auto range = sel.isEmpty() ? juce::Range<int64_t> (0, eng.numSamples()) : selectionSamples();
    std::string err;
    eng.stop();
    if (! eng.ensureEditable (&err) || ! eng.gainSamples (range, db))
    {
        error = err.empty() ? juce::String ("Gain failed.") : juce::String (err);
        return false;
    }
    changed();
    return true;
}

bool MobileDocument::cropToSelection (juce::String& error)
{
    if (! hasAudio() || sel.isEmpty()) { error = "Select a time range first."; return false; }
    auto& eng = current->engine;
    const auto keep = selectionSamples();
    const double a = sel.getStart(), b = sel.getEnd(), dur = duration();
    std::string err;
    eng.stop();
    const size_t depthBefore = current->undo.depth();
    auto oldMarkers = current->markers.markers();
    auto oldSaved = current->savedSelections;
    if (! eng.ensureEditable (&err) || ! eng.trimToRange (keep, &err))
    {
        error = err.empty() ? juce::String ("Crop failed.") : juce::String (err);
        return false;
    }
    // Markers, stored selections and drawings follow the kept range.
    current->remapForDeletion (b, dur);
    current->remapForDeletion (0.0, a);
    recordSideState (depthBefore, std::move (oldMarkers), std::move (oldSaved));
    sel = { 0.0, duration() };
    head = 0.0;
    spectralEngine.clearCache();
    changed();
    return true;
}

juce::File MobileDocument::cropToNewFile (juce::String& error)
{
    if (! hasAudio() || sel.isEmpty()) { error = "Select a time range first."; return {}; }
    auto& eng = current->engine;
    const auto range = selectionSamples();
    const int64_t len = range.getLength();
    std::vector<std::vector<float>> data ((size_t) eng.numChannels(), std::vector<float> ((size_t) len));
    for (int c = 0; c < eng.numChannels(); ++c)
        if (! eng.readSamples (c, range.getStart(), len, data[(size_t) c].data()))
        {
            error = "The selection could not be read.";
            return {};
        }
    FileDoc crop;
    if (! crop.engine.initNew (eng.numChannels(), eng.sampleRate(), &data))
    {
        error = "Not enough memory for the new recording.";
        return {};
    }
    crop.scale = current->scale;   // same microphone, same calibration
    crop.axes = current->axes;
    const auto base = current->file != juce::File() ? current->file.getFileNameWithoutExtension()
                                                    : juce::String ("Recording");
    const auto target = recordingsFolder().getNonexistentChildFile (base + " crop", ".wav", false);
    if (! crop.engine.saveFileAs (target))
    {
        error = "Could not write " + target.getFileName() + ".";
        return {};
    }
    return target;
}

void MobileDocument::recordSideState (size_t depthBefore, std::vector<Marker> oldMarkers,
                                      std::vector<SavedSpectralSelection> oldSaved)
{
    if (current == nullptr || current->undo.depth() <= depthBefore) return;   // no step was recorded
    auto& p = current->undo.lastRecorded();
    p.hasSideState = true;
    p.oldMarkers = std::move (oldMarkers);
    p.newMarkers = current->markers.markers();
    p.oldSavedSel = std::move (oldSaved);
    p.newSavedSel = current->savedSelections;
}

bool MobileDocument::canUndo() const { return current != nullptr && current->undo.canUndo(); }
bool MobileDocument::canRedo() const { return current != nullptr && current->undo.canRedo(); }

bool MobileDocument::undo()
{
    if (! canUndo()) return false;
    auto& eng = current->engine;
    eng.stop();
    auto p = current->undo.popUndo();
    if (! p || ! eng.applyPatch (*p, false)) return false;
    if (p->hasSideState)   // as the desktop's Application::restorePatchSideState
    {
        current->markers.restore (p->oldMarkers);
        current->savedSelections = p->oldSavedSel;
    }
    spectralEngine.clearCache();
    setSelection (sel);   // clamps to the new length
    changed();
    return true;
}

bool MobileDocument::redo()
{
    if (! canRedo()) return false;
    auto& eng = current->engine;
    eng.stop();
    auto p = current->undo.popRedo();
    if (! p || ! eng.applyPatch (*p, true)) return false;
    if (p->hasSideState)
    {
        current->markers.restore (p->newMarkers);
        current->savedSelections = p->newSavedSel;
    }
    spectralEngine.clearCache();
    setSelection (sel);
    changed();
    return true;
}

ScaleCalibration MobileDocument::calibration() const
{
    if (current == nullptr) return {};
    if (const auto* e = sc::axes::primary (current->axes, sc::axes::Kind::Amplitude))
    {
        ScaleCalibration s;
        s.unit = sc::axes::calibrationUnit (e->units);
        if (s.unit == ScaleCalibration::Unit::None) return current->scale;
        s.fullScaleValue = e->scale;
        s.channelFullScale = e->chanScale;
        return s;
    }
    return current->scale;
}

miccomp::Compensation MobileDocument::micCompensation() const
{
    return current != nullptr ? miccomp::Compensation::fromVar (current->micCompensation) : miccomp::Compensation {};
}

void MobileDocument::setMicCompensation (const miccomp::Compensation& c)
{
    if (current == nullptr) return;
    current->micCompensation = c.valid() ? c.toVar() : juce::var();
    current->metaDirty = true;
    changed();
}

void MobileDocument::setCalibration (const ScaleCalibration& c)
{
    if (current == nullptr) return;
    current->scale = c;
    // A file with Scale-form axes reads its calibration from the primary
    // Amplitude entry on the desktop: keep it in step.
    for (auto& e : current->axes)
        if (e.kind == sc::axes::Kind::Amplitude && e.visible && e.isAddAxis())
        {
            e.units = c.isCalibrated() ? sc::axes::unitsFromCalibration (c) : sc::axes::defaultUnits (sc::axes::Kind::Amplitude);
            e.scale = c.isCalibrated() ? c.fullScaleValue : 1.0;
            e.chanScale = c.channelFullScale;
            break;
        }
    current->metaDirty = true;
    changed();
}

void MobileDocument::linkVideo (const juce::File& movie, double offsetSecs)
{
    if (current == nullptr) return;
    sc::VideoTrackData t;
    t.file = movie;
    t.relPath = movie.getFileName();   // saved next to the WAV
    t.offsetSecs = offsetSecs;
    current->videoTracks = { t };
    current->metaDirty = true;
    changed();
}

juce::File MobileDocument::linkedVideo() const
{
    if (current == nullptr || current->videoTracks.empty()) return {};
    return current->videoTracks.front().file;
}

double MobileDocument::linkedVideoOffset() const
{
    if (current == nullptr || current->videoTracks.empty()) return 0.0;
    return current->videoTracks.front().offsetSecs;
}

void MobileDocument::plotsChanged()
{
    if (current == nullptr) return;
    current->storedPlots = storedPlots.toVar();
    current->metaDirty = true;
    changed();
}
// ---- unsaved takes (issue #79)

juce::File MobileDocument::recoveryFolder()
{
   #if ! (JUCE_IOS || JUCE_ANDROID)
    // desktop development builds and tests: next to their recordings
    const auto custom = juce::SystemStats::getEnvironmentVariable ("SC_MOBILE_RECORDINGS", {});
    if (custom.isNotEmpty())
        return juce::File (custom).getChildFile (".unsaved");
   #endif
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("SpectroCraftMobile").getChildFile ("Unsaved");
}

namespace
{
juce::File recoveryWav()  { return MobileDocument::recoveryFolder().getChildFile ("take.wav"); }
juce::File recoveryInfo() { return MobileDocument::recoveryFolder().getChildFile ("take.json"); }
} // namespace

void MobileDocument::markUnsaved()
{
    if (current == nullptr) return;
    current->metaDirty = true;
    changed();
}

void MobileDocument::writeRecovery()
{
    if (! isUnsavedTake() || ! hasAudio()) return;
    const auto dir = recoveryFolder();
    dir.createDirectory();
    current->storedPlots = storedPlots.toVar();
    current->metaMode = sc::MetaMode::Embedded;
    // saveFile (not saveFileAs): the take keeps no file and stays unsaved
    if (! current->engine.saveFile (recoveryWav())) return;
    auto* info = new juce::DynamicObject();
    info->setProperty ("planned", planned.getFullPathName());
    info->setProperty ("movie", linkedVideo().getFullPathName());
    info->setProperty ("movieOffset", linkedVideoOffset());
    recoveryInfo().replaceWithText (juce::JSON::toString (juce::var (info)));
}

void MobileDocument::clearRecovery()
{
    recoveryWav().deleteFile();
    recoveryInfo().deleteFile();
}

void MobileDocument::discardUnsavedTake()
{
    if (! isUnsavedTake()) return;
    const auto movie = linkedVideo();
    if (movie.existsAsFile() && ! movie.withFileExtension (".wav").existsAsFile())
        movie.deleteFile();   // filmed with the take, never saved
    clearRecovery();
    planned = juce::File();
}

bool MobileDocument::recoverTake()
{
    const auto wav = recoveryWav();
    if (! wav.existsAsFile()) return false;
    const auto info = juce::JSON::parse (recoveryInfo());
    juce::String err;
    if (! open (wav, err)) { clearRecovery(); return false; }
    // a new take again: no file, its planned name, and changes to save
    juce::File target (info.getProperty ("planned", "").toString());
    if (! juce::File::isAbsolutePath (target.getFullPathName()) || target.existsAsFile())
        target = newRecordingFile();
    current->file = juce::File();
    current->name = target.getFileName();
    planned = target;
    const juce::File movie (info.getProperty ("movie", "").toString());
    if (juce::File::isAbsolutePath (movie.getFullPathName()) && movie.existsAsFile())
        linkVideo (movie, (double) info.getProperty ("movieOffset", 0.0));
    else if (current != nullptr)
        current->videoTracks.clear();
    markUnsaved();
    return true;
}
} // namespace scm
