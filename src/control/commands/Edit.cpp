// SpectroCraft - AI control lot 6: typed commands for every action step
// (effect.* / gen.* / edit.*, aliases = the old step types), clipboard edits,
// documents, selection tools, settings, recent files, metadata, recording,
// recorded actions, tables.
#include "control/CommandRegistry.h"
#include "control/ControlState.h"
#include "control/PathPolicy.h"
#include "control/StateJson.h"
#include "control/StepRunner.h"
#include "Application.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace sc::control {

namespace {

Outcome invalid (const juce::String& path, const juce::String& expected, const juce::String& msg)
{
    return Outcome::failure (err::invalidParams, msg, obj ({ { "path", path }, { "expected", expected } }));
}

// ---------------------------------------------------------------- typed steps

struct TypedStep
{
    const char* id;
    const char* type;      // sc::actionTypes
    const char* title;
    std::vector<ParamSpec> params;
};

/** Effects > Compressor / Limiter (issue #323): the keys of sc::dyn::toVar,
    all optional. */
std::vector<ParamSpec> compressorParams()
{
    using namespace sc::dyn;
    const Params d;
    return {
        P ("curve", PType::String).oneOf ({ "ratio", "points" }).def ("ratio").describe ("threshold / ratio / knee, or \"points\""),
        P ("threshold", PType::Number).range (kMinLevelDb, kMaxLevelDb).def (d.threshold).describe ("dBFS"),
        P ("ratio", PType::Number).range (1, kInfiniteRatio).def (d.ratio).describe ("4 = 4:1; 100 = infinite (a limiter)"),
        P ("knee", PType::Number).range (0, kMaxKneeDb).def (d.knee).describe ("Width in dB, centred on the threshold"),
        P ("points", PType::Array).items (PType::Object).describe ("[{in, out}] in dBFS: any curve, straight lines between the points"),
        P ("makeup", PType::Number).range (-kMaxMakeupDb, kMaxMakeupDb).def (d.makeup).describe ("Make-up gain in dB"),
        P ("autoMakeup", PType::Boolean).def (d.autoMakeup).describe ("Make-up so that 0 dBFS in gives 0 dBFS out"),
        P ("mix", PType::Number).range (0, 100).def (d.mix).describe ("% of the processed signal"),
        P ("instant", PType::Boolean).def (d.instant)
            .describe ("true = no attack, release or detector: every sample's amplitude goes through the curve by itself"),
        P ("attack", PType::Number).range (0, kMaxAttackMs).def (d.attack).describe ("ms (63 % of a step)"),
        P ("hold", PType::Number).range (0, kMaxHoldMs).def (d.hold).describe ("ms"),
        P ("release", PType::Number).range (0, kMaxReleaseMs).def (d.release).describe ("ms (63 % of a step)"),
        P ("autoRelease", PType::Boolean).def (d.autoRelease).describe ("Fast after short peaks, slow after long loud passages"),
        P ("lookAhead", PType::Number).range (0, kMaxLookAheadMs).def (d.lookAhead).describe ("ms"),
        P ("detector", PType::String).oneOf ({ "peak", "rms" }).def ("peak"),
        P ("rmsWindow", PType::Number).range (kMinRmsMs, kMaxRmsMs).def (d.rmsWindow).describe ("ms"),
        P ("linked", PType::Boolean).def (d.linked).describe ("One gain for every channel, from the loudest one"),
        P ("keyChannel", PType::Integer).range (-1, 1023).def (d.keyChannel).describe ("0-based channel the detector listens to (side chain); -1 = the processed ones"),
        P ("lowCut", PType::Number).range (0, kMaxCutHz).def (d.lowCut).describe ("High-pass on the detector in Hz, 0 = off"),
        P ("highCut", PType::Number).range (0, kMaxCutHz).def (d.highCut).describe ("Low-pass on the detector in Hz, 0 = off"),
        P ("limiter", PType::Boolean).def (d.limiter).describe ("A look-ahead limiter last (instant: it clips)"),
        P ("ceiling", PType::Number).range (kMinLevelDb, kMaxLevelDb).def (d.ceiling).describe ("The limiter's ceiling, dBFS"),
        P ("limiterRelease", PType::Number).range (0, kMaxReleaseMs).def (d.limiterRelease).describe ("ms"),
        P ("truePeak", PType::Boolean).def (d.truePeak).describe ("The limiter also holds the peaks between the samples"),
    };
}

std::vector<TypedStep> typedSteps()
{
    using namespace sc::actionTypes;
    const auto points = [] (const char* x) {
        return P ("points", PType::Array).req().items (PType::Object)
            .describe (juce::String ("[{") + x + ", g}] (g in dB)");
    };
    return {
        { "effect.silence",      kSilence,     "Silence the range", {} },
        { "effect.fadeIn",       kFadeIn,      "Fade in over the range", {} },
        { "effect.fadeOut",      kFadeOut,     "Fade out over the range", {} },
        { "effect.normalize",    kNormalize,   "Normalize the range", {} },
        { "effect.reverse",      kReverse,     "Reverse the range", {} },
        { "effect.invert",       kInvert,      "Invert the polarity of the range", {} },
        { "effect.changeGain",   kChangeGain,  "Change gain (dB)", { P ("db", PType::Number).req().range (-96, 96).describe ("Gain in dB") } },
        { "effect.timeStretch",  kTimeStretch, "Pitch-preserving tempo change", { P ("pct", PType::Number).req().range (-95, 1000).describe ("+ faster / - slower (%)") } },
        { "effect.catTimeScale", kCatTimeScale, "Content-aware time scale", { P ("reduceGaps", PType::Boolean).def (false),
                                                                              P ("percentile", PType::Number).range (0, 100).def (95),
                                                                              P ("speedFactor", PType::Number).range (0.1, 10).def (1.25) } },
        { "effect.filterEq",     kFilterEq,    "Zero-phase curve EQ", { points ("f") } },
        { "effect.envelope",     kEnvelope,    "Amplitude envelope over time", { points ("t") } },
        { "effect.compressor",   kCompressor,  "Compressor / limiter, or (instant) a remapping of every sample's amplitude", compressorParams() },
        { "effect.resample",     kResample,    "Resample the file (not undoable: clears the history)",
                                               { P ("rate", PType::Number).req().range (100, 768000),
                                                 P ("weights", PType::Array).describe ("Channel remix matrix [[...], ...]") } },
        { "gen.silence",         kGenSilence,  "Generate silence (replaces the range, or inserts at the playhead)", { P ("dur", PType::Number).req().range (0, 86400) } },
        { "gen.noise",           kGenNoise,    "Generate noise", { P ("type", PType::String).oneOf ({ "white", "pink", "brown" }).def ("white"),
                                                                   P ("intensity", PType::Number).range (0, 1).def (1),
                                                                   P ("dur", PType::Number).req().range (0, 86400) } },
        { "gen.tone",            kGenTone,     "Generate tones", { P ("tones", PType::Array).req().items (PType::Object).describe ("[{f: Hz, a: 0..1}]"),
                                                                   P ("shape", PType::String).oneOf ({ "sine", "square", "sawtooth", "triangle" }).def ("sine"),
                                                                   P ("dur", PType::Number).req().range (0, 86400) } },
        { "edit.delete",         kDelete,      "Delete the range", {} },
        { "edit.trim",           kTrim,        "Keep only the range", {} },
    };
}

/** effect.changeGain {db, select} == step.run {step:{type:"changeGain", params:{db}}, select}. */
Handler typedHandler (const juce::String& type, std::vector<juce::String> keys)
{
    return [type, keys] (Context& ctx) {
        // Generators: refuse a size the machine cannot hold (no silent huge allocation).
        if (ctx.has ("dur"))
        {
            const double bytes = ctx.num ("dur", 0.0) * ctx.app.audioEngine().sampleRate()
                                 * std::max (1, ctx.app.audioEngine().numChannels()) * 4.0;
            if (bytes > 4.0 * 1024 * 1024 * 1024)
                return invalid ("dur", "<= 4 GiB of audio", "generated audio would exceed 4 GiB");
        }
        sc::ActionStep s;
        s.type = type;
        s.params = obj();
        for (const auto& k : keys)
            if (ctx.has (k.toRawUTF8())) set (s.params, k, ctx.get (k.toRawUTF8()));
        return runStepsCommand (ctx, { s }, true, true);
    };
}

// ---------------------------------------------------------------- clipboard edits

using EditFn = std::function<bool (Application&, std::string*)>;

Handler editHandler (EditFn fn, const char* what)
{
    return [fn, what] (Context& ctx) {
        std::optional<std::vector<int>> none;
        std::string e;
        // Explicit range (optional): same "select" as step.run.
        const auto sel = ctx.get ("select");
        if (isObj (sel))
        {
            const double a = (double) sel.getProperty ("start", 0.0), b = (double) sel.getProperty ("end", 0.0);
            if (b <= a) return invalid ("select.end", "> start", "select is empty");
            ctx.app.selectionRow = -1;
            ctx.app.setSelection ({ a, b });
        }
        else if (sel.isString())
            ctx.app.selectAll();
        FileDoc* d = ctx.app.doc();
        const size_t before = d != nullptr ? d->undo.undoSize() : 0;
        if (!fn (ctx.app, &e))
            return Outcome::failure (err::failed, juce::String (what) + ": " + (e.empty() ? std::string ("nothing done") : e));
        auto r = obj ({ { "applied", what } });
        if ((d = ctx.app.doc()) != nullptr)
        {
            if (d->undo.undoSize() != before && d->undo.canUndo())
                set (r, "description", d->undo.lastRecorded().description);
            set (r, "doc", d->id);
        }
        set (r, "clipboardSeconds", ctx.app.canPaste() && ctx.app.audioEngine().sampleRate() > 0
                                        ? (double) ctx.app.clipboard->getNumSamples() / ctx.app.audioEngine().sampleRate() : 0.0);
        return Outcome::success (r);
    };
}

// ---------------------------------------------------------------- documents / selection tools

Outcome docNewCmd (Context& ctx)
{
    const int ch = ctx.integer ("channels", 2);
    const double rate = ctx.num ("sampleRate", 48000.0);
    if (ctx.num ("durationSec", 0.0) * rate * ch * 4.0 > 4.0 * 1024 * 1024 * 1024)
        return invalid ("durationSec", "<= 4 GiB of audio", "the document would exceed 4 GiB");
    if (!ctx.app.newFile (ch, rate))
        return Outcome::failure (err::failed, "could not create the document");
    FileDoc* d = ctx.app.doc();
    if (d != nullptr && ctx.num ("durationSec", 0.0) > 0)
    {
        sc::ActionStep s;
        s.type = sc::actionTypes::kGenSilence;
        s.params = obj ({ { "dur", ctx.num ("durationSec", 0.0) } });
        std::string e;
        sc::applyActionStep (ctx.app, s, &e);
    }
    auto r = docSummary (ctx.app, *d);
    set (r, "doc", d->id);
    return Outcome::success (r);
}

Outcome selectionToolCmd (Context& ctx)
{
    const juce::String t = ctx.str ("tool");
    const SpectralSelMode m = t == "marquee" ? SpectralSelMode::Marquee
                            : t == "lasso" ? SpectralSelMode::Lasso
                            : t == "paintbrush" ? SpectralSelMode::Paintbrush
                            : t == "line" ? SpectralSelMode::Line : SpectralSelMode::TimeRange;
    ctx.app.setSelectionTool (m);
    if (ctx.app.onStateChange) ctx.app.onStateChange();
    return Outcome::success (obj ({ { "tool", t }, { "brushPct", ctx.app.brushPctValue() },
                                    { "brushHz", ctx.app.brushHzValue() },
                                    { "sizeInPercent", ctx.app.brushSizeInPercent() } }));
}

Outcome clearSpectralCmd (Context& ctx)
{
    ctx.app.clearSpectralSelection();
    return Outcome::success (obj ({ { "hasSpectral", ctx.app.hasSpectralSelection() } }));
}

Outcome brushCmd (Context& ctx)
{
    // Brush size: a percentage of the cursor's own frequency, snapped to the
    // 1/2/4/8/16/32 % ladder, or (Selection > Size in Percentage off, PR
    // #203) a half-height in Hz on the 5 .. 5000 Hz 1-2-5 ladder. "percent"
    // switches the mode (persisted like the menu item); "larger" steps the
    // ladder of the mode in use.
    if (ctx.has ("percent"))
        ctx.app.settings.brushSizeInPercent = ctx.flag ("percent", ctx.app.brushSizeInPercent());
    const bool sized = ctx.has ("pct") || ctx.has ("hz");
    if (ctx.has ("pct"))
        ctx.app.setBrushPct (ctx.num ("pct", ctx.app.brushRadiusPct () * 100.0));
    if (ctx.has ("hz"))
        ctx.app.setBrushHz (ctx.num ("hz", (double) ctx.app.brushHzValue ()));
    if (!sized && (ctx.has ("larger") || !ctx.has ("percent")))
        ctx.app.stepBrushRadius (ctx.flag ("larger", true));
    if (ctx.has ("percent"))
        ctx.app.saveSettings();
    if (ctx.app.onStateChange) ctx.app.onStateChange();
    return Outcome::success (obj ({ { "brushPct", ctx.app.brushPctValue() },
                                    { "brushHz", ctx.app.brushHzValue() },
                                    { "sizeInPercent", ctx.app.brushSizeInPercent() } }));
}

Outcome splitCmd (Context& ctx)
{
    std::string e;
    if (!ctx.app.splitSpectralSelectionConfigured (&e))
        return Outcome::failure (err::failed, juce::String (e), obj ({ { "hint", "needs a spectral selection and a configured split (Effects menu)" } }));
    return Outcome::success (obj ({ { "channels", ctx.app.audioEngine().numChannels() } }));
}

// ---------------------------------------------------------------- settings

/** API-settable settings: name -> getter/setter with the same clamps as
    loadSettings. Security: control_enabled / control_roots are NOT here (a
    client must not widen its own access). */
struct SettingKey
{
    const char* name;
    PType type;
    std::function<juce::var (const Settings&)> get;
    std::function<juce::var (Settings&, const juce::var&)> set;   // returns the value applied
};

int pow2Clamp (int v, int lo, int hi)
{
    int p = lo;
    while (p < v && p < hi) p *= 2;
    return std::clamp (p, lo, hi);
}

std::vector<SettingKey> settingKeys()
{
    auto b = [] (const char* n, bool Settings::* f) {
        return SettingKey { n, PType::Boolean, [f] (const Settings& s) { return juce::var (s.*f); },
                            [f] (Settings& s, const juce::var& v) { s.*f = (bool) v; return juce::var (s.*f); } };
    };
    return {
        { "fft_size", PType::Integer, [] (const Settings& s) { return juce::var (s.fftSize); },
          [] (Settings& s, const juce::var& v) { s.fftSize = pow2Clamp ((int) v, 512, 65536); return juce::var (s.fftSize); } },
        b ("fft_auto", &Settings::fftAuto),
        b ("fft_multires", &Settings::fftMultiRes),
        b ("log_freq", &Settings::logFrequency),
        // Spectral Controls > Readability (issue #69): display only.
        b ("readability", &Settings::readability),
        { "readability_freq", PType::Number, [] (const Settings& s) { return juce::var ((double) s.freqBalance); },
          [] (Settings& s, const juce::var& v) { s.freqBalance = (float) std::clamp ((double) v, 0.0, 1.0); return juce::var ((double) s.freqBalance); } },
        { "readability_time", PType::Number, [] (const Settings& s) { return juce::var ((double) s.timeBalance); },
          [] (Settings& s, const juce::var& v) { s.timeBalance = (float) std::clamp ((double) v, 0.0, 1.0); return juce::var ((double) s.timeBalance); } },
        b ("snap_zero", &Settings::snapToZeroCrossings),
        { "fft_local_n", PType::Integer, [] (const Settings& s) { return juce::var (s.fftLocalN); },
          [] (Settings& s, const juce::var& v) { s.fftLocalN = pow2Clamp ((int) v, 1024, 65536); return juce::var (s.fftLocalN); } },
        { "fft_axis_mode", PType::Integer, [] (const Settings& s) { return juce::var (s.fftAxisMode); },
          [] (Settings& s, const juce::var& v) { s.fftAxisMode = std::clamp ((int) v, 0, 5); return juce::var (s.fftAxisMode); } },
        { "fft_track", PType::Integer, [] (const Settings& s) { return juce::var (s.fftTrack); },
          [] (Settings& s, const juce::var& v) { s.fftTrack = std::clamp ((int) v, 0, 2); return juce::var (s.fftTrack); } },
        b ("multi_instance", &Settings::allowMultipleInstances),
        b ("check_updates_startup", &Settings::checkUpdatesAtStartup),   // docs/updates.md
        b ("track_axis_right", &Settings::trackAxisOnRight),
        b ("track_ruler_bottom", &Settings::trackRulerAtBottom),
        b ("show_amp_grid", &Settings::showAmpGrid),
        b ("show_freq_grid", &Settings::showFreqGrid),
        b ("show_third_oct_grid", &Settings::showThirdOctaveGrid),
        b ("show_ded_track_grid", &Settings::showDedicatedTrackGrid),
        b ("brush_size_percent", &Settings::brushSizeInPercent),   // Selection > Size in Percentage (PR #203)
        b ("smooth_line", &Settings::smoothLine),                  // Selection > Smooth Line (issue #226)
        b ("export_axes", &Settings::exportAxes),
        b ("export_markers", &Settings::exportMarkers),
        b ("export_selections", &Settings::exportSelections),
        b ("export_drawings", &Settings::exportDrawings),
        b ("export_filename_header", &Settings::exportFilenameHeader),
    };
}

Outcome settingsGetCmd (Context& ctx)
{
    auto keys = settingKeys();
    juce::StringArray want;
    const auto k = ctx.get ("keys");
    if (k.isArray()) for (int i = 0; i < k.size(); ++i) want.add (k[i].toString());
    auto values = obj();
    for (const auto& s : keys)
        if (want.isEmpty() || want.contains (s.name)) set (values, s.name, s.get (ctx.app.settings));
    if (want.isEmpty() || want.contains ("ai_device")) set (values, "ai_device", juce::String (ctx.app.aiDevicePref));
    if (want.isEmpty() || want.contains ("ai_auto_download")) set (values, "ai_auto_download", ctx.app.aiAutoDownload);
    if (want.isEmpty() || want.contains ("control_enabled")) set (values, "control_enabled", ctx.app.settings.controlEnabled);
    for (const auto& w : want)
        if (!values.hasProperty (w))
            return invalid ("keys", "known setting names", "unknown setting \"" + w + "\"");
    return Outcome::success (obj ({ { "values", values },
                                    { "file", ctx.app.recentStore != nullptr ? juce::var (ctx.app.recentStore->getFile().getFullPathName()) : juce::var() } }));
}

Outcome settingsSetCmd (Context& ctx)
{
    const auto vals = ctx.get ("values");
    auto keys = settingKeys();
    auto applied = obj();
    juce::Array<juce::var> clamped;
    if (auto* o = vals.getDynamicObject())
    {
        // Validate everything first: unknown key or wrong type -> nothing applied.
        for (const auto& kv : o->getProperties())
        {
            const juce::String n = kv.name.toString();
            const SettingKey* sk = nullptr;
            for (const auto& s : keys) if (n == s.name) sk = &s;
            if (sk == nullptr && n != "ai_auto_download")
                return invalid ("values." + n, "an API-settable setting (see settings.get)",
                                n.startsWith ("control_") ? "control settings cannot be changed through the API"
                                                          : "unknown setting \"" + n + "\"");
            const bool isBool = sk == nullptr || sk->type == PType::Boolean;
            if (isBool ? !kv.value.isBool() : !(kv.value.isInt() || kv.value.isInt64() || kv.value.isDouble()))
                return invalid ("values." + n, isBool ? "boolean" : "integer", "wrong type for " + n);
        }
        for (const auto& kv : o->getProperties())
        {
            const juce::String n = kv.name.toString();
            if (n == "ai_auto_download") { ctx.app.aiAutoDownload = (bool) kv.value; set (applied, n, ctx.app.aiAutoDownload); continue; }
            for (const auto& s : keys)
                if (n == s.name)
                {
                    const auto got = s.set (ctx.app.settings, kv.value);
                    set (applied, n, got);
                    if (got != kv.value && !(kv.value.isBool())) clamped.add (n);
                }
        }
    }
    ctx.app.saveSettings();
    ctx.app.saveAiSettings();
    if (ctx.app.onStateChange) ctx.app.onStateChange();
    return Outcome::success (obj ({ { "applied", applied }, { "clamped", clamped }, { "persisted", true } }));
}

// ---------------------------------------------------------------- recent / meta / record / actions / tables

Outcome recentListCmd (Context& ctx)
{
    juce::Array<juce::var> a;
    for (const auto& f : ctx.app.recentFiles)
        a.add (obj ({ { "path", f.getFullPathName() }, { "exists", f.existsAsFile() } }));
    return Outcome::success (obj ({ { "recent", a } }));
}

Outcome recentRemoveCmd (Context& ctx)
{
    const juce::File f (ctx.str ("path"));
    ctx.app.removeRecentFile (f);
    return recentListCmd (ctx);
}

Outcome recentClearCmd (Context& ctx)
{
    ctx.app.clearRecentFiles();
    return recentListCmd (ctx);
}

Outcome metaSetModeCmd (Context& ctx)
{
    const auto mode = ctx.str ("mode") == "external" ? sc::MetaMode::External : sc::MetaMode::Embedded;
    if (!ctx.app.setActiveDocMetaMode (mode))
        return Outcome::failure (err::failed, "could not switch the metadata storage (embedding needs a .wav, a .flac or a .wv)");
    return Outcome::success (obj ({ { "mode", metaModeName (*ctx.doc) }, { "metaDirty", (bool) ctx.doc->metaDirty } }));
}

Outcome metaSaveCmd (Context& ctx)
{
    std::string e;
    if (!ctx.app.saveActiveDocMeta (&e))
        return Outcome::failure (err::failed, juce::String (e));
    return Outcome::success (obj ({ { "mode", metaModeName (*ctx.doc) }, { "metaDirty", (bool) ctx.doc->metaDirty } }));
}

Outcome recordStartCmd (Context& ctx)
{
    if (ctx.app.recording.active)
        return Outcome::failure (err::busy, "already recording");
    std::string e;
    if (!ctx.app.startRecording (&e))
        return Outcome::failure (err::failed, juce::String (e), obj ({ { "hint", "choose a recording device in Transport > Recording Device" } }));
    FileDoc* d = ctx.app.recDoc();
    return Outcome::success (obj ({ { "recording", true }, { "doc", d != nullptr ? juce::var (d->id) : juce::var() } }));
}

Outcome recordStopCmd (Context& ctx)
{
    if (!ctx.app.recording.active)
        return Outcome::failure (err::failed, "not recording");
    FileDoc* d = ctx.app.recDoc();
    const int id = d != nullptr ? d->id : -1;
    ctx.app.stopRecording();
    return Outcome::success (obj ({ { "recording", false }, { "doc", id } }));
}

Outcome recordModeCmd (Context& ctx)
{
    const juce::String m = ctx.str ("mode", "unlimited");
    using M = Application::RecordingState::Mode;
    const M mode = m == "loop" ? M::Loop : m == "timed" ? M::Timed : M::Unlimited;
    if (mode != M::Unlimited && ctx.num ("seconds", 0.0) <= 0)
        return invalid ("seconds", "> 0", "loop and timed modes need seconds");
    ctx.app.setRecordingMode (mode, ctx.num ("seconds", 0.0));
    return Outcome::success (obj ({ { "mode", m }, { "seconds", ctx.app.recording.durationSecs } }));
}

Outcome actionsListCmd (Context& ctx)
{
    juce::Array<juce::var> a;
    for (int i = 0; i < ctx.app.actions.size(); ++i)
    {
        auto v = ctx.app.actions.get (i)->toJson();
        set (v, "index", i);
        a.add (v);
    }
    return Outcome::success (obj ({ { "actions", a },
                                    { "recording", ctx.app.actionRec.active } }));
}

Outcome actionsRunCmd (Context& ctx)
{
    const sc::Action* act = nullptr;
    if (ctx.has ("name"))
    {
        for (int i = 0; i < ctx.app.actions.size(); ++i)
            if (ctx.app.actions.get (i)->name == ctx.str ("name")) act = ctx.app.actions.get (i);
    }
    else
        act = ctx.app.actions.get (ctx.integer ("index", -1));
    if (act == nullptr) return invalid ("name", "a recorded action (actions.list)", "no such action");
    if (act->steps.empty()) return Outcome::failure (err::failed, "the action has no steps");
    return runStepsCommand (ctx, act->steps, ctx.flag ("stopOnError", true), false);
}

Outcome tablesListCmd (Context& ctx)
{
    juce::Array<juce::var> a;
    for (const auto& t : ctx.app.activeTables())
        a.add (obj ({ { "name", t.name }, { "parameters", (int) t.params.size() }, { "sampleRate", t.sampleRate },
                      { "durationSec", t.duration() }, { "visible", t.visible } }));
    return Outcome::success (obj ({ { "tables", a }, { "mode", ctx.app.tablesMode() } }));
}

// Issue #207: read, rename, edit and delete tables and their parameters.

/** The table named by "table": its index in tables.list, or its name. */
int tableIndexOf (Context& ctx, Outcome& bad)
{
    auto& ts = ctx.app.activeTables();
    const auto v = ctx.get ("table");
    if (v.isString())
    {
        for (size_t i = 0; i < ts.size(); ++i)
            if (ts[i].name == v.toString()) return (int) i;
        bad = invalid ("table", "a table's name or index (tables.list)", "no table named \"" + v.toString() + "\"");
        return -1;
    }
    const int i = (v.isInt() || v.isInt64() || v.isDouble()) ? (int) v : -1;
    if (i < 0 || i >= (int) ts.size())
    {
        bad = invalid ("table", "a table's name or index 0.." + juce::String ((int) ts.size() - 1),
                       ts.empty() ? "the document has no tables" : "no table at that index");
        return -1;
    }
    return i;
}

/** The parameter named by "parameter" in table t (-1 when absent: the table
    itself; -2 on error). */
int paramIndexOf (Context& ctx, const sc::tables::TableData& t, Outcome& bad)
{
    if (!ctx.has ("parameter")) return -1;
    const auto v = ctx.get ("parameter");
    if (v.isString())
    {
        for (size_t i = 0; i < t.params.size(); ++i)
            if (t.params[i].name == v.toString()) return (int) i;
        bad = invalid ("parameter", "a parameter's name or index (tables.get)", "no parameter named \"" + v.toString() + "\"");
        return -2;
    }
    const int i = (v.isInt() || v.isInt64() || v.isDouble()) ? (int) v : -1;
    if (i < 0 || i >= (int) t.params.size())
    {
        bad = invalid ("parameter", "a parameter's name or index 0.." + juce::String ((int) t.params.size() - 1),
                       "no parameter at that index");
        return -2;
    }
    return i;
}

juce::var paramVar (const sc::tables::TableData& t, int i, bool withValues, int maxValues)
{
    const auto& p = t.params[(size_t) i];
    auto v = obj ({ { "index", i }, { "name", p.name }, { "comment", p.comment }, { "visible", p.visible },
                    { "count", (int) p.values.size() }, { "offsetSecs", p.offsetSecs }, { "scaleTime", p.scaleTime },
                    { "colorIndex", p.colorIndex } });
    if (withValues)
    {
        juce::Array<juce::var> a;
        const int n = std::min ((int) p.values.size(), maxValues);
        a.ensureStorageAllocated (n);
        for (int k = 0; k < n; ++k) a.add (std::isfinite (p.values[(size_t) k]) ? juce::var (p.values[(size_t) k]) : juce::var());
        set (v, "values", a);
        if (n < (int) p.values.size()) set (v, "truncated", true);
    }
    return v;
}

juce::var tableVar (const sc::tables::TableData& t, int index, bool withValues, int maxValues)
{
    juce::Array<juce::var> ps;
    for (int i = 0; i < (int) t.params.size(); ++i) ps.add (paramVar (t, i, withValues, maxValues));
    return obj ({ { "index", index }, { "name", t.name }, { "comment", t.comment }, { "visible", t.visible },
                  { "sampleRate", t.sampleRate }, { "offsetSecs", t.offsetSecs }, { "scaleTime", t.scaleTime },
                  { "durationSec", t.duration() }, { "parameters", ps } });
}

void tablesChanged (Context& ctx)
{
    ctx.doc->metaDirty = true;   // saved with the file's metadata
    if (ctx.app.onTablesChanged) ctx.app.onTablesChanged();
    if (ctx.app.onStateChange) ctx.app.onStateChange();
}

Outcome tablesGetCmd (Context& ctx)
{
    Outcome bad;
    const int ti = tableIndexOf (ctx, bad);
    if (ti < 0) return bad;
    const auto& t = ctx.app.activeTables()[(size_t) ti];
    const int pi = paramIndexOf (ctx, t, bad);
    if (pi == -2) return bad;
    const bool values = ctx.flag ("values", true);
    const int maxValues = ctx.integer ("maxValues", 100000);
    if (pi >= 0)
    {
        auto v = paramVar (t, pi, values, maxValues);
        set (v, "table", t.name);
        set (v, "sampleRate", t.sampleRate);
        return Outcome::success (v);
    }
    return Outcome::success (tableVar (t, ti, values, maxValues));
}

Outcome tablesRenameCmd (Context& ctx)
{
    Outcome bad;
    const int ti = tableIndexOf (ctx, bad);
    if (ti < 0) return bad;
    auto& t = ctx.app.activeTables()[(size_t) ti];
    const int pi = paramIndexOf (ctx, t, bad);
    if (pi == -2) return bad;
    const auto name = ctx.str ("name").trim();
    if (name.isEmpty()) return invalid ("name", "a non-empty name", "a table or parameter keeps a name");
    if (pi >= 0) t.params[(size_t) pi].name = name;
    else t.name = name;
    tablesChanged (ctx);
    return Outcome::success (tableVar (t, ti, false, 0));
}

Outcome tablesDeleteCmd (Context& ctx)
{
    Outcome bad;
    const int ti = tableIndexOf (ctx, bad);
    if (ti < 0) return bad;
    auto& ts = ctx.app.activeTables();
    const int pi = paramIndexOf (ctx, ts[(size_t) ti], bad);
    if (pi == -2) return bad;
    juce::String what;
    if (pi >= 0)
    {
        auto& ps = ts[(size_t) ti].params;
        what = ps[(size_t) pi].name;
        ps.erase (ps.begin() + pi);
    }
    else
    {
        what = ts[(size_t) ti].name;
        ts.erase (ts.begin() + ti);
    }
    tablesChanged (ctx);
    return Outcome::success (obj ({ { "deleted", what }, { "parameter", pi >= 0 }, { "tables", (int) ts.size() } }));
}

Outcome tablesEditCmd (Context& ctx)
{
    // The fields the Tables panel edits: comment, visibility, time
    // alignment (offset, scale), the table's rows per second, a parameter's
    // values and colour.
    Outcome bad;
    const int ti = tableIndexOf (ctx, bad);
    if (ti < 0) return bad;
    auto& t = ctx.app.activeTables()[(size_t) ti];
    const int pi = paramIndexOf (ctx, t, bad);
    if (pi == -2) return bad;
    auto finite = [&] (const char* k, double lo, double hi, double& out) -> bool
    {
        if (!ctx.has (k)) return true;
        const double v = ctx.num (k, 0.0);
        if (!std::isfinite (v) || v < lo || v > hi)
        {
            bad = invalid (k, juce::String (lo) + ".." + juce::String (hi), juce::String (k) + " is out of range");
            return false;
        }
        out = v;
        return true;
    };
    if (pi < 0 && (ctx.has ("values") || ctx.has ("colorIndex")))
        return invalid ("parameter", "a parameter (values and colours are per parameter)", "name the parameter to change");
    if (pi >= 0 && ctx.has ("sampleRate"))
        return invalid ("sampleRate", "the table (no parameter)", "the rows per second belong to the table");
    double offset = pi >= 0 ? t.params[(size_t) pi].offsetSecs : t.offsetSecs;
    double scale = pi >= 0 ? t.params[(size_t) pi].scaleTime : t.scaleTime;
    double rate = t.sampleRate;
    if (!finite ("offsetSecs", -1.0e7, 1.0e7, offset) || !finite ("scaleTime", 1.0e-6, 1.0e6, scale)
        || !finite ("sampleRate", 1.0e-6, 1.0e7, rate))
        return bad;
    std::vector<double> values;
    if (ctx.has ("values"))
    {
        const auto a = ctx.get ("values");
        if (a.size() > 10000000) return invalid ("values", "at most 10000000 values", "too many values");
        values.reserve ((size_t) a.size());
        for (int k = 0; k < a.size(); ++k)
            values.push_back (a[k].isVoid() ? std::numeric_limits<double>::quiet_NaN() : (double) a[k]);
    }
    if (pi >= 0)
    {
        auto& p = t.params[(size_t) pi];
        if (ctx.has ("comment")) p.comment = ctx.str ("comment");
        if (ctx.has ("visible")) p.visible = ctx.flag ("visible", p.visible);
        if (ctx.has ("colorIndex")) p.colorIndex = std::max (0, ctx.integer ("colorIndex", p.colorIndex));
        if (ctx.has ("values")) p.values = std::move (values);
        p.offsetSecs = offset;
        p.scaleTime = scale;
    }
    else
    {
        if (ctx.has ("comment")) t.comment = ctx.str ("comment");
        if (ctx.has ("visible")) t.visible = ctx.flag ("visible", t.visible);
        t.offsetSecs = offset;
        t.scaleTime = scale;
        t.sampleRate = rate;
    }
    tablesChanged (ctx);
    return Outcome::success (tableVar (t, ti, false, 0));
}

Outcome tablesImportCmd (Context& ctx)
{
    const juce::String p = ctx.str ("path");
    if (!juce::File::isAbsolutePath (p)) return invalid ("path", "absolute .csv path", "path must be absolute");
    const juce::File f (p);
    {
        const auto chk = checkPath (ctx.app, f, false, ctx.confirmed());
        if (!chk.ok) return chk;
    }
    if (!f.existsAsFile() || f.getSize() > 64 * 1024 * 1024)
        return Outcome::failure (err::failed, "missing or too large (> 64 MB): " + f.getFullPathName());
    std::string e;
    if (!ctx.app.addTableFromCsv (f.getFileNameWithoutExtension(), f.loadFileAsString(), &e))
        return Outcome::failure (err::failed, juce::String (e));
    return tablesListCmd (ctx);
}

} // namespace

void registerEditCommands (CommandRegistry& r)
{
    for (const auto& t : typedSteps())
    {
        auto params = stepScopeParams();
        std::vector<juce::String> keys;
        for (const auto& p : t.params) keys.push_back (p.name);
        params.insert (params.begin(), t.params.begin(), t.params.end());
        const juce::String cat = juce::String (t.id).upToFirstOccurrenceOf (".", false, false);
        r.add ({ t.id, t.title, cat, params, {}, Mutates | NeedsDoc, { t.type }, typedHandler (t.type, keys) });
    }

    const auto sel = P ("select", PType::Range).describe ("\"all\" or {start, end} (default: current selection)");
    r.add ({ "edit.cut", "Cut the range to the app clipboard", "edit", { sel }, {}, Mutates | NeedsDoc, { "cut" },
             editHandler ([] (Application& a, std::string* e) { return a.cut (e); }, "cut") });
    r.add ({ "edit.copy", "Copy the range to the app clipboard", "edit", { sel }, {}, NeedsDoc, { "copy" },
             editHandler ([] (Application& a, std::string*) { a.copy(); return a.canPaste(); }, "copy") });
    r.add ({ "edit.paste", "Insert the clipboard at the selection start / playhead", "edit", { sel }, {}, Mutates | NeedsDoc, { "paste" },
             editHandler ([] (Application& a, std::string* e) { return a.paste (e); }, "paste") });
    r.add ({ "edit.pasteMix", "Mix the clipboard into the file", "edit", { sel }, {}, Mutates | NeedsDoc, { "pasteMix" },
             editHandler ([] (Application& a, std::string* e) { return a.pasteMix (e); }, "pasteMix") });
    r.add ({ "edit.pasteToNewChannels", "Paste the clipboard into new channels", "edit", { sel }, {}, Mutates | NeedsDoc, { "pasteToNewChannels" },
             editHandler ([] (Application& a, std::string* e) { return a.pasteToNewChannels (e); }, "pasteToNewChannels") });
    r.add ({ "edit.copyToNewFile", "Copy the range (visible channels) into a new document", "edit", { sel }, {}, NeedsDoc, { "copyToNewFile" },
             editHandler ([] (Application& a, std::string* e) { return a.copyToNewFile (e); }, "copyToNewFile") });
    r.add ({ "edit.splitSpectralSel", "Run the configured Split Spectral Selection", "edit", {}, {}, Mutates | NeedsDoc, {}, splitCmd });

    r.add ({ "doc.new", "New empty document", "doc",
             { P ("channels", PType::Integer).range (1, 64).def (2), P ("sampleRate", PType::Number).range (100, 768000).def (48000),
               P ("durationSec", PType::Number).range (0, 86400).def (0) },
             {}, NoDocSwitch, {}, docNewCmd });
    r.add ({ "selection.tool", "Spectral selection tool", "selection",
             { P ("tool", PType::String).req().oneOf ({ "timeRange", "marquee", "lasso", "paintbrush", "line" }) },
             {}, None, {}, selectionToolCmd });
    r.add ({ "selection.clearSpectral", "Clear the spectral selection", "selection", {}, {}, NeedsDoc, {}, clearSpectralCmd });
    r.add ({ "selection.brush", "Paintbrush and Line size: % of cursor frequency (1/2/4/8/16/32 ladder) or half-height in Hz "
                                "(5..5000, 1-2-5 ladder); percent picks which one is used", "selection",
             { P ("pct", PType::Number).range (1, 32), P ("hz", PType::Number).range (5, 5000),
               P ("percent", PType::Boolean), P ("larger", PType::Boolean) }, {}, None, {}, brushCmd });

    r.add ({ "settings.get", "Read settings (same clamps and names as the settings store)", "settings",
             { P ("keys", PType::Array).items (PType::String) }, {}, Query, {}, settingsGetCmd });
    r.add ({ "settings.set", "Change settings (clamped like the app, persisted); control_* refused", "settings",
             { P ("values", PType::Object).req().describe ("{name: value}; see settings.get") }, {}, None, {}, settingsSetCmd });

    r.add ({ "recent.list", "Open Recent list", "recent", {}, {}, Query, {}, recentListCmd });
    r.add ({ "recent.remove", "Remove a path from Open Recent", "recent", { P ("path", PType::String).req() }, {}, None, {}, recentRemoveCmd });
    r.add ({ "recent.clear", "Clear Open Recent", "recent", {}, {}, None, {}, recentClearCmd });

    r.add ({ "meta.setMode", "Metadata storage: embedded RIFF chunks or .meta.json sidecar (migrates on disk)", "meta",
             { P ("mode", PType::String).req().oneOf ({ "embedded", "external" }) }, {}, NeedsDoc | ActiveDocOnly, {}, metaSetModeCmd });
    r.add ({ "meta.save", "Write the metadata only (no audio)", "meta", {}, {}, NeedsDoc | ActiveDocOnly, {}, metaSaveCmd });

    r.add ({ "record.start", "Start recording (device chosen in the Transport menu): into the active file from the playhead, else a new file", "record", {}, {}, None, {}, recordStartCmd });
    r.add ({ "record.stop", "Stop recording", "record", {}, {}, None, {}, recordStopCmd });
    r.add ({ "record.setMode", "Recording mode", "record",
             { P ("mode", PType::String).req().oneOf ({ "unlimited", "loop", "timed" }), P ("seconds", PType::Number).min (0) },
             {}, None, {}, recordModeCmd });

    r.add ({ "actions.list", "Recorded actions (Actions panel)", "actions", {}, {}, Query, {}, actionsListCmd });
    r.add ({ "actions.run", "Replay a recorded action on a range (one history entry per step)", "actions",
             { P ("name", PType::String), P ("index", PType::Integer).min (0), P ("stopOnError", PType::Boolean).def (true),
               P ("select", PType::Range), P ("channels", PType::Array).items (PType::Integer, 0.0) },
             {}, Mutates | NeedsDoc, {}, actionsRunCmd });

    r.add ({ "tables.list", "Parameter tables of the document", "tables", {}, {}, NeedsDoc | Query, {}, tablesListCmd });
    r.add ({ "tables.importCsv", "Import a CSV table onto the document", "tables",
             { P ("path", PType::String).req(), P ("confirm", PType::Boolean) }, {}, NeedsDoc | ActiveDocOnly, {}, tablesImportCmd });
    const auto table = P ("table", PType::Any).req().describe ("The table's name or its index in tables.list");
    const auto param = P ("parameter", PType::Any).describe ("A parameter's name or index (omit: the table itself)");
    r.add ({ "tables.get", "A table (or one parameter) with its settings and values", "tables",
             { table, param, P ("values", PType::Boolean).def (true), P ("maxValues", PType::Integer).min (0).def (100000) },
             {}, NeedsDoc | Query, {}, tablesGetCmd });
    r.add ({ "tables.rename", "Rename a table or one of its parameters", "tables",
             { table, param, P ("name", PType::String).req() }, {}, NeedsDoc, {}, tablesRenameCmd });
    r.add ({ "tables.delete", "Delete a table, or one of its parameters", "tables",
             { table, param }, {}, NeedsDoc, {}, tablesDeleteCmd });
    r.add ({ "tables.edit", "Change a table's or a parameter's comment, visibility, time alignment (offsetSecs, scaleTime), "
                            "the table's rows per second, a parameter's values or colour", "tables",
             { table, param, P ("comment", PType::String), P ("visible", PType::Boolean),
               P ("offsetSecs", PType::Number), P ("scaleTime", PType::Number), P ("sampleRate", PType::Number),
               P ("values", PType::Array).describe ("A parameter's new values, one per row (null: no value)"),
               P ("colorIndex", PType::Integer).min (0) },
             {}, NeedsDoc, {}, tablesEditCmd });
}

} // namespace sc::control
