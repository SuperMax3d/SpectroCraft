/*
 * ApplicationMusic.cpp - the Music Sheet panel's actions on the active file
 * (issue #225): the sheet itself, picking a note or a bar (the playhead and
 * the views follow), the detection's band, span and audio. The model is
 * include/MusicSheet.h; behaviour: docs/music-sheet.md.
 */
#include "Application.h"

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
    }
    if (onMusicSheetChanged) onMusicSheetChanged();
}

void Application::clearMusicSelection()
{
    if (musicSelectedNote == 0 && musicSelectedBar == INT_MIN) return;
    musicSelectedNote = 0;
    musicSelectedBar = INT_MIN;
    if (onMusicSheetChanged) onMusicSheetChanged();
}

void Application::selectMusicNote (int id)
{
    const auto* d = doc();
    const auto* n = d != nullptr ? d->musicSheet.find (id) : nullptr;
    if (n == nullptr) return;
    musicSelectedNote = id;
    musicSelectedBar = INT_MIN;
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
    if (! sc::music::detect (musicSource (*d), span.getStart(), span.getEnd(), lo, hi, d->musicSheet.analysis,
                             found, err, progress))
        return false;
    d->musicSheet.replaceRange (span.getStart(), span.getEnd() + 1e-9, std::move (found));
    musicSelectedNote = 0;
    musicSheetChanged();
    return true;
}
