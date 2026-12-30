/*
 * ApplicationTimeScale.cpp - Effects > Content Aware Time Scale on the active
 * file (issue #316): the edit itself, the same cuts marked as collapsible
 * sections or region markers instead, and the export of how much the sound
 * changes at each moment. The analysis and the cuts are the headless engine's
 * (include/ContentAwareTimeScale.h).
 *
 * Effects > Time Stretch > Smart Music Remix (issue #317) is the same kind of
 * edit, its passages chosen by include/MusicRemix.h: at the end of the file.
 */
#include "Application.h"
#include "TimeStretch.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace
{
// In-memory analysis cap: nch * span floats must fit comfortably (~1.2 GB).
constexpr size_t kCatMaxBytes = (size_t) 1200 * 1024 * 1024;

/** The active range: the time selection, or the whole file. */
struct Source
{
    juce::Range<int64_t> range;
    double rate = 0.0;
    int nch = 0;
    std::vector<std::vector<float>> data;
};
/** The same with its content-aware analysis. */
struct CatSource : Source { sc::cat::Analysis analysis; };

/** Where the range is, not its audio. Empty: all went well (an empty range is
    not an error). */
std::string findSource (Application& app, Source& out)
{
    auto& eng = app.audioEngine();
    if (! eng.isFileLoaded() || app.doc() == nullptr) return "No file loaded.";
    out.rate = eng.sampleRate();
    out.nch = eng.numChannels();
    const int64_t total = eng.numSamples();
    out.range = { 0, total };
    if (! app.selection.isEmpty())
        out.range = juce::Range<int64_t> ((int64_t) (app.selection.getStart() * out.rate),
                                          (int64_t) (app.selection.getEnd() * out.rate)).getIntersectionWith ({ 0, total });
    if ((size_t) out.nch * (size_t) out.range.getLength() * sizeof (float) > kCatMaxBytes)
        return "The selection is too large to analyse in memory.";
    return {};
}

std::string readAudio (Application& app, Source& s)
{ return app.audioEngine().readRange (s.range.getStart(), s.range.getLength(), s.data) ? "" : "Could not read the audio data."; }

std::string readSource (Application& app, CatSource& out, const sc::cat::Analysis* known, bool keepAudio)
{
    if (auto e = findSource (app, out); ! e.empty() || out.range.isEmpty()) return e;
    const bool have = known != nullptr && known->hop > 0 && known->rate == out.rate
                      && known->numFrames == (int) (out.range.getLength() / known->hop) + 1;
    if (have) out.analysis = *known;
    if (have && ! keepAudio) return {};
    if (auto e = readAudio (app, out); ! e.empty()) return e;
    if (! have && ! sc::cat::analyze (out.data, out.nch, out.rate, out.analysis))
        return "The selection is too short for content-aware time scaling.";
    return {};
}

/** The cuts or repeats asked for, their ends lined up; none when there is
    nothing to do or nothing steady enough. */
std::vector<sc::cat::Edit> planEdits (const CatSource& s, bool reduceGaps, double percentile, double speedFactor)
{
    if (reduceGaps)
        return sc::cat::refineEdits (s.data, s.nch, s.rate, sc::cat::reduceGapsEdits (s.analysis, percentile, 3), &s.analysis);
    const double span = (double) s.range.getLength();
    return sc::cat::timeScaleEdits (s.data, s.nch, s.rate, s.analysis, (int64_t) std::llround (span / speedFactor - span));
}
} // namespace

bool Application::catAnalyzeActiveRange (sc::cat::Analysis& out)
{
    CatSource s;
    if (! readSource (*this, s, nullptr, false).empty() || s.range.isEmpty()) return false;
    out = std::move (s.analysis);
    return true;
}

bool Application::contentAwareTimeScale (bool reduceGaps, double percentile, double speedFactor,
                                         std::string* errOut, const sc::cat::Analysis* known)
{
    const auto fail = [errOut] (std::string m) { if (errOut != nullptr) *errOut = std::move (m); return false; };
    if (! reduceGaps && ! (speedFactor > 0.0)) return fail ("Invalid speed factor.");
    if (! reduceGaps && std::abs (speedFactor - 1.0) < 1e-9) return true;   // bit-exact no-op

    CatSource s;
    if (auto e = readSource (*this, s, known, true); ! e.empty()) return fail (e);
    if (s.range.isEmpty()) return true;   // nothing to do - not an error
    const auto edits = planEdits (s, reduceGaps, percentile, speedFactor);
    if (edits.empty()) return true;       // nothing qualifies - bit-exact no-op
    const auto newData = sc::cat::applyEdits (s.data, s.nch, s.rate, edits);

    const auto map = std::make_shared<sc::cat::TimeMap> (edits, s.range.getLength(), s.rate);
    return replaceRangeAndFollow (s.range, newData, "Content-aware time scale",
                                  [map] (double t) { return map->forward (t); }, [map] (double t) { return map->inverse (t); }, errOut);
}

bool Application::replaceRangeAndFollow (juce::Range<int64_t> range, const std::vector<std::vector<float>>& newData,
                                         const juce::String& label, std::function<double (double)> forward,
                                         std::function<double (double)> inverse, std::string* errOut)
{
    FileDoc* d = doc();
    const double rate = audioEngine().sampleRate();
    const size_t depthBefore = d->undo.depth();
    auto oldMarkers = d->markers.markers();
    auto oldSavedSel = d->savedSelections;
    const TimeAnchoredState before = captureTimeAnchored();
    if (! audioEngine().replaceRangeWithDifferentLength (range, newData, label, errOut))
        return false;   // the engine sets *errOut

    // Everything tied to the timeline goes where its audio went.
    const double t0 = (double) range.getStart() / rate;
    sc::TimeWarp warp;
    warp.forward = [forward, t0] (double t) { return t <= t0 ? t : t0 + forward (t - t0); };
    warp.inverse = [inverse, t0] (double t) { return t <= t0 ? t : t0 + inverse (t - t0); };
    const double t1 = ((double) range.getStart() + (double) newData[0].size()) / rate;
    followTimeWarp (*d, warp, { t0, t1 }, before, std::move (oldMarkers), std::move (oldSavedSel), depthBefore);
    return true;
}

int Application::contentAwareMarkSections (bool reduceGaps, double percentile, double speedFactor,
                                           std::string* errOut, const sc::cat::Analysis* known)
{
    const auto fail = [errOut] (std::string m) { if (errOut != nullptr) *errOut = std::move (m); return -1; };
    if (! reduceGaps && ! (speedFactor > 1.0))
        return fail ("Only a shorter duration removes segments that can be marked as collapsible sections.");
    CatSource s;
    if (auto e = readSource (*this, s, known, true); ! e.empty()) return fail (e);
    if (s.range.isEmpty()) return fail ("Nothing to mark.");

    std::vector<juce::Range<double>> ranges;
    for (const auto& e : planEdits (s, reduceGaps, percentile, speedFactor))
        ranges.push_back ({ (double) (s.range.getStart() + e.start) / s.rate,
                            (double) (s.range.getStart() + e.end()) / s.rate });
    const int added = addCollapsibleSections (ranges, true);
    return added > 0 ? added : fail ("No segment qualifies for removal in this range.");
}

int Application::contentAwareMarkRemovals (double percentile, std::string* errOut)
{
    const auto fail = [errOut] (std::string m) { if (errOut != nullptr) *errOut = std::move (m); return -1; };
    CatSource s;
    if (auto e = readSource (*this, s, nullptr, false); ! e.empty()) return fail (e);
    if (s.range.isEmpty()) return fail ("Nothing to mark.");

    const auto edits = sc::cat::reduceGapsEdits (s.analysis, percentile, 3);
    if (edits.empty()) return fail ("No gaps qualify for removal in this range.");
    const double t0 = (double) s.range.getStart() / s.rate;
    int added = 0;
    for (const auto& e : edits)
        markers().addRegionMarker (t0 + (double) e.start / s.rate, t0 + (double) e.end() / s.rate,
                                   "CAT remove " + juce::String (++added));
    return added;
}

bool Application::contentAwareExportVariation (std::string* errOut, double windowSecs)
{
    const auto fail = [errOut] (std::string m) { if (errOut != nullptr) *errOut = std::move (m); return false; };
    CatSource s;
    if (auto e = readSource (*this, s, nullptr, false); ! e.empty()) return fail (e);
    if (s.range.isEmpty()) return fail ("Nothing to analyse.");
    FileDoc* d = doc();

    // Unique table name: CAT Variation, CAT Variation 2, ...
    const juce::String baseName = "CAT Variation";
    juce::String name = baseName;
    const auto taken = [d] (const juce::String& n)
    { return std::any_of (d->tables.begin(), d->tables.end(), [&] (const auto& t) { return t.name == n; }); };
    for (int n = 2; taken (name); ++n)
        name = baseName + " " + juce::String (n);

    sc::tables::TableData t;
    t.name = name;
    // One row per gap: row i sits at the centre of gap i in document time.
    const double hopSecs = (double) s.analysis.hop / s.rate;
    t.sampleRate = 1.0 / hopSecs;                       // rows per second
    t.offsetSecs = (double) s.range.getStart() / s.rate + 0.5 * hopSecs;

    // The first palette colours unused by the document's parameters.
    std::set<int> used;
    for (const auto& other : d->tables)
        for (const auto& q : other.params)
            used.insert (q.colorIndex);
    const auto add = [&] (const char* param, std::vector<double> values)
    {
        sc::tables::ParamData p;
        p.name = param;
        p.values = std::move (values);
        int ci = 0;
        while (ci < 12 && used.count (ci) > 0) ++ci;
        used.insert (ci);
        p.colorIndex = ci;
        t.params.push_back (std::move (p));
    };
    add ("Variation", s.analysis.normDiff);
    add ("Change Index", sc::cat::changeIndex (s.analysis, windowSecs));

    d->tables.push_back (std::move (t));
    d->metaDirty = true;   // the tables persist with the file metadata
    if (onTablesChanged)
        onTablesChanged();
    return true;
}

// ------------------------------------------------------- Smart Music Remix --

namespace
{
/** The active range, its analysis (`known` when it is of this range) and, for
    an edit, its audio. */
struct RemixSource : Source { sc::remix::Analysis analysis; };

std::string readSource (Application& app, RemixSource& out, const sc::remix::Analysis* known, bool keepAudio)
{
    if (auto e = findSource (app, out); ! e.empty()) return e;
    const double seconds = (double) out.range.getLength() / std::max (1.0, out.rate);
    if (seconds > sc::remix::kMaxSeconds)
        return "The music is too long to remix: select at most " + std::to_string ((int) (sc::remix::kMaxSeconds / 60.0)) + " minutes.";
    const bool have = known != nullptr && known->units() > 0 && known->rate == out.rate && known->span == out.range.getLength();
    if (have) out.analysis = *known;
    if (have && ! keepAudio) return {};
    if (auto e = readAudio (app, out); ! e.empty()) return e;
    if (! have && ! sc::remix::analyze (out.data, out.nch, out.rate, out.analysis))
        return "The music is too short to remix: 8 beats at least are needed.";
    return {};
}

/** Why nothing can be done, for the user. */
std::string whyNot (const sc::remix::Analysis& a, const Application::RemixPreview& p, const Application::RemixOptions& o)
{
    if (! (o.seconds > 0.0)) return "Invalid duration.";
    if (p.plan.edits.empty())
        return "No passage of this music can be left out or repeated for that duration. Try another one, shorter "
               "passages, or a Tempo Change.";
    return "The nearest duration with these settings is " + juce::String (((double) a.span + (double) p.plan.delta) / a.rate, 2).toStdString()
           + " s, too far for a slight tempo change. Try other settings, or turn Exact duration off.";
}
} // namespace

double Application::editedRangeSeconds ()
{
    const double length = audioEngine().isFileLoaded() ? (double) audioEngine().numSamples() / audioEngine().sampleRate() : 0.0;
    return selection.isEmpty() ? length : selection.getIntersectionWith ({ 0.0, length }).getLength();
}

Application::RemixPreview Application::previewRemix (const sc::remix::Analysis& a, const RemixOptions& o)
{
    RemixPreview p;
    const double old = (double) a.span / a.rate;
    p.seconds = old;
    if (! (o.seconds > 0.0) || a.units() == 0) return p;
    p.plan = sc::remix::plan (a, (int64_t) std::llround ((o.seconds - old) * a.rate), o.settings);
    p.seconds = ((double) a.span + (double) p.plan.delta) / a.rate;
    p.possible = ! p.plan.edits.empty();
    if (o.exact)
    {
        p.tempoPercent = 100.0 * (p.seconds / o.seconds - 1.0);
        p.possible = std::abs (p.tempoPercent) <= kMaxRemixTempo && std::abs (o.seconds - old) > 0.5 / a.rate;
        if (p.possible) p.seconds = o.seconds;
    }
    return p;
}

bool Application::remixAnalyzeActiveRange (sc::remix::Analysis& out, std::string* errOut)
{
    RemixSource s;
    if (auto e = readSource (*this, s, nullptr, false); ! e.empty())
    {
        if (errOut != nullptr) *errOut = std::move (e);
        return false;
    }
    out = std::move (s.analysis);
    return true;
}

bool Application::musicRemix (const RemixOptions& options, std::string* errOut, const sc::remix::Analysis* known)
{
    const auto fail = [errOut] (std::string m) { if (errOut != nullptr) *errOut = std::move (m); return false; };
    if (std::abs (options.seconds - editedRangeSeconds()) * audioEngine().sampleRate() < 1.0) return true;   // the duration it has
    RemixSource s;
    if (auto e = readSource (*this, s, known, true); ! e.empty()) return fail (e);
    const auto preview = previewRemix (s.analysis, options);
    if (! preview.possible) return fail (whyNot (s.analysis, preview, options));

    const auto edits = sc::remix::joins (s.data, s.nch, s.rate, preview.plan);
    auto newData = sc::cat::applyEdits (s.data, s.nch, s.rate, edits);
    // The rest of the way to the exact duration.
    const auto wanted = (int64_t) std::llround (options.seconds * s.rate);
    double k = 1.0;
    if (options.exact && (int64_t) newData[0].size() != wanted)
    {
        k = (double) wanted / (double) newData[0].size();
        newData = sc::stretch::stretchChannels (newData, s.rate, (int) wanted);
    }

    const auto map = std::make_shared<sc::cat::TimeMap> (edits, s.range.getLength(), s.rate);
    const double oldEnd = (double) s.range.getLength() / s.rate, newEnd = (double) newData[0].size() / s.rate;
    return replaceRangeAndFollow (s.range, newData, "Smart music remix",
        [map, k, oldEnd, newEnd] (double t) { return t >= oldEnd ? t - oldEnd + newEnd : std::min (newEnd, map->forward (t) * k); },
        [map, k, oldEnd, newEnd] (double t) { return t >= newEnd ? t - newEnd + oldEnd : map->inverse (t / k); }, errOut);
}

int Application::musicRemixMarkSections (const RemixOptions& options, std::string* errOut, const sc::remix::Analysis* known)
{
    const auto fail = [errOut] (std::string m) { if (errOut != nullptr) *errOut = std::move (m); return -1; };
    if (options.seconds >= editedRangeSeconds())
        return fail ("Only a shorter duration leaves out passages that can be marked as collapsible sections.");
    RemixSource s;
    if (auto e = readSource (*this, s, known, true); ! e.empty()) return fail (e);
    auto o = options;
    o.exact = false;   // the audio stays
    const auto preview = previewRemix (s.analysis, o);
    if (! preview.possible) return fail (whyNot (s.analysis, preview, o));
    std::vector<juce::Range<double>> ranges;
    for (const auto& e : sc::remix::joins (s.data, s.nch, s.rate, preview.plan))
        ranges.push_back ({ (double) (s.range.getStart() + e.start) / s.rate, (double) (s.range.getStart() + e.end()) / s.rate });
    const int added = addCollapsibleSections (ranges, true);
    return added > 0 ? added : fail ("These passages are collapsible sections already.");
}
