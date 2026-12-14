/*
 * ApplicationMusic.cpp - the Music Sheet panel's actions on the active file
 * (issue #225): the sheet itself, picking a note or a bar (the playhead and
 * the views follow), the detection's band, span and audio. The model is
 * include/MusicSheet.h; behaviour: docs/music-sheet.md.
 */
#include "Application.h"
#include "PitchCorrect.h"
#include "NoteSynth.h"
#include "Measures.h"   // sc::measures::timeCurve: a spectral selection's partial

#include <algorithm>
#include <cmath>

sc::music::Sheet* Application::musicSheet()
{
    auto* d = doc();
    return d != nullptr ? &d->musicSheet : nullptr;
}

void Application::musicSheetChanged()
{
    if (auto* d = doc())
    {
        d->metaDirty = true;
        if (musicSelectedNote != 0 && d->musicSheet.find (musicSelectedNote) == nullptr)
            musicSelectedNote = 0;
        musicExtraNotes.erase (std::remove_if (musicExtraNotes.begin(), musicExtraNotes.end(),
                                               [d, this] (int id) { return id == musicSelectedNote || d->musicSheet.find (id) == nullptr; }),
                               musicExtraNotes.end());
    }
    else
        musicExtraNotes.clear();
    refreshAutotune();   // the Autotune lines follow their notes (the #227 review)
    if (onMusicSheetChanged) onMusicSheetChanged();
}

void Application::clearMusicSelection()
{
    if (musicSelectedNote == 0 && musicSelectedBar == INT_MIN && musicExtraNotes.empty()) return;
    musicSelectedNote = 0;
    musicSelectedBar = INT_MIN;
    musicExtraNotes.clear();
    if (onMusicSheetChanged) onMusicSheetChanged();
}

void Application::selectMusicNote (int id)
{
    const auto* d = doc();
    const auto* n = d != nullptr ? d->musicSheet.find (id) : nullptr;
    if (n == nullptr) return;
    musicSelectedNote = id;
    musicSelectedBar = INT_MIN;
    musicExtraNotes.clear();
    const double start = n->start, end = n->end, f = n->frequency();
    setPlayhead (start);
    ensureTimeRangeVisible (start, std::min (end, start + std::max (0.0, viewEnd - viewStart)));
    // The frequency: the spectrogram's axis moves (same span) when the note is off it.
    if (onSetSpectralFreqRange && getSpectralFreqRange)
    {
        const auto [lo, hi] = getSpectralFreqRange();
        const double nyq = 0.5 * audioEngine().sampleRate();
        if (hi > lo && (f < lo || f > hi) && nyq > 0.0)
        {
            const double span = std::min (hi - lo, nyq);
            const double newLo = std::clamp (f - span * 0.5, 0.0, std::max (0.0, nyq - span));
            onSetSpectralFreqRange (newLo, newLo + span);
        }
    }
    if (onMusicSheetChanged) onMusicSheetChanged();
}

void Application::selectMusicBar (int bar)
{
    const auto* d = doc();
    if (d == nullptr) return;
    const sc::music::BarMap map (d->musicSheet.tempo);
    const double t0 = std::max (0.0, map.timeOfBar (bar)), t1 = map.timeOfBar (bar + 1);
    musicSelectedBar = bar;
    musicSelectedNote = 0;
    setPlayhead (t0);
    if (t1 > t0) ensureTimeRangeVisible (t0, t1);
    if (onMusicSheetChanged) onMusicSheetChanged();
}

std::pair<double, double> Application::musicDetectionBand() const
{
    const auto* d = doc();
    if (d == nullptr) return { 50.0, 2000.0 };
    const auto& a = d->musicSheet.analysis;
    if (! a.autoRange) return { a.fMin, a.fMax };
    if (! d->spectralSel.empty())
    {
        const auto bb = d->spectralSel.boundingBox();
        if (bb.getHeight() > 1.0 && bb.getY() >= 0.0)
            return { std::max (20.0, bb.getY()), bb.getBottom() };
    }
    return { 50.0, 2000.0 };
}

juce::Range<double> Application::musicDetectionSpan() const
{
    const auto* d = doc();
    if (d == nullptr) return {};
    if (selection.getLength() > 1e-6) return selection;
    return { 0.0, d->engine.duration() };
}

sc::music::Source Application::musicSource (const FileDoc& d) const
{
    sc::music::Source s;
    const auto& eng = d.engine;
    s.sampleRate = eng.sampleRate();
    s.numSamples = eng.numSamples();
    std::vector<int> chans;
    for (int ch = 0; ch < eng.numChannels(); ++ch)
        if (std::find (d.visibleChannels.begin(), d.visibleChannels.end(), ch) != d.visibleChannels.end())
            chans.push_back (ch);
    if (chans.empty())
        for (int ch = 0; ch < eng.numChannels(); ++ch) chans.push_back (ch);
    s.read = [&eng, chans] (int64_t start, int n, float* out)
    {
        std::fill (out, out + n, 0.0f);
        const int64_t s0 = std::max<int64_t> (0, start);
        const int64_t s1 = std::min<int64_t> (eng.numSamples(), start + n);
        if (s1 <= s0) return;
        std::vector<float> tmp ((size_t) (s1 - s0));
        const float k = 1.0f / (float) chans.size();
        for (int ch : chans)
        {
            if (! eng.readSamples (ch, s0, s1 - s0, tmp.data())) continue;
            float* o = out + (s0 - start);
            for (int64_t i = 0; i < s1 - s0; ++i) o[i] += tmp[(size_t) i] * k;
        }
    };
    return s;
}

sc::music::Source Application::musicChannelSource (const FileDoc& d, int channel) const
{
    sc::music::Source s;
    const auto& eng = d.engine;
    s.sampleRate = eng.sampleRate();
    s.numSamples = eng.numSamples();
    s.read = [&eng, channel] (int64_t start, int n, float* out)
    {
        std::fill (out, out + n, 0.0f);
        const int64_t s0 = std::max<int64_t> (0, start);
        const int64_t s1 = std::min<int64_t> (eng.numSamples(), start + n);
        if (s1 <= s0 || channel < 0 || channel >= eng.numChannels()) return;
        eng.readSamples (channel, s0, s1 - s0, out + (s0 - start));
    };
    return s;
}

std::vector<sc::music::TrackSource> Application::musicSources (const FileDoc& d) const
{
    std::vector<sc::music::TrackSource> out;
    if (d.musicSheet.analysis.multiTrack && d.engine.numChannels() > 1)
    {
        for (int ch = 0; ch < d.engine.numChannels(); ++ch)
            if (d.visibleChannels.empty()
                || std::find (d.visibleChannels.begin(), d.visibleChannels.end(), ch) != d.visibleChannels.end())
                out.push_back ({ ch, musicChannelSource (d, ch) });
    }
    if (out.empty()) out.push_back ({ 0, musicSource (d) });
    return out;
}

bool Application::detectMusicNotes (juce::String* err, const std::function<bool (double)>& progress)
{
    auto* d = doc();
    if (d == nullptr || ! d->engine.isFileLoaded())
    {
        if (err != nullptr) *err = "Open a file first.";
        return false;
    }
    const auto span = musicDetectionSpan();
    const auto [lo, hi] = musicDetectionBand();
    std::vector<sc::music::Note> found;
    const auto sources = musicSources (*d);
    if (! sc::music::detectTracks (sources, span.getStart(), span.getEnd(), lo, hi, d->musicSheet.analysis,
                                   found, err, progress))
        return false;
    applyDetectedTracks (*d, sources);
    d->musicSheet.replaceRange (span.getStart(), span.getEnd() + 1e-9, std::move (found));
    musicSelectedNote = 0;
    if (autotune.active) stopAutotune();
    musicSheetChanged();
    return true;
}

void Application::applyDetectedTracks (FileDoc& d, const std::vector<sc::music::TrackSource>& sources)
{
    // Multi Track: each channel's track knows its channel (the overlay draws
    // its notes in that channel's row); the mix is track 0.
    int maxPart = 0;
    for (const auto& ts : sources) maxPart = std::max (maxPart, ts.part);
    d.musicSheet.ensureParts (maxPart + 1);
    const bool perChannel = sources.size() > 1 || (sources.size() == 1 && d.musicSheet.analysis.multiTrack
                                                                       && d.engine.numChannels() > 1);
    for (const auto& ts : sources)
        d.musicSheet.parts[(size_t) ts.part].channel = perChannel ? ts.part : -1;
}

std::vector<int> Application::musicPickedNotes() const
{
    std::vector<int> out;
    const auto* d = doc();
    if (d == nullptr) return out;
    if (musicSelectedNote != 0 && d->musicSheet.find (musicSelectedNote) != nullptr) out.push_back (musicSelectedNote);
    for (int id : musicExtraNotes)
        if (d->musicSheet.find (id) != nullptr && std::find (out.begin(), out.end(), id) == out.end()) out.push_back (id);
    return out;
}

void Application::toggleMusicNote (int id)
{
    const auto* d = doc();
    if (d == nullptr || d->musicSheet.find (id) == nullptr) return;
    auto picked = musicPickedNotes();
    if (const auto it = std::find (picked.begin(), picked.end(), id); it != picked.end())
        picked.erase (it);                     // out of the pick
    else
        picked.insert (picked.begin(), id);    // in, and the one the fields show
    musicSelectedNote = picked.empty() ? 0 : picked.front();
    musicExtraNotes.assign (picked.begin() + (picked.empty() ? 0 : 1), picked.end());
    musicSelectedBar = INT_MIN;
    if (onMusicSheetChanged) onMusicSheetChanged();
}

int Application::deleteMusicNotes()
{
    auto* d = doc();
    if (d == nullptr) return 0;
    int n = 0;
    for (int id : musicPickedNotes())
        if (d->musicSheet.remove (id)) ++n;
    musicSelectedNote = 0;
    musicExtraNotes.clear();
    if (n > 0) musicSheetChanged();
    else if (onMusicSheetChanged) onMusicSheetChanged();
    return n;
}

// ------------------------------------------------ View, remembered settings ---

void Application::loadMusicPrefs()
{
    if (recentStore == nullptr) return;
    const auto v = juce::JSON::parse (recentStore->getValue ("music_view"));
    if (v.isObject())
    {
        musicView.track = (bool) v.getProperty ("track", musicView.track);
        musicView.overlay = (bool) v.getProperty ("overlay", musicView.overlay);
        musicView.panelDark = (bool) v.getProperty ("panelDark", musicView.panelDark);
        musicView.trackDark = (bool) v.getProperty ("trackDark", musicView.trackDark);
    }
    const auto at = juce::JSON::parse (recentStore->getValue ("music_autotune"));
    if (at.isObject())
    {
        auto num = [&at] (const char* key, double def, double lo, double hi)
        {
            const double x = (double) at.getProperty (key, def);
            return std::isfinite (x) ? std::clamp (x, lo, hi) : def;
        };
        // the vibrato's strength (0..1); older settings kept an on / off Keep Vibrato
        const bool keep = (bool) at.getProperty ("keepVibrato", false);
        autotune.vibrato = num ("vibrato", keep ? 1.0 : 0.0, 0.0, 1.0);
        autotune.method = (int) at.getProperty ("method", 0) == 1 ? sc::pitchfix::Method::psola
                                                                  : sc::pitchfix::Method::soundTouch;
        autotune.shaping.strength = num ("strength", 1.0, 0.0, 1.0);
        autotune.shaping.speedMs = num ("speedMs", 0.0, 0.0, 2000.0);
        autotune.shaping.toleranceCents = num ("toleranceCents", 0.0, 0.0, 100.0);
    }
}

namespace
{
void saveAutotunePrefs (juce::PropertiesFile* store, const Application::Autotune& a)
{
    if (store == nullptr) return;
    auto* o = new juce::DynamicObject();
    o->setProperty ("vibrato", a.vibrato);
    o->setProperty ("keepVibrato", a.vibrato >= 0.5);   // what older builds read
    o->setProperty ("method", (int) a.method);
    o->setProperty ("strength", a.shaping.strength);
    o->setProperty ("speedMs", a.shaping.speedMs);
    o->setProperty ("toleranceCents", a.shaping.toleranceCents);
    store->setValue ("music_autotune", juce::JSON::toString (juce::var (o), true));
}
} // namespace

void Application::setMusicView (const MusicView& v)
{
    musicView = v;
    if (recentStore != nullptr)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("track", v.track);
        o->setProperty ("overlay", v.overlay);
        o->setProperty ("panelDark", v.panelDark);
        o->setProperty ("trackDark", v.trackDark);
        recentStore->setValue ("music_view", juce::JSON::toString (juce::var (o), true));
    }
    if (onMusicSheetChanged) onMusicSheetChanged();
}

void Application::rememberMusicSettings()
{
    const auto* d = doc();
    if (d == nullptr || recentStore == nullptr) return;
    recentStore->setValue ("music_settings",
                           juce::JSON::toString (sc::music::settingsToVar (d->musicSheet.analysis, d->musicSheet.display), true));
}

void Application::seedMusicSheet (FileDoc& d)
{
    auto& s = d.musicSheet;
    if (recentStore == nullptr || ! s.isDefault() || ! (s.analysis == sc::music::Analysis())
        || ! (s.display == sc::music::Display()))
        return;
    const auto v = juce::JSON::parse (recentStore->getValue ("music_settings"));
    if (v.isObject()) sc::music::settingsFromVar (v, s.analysis, s.display);
}

void Application::resetMusicSettings()
{
    if (recentStore != nullptr)
    {
        recentStore->removeValue ("music_settings");
        recentStore->removeValue ("music_autotune");
    }
    autotune.vibrato = 0.0;
    autotune.shaping = {};
    autotune.method = sc::pitchfix::Method::soundTouch;
    refreshAutotune();
    if (auto* d = doc())
    {
        d->musicSheet.analysis = {};
        d->musicSheet.display = {};
        d->metaDirty = true;
    }
    setMusicView (MusicView());
}

// ------------------------------------------------------------- Autotune ---

namespace
{
    /** The channels the Autotune measures and shifts for a note: its track's
        channel (Multi Track), else the visible ones. */
    std::vector<int> autotuneChannels (const Application& app, const FileDoc& d, const sc::music::Note& n)
    {
        const auto& parts = d.musicSheet.parts;
        if (n.part >= 0 && n.part < (int) parts.size() && parts[(size_t) n.part].channel >= 0
            && parts[(size_t) n.part].channel < d.engine.numChannels())
            return { parts[(size_t) n.part].channel };
        std::vector<int> out;
        for (int ch = 0; ch < d.engine.numChannels(); ++ch)
            if (app.isChannelVisible (ch)) out.push_back (ch);
        if (out.empty())
            for (int ch = 0; ch < d.engine.numChannels(); ++ch) out.push_back (ch);
        return out;
    }

    void measureLine (const Application& app, const FileDoc& d, const sc::music::Note& n, Application::AutotuneLine& line)
    {
        const auto chans = autotuneChannels (app, d, n);
        const auto src = chans.size() == 1 ? app.musicChannelSource (d, chans.front()) : app.musicSource (d);
        line.start = n.start;
        line.end = n.end;
        line.measured = sc::pitchfix::measure (src, n.start, n.end, line.refHz);
    }
}

bool Application::autotuneShown() const
{
    const auto* d = doc();
    return autotune.active && d != nullptr && d->id == autotune.docId;
}

Application::AutotuneLine* Application::autotuneLine (int noteId)
{
    for (auto& l : autotune.lines)
        if (l.noteId == noteId) return &l;
    return nullptr;
}

bool Application::startAutotune (juce::String* err)
{
    auto* d = doc();
    if (d == nullptr || ! d->engine.isFileLoaded())
    {
        if (err != nullptr) *err = "Open a file first.";
        return false;
    }
    autotune.lines.clear();
    const bool inSel = selection.getLength() > 1e-6;
    for (const auto& n : d->musicSheet.notes)
    {
        if (inSel && (n.end <= selection.getStart() || n.start >= selection.getEnd())) continue;
        AutotuneLine line;
        line.noteId = n.id;
        line.refHz = n.frequency();
        line.midi = n.midi;
        measureLine (*this, *d, n, line);
        if (sc::pitchfix::median (line.measured) <= 0.0) continue;   // nothing pitched there
        line.target = sc::pitchfix::flatTarget (line.measured, sc::music::midiToHz (n.midi), autotune.vibrato);
        autotune.lines.push_back (std::move (line));
    }
    if (autotune.lines.empty())
    {
        autotune.active = false;
        if (err != nullptr)
            *err = d->musicSheet.notes.empty() ? juce::String ("No notes yet: Detect first.")
                                               : juce::String ("No pitch found under the notes") + (inSel ? " of the selection." : ".");
        if (onMusicSheetChanged) onMusicSheetChanged();
        return false;
    }
    autotune.active = true;
    autotune.docId = d->id;
    if (onMusicSheetChanged) onMusicSheetChanged();
    return true;
}

void Application::stopAutotune()
{
    const bool was = autotune.active;
    autotune.active = false;
    autotune.lines.clear();
    if (was && onMusicSheetChanged) onMusicSheetChanged();
}

void Application::refreshAutotune()
{
    if (! autotuneShown()) return;
    auto* d = doc();
    for (size_t i = 0; i < autotune.lines.size();)
    {
        auto& l = autotune.lines[i];
        const auto* n = d->musicSheet.find (l.noteId);
        if (n == nullptr)
        {
            autotune.lines.erase (autotune.lines.begin() + (long) i);
            continue;
        }
        if (std::abs (n->start - l.start) > 1e-9 || std::abs (n->end - l.end) > 1e-9)
        {
            measureLine (*this, *d, *n, l);
            l.custom = false;
        }
        if (l.custom && n->midi != l.midi)
        {
            // A redrawn line moves with its note's pitch.
            const double k = sc::music::midiToHz (n->midi) / sc::music::midiToHz (l.midi);
            for (auto& f : l.target.hz) if (f > 0.0f) f = (float) (f * k);
        }
        l.midi = n->midi;
        if (! l.custom)
            l.target = sc::pitchfix::flatTarget (l.measured, sc::music::midiToHz (n->midi), autotune.vibrato);
        ++i;
    }
}

void Application::setAutotuneShaping (const sc::pitchfix::Shaping& shaping)
{
    autotune.shaping.strength = std::clamp (shaping.strength, 0.0, 1.0);
    autotune.shaping.speedMs = std::clamp (shaping.speedMs, 0.0, 2000.0);
    autotune.shaping.toleranceCents = std::clamp (shaping.toleranceCents, 0.0, 100.0);
    saveAutotunePrefs (recentStore.get(), autotune);
    if (onMusicSheetChanged) onMusicSheetChanged();
}

sc::pitchfix::Curve Application::autotuneResult (const AutotuneLine& line) const
{
    return sc::pitchfix::shapeTarget (line.measured, line.target, autotune.shaping);
}

void Application::setAutotuneVibrato (double amount)
{
    autotune.vibrato = std::clamp (amount, 0.0, 1.0);
    saveAutotunePrefs (recentStore.get(), autotune);
    refreshAutotune();
    if (onMusicSheetChanged) onMusicSheetChanged();
}

void Application::setAutotuneMethod (sc::pitchfix::Method method)
{
    autotune.method = method;
    saveAutotunePrefs (recentStore.get(), autotune);
    if (onMusicSheetChanged) onMusicSheetChanged();
}

void Application::resetAutotuneTargets()
{
    for (auto& l : autotune.lines) l.custom = false;
    refreshAutotune();
    if (onMusicSheetChanged) onMusicSheetChanged();
}

bool Application::applyAutotune (std::string* err)
{
    auto* d = doc();
    if (! autotuneShown() || d == nullptr)
    {
        if (err != nullptr) *err = "No Autotune lines to apply.";
        return false;
    }
    refreshAutotune();
    auto& eng = d->engine;
    const double sr = eng.sampleRate();
    const int nch = eng.numChannels();
    // Room around each note: correct() changes only the stretches whose pitch
    // moves and crossfades them in where they match the original best, within
    // the 0.1 s around them.
    constexpr double kMargin = 0.15;
    double a = 1e300, b = -1e300;
    for (const auto& l : autotune.lines)
    {
        a = std::min (a, l.start - kMargin);
        b = std::max (b, l.end + kMargin);
    }
    const int64_t s0 = std::clamp<int64_t> ((int64_t) std::floor (std::max (0.0, a) * sr), 0, eng.numSamples());
    const int64_t s1 = std::clamp<int64_t> ((int64_t) std::ceil (b * sr), 0, eng.numSamples());
    if (s1 - s0 < 64)
    {
        if (err != nullptr) *err = "Nothing to correct.";
        return false;
    }
    std::vector<std::vector<float>> all ((size_t) nch);
    for (int ch = 0; ch < nch; ++ch)
    {
        all[(size_t) ch].assign ((size_t) (s1 - s0), 0.0f);
        if (! eng.readSamples (ch, s0, s1 - s0, all[(size_t) ch].data()))
        {
            if (err != nullptr) *err = "Failed to read audio";
            return false;
        }
    }
    int corrected = 0;
    for (const auto& l : autotune.lines)
    {
        const auto* n = d->musicSheet.find (l.noteId);
        if (n == nullptr) continue;
        const int64_t a0 = std::clamp<int64_t> ((int64_t) std::floor ((l.start - kMargin) * sr), s0, s1);
        const int64_t a1 = std::clamp<int64_t> ((int64_t) std::ceil ((l.end + kMargin) * sr), s0, s1);
        if (a1 - a0 < 64) continue;
        const auto chans = autotuneChannels (*this, *d, *n);
        std::vector<std::vector<float>> region;
        for (int ch : chans)
            region.emplace_back (all[(size_t) ch].begin() + (a0 - s0), all[(size_t) ch].begin() + (a1 - s0));
        sc::pitchfix::correct (region, sr, (double) a0 / sr, l.measured, autotuneResult (l), 0.015, autotune.method);
        for (size_t k = 0; k < chans.size(); ++k)
            std::copy (region[k].begin(), region[k].end(), all[(size_t) chans[k]].begin() + (a0 - s0));
        ++corrected;
    }
    if (corrected == 0)
    {
        if (err != nullptr) *err = "Nothing to correct.";
        return false;
    }
    if (! eng.replaceSamples ({ s0, s1 }, all, "Autotune", err)) return false;
    eng.rebuildMipmaps();
    // The notes now sound at their written pitch (the lines not redrawn);
    // the lines go. The views follow on the message thread (a streamed file
    // runs this edit on a worker).
    // With a Strength, Speed or Tolerance the notes keep the pitch they now have
    // (the result's median), not exactly their written one.
    std::vector<std::pair<int, double>> onPitch;
    for (const auto& l : autotune.lines)
        if (! l.custom) onPitch.emplace_back (l.noteId, autotune.shaping.identity() ? 0.0 : sc::pitchfix::median (autotuneResult (l)));
    const int docId = d->id;
    auto finish = [this, onPitch, docId]
    {
        for (auto& p : docs)
            if (p->id == docId)
                for (const auto& [id, hz] : onPitch)
                    if (auto* n = p->musicSheet.find (id)) n->hz = std::max (0.0, hz);
        stopAutotune();
        musicSheetChanged();
    };
    if (juce::MessageManager::getInstance()->isThisTheMessageThread()) finish();
    else juce::MessageManager::callAsync (finish);
    return true;
}

// ------------------------------------- a note from a selection, playback ---

bool Application::musicNoteFromSelection (sc::music::Note& out, juce::String* err) const
{
    const auto* d = doc();
    if (d == nullptr || ! d->engine.isFileLoaded())
    {
        if (err != nullptr) *err = "Open a file first.";
        return false;
    }
    if (d->spectralSel.empty())
    {
        if (err != nullptr) *err = "No spectral selection.";
        return false;
    }
    const auto& eng = d->engine;
    const auto ext = d->spectralSel.timeExtent();
    const double t0 = std::clamp (ext.getStart(), 0.0, eng.duration());
    const double t1 = std::clamp (ext.getEnd(), t0, eng.duration());
    if (t1 - t0 < 1e-3)
    {
        if (err != nullptr) *err = "The spectral selection is too short.";
        return false;
    }
    std::vector<int> chans;
    for (int ch : visibleChannels)
        if (ch >= 0 && ch < eng.numChannels()) chans.push_back (ch);
    if (chans.empty())
        for (int ch = 0; ch < eng.numChannels(); ++ch) chans.push_back (ch);
    // The strongest partial inside the selection, frame by frame (the
    // Frequency Analysis panel's Freq vs Time, Track = Max).
    std::vector<sc::measures::CurveData> curves;
    std::vector<double> hz;
    if (sc::measures::timeCurve (eng, chans, t0, t1, sc::measures::TrackMax, &d->spectralSel, curves) && ! curves.empty())
    {
        const auto& c = curves.front();
        float top = -1e9f;
        for (float a : c.ampDb) top = std::max (top, a);
        for (size_t i = 0; i < c.freqHz.size() && i < c.ampDb.size(); ++i)
            if (c.freqHz[i] > 1.0f && c.ampDb[i] > top - 20.0f) hz.push_back (c.freqHz[i]);   // the loud frames
    }
    double f = 0.0;
    if (! hz.empty())
    {
        std::nth_element (hz.begin(), hz.begin() + (long) hz.size() / 2, hz.end());
        f = hz[hz.size() / 2];
    }
    else
    {
        // nothing tracked (a short or silent selection): the band's middle
        const auto bb = d->spectralSel.boundingBox();
        if (bb.getHeight() > 0.0 && bb.getY() > 0.0) f = std::sqrt (bb.getY() * bb.getBottom());
    }
    if (! (f > 8.0))
    {
        if (err != nullptr) *err = "No pitch found in the spectral selection.";
        return false;
    }
    out = sc::music::Note();
    out.start = t0;
    out.end = t1;
    out.midi = std::clamp ((int) std::lround (sc::music::hzToMidi (f)), 0, 127);
    out.hz = f;
    return true;
}

int Application::addMusicNote (double start, double end, int midi, int part)
{
    auto* d = doc();
    if (d == nullptr || ! (end > start)) return 0;
    sc::music::Note n;
    n.start = std::max (0.0, start);
    n.end = std::max (n.start + 1e-3, end);
    n.midi = std::clamp (midi, 0, 127);
    n.hz = 0.0;
    n.levelDb = 0.0f;
    n.part = std::clamp (part, 0, 63);
    d->musicSheet.ensureParts (n.part + 1);
    const int id = d->musicSheet.add (n);
    musicSelectedNote = id;
    musicSelectedBar = INT_MIN;
    musicExtraNotes.clear();
    musicSheetChanged();
    return id;
}

int Application::addMusicNoteAt (double t, double hz)
{
    auto* d = doc();
    if (d == nullptr) return 0;
    // on the picked note's track, else the first
    int part = 0;
    if (const auto* p = musicSelectedNote != 0 ? d->musicSheet.find (musicSelectedNote) : nullptr) part = p->part;
    if (! d->spectralSel.empty())
    {
        sc::music::Note n;
        if (! musicNoteFromSelection (n)) return 0;
        return addMusicNote (n.start, n.end, n.midi, part);
    }
    if (! (hz > 8.0)) return 0;
    const sc::music::BarMap map (d->musicSheet.tempo);
    const double g = sc::music::gridQuarters (d->musicSheet.analysis.roundTo);
    const double beat = 4.0 / std::max (1, d->musicSheet.tempo.beatUnit);
    const double q = std::round (map.quarterAt (std::max (0.0, t)) / g) * g;
    const double start = std::max (0.0, map.timeOfQuarter (q));
    const double end = map.timeOfQuarter (q + std::max (g, beat));
    return addMusicNote (start, end, (int) std::lround (sc::music::hzToMidi (hz)), part);
}

bool Application::startMusicPlayback (juce::String* err)
{
    auto* d = doc();
    if (d == nullptr || ! d->engine.isFileLoaded())
    {
        if (err != nullptr) *err = "Open a file first.";
        return false;
    }
    if (musicPlayback_.active) stopMusicPlayback();
    const auto notes = sc::music::synth::playedNotes (d->musicSheet);
    if (notes.empty())
    {
        if (err != nullptr) *err = "No notes to play: Detect first.";
        return false;
    }
    double first = 1e300, last = 0.0;
    for (const auto& n : notes)
    {
        first = std::min (first, n.start);
        last = std::max (last, n.end + sc::music::synth::releaseOf (n.voice));
    }
    auto& eng = d->engine;
    // From the playhead when it is among the notes, else from the first one.
    double t0 = playhead;
    if (t0 < first - 1e-6 || t0 >= last - 0.05) t0 = first;
    t0 = std::clamp (t0, 0.0, eng.duration());
    const double t1 = std::min (last, t0 + 20.0 * 60.0);   // 20 minutes at most
    if (! (t1 > t0))
    {
        if (err != nullptr) *err = "No notes to play.";
        return false;
    }
    // 32 kHz is plenty for these voices; the engine reads it at its own rate.
    constexpr double kRate = 32000.0;
    auto solo = std::make_shared<AudioEngine::SoloAudio>();
    solo->rate = kRate;
    solo->offsetSecs = t0;
    std::vector<float> mono;
    sc::music::synth::render (d->musicSheet, t0, t1, kRate, mono);
    if (mono.empty())
    {
        if (err != nullptr) *err = "No notes to play.";
        return false;
    }
    solo->data = { mono, std::move (mono) };   // both outputs
    musicPlayback_.active = true;
    musicPlayback_.docId = d->id;
    musicPlayback_.end = t1;
    musicPlayback_.wasLooping = eng.isLooping();
    eng.setLooping (false);
    eng.setSoloAudio (solo);
    setPlayhead (t0);
    play (false);   // the notes, not the selection (issue #251)
    if (onMusicPlaybackChanged) onMusicPlaybackChanged();
    return true;
}

void Application::stopMusicPlayback()
{
    if (! musicPlayback_.active) return;
    musicPlayback_.active = false;
    for (auto& p : docs)
        if (p->id == musicPlayback_.docId)
        {
            if (p->engine.isPlaying()) p->engine.pause();
            p->engine.setSoloAudio (nullptr);
            if (musicPlayback_.wasLooping) p->engine.setLooping (true);
        }
    if (onMusicPlaybackChanged) onMusicPlaybackChanged();
}

void Application::updateMusicPlayback()
{
    if (! musicPlayback_.active) return;
    const auto* d = doc();
    if (d == nullptr || d->id != musicPlayback_.docId || ! d->engine.isPlaying()
        || d->engine.position() >= musicPlayback_.end)
        stopMusicPlayback();
}
