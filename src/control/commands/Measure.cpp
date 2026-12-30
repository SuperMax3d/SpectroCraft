// SpectroCraft - AI control: measurements (measure.*), spectrogram export,
// marker CSV (REPORT §6.6, lot 4). Thin wrappers over sc::measures (the
// module the FFT panel itself uses, so the numbers are the screen's) and
// SpectralEngine. Long measurements run as exclusive jobs: the document they
// read can be neither edited nor closed meanwhile.
#include "control/CommandRegistry.h"
#include "control/ControlState.h"
#include "control/PathPolicy.h"
#include "control/StateJson.h"
#include "control/StepRunner.h"
#include "control/UiBridge.h"
#include "Application.h"
#include "ContentAwareTimeScale.h"
#include "Measures.h"
#include "SpectralEngine.h"

#include <fstream>

namespace sc::control {

namespace ms = sc::measures;

namespace {

Outcome invalid (const juce::String& path, const juce::String& expected, const juce::String& msg)
{
    return Outcome::failure (err::invalidParams, msg, obj ({ { "path", path }, { "expected", expected } }));
}

/** Inline result size limit (values); beyond it data goes to a file. */
constexpr juce::int64 kInlineValues = 1000000;
/** Work above which a measurement runs as a job (sample-channels read). */
constexpr double kJobSampleChannels = 20.0e6;

struct Region { double t0 = 0, t1 = 0; };

bool regionOf (Context& ctx, Region& r, Outcome& bad, bool allowPoint = false)
{
    const double dur = ctx.doc->engine.duration();
    r.t0 = std::clamp (ctx.num ("start", 0.0), 0.0, dur);
    r.t1 = ctx.has ("end") ? std::clamp (ctx.num ("end", dur), 0.0, dur) : dur;
    if (r.t1 < r.t0 || (!allowPoint && r.t1 == r.t0 && dur > 0))
    {
        bad = invalid ("end", "> start", "end must be greater than start");
        return false;
    }
    return true;
}

bool channelsOf (Context& ctx, const char* key, std::vector<int>& out, Outcome& bad, bool single = false)
{
    const int n = ctx.doc->engine.numChannels();
    out.clear();
    if (single)
    {
        const int c = ctx.integer (key, 0);
        if (c < 0 || c >= n) { bad = invalid (key, "0.." + juce::String (n - 1), "channel does not exist"); return false; }
        out.push_back (c);
        return true;
    }
    const auto v = ctx.get (key);
    if (!v.isArray()) { for (int c = 0; c < n; ++c) out.push_back (c); return true; }
    for (int i = 0; i < v.size(); ++i)
    {
        const int c = (int) v[i];
        if (c < 0 || c >= n)
        {
            bad = invalid (juce::String (key) + "[" + juce::String (i) + "]", "0.." + juce::String (n - 1), "channel does not exist");
            return false;
        }
        if (std::find (out.begin(), out.end(), c) == out.end()) out.push_back (c);
    }
    if (out.empty()) { bad = invalid (key, "non-empty array", "no channel given"); return false; }
    return true;
}

bool fftSizeOf (Context& ctx, int def, int& n, Outcome& bad)
{
    n = ctx.integer ("fftSize", def);
    if (n < 2 || n > 65536 || (n & (n - 1)) != 0)
    {
        bad = invalid ("fftSize", "power of two in 2..65536", "fftSize must be a power of two in 2..65536");
        return false;
    }
    return true;
}

bool windowOf (Context& ctx, int& w, Outcome& bad)
{
    w = ms::windowTypeFromName (ctx.str ("window", "hann"));
    if (w < 0) { bad = invalid ("window", "hann, hamming or rect", "unknown window"); return false; }
    return true;
}

juce::var dbArray (const std::vector<double>& v)
{
    juce::Array<juce::var> a;
    a.ensureStorageAllocated ((int) v.size());
    for (double x : v) a.add (std::round (x * 1000.0) / 1000.0);
    return a;
}

juce::var dbArrayF (const std::vector<float>& v, double offset = 0.0)
{
    juce::Array<juce::var> a;
    a.ensureStorageAllocated ((int) v.size());
    for (float x : v) a.add (std::round (((double) x + offset) * 1000.0) / 1000.0);
    return a;
}

juce::var calibrationVar (const ms::ChannelCalibration& c)
{
    return obj ({ { "calibrated", c.calibrated }, { "fullScale", c.fullScale }, { "levelOffsetDb", c.levelOffsetDb } });
}

/** Runs fn inline (small) or as an exclusive job (large). fn receives the
    progress callback (relays progress + cancel) and must not touch the app:
    it gets an engine reference and a calibration copy. */
Outcome runMeasure (Context& ctx, const juce::String& title, bool asJob,
                    std::function<Outcome (const ms::ProgressFn&)> fn)
{
    if (!asJob)
        return fn ({});
    // Query commands pass invoke()'s busy guard; a measurement JOB must not
    // read a document that another job is editing.
    juce::String other;
    const auto running = ctx.state.jobs.runningMutating (&other);
    if (running.isNotEmpty())
        return Outcome::failure (err::busy, "a mutating job is running", obj ({ { "job", running }, { "cmd", other } }));
    const auto id = startJob (ctx, ctx.cmd, title, /*exclusive*/ true,
        [fn] (JobControl& jc) {
            const ms::ProgressFn p = [&jc] (double f) { jc.progress (f); return !jc.cancelled(); };
            auto o = fn (p);
            if (!o.ok && jc.cancelled()) return Outcome::failure (err::cancelled, "cancelled by client");
            return o;
        });
    return Outcome::job (id);
}

double workOf (const FileDoc& d, const Region& r, size_t nch)
{
    return (r.t1 - r.t0) * d.engine.sampleRate() * (double) nch;
}

// ---------------------------------------------------------------- levels

Outcome levelsCmd (Context& ctx)
{
    Region r; std::vector<int> ch; Outcome bad;
    if (!regionOf (ctx, r, bad) || !channelsOf (ctx, "channels", ch, bad)) return bad;
    ms::LevelsParams p;
    p.t0 = r.t0; p.t1 = r.t1; p.channels = ch;
    if (ctx.has ("clipThreshold")) p.clipThreshold = (float) ctx.num ("clipThreshold", p.clipThreshold);
    const AudioEngine* eng = &ctx.doc->engine;
    const ScaleCalibration cal = ctx.doc->scale;
    return runMeasure (ctx, "Measuring levels", workOf (*ctx.doc, r, ch.size()) > kJobSampleChannels,
        [eng, cal, p] (const ms::ProgressFn& prog) {
            const auto res = ms::levels (*eng, p, &cal, prog);
            if (res.cancelled) return Outcome::failure (err::cancelled, "cancelled");
            juce::Array<juce::var> chans, fs, off, calib;
            for (const auto& c : res.channels)
            {
                auto v = obj ({ { "ch", c.ch }, { "rmsDb", c.rmsDb }, { "peakDb", c.peakDb }, { "peakAtSec", c.peakAtSec },
                                { "crestDb", c.crestDb }, { "dcOffset", c.dcOffset }, { "minSample", c.minSample },
                                { "maxSample", c.maxSample }, { "clipped", (juce::int64) c.clipped },
                                { "samples", (juce::int64) c.samples } });
                if (c.cal.calibrated)
                {
                    set (v, "rmsAbsDb", c.rmsAbsDb); set (v, "peakAbsDb", c.peakAbsDb);
                    set (v, "absUnit", juce::String (res.absUnit));
                    set (v, "rmsPhysical", c.rmsPhysical); set (v, "peakPhysical", c.peakPhysical);
                }
                chans.add (v);
                fs.add (c.cal.fullScale); off.add (c.cal.levelOffsetDb); calib.add (c.cal.calibrated);
            }
            return Outcome::success (obj ({
                { "region", obj ({ { "start", res.t0 }, { "end", res.t1 }, { "samples", (juce::int64) (res.s1 - res.s0) } }) },
                { "unit", juce::String (res.unit) },
                { "calibration", obj ({ { "unit", juce::String (res.physicalUnit) }, { "fullScale", fs },
                                        { "levelOffsetDb", off }, { "calibrated", calib } }) },
                { "channels", chans } }));
        });
}

// ---------------------------------------------------------------- spectrum / harmonics

bool spectrumParamsOf (Context& ctx, ms::SpectrumParams& p, Region& r, Outcome& bad, bool singleChannel)
{
    std::vector<int> ch;
    if (!regionOf (ctx, r, bad, true) || !channelsOf (ctx, singleChannel ? "channel" : "channels", ch, bad, singleChannel))
        return false;
    int n = 0, w = 0;
    if (!fftSizeOf (ctx, std::clamp (ctx.app.settings.fftLocalN, 2, 65536), n, bad) || !windowOf (ctx, w, bad))
        return false;
    p.t0 = r.t0; p.t1 = r.t1; p.channels = ch; p.fftSize = n; p.windowType = w;
    if (ctx.has ("overlap")) p.overlap = ctx.num ("overlap", -1.0);
    return true;
}

juce::var analysisVar (const ms::SpectrumResult& s)
{
    return obj ({ { "fftSize", s.fftSize }, { "window", juce::String (ms::windowName (s.windowType)) },
                  { "enbwBins", s.enbwBins }, { "framesAveraged", s.framesAveraged }, { "framesCapped", s.framesCapped },
                  { "binHz", s.binHz }, { "sampleRate", s.sampleRate }, { "levelConvention", juce::String (s.levelConvention) },
                  { "unit", juce::String (s.unit) }, { "region", obj ({ { "start", s.t0 }, { "end", s.t1 } }) } });
}

Outcome spectrumCmd (Context& ctx)
{
    ms::SpectrumParams p; Region r; Outcome bad;
    if (!spectrumParamsOf (ctx, p, r, bad, false)) return bad;
    const bool wantPeaks = ctx.has ("peaks");
    ms::PeakParams pp;
    if (wantPeaks)
    {
        const auto pk = ctx.get ("peaks");
        pp.maxCount = pk.hasProperty ("maxCount") ? (int) pk.getProperty ("maxCount", 10) : 10;
        pp.minProminenceDb = pk.hasProperty ("minProminenceDb") ? (double) pk.getProperty ("minProminenceDb", 6.0) : 6.0;
        if (pk.hasProperty ("minLevelDb")) pp.minLevelDb = (double) pk.getProperty ("minLevelDb", -150.0);
        if (pk.hasProperty ("minFreqHz"))  pp.minFreqHz = (double) pk.getProperty ("minFreqHz", 0.0);
        if (pk.hasProperty ("maxFreqHz"))  pp.maxFreqHz = (double) pk.getProperty ("maxFreqHz", 0.0);
    }
    const bool values = ctx.flag ("values", true);
    if (values && (juce::int64) (p.fftSize / 2 + 1) * (juce::int64) p.channels.size() > kInlineValues)
        return invalid ("fftSize", "smaller FFT or fewer channels", "spectrum too large to return inline (use values:false with peaks)");
    const AudioEngine* eng = &ctx.doc->engine;
    const ScaleCalibration cal = ctx.doc->scale;
    return runMeasure (ctx, "Computing the spectrum", workOf (*ctx.doc, r, p.channels.size()) > kJobSampleChannels / 4,
        [eng, cal, p, wantPeaks, pp, values] (const ms::ProgressFn& prog) {
            const auto s = ms::spectrum (*eng, p, &cal, prog);
            if (s.cancelled) return Outcome::failure (err::cancelled, "cancelled");
            if (s.channels.empty()) return Outcome::failure (err::failed, "no spectrum (region too short or bad parameters)");
            juce::Array<juce::var> chans;
            for (const auto& c : s.channels)
            {
                auto v = obj ({ { "ch", c.ch }, { "calibration", calibrationVar (c.cal) } });
                if (values)
                {
                    set (v, "relDb", dbArray (c.relDb));
                    if (c.cal.calibrated)
                    {
                        std::vector<double> ab (c.relDb);
                        for (auto& x : ab) x += c.cal.levelOffsetDb;
                        set (v, "absDb", dbArray (ab));
                        set (v, "absUnit", juce::String (s.absUnit));
                    }
                }
                chans.add (v);
            }
            auto res = obj ({ { "analysis", analysisVar (s) }, { "channels", chans } });
            if (wantPeaks)
            {
                juce::Array<juce::var> pk;
                for (const auto& cp : ms::peaks (s, pp))
                    for (const auto& q : cp.peaks)
                    {
                        auto v = obj ({ { "ch", cp.ch }, { "freqHz", q.freqHz }, { "relDb", q.relDb },
                                        { "prominenceDb", q.prominenceDb }, { "bin", q.bin }, { "binRelDb", q.binRelDb } });
                        if (s.absUnit.size() > 0) set (v, "absDb", q.absDb);
                        pk.add (v);
                    }
                set (res, "peaks", pk);
            }
            return Outcome::success (res);
        });
}

Outcome harmonicsCmd (Context& ctx)
{
    ms::SpectrumParams p; Region r; Outcome bad;
    if (!spectrumParamsOf (ctx, p, r, bad, true)) return bad;
    ms::HarmonicsParams hp;
    hp.fundamentalHz = ctx.num ("fundamentalHz", 0.0);
    hp.anchorHz = ctx.num ("anchorHz", 0.0);
    hp.anchorN = ctx.integer ("n", 1);
    hp.maxK = ctx.integer ("maxK", 10);
    hp.toleranceHz = ctx.num ("toleranceHz", 0.0);
    hp.search = ctx.str ("search", "peak") == "nearestBin" ? ms::HarmonicsParams::Search::NearestBin
                                                          : ms::HarmonicsParams::Search::PeakInTolerance;
    const AudioEngine* eng = &ctx.doc->engine;
    const ScaleCalibration cal = ctx.doc->scale;
    return runMeasure (ctx, "Measuring harmonics", workOf (*ctx.doc, r, 1) > kJobSampleChannels / 4,
        [eng, cal, p, hp] (const ms::ProgressFn& prog) {
            const auto s = ms::spectrum (*eng, p, &cal, prog);
            if (s.cancelled) return Outcome::failure (err::cancelled, "cancelled");
            if (s.channels.empty()) return Outcome::failure (err::failed, "no spectrum (region too short or bad parameters)");
            const auto h = ms::harmonics (s, 0, hp);
            if (h.fundamentalHz <= 0)
                return Outcome::failure (err::failed, "no fundamental found", obj ({ { "hint", "pass fundamentalHz or anchorHz" } }));
            juce::Array<juce::var> hs;
            for (const auto& k : h.harmonics)
            {
                auto v = obj ({ { "k", k.k }, { "expectedHz", k.expectedHz }, { "freqHz", k.freqHz }, { "relDb", k.relDb },
                                { "relToFundamentalDb", k.relToFundamentalDb }, { "valid", k.valid }, { "isLocalMax", k.isLocalMax } });
                if (!s.absUnit.empty()) set (v, "absDb", k.absDb);
                hs.add (v);
            }
            auto res = obj ({ { "fundamentalHz", h.fundamentalHz }, { "autoDetected", h.autoDetected },
                              { "toleranceHz", h.toleranceHz }, { "unit", s.absUnit.empty() ? juce::String ("dBFS") : juce::String (s.absUnit) },
                              { "fftSize", s.fftSize }, { "window", juce::String (ms::windowName (s.windowType)) },
                              { "harmonics", hs } });
            if (h.thdPercent >= 0) set (res, "thdPercent", h.thdPercent);
            return Outcome::success (res);
        });
}

// ---------------------------------------------------------------- third octave

Outcome thirdOctaveCmd (Context& ctx)
{
    Region r; std::vector<int> ch; Outcome bad;
    if (!regionOf (ctx, r, bad) || !channelsOf (ctx, "channels", ch, bad)) return bad;
    ms::ThirdOctaveParams p;
    p.t0 = r.t0; p.t1 = r.t1; p.channels = ch;
    // Default = the panel's choice: the reference (dB-SPL) analyzer for a
    // Pascal-calibrated file, IEC bands otherwise.
    const bool pascal = ctx.doc->scale.unit == ScaleCalibration::Unit::Pascal;
    const juce::String mode = ctx.str ("mode", pascal ? "reference" : "iec");
    p.mode = mode == "reference" ? ms::ThirdOctaveParams::Mode::Reference : ms::ThirdOctaveParams::Mode::Iec;
    p.order = ctx.integer ("order", 40);
    static const int orders[] = { 1, 2, 3, 4, 5, 10, 20, 30, 40 };
    if (std::find (std::begin (orders), std::end (orders), p.order) == std::end (orders))
        return invalid ("order", "one of [1, 2, 3, 4, 5, 10, 20, 30, 40]", "unsupported filter order");
    int n = 0, w = 0;
    if (!fftSizeOf (ctx, std::clamp (ctx.app.settings.fftLocalN, 2, 65536), n, bad) || !windowOf (ctx, w, bad)) return bad;
    p.fftSize = n; p.windowType = w;
    const AudioEngine* eng = &ctx.doc->engine;
    const ScaleCalibration cal = ctx.doc->scale;
    const bool heavy = p.mode == ms::ThirdOctaveParams::Mode::Reference || workOf (*ctx.doc, r, ch.size()) > kJobSampleChannels / 4;
    return runMeasure (ctx, "Computing 1/3-octave bands", heavy,
        [eng, cal, p] (const ms::ProgressFn& prog) {
            const auto t = ms::thirdOctave (*eng, p, &cal, prog);
            if (t.cancelled) return Outcome::failure (err::cancelled, "cancelled");
            if (t.channels.empty()) return Outcome::failure (err::failed, "no bands (region too short or bad parameters)");
            const bool ref = t.mode == ms::ThirdOctaveParams::Mode::Reference;
            juce::Array<juce::var> chans;
            for (const auto& c : t.channels)
            {
                juce::Array<juce::var> bands;
                for (size_t b = 0; b < c.relDb.size() && b < t.centresHz.size(); ++b)
                {
                    const bool empty = b < c.noData.size() && c.noData[b];
                    auto v = obj ({ { "fcHz", t.centresHz[b] },
                                    { "relDb", empty ? t.emptyBandValue : std::round ((double) c.relDb[b] * 1000.0) / 1000.0 } });
                    if (c.cal.calibrated)
                        set (v, "absDb", empty ? t.emptyBandValue
                                               : std::round (((double) c.relDb[b] + c.cal.levelOffsetDb) * 1000.0) / 1000.0);
                    bands.add (v);
                }
                chans.add (obj ({ { "ch", c.ch }, { "levelOffsetDb", c.cal.levelOffsetDb },
                                  { "calibrated", c.cal.calibrated }, { "bands", bands } }));
            }
            return Outcome::success (obj ({
                { "mode", ref ? "reference" : "iec" }, { "order", t.order },
                { "window", ref ? juce::String ("hanning-65536")
                                : juce::String (ms::windowName (t.windowType)) + "-" + juce::String (t.fftSize) },
                { "unit", t.absUnit.empty() ? juce::String ("dB") : juce::String (t.absUnit) },
                { "framesUsed", t.framesUsed }, { "framesCap", t.framesCap },
                { "emptyBandValue", t.emptyBandValue }, { "channels", chans } }));
        });
}

// ---------------------------------------------------------------- curves

Outcome curveCmd (Context& ctx)
{
    Region r; std::vector<int> ch; Outcome bad;
    if (!regionOf (ctx, r, bad) || !channelsOf (ctx, "channel", ch, bad, true)) return bad;
    const juce::String kind = ctx.str ("kind", "rms");
    const AudioEngine* eng = &ctx.doc->engine;
    const bool heavy = workOf (*ctx.doc, r, 1) > kJobSampleChannels / 4;

    if (kind == "rms" || kind == "peak")
    {
        const double win = ctx.num ("windowMs", 50.0) / 1000.0, hop = ctx.num ("hopMs", 10.0) / 1000.0;
        if ((r.t1 - r.t0) / hop > (double) kInlineValues)
            return invalid ("hopMs", "a larger hop", "too many values (> 1 M)");
        const int c = ch[0];
        return runMeasure (ctx, "Computing the level curve", heavy,
            [eng, c, r, win, hop, kind] (const ms::ProgressFn& prog) {
                const auto lc = ms::levelCurve (*eng, c, r.t0, r.t1, win, hop,
                                                kind == "rms" ? ms::LevelKind::Rms : ms::LevelKind::Peak, prog);
                if (lc.cancelled) return Outcome::failure (err::cancelled, "cancelled");
                return Outcome::success (obj ({ { "kind", kind }, { "unit", "dBFS" }, { "channel", c }, { "t0", lc.t0 },
                                                { "hopSec", lc.hopSec }, { "windowSec", lc.windowSec },
                                                { "count", (int) lc.valuesDb.size() }, { "values", dbArray (lc.valuesDb) } }));
            });
    }

    const int track = ctx.str ("track", "max") == "total" ? ms::TrackTotal
                    : ctx.str ("track", "max") == "weighted" ? ms::TrackWeighted : ms::TrackMax;
    const int smooth = ctx.integer ("smooth", 0);
    std::shared_ptr<SpectralSelection> mask;
    if (ctx.flag ("useSpectralSelection", false) && ctx.app.hasSpectralSelection())
        mask = std::make_shared<SpectralSelection> (ctx.doc->spectralSel);
    int n = 0, w = 0;
    if (!fftSizeOf (ctx, ms::kTimeModeFFT, n, bad) || !windowOf (ctx, w, bad)) return bad;
    return runMeasure (ctx, "Computing the curve", heavy,
        [eng, ch, r, kind, track, smooth, mask, n, w] (const ms::ProgressFn& prog) {
            std::vector<ms::CurveData> out;
            const bool ok = kind == "ampVsFreq"
                ? ms::spectrumCurve (*eng, ch, r.t0, r.t1, n, w, track, mask.get(), out, prog)
                : ms::timeCurve (*eng, ch, r.t0, r.t1, track, mask.get(), out, prog);
            if (!ok || out.empty()) return Outcome::failure (err::failed, "no curve (region too short or cancelled)");
            auto& c = out[0];
            if (smooth > 1)
            {
                ms::smoothSeries (c.ampDb, smooth);
                if (kind != "ampVsFreq") ms::smoothSeries (c.freqHz, smooth);
            }
            juce::Array<juce::var> x;
            for (double v : c.x) x.add (v);
            auto res = obj ({ { "kind", kind }, { "unit", "dBFS" }, { "channel", ch[0] },
                              { "xUnit", kind == "ampVsFreq" ? "Hz" : "s" }, { "count", (int) c.x.size() },
                              { "x", x }, { "ampDb", dbArrayF (c.ampDb) } });
            if (kind != "ampVsFreq") set (res, "freqHz", dbArrayF (c.freqHz));
            return Outcome::success (res);
        });
}

// ---------------------------------------------------------------- probe / spectrogram data

Outcome probeCmd (Context& ctx)
{
    std::vector<int> ch; Outcome bad;
    if (!channelsOf (ctx, "channel", ch, bad, true)) return bad;
    auto& eng = ctx.doc->engine;
    const double t = std::clamp (ctx.num ("t", 0.0), 0.0, eng.duration());
    const double f = std::clamp (ctx.num ("f", 1000.0), 0.0, eng.sampleRate() / 2);
    // SpectralEngine's tile cache is shared with the views: message thread.
    const float mag = ctx.app.spectralEngine.probeMagnitude (eng, ch[0], t, f, ctx.app.settings, 0);
    const int fft = ctx.app.settings.fftSize;
    auto r = obj ({ { "t", t }, { "f", f }, { "channel", ch[0] }, { "fftSize", fft },
                    { "binHz", eng.sampleRate() / std::max (1, fft) }, { "magDb", (double) mag }, { "unit", "dBFS" },
                    { "note", "spectrogram settings of the app (FFT size, window, hop)" } });
    const auto c = ms::channelCalibration (&ctx.doc->scale, ch[0]);
    if (c.calibrated)
    {
        set (r, "absDb", (double) mag + c.levelOffsetDb);
        set (r, "absUnit", juce::String (ms::absUnitFor (&ctx.doc->scale)));
    }
    return Outcome::success (r);
}

juce::File outputFile (const juce::String& stem, const juce::String& ext)
{
    static std::atomic<int> counter { 0 };
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("control-out");
    dir.createDirectory();
    return dir.getChildFile (stem + "-" + juce::String (processId()) + "-" + juce::String (++counter) + ext);
}

Outcome spectrogramDataCmd (Context& ctx)
{
    Region r; std::vector<int> ch; Outcome bad;
    if (!regionOf (ctx, r, bad) || !channelsOf (ctx, "channel", ch, bad, true)) return bad;
    int n = 0, w = 0;
    if (!fftSizeOf (ctx, 2048, n, bad) || !windowOf (ctx, w, bad)) return bad;
    const int hop = ctx.integer ("hop", n / 4);
    if (hop < 1) return invalid ("hop", ">= 1", "hop must be >= 1");
    auto& eng = ctx.doc->engine;
    const double rate = eng.sampleRate();
    const double binHz = rate / n;
    const int maxBin = n / 2 + 1;
    const int bins = ctx.has ("fMax") ? std::clamp ((int) std::ceil (ctx.num ("fMax", rate / 2) / binHz) + 1, 1, maxBin) : maxBin;
    const auto s0 = (int64_t) std::floor (r.t0 * rate), s1 = (int64_t) std::ceil (r.t1 * rate);
    const juce::int64 frames = (s1 - s0) / hop + 1;
    if (frames * bins > 50000000)
        return invalid ("hop", "fewer frames x bins (<= 50 M values)", "spectrogram too large");
    const juce::String format = ctx.str ("format", "auto");
    const bool inl = format == "inline" || (format == "auto" && frames * bins <= kInlineValues);
    if (format == "inline" && frames * bins > kInlineValues)
        return invalid ("format", "f32 or csv above 1 M values", "too large to return inline");
    const juce::File out = inl ? juce::File() : outputFile ("spectrogram", format == "csv" ? ".csv" : ".f32");
    const AudioEngine* e = &eng;
    const int c = ch[0];
    return runMeasure (ctx, "Computing spectrogram data", true,
        [e, c, s0, s1, n, hop, w, bins, binHz, rate, inl, out, format] (const ms::ProgressFn& prog) {
            SpectralEngine local;   // own instance: no shared cache, safe on a worker
            if (prog && !prog (0.0)) return Outcome::failure (err::cancelled, "cancelled");
            auto tile = local.computeTile (*e, c, s0, s1 - s0, n, hop, w);
            if (tile == nullptr || tile->numFrames <= 0) return Outcome::failure (err::failed, "no frames");
            const int F = tile->numFrames, B = std::min (bins, tile->numBins);
            auto res = obj ({ { "frames", F }, { "bins", B }, { "binHz", binHz }, { "hopSec", hop / rate },
                              { "t0", (double) s0 / rate }, { "fftSize", n }, { "unit", "dBFS" }, { "inline", inl } });
            if (inl)
            {
                juce::Array<juce::var> rows;
                for (int fr = 0; fr < F; ++fr)
                {
                    juce::Array<juce::var> row;
                    for (int b = 0; b < B; ++b) row.add (std::round ((double) tile->get (fr, b) * 100.0) / 100.0);
                    rows.add (row);
                }
                set (res, "values", rows);
                return Outcome::success (res);
            }
#if JUCE_WINDOWS
            std::ofstream os (out.getFullPathName().toWideCharPointer(), std::ios::binary);
#else
            std::ofstream os (out.getFullPathName().toRawUTF8(), std::ios::binary);
#endif
            if (!os) return Outcome::failure (err::failed, "cannot write " + out.getFullPathName());
            for (int fr = 0; fr < F; ++fr)
            {
                if (format == "csv")
                {
                    for (int b = 0; b < B; ++b) os << (b ? "," : "") << tile->get (fr, b);
                    os << "\n";
                }
                else
                    for (int b = 0; b < B; ++b) { const float v = tile->get (fr, b); os.write ((const char*) &v, sizeof (float)); }
                if (prog && (fr % 256) == 0 && !prog ((double) fr / F)) return Outcome::failure (err::cancelled, "cancelled");
            }
            os.close();
            set (res, "format", format == "csv" ? "csv" : "f32");
            set (res, "path", out.getFullPathName());
            set (res, "bytes", (juce::int64) out.getSize());
            set (res, "layout", format == "csv" ? "frames rows x bins columns, dBFS"
                                                : "frames x bins, float32 little-endian, C order (numpy.fromfile(p, '<f4').reshape(frames, bins))");
            return Outcome::success (res);
        });
}

// ---------------------------------------------------------------- export / markers CSV

double r6 (double v) { return std::isfinite (v) ? std::round (v * 1.0e6) / 1.0e6 : 0.0; }

// Issue #266: what the picture spans, so its pixels map to seconds and Hz:
// the plot's place in the image (x to the right, y down), its time window
// (left edge .. right edge) and its frequency window (bottom edge .. top
// edge, linear or logarithmic in between).
juce::var exportBoundsVar (int imageW, int imageH, int plotX, int plotY, int plotW, int plotH,
                           double t0, double t1, double lowHz, double highHz, bool logFrequency)
{
    return obj ({ { "image", obj ({ { "width", imageW }, { "height", imageH } }) },
                  { "plot", obj ({ { "x", plotX }, { "y", plotY }, { "width", plotW }, { "height", plotH } }) },
                  { "time", obj ({ { "start", r6 (t0) }, { "end", r6 (t1) } }) },
                  { "frequency", obj ({ { "lowHz", r6 (lowHz) }, { "highHz", r6 (highHz) },
                                        { "scale", logFrequency ? "log" : "linear" } }) },
                  { "mapping", juce::String ("seconds = time.start + (x - plot.x) / plot.width * (time.end - time.start); ")
                                   + (logFrequency
                                          ? "Hz = lowHz * (highHz / lowHz) ^ ((plot.y + plot.height - y) / plot.height)"
                                          : "Hz = lowHz + (plot.y + plot.height - y) / plot.height * (highHz - lowHz)")
                                   + " (x, y: pixel edges from the image's top-left corner)" } });
}

/** minFreqHz / maxFreqHz / frequencyScale (issue #266): false with `bad` set
    when they make no window. lo / hi < 0 and scale -1: not given. */
bool frequencyWindowOf (Context& ctx, double nyq, double& lo, double& hi, int& scale, Outcome& bad)
{
    lo = ctx.has ("minFreqHz") ? ctx.num ("minFreqHz", 0.0) : -1.0;
    hi = ctx.has ("maxFreqHz") ? ctx.num ("maxFreqHz", 0.0) : -1.0;
    scale = ctx.has ("frequencyScale") ? (ctx.str ("frequencyScale") == "log" ? 1 : 0) : -1;
    if (lo < 0.0 && hi < 0.0) return true;
    if (lo < 0.0) lo = 0.0;
    if (hi < 0.0) hi = nyq;
    hi = std::min (hi, nyq);
    if (!(hi > lo))
    {
        bad = invalid ("maxFreqHz", "> minFreqHz and <= " + juce::String (nyq) + " Hz (Nyquist)",
                       "the frequency window is empty");
        return false;
    }
    return true;
}

Outcome exportSpectrogramCmd (Context& ctx)
{
    const juce::String p = ctx.str ("path");
    if (!juce::File::isAbsolutePath (p)) return invalid ("path", "absolute .png path", "path must be absolute");
    const juce::File png (p);
    {
        const auto chk = checkPath (ctx.app, png, true, ctx.confirmed());
        if (!chk.ok) return chk;
    }
    if (png.existsAsFile() && !ctx.confirmed())
        return Outcome::failure (err::confirmRequired, "Target exists; resend with params.confirm=true",
                                 obj ({ { "path", png.getFullPathName() }, { "hint", "pass confirm:true" } }));
    const double nyq = 0.5 * ctx.doc->engine.sampleRate();
    double lowHz = -1.0, highHz = -1.0;
    int scale = -1;
    {
        Outcome bad;
        if (!frequencyWindowOf (ctx, nyq, lowHz, highHz, scale, bad)) return bad;
    }
    const auto ov = ctx.get ("overlays");
    bool anyOverlay = false;
    if (isObj (ov))
        for (const char* k : { "axes", "markers", "selections", "drawings", "filenameHeader" })
            anyOverlay = anyOverlay || (bool) ov.getProperty (k, false);
    if (anyOverlay)
    {
        // Issue #207: the window's renderer (File > Export Spectral Image):
        // the spectrogram as the view shows it, with the overlays asked for.
        // Issue #266: width / height (the plot's) and the frequency window
        // apply too; the view itself is left as it is.
        if (ctx.ui == nullptr)
            return Outcome::failure (err::needsUi,
                                     "overlays need the open app's window (File > Export Spectral Image)",
                                     obj ({ { "hint", "export without overlays, or open the app with AI control on" } }));
        if (ctx.doc != ctx.app.doc())
            return Outcome::failure (err::invalidParams, "overlays export what the window shows: activate the document first",
                                     obj ({ { "path", "doc" }, { "hint", "doc.activate" } }));
        if (ctx.has ("start") || ctx.has ("end"))
        {
            Region r; Outcome bad;
            if (!regionOf (ctx, r, bad)) return bad;
            ctx.ui->applyTimeWindow (r.t0, r.t1);   // the view shows that region first
        }
        UiBridge::ExportRequest req;
        req.axes = (bool) ov.getProperty ("axes", false);
        req.markers = (bool) ov.getProperty ("markers", false);
        req.selections = (bool) ov.getProperty ("selections", false);
        req.drawings = (bool) ov.getProperty ("drawings", false);
        req.filenameHeader = (bool) ov.getProperty ("filenameHeader", false);
        req.plotWidth = ctx.has ("width") ? ctx.integer ("width", 0) : 0;
        req.plotHeight = ctx.has ("height") ? ctx.integer ("height", 0) : 0;
        req.lowHz = lowHz;
        req.highHz = highHz;
        req.logScale = scale;
        UiBridge::ExportLayout lay;
        auto job = ctx.ui->spectralExportJobFor (png, req, &lay);
        if (!job)
            return Outcome::failure (err::failed, "nothing to export: the spectrogram is not shown",
                                     obj ({ { "hint", "show the spectrogram (view.show)" } }));
        const auto ovCopy = ov;
        const auto bounds = exportBoundsVar (lay.imageWidth, lay.imageHeight, lay.plotX, lay.plotY, lay.plotWidth, lay.plotHeight,
                                             lay.start, lay.end, lay.lowHz, lay.highHz, lay.logFrequency);
        return runMeasure (ctx, "Exporting the spectrogram", true,
            [job, png, ovCopy, bounds] (const ms::ProgressFn& prog) {
                std::atomic<bool> cancel { false };
                if (prog && !prog (0.0)) return Outcome::failure (err::cancelled, "cancelled");
                if (!job (&cancel) || !png.existsAsFile())
                    return Outcome::failure (err::failed, "could not render / write " + png.getFullPathName());
                juce::Image img = juce::ImageFileFormat::loadFrom (png);
                return Outcome::success (obj ({ { "path", png.getFullPathName() }, { "width", img.getWidth() },
                                                { "height", img.getHeight() }, { "bytes", (juce::int64) png.getSize() },
                                                { "fileReady", img.isValid() },
                                                { "overlays", ovCopy }, { "asShown", true }, { "bounds", bounds } }));
            });
    }
    Region r; Outcome bad;
    if (!regionOf (ctx, r, bad)) return bad;
    const int w = ctx.integer ("width", 1920), h = ctx.integer ("height", 600);
    const AudioEngine* eng = &ctx.doc->engine;
    Settings s = ctx.app.settings;   // copy (colour map, FFT, dB range)
    if (scale >= 0) s.logFrequency = scale != 0;
    if (lowHz >= 0.0)
    {
        s.minFrequency = (float) lowHz;
        s.maxFrequency = (float) highHz;
    }
    // What renderToPixels spans (rowFrequency): the log scale starts at 1 Hz
    // at least, both end at Nyquist at most.
    const double drawnLow = s.logFrequency ? std::max (1.0, (double) s.minFrequency) : (double) s.minFrequency;
    const double drawnHigh = s.logFrequency ? std::min (nyq, (double) s.maxFrequency) : (double) s.maxFrequency;
    const auto bounds = exportBoundsVar (w, h, 0, 0, w, h, r.t0, r.t1, drawnLow, drawnHigh, s.logFrequency);
    const juce::File src = ctx.doc->file;
    return runMeasure (ctx, "Exporting the spectrogram", true,
        [eng, s, src, png, w, h, r, bounds] (const ms::ProgressFn& prog) {
            SpectralEngine local;
            std::atomic<bool> cancel { false };
            if (prog && !prog (0.0)) return Outcome::failure (err::cancelled, "cancelled");
            if (!local.renderToPng (*eng, s, src, png, w, h, r.t0, r.t1, &cancel))
                return Outcome::failure (err::failed, "could not render / write " + png.getFullPathName());
            return Outcome::success (obj ({ { "path", png.getFullPathName() }, { "width", w }, { "height", h },
                                            { "bytes", (juce::int64) png.getSize() }, { "fileReady", png.getSize() > 0 },
                                            { "region", obj ({ { "start", r.t0 }, { "end", r.t1 } }) },
                                            { "overlays", false }, { "bounds", bounds } }));
        });
}

// ---------------------------------------------------------------- the Frequency Analysis panel (issue #207)

const juce::StringArray& graphNames()
{
    static const juce::StringArray g { "fftLinear", "fftLog", "thirdOctave", "freqVsTime", "ampVsTime", "ampVsFreq" };
    return g;
}
const juce::StringArray& trackNames()  { static const juce::StringArray t { "max", "total", "weighted" }; return t; }
const juce::StringArray& levelNames()  { static const juce::StringArray l { "track", "z", "a" }; return l; }
const juce::StringArray& refTimeNames() { static const juce::StringArray r { "relative", "absolute" }; return r; }

juce::var analysisSettingsVar (const Settings& s)
{
    return obj ({ { "graph", graphNames()[std::clamp (s.fftAxisMode, 0, 5)] },
                  { "fftSize", s.fftLocalN },
                  { "thirdOctaveOrder", s.fftThirdOctOrder },
                  { "timeReference", refTimeNames()[std::clamp (s.fftRefTime, 0, 1)] },
                  { "smoothing", s.fftSmooth },
                  { "track", trackNames()[std::clamp (s.fftTrack, 0, 2)] },
                  { "level", levelNames()[std::clamp (s.fftLevelMode, 0, 2)] } });
}

Outcome analysisSettingsCmd (Context& ctx)
{
    // The panel's own settings (they are the file's: saved like the panel
    // saves them). Everything is checked before anything changes.
    Settings s = ctx.app.settings;
    if (ctx.has ("graph")) s.fftAxisMode = graphNames().indexOf (ctx.str ("graph"));
    if (ctx.has ("fftSize"))
    {
        const int n = ctx.integer ("fftSize", s.fftLocalN);
        if (n < 1024 || n > 65536 || (n & (n - 1)) != 0)
            return invalid ("fftSize", "a power of two in 1024..65536", "the panel's FFT size is a power of two from 1024 to 65536");
        s.fftLocalN = n;
    }
    if (ctx.has ("thirdOctaveOrder"))
    {
        const int o = ctx.integer ("thirdOctaveOrder", s.fftThirdOctOrder);
        if (! juce::Array<int> ({ 1, 2, 3, 4, 5, 10, 20, 30, 40 }).contains (o))
            return invalid ("thirdOctaveOrder", "1, 2, 3, 4, 5, 10, 20, 30 or 40", "not an order the panel offers");
        s.fftThirdOctOrder = o;
    }
    if (ctx.has ("smoothing"))
    {
        const int sm = ctx.integer ("smoothing", s.fftSmooth);
        if (! juce::Array<int> ({ 0, 3, 5, 7, 9, 11, 21, 51 }).contains (sm))
            return invalid ("smoothing", "0 (none), 3, 5, 7, 9, 11, 21 or 51 frames", "not a smoothing the panel offers");
        s.fftSmooth = sm;
    }
    if (ctx.has ("timeReference")) s.fftRefTime = refTimeNames().indexOf (ctx.str ("timeReference"));
    if (ctx.has ("track")) s.fftTrack = trackNames().indexOf (ctx.str ("track"));
    if (ctx.has ("level")) s.fftLevelMode = levelNames().indexOf (ctx.str ("level"));
    const Settings& was = ctx.app.settings;
    const bool changed = s.fftAxisMode != was.fftAxisMode || s.fftLocalN != was.fftLocalN
                         || s.fftThirdOctOrder != was.fftThirdOctOrder || s.fftRefTime != was.fftRefTime
                         || s.fftSmooth != was.fftSmooth || s.fftTrack != was.fftTrack || s.fftLevelMode != was.fftLevelMode;
    if (changed)
    {
        ctx.app.settings = s;
        ctx.app.saveSettings();
        if (ctx.ui != nullptr) ctx.ui->frequencyAnalysisChanged();
        if (ctx.app.onStateChange) ctx.app.onStateChange();
    }
    auto v = analysisSettingsVar (ctx.app.settings);
    set (v, "changed", changed);
    return Outcome::success (v);
}

Outcome analysisGetCmd (Context& ctx)
{
    // One of the panel's graphs, computed with the panel's settings
    // (analysis.settings) over the given region, else the time selection,
    // else the whole file: the same numbers as measure.spectrum /
    // measure.thirdOctave / measure.curve.
    const Settings& s = ctx.app.settings;
    const int mode = ctx.has ("graph") ? graphNames().indexOf (ctx.str ("graph")) : std::clamp (s.fftAxisMode, 0, 5);
    auto p = obj();
    if (ctx.has ("start") || ctx.has ("end"))
    {
        if (ctx.has ("start")) set (p, "start", ctx.num ("start", 0.0));
        if (ctx.has ("end")) set (p, "end", ctx.num ("end", 0.0));
    }
    else if (ctx.doc == ctx.app.doc() && ctx.app.selection.getLength() > 0.0)
    {
        set (p, "start", ctx.app.selection.getStart());
        set (p, "end", ctx.app.selection.getEnd());
    }
    const bool curve = mode >= 3;
    if (curve)
        set (p, "channel", ctx.has ("channel") ? ctx.get ("channel") : juce::var (0));
    else if (ctx.has ("channels"))
        set (p, "channels", ctx.get ("channels"));
    if (mode != 3 && mode != 4)   // the time curves use their own FFT size
        set (p, "fftSize", ctx.has ("fftSize") ? ctx.get ("fftSize") : juce::var (s.fftLocalN));
    Outcome o;
    {
        Context sub { ctx.app, ctx.state, ctx.ui, p, ctx.doc, ctx.source, ctx.cmd };
        if (mode == 2)
        {
            set (p, "order", s.fftThirdOctOrder);
            o = thirdOctaveCmd (sub);
        }
        else if (curve)
        {
            set (p, "kind", graphNames()[mode]);
            set (p, "track", trackNames()[std::clamp (s.fftTrack, 0, 2)]);
            set (p, "smooth", s.fftSmooth);
            set (p, "useSpectralSelection", ctx.flag ("useSpectralSelection", false));
            o = curveCmd (sub);
        }
        else
        {
            set (p, "values", true);
            o = spectrumCmd (sub);
        }
    }
    if (o.ok && !o.isJob())
    {
        set (o.result, "graph", graphNames()[mode]);
        set (o.result, "settings", analysisSettingsVar (s));
    }
    return o;
}

/** How much the sound changes at each moment (issue #316): the curve, any
    regions evaluated against it, and time segments picked by it. */
Outcome variationCmd (Context& ctx)
{
    Region r; Outcome bad;
    if (!regionOf (ctx, r, bad)) return bad;
    const double rate = ctx.doc->engine.sampleRate();
    const int nch = ctx.doc->engine.numChannels();
    const auto first = (juce::int64) std::llround (r.t0 * rate);
    const auto count = std::min ((juce::int64) std::llround (r.t1 * rate), (juce::int64) ctx.doc->engine.numSamples()) - first;
    if ((double) count * nch * 4.0 > 1200.0 * 1024 * 1024)
        return invalid ("end", "a shorter region", "the region is too large to analyse in memory");

    struct Ask { double windowSecs, stepSecs, minSecs, maxIndex; bool values, changing; int maxSegments; std::vector<Region> regions; } ask;
    ask.windowSecs = ctx.num ("windowMs", 250.0) / 1000.0;
    ask.stepSecs = ctx.num ("stepMs", 100.0) / 1000.0;
    ask.values = ctx.flag ("values", true);
    ask.minSecs = ctx.num ("minSeconds", 0.0);
    ask.maxIndex = ctx.num ("maxIndex", 20.0);
    ask.maxSegments = ctx.integer ("maxSegments", 5);
    ask.changing = ctx.str ("order", "steadiest") == "changing";
    const auto regions = ctx.get ("regions");
    for (int i = 0; i < regions.size(); ++i)
    {
        const double a = (double) regions[i].getProperty ("start", -1.0), b = (double) regions[i].getProperty ("end", -1.0);
        if (!(a >= r.t0 - 1e-6 && b > a && b <= r.t1 + 1e-6))
            return invalid ("regions[" + juce::String (i) + "]", "{start, end} inside the analysed time", "bad region");
        ask.regions.push_back ({ a, b });
    }

    const AudioEngine* eng = &ctx.doc->engine;
    return runMeasure (ctx, "Measuring the variation", workOf (*ctx.doc, r, (size_t) nch) > kJobSampleChannels,
        [eng, r, ask, first, count, rate, nch] (const ms::ProgressFn&) {
            std::vector<std::vector<float>> data;
            if (!eng->readRange (first, count, data)) return Outcome::failure (err::failed, "could not read the audio");
            cat::Analysis a;
            if (!cat::analyze (data, nch, rate, a))
                return Outcome::failure (err::failed, "the region is too short (about 50 ms at least)");
            const auto index = cat::changeIndex (a, ask.windowSecs);
            const double hop = (double) a.hop / rate;
            const auto r1 = [] (double v) { return std::round (v * 10.0) / 10.0; };
            const auto ms1 = [] (double v) { return std::round (v * 1000.0) / 1000.0; };
            auto sorted = index;
            std::sort (sorted.begin(), sorted.end());
            const auto pct = [&] (double p) { return r1 (sorted[(size_t) std::lround (p * (double) (sorted.size() - 1))]); };
            const auto whole = cat::evaluateSegment (index, hop, 0.0, (double) index.size() * hop);
            auto res = obj ({ { "start", r.t0 }, { "end", r.t1 }, { "windowMs", ask.windowSecs * 1000.0 },
                              { "scale", "0 (steady) to 100 (another sound): the spectrum of the windowMs after a moment against the windowMs before it" },
                              { "summary", obj ({ { "mean", r1 (whole.mean) }, { "median", pct (0.5) }, { "p10", pct (0.1) },
                                                  { "p90", pct (0.9) }, { "max", r1 (whole.max) } }) } });
            if (ask.values)
            {
                // The highest value of each step: a short change is not averaged away.
                const int step = std::max (1, (int) std::lround (ask.stepSecs / hop));
                juce::Array<juce::var> v;
                for (size_t i = 0; i < index.size(); i += (size_t) step)
                    v.add (r1 (*std::max_element (index.begin() + (std::ptrdiff_t) i,
                                                  index.begin() + (std::ptrdiff_t) std::min (index.size(), i + (size_t) step))));
                if (v.size() > kInlineValues) return Outcome::failure (err::failed, "too many values: give a larger stepMs");
                set (res, "stepSec", step * hop);
                set (res, "values", v);
            }
            const auto segment = [&] (const cat::Segment& s) {
                return obj ({ { "start", ms1 (r.t0 + s.start) }, { "end", ms1 (r.t0 + s.end) }, { "duration", ms1 (s.end - s.start) },
                              { "mean", r1 (s.mean) }, { "max", r1 (s.max) } });
            };
            if (!ask.regions.empty())
            {
                juce::Array<juce::var> v;
                for (const auto& q : ask.regions)
                    v.add (segment (cat::evaluateSegment (index, hop, q.t0 - r.t0, q.t1 - r.t0)));
                set (res, "regions", v);
            }
            if (ask.minSecs > 0.0)
            {
                juce::Array<juce::var> v;
                for (const auto& s : cat::pickSegments (index, hop, ask.minSecs, ask.maxIndex, ask.maxSegments, ask.changing))
                {
                    auto o = segment (s);
                    if (!ask.changing) set (o, "withinMaxIndex", s.within);
                    v.add (o);
                }
                set (res, "segments", v);
            }
            return Outcome::success (res);
        });
}

/** What effect.musicRemix would do (issue #317): the beats found and the
    passages it would leave out or play again. */
Outcome remixPlanCmd (Context& ctx)
{
    Region r; Outcome bad;
    if (!regionOf (ctx, r, bad)) return bad;
    const double rate = ctx.doc->engine.sampleRate();
    const int nch = ctx.doc->engine.numChannels();
    const auto first = (juce::int64) std::llround (r.t0 * rate);
    const auto count = std::min ((juce::int64) std::llround (r.t1 * rate), (juce::int64) ctx.doc->engine.numSamples()) - first;
    if ((double) count > remix::kMaxSeconds * rate)
        return invalid ("end", "at most " + juce::String (remix::kMaxSeconds) + " s", "the region is too long");
    juce::DynamicObject::Ptr given = new juce::DynamicObject();
    for (const auto& p : remixParams (false))
        if (const auto* key = p.name.toRawUTF8(); ctx.has (key)) given->setProperty (p.name, ctx.get (key));
    auto o = Application::remixOptionsFrom (juce::var (given.get()));
    if (o.seconds <= 0.0) o.seconds = (double) count / rate / ctx.num ("speedFactor", 1.0);
    const bool withBeats = ctx.flag ("beats", false);

    const AudioEngine* eng = &ctx.doc->engine;
    return runMeasure (ctx, "Listening to the music", workOf (*ctx.doc, r, (size_t) nch) > kJobSampleChannels,
        [eng, r, o, first, count, rate, nch, withBeats] (const ms::ProgressFn&) {
            std::vector<std::vector<float>> data;
            if (!eng->readRange (first, count, data)) return Outcome::failure (err::failed, "could not read the audio");
            remix::Analysis a;
            if (!remix::analyze (data, nch, rate, a))
                return Outcome::failure (err::failed, "the music is too short: 8 beats at least are needed");
            const auto p = Application::previewRemix (a, o);
            const auto ms1 = [] (double v) { return std::round (v * 1000.0) / 1000.0; };
            const auto at = [&] (juce::int64 sample) { return ms1 (r.t0 + (double) sample / rate); };
            juce::Array<juce::var> passages;
            for (size_t i = 0; i < p.plan.edits.size(); ++i)
            {
                const auto& e = p.plan.edits[i];
                auto v = obj ({ { "start", at (e.start) }, { "end", at (e.end()) }, { "action", e.duplicate ? "repeat" : "remove" },
                                { "match", juce::roundToInt (p.plan.matches[i]) } });
                if (e.duplicate) set (v, "times", e.copies);
                passages.add (v);
            }
            auto res = obj ({ { "bpm", std::round (a.bpm * 100.0) / 100.0 }, { "beatClarity", std::round (a.pulse * 100.0) / 100.0 },
                              { "beatsPerBar", a.barBeats }, { "beatCount", a.units() }, { "asked", ms1 (o.seconds) },
                              { "possible", p.possible }, { "reached", p.plan.reached || (o.exact && p.possible) },
                              { "duration", ms1 (p.seconds) }, { "passages", passages },
                              { "matchScale", "100 (the same music on both sides of the join) to 0; below 50 a join may be heard" } });
            if (o.exact) set (res, "tempoChangePercent", std::round (p.tempoPercent * 100.0) / 100.0);
            if (withBeats)
            {
                juce::Array<juce::var> beats;
                for (const auto b : a.beats) beats.add (at (b));
                set (res, "beats", beats);
            }
            return Outcome::success (res);
        });
}

Outcome exportVariationCmd (Context& ctx)
{
    std::string e;
    if (!ctx.app.contentAwareExportVariation (&e, ctx.num ("windowMs", 250.0) / 1000.0))
        return Outcome::failure (err::failed, juce::String (e));
    const auto& t = ctx.app.activeTables().back();
    juce::Array<juce::var> names;
    for (const auto& p : t.params) names.add (p.name);
    return Outcome::success (obj ({ { "table", t.name }, { "parameters", names }, { "rowsPerSecond", t.sampleRate },
                                    { "offsetSecs", t.offsetSecs },
                                    { "rows", t.params.empty() ? 0 : (int) t.params[0].values.size() } }));
}

Outcome markersExportCmd (Context& ctx)
{
    const juce::String p = ctx.str ("path");
    if (!juce::File::isAbsolutePath (p)) return invalid ("path", "absolute .csv path", "path must be absolute");
    const juce::File f (p);
    {
        const auto chk = checkPath (ctx.app, f, true, ctx.confirmed());
        if (!chk.ok) return chk;
    }
    if (f.existsAsFile() && !ctx.confirmed())
        return Outcome::failure (err::confirmRequired, "Target exists; resend with params.confirm=true",
                                 obj ({ { "path", f.getFullPathName() }, { "hint", "pass confirm:true" } }));
    if (!ctx.doc->markers.saveCsv (f))
        return Outcome::failure (err::failed, "could not write " + f.getFullPathName());
    return Outcome::success (obj ({ { "path", f.getFullPathName() }, { "count", (int) ctx.doc->markers.markers().size() } }));
}

Outcome markersImportCmd (Context& ctx)
{
    const juce::String p = ctx.str ("path");
    if (!juce::File::isAbsolutePath (p)) return invalid ("path", "absolute .csv path", "path must be absolute");
    const juce::File f (p);
    {
        const auto chk = checkPath (ctx.app, f, false, ctx.confirmed());
        if (!chk.ok) return chk;
    }
    if (!f.existsAsFile()) return Outcome::failure (err::failed, "file not found: " + f.getFullPathName());
    const int n = ctx.doc->markers.loadCsv (f, ctx.doc->engine.duration());
    if (n < 0) return Outcome::failure (err::failed, "could not read markers from " + f.getFullPathName());
    if (ctx.app.onStateChange) ctx.app.onStateChange();
    return Outcome::success (obj ({ { "path", f.getFullPathName() }, { "imported", n },
                                    { "count", (int) ctx.doc->markers.markers().size() } }));
}

std::vector<ParamSpec> regionParams (bool single)
{
    std::vector<ParamSpec> v { P ("start", PType::Number).min (0).describe ("Start (s), default 0"),
                               P ("end", PType::Number).min (0).describe ("End (s), default the end of the file") };
    if (single) v.push_back (P ("channel", PType::Integer).min (0).def (0));
    else        v.push_back (P ("channels", PType::Array).items (PType::Integer, 0.0).describe ("0-based, default all"));
    return v;
}

std::vector<ParamSpec> with (std::vector<ParamSpec> a, std::initializer_list<ParamSpec> b)
{
    for (const auto& x : b) a.push_back (x);
    return a;
}

} // namespace

void registerMeasureCommands (CommandRegistry& r)
{
    const auto fft = P ("fftSize", PType::Integer).range (2, 65536).describe ("Power of two (default: the FFT panel's size)");
    const auto win = P ("window", PType::String).oneOf ({ "hann", "hanning", "hamming", "rect", "rectangular" }).def ("hann");
    const uint32_t f = NeedsDoc | LongRunning | Query;

    r.add ({ "measure.levels", "RMS / peak / crest / DC / clipping per channel, dBFS and calibrated units", "measure",
             with (regionParams (false), { P ("clipThreshold", PType::Number).range (0, 1) }), {}, f, {}, levelsCmd });
    r.add ({ "measure.spectrum", "Averaged spectrum of a region (the FFT panel's numbers), optional peak list", "measure",
             with (regionParams (false), { fft, win,
                   P ("overlap", PType::Number).range (0, 0.99).describe ("Window overlap (default: the panel's placement)"),
                   P ("values", PType::Boolean).def (true).describe ("Return the per-bin levels"),
                   P ("peaks", PType::Object).props ({ P ("maxCount", PType::Integer).min (0), P ("minProminenceDb", PType::Number),
                                                       P ("minLevelDb", PType::Number), P ("minFreqHz", PType::Number).min (0),
                                                       P ("maxFreqHz", PType::Number).min (0) }) }),
             {}, f, {}, spectrumCmd });
    r.add ({ "measure.thirdOctave", "1/3-octave bands: reference dB-SPL analyzer or IEC bands", "measure",
             with (regionParams (false), { P ("mode", PType::String).oneOf ({ "reference", "iec" })
                                               .describe ("Default: reference for a Pascal-calibrated file, else iec"),
                                           P ("order", PType::Integer).def (40), fft, win }),
             {}, f, {}, thirdOctaveCmd });
    r.add ({ "measure.harmonics", "Harmonic levels (given, anchored or auto-detected fundamental) and THD", "measure",
             with (regionParams (true), { fft, win, P ("fundamentalHz", PType::Number).min (0),
                                          P ("anchorHz", PType::Number).min (0), P ("n", PType::Integer).min (1).def (1),
                                          P ("maxK", PType::Integer).range (1, 100).def (10),
                                          P ("search", PType::String).oneOf ({ "peak", "nearestBin" }).def ("peak"),
                                          P ("toleranceHz", PType::Number).min (0) }),
             {}, f, {}, harmonicsCmd });
    r.add ({ "measure.curve", "Level vs time (rms|peak) or the panel's curves (ampVsTime|freqVsTime|ampVsFreq)", "measure",
             with (regionParams (true), { P ("kind", PType::String).oneOf ({ "rms", "peak", "ampVsTime", "freqVsTime", "ampVsFreq" }).def ("rms"),
                                          P ("windowMs", PType::Number).range (0.1, 60000).def (50),
                                          P ("hopMs", PType::Number).range (0.1, 60000).def (10),
                                          P ("track", PType::String).oneOf ({ "max", "total", "weighted" }).def ("max"),
                                          P ("smooth", PType::Integer).range (0, 101).def (0),
                                          P ("useSpectralSelection", PType::Boolean).def (false), fft, win }),
             {}, f, {}, curveCmd });
    r.add ({ "measure.probe", "Spectrogram magnitude at one (time, frequency) point", "measure",
             { P ("t", PType::Number).req().min (0), P ("f", PType::Number).req().min (0),
               P ("channel", PType::Integer).min (0).def (0) },
             {}, NeedsDoc | Query, {}, probeCmd });
    r.add ({ "measure.spectrogramData", "Spectrogram matrix (frames x bins, dBFS), inline or as a float32/CSV file", "measure",
             with (regionParams (true), { fft, win, P ("hop", PType::Integer).min (1),
                                          P ("fMax", PType::Number).min (0),
                                          P ("format", PType::String).oneOf ({ "auto", "inline", "f32", "csv" }).def ("auto") }),
             {}, f, {}, spectrogramDataCmd });
    r.add ({ "export.spectrogram", "Render the spectrogram of a region to a PNG; with overlays (open app): as the view shows it", "export",
             { P ("path", PType::String).req().describe ("Absolute .png path"),
               P ("start", PType::Number).min (0), P ("end", PType::Number).min (0),
               P ("width", PType::Integer).range (16, 16384).def (1920)
                   .describe ("Image width (with overlays: the plot's width; default the view's)"),
               P ("height", PType::Integer).range (16, 16384).def (600)
                   .describe ("Image height (with overlays: the plot's height; default the view's)"),
               P ("minFreqHz", PType::Number).min (0).describe ("Bottom of the frequency window (Hz; default as the view / settings)"),
               P ("maxFreqHz", PType::Number).min (0).describe ("Top of the frequency window (Hz, at most Nyquist)"),
               P ("frequencyScale", PType::String).oneOf ({ "linear", "log" })
                   .describe ("The frequency axis (default as the view / settings); log starts at 1 Hz at least"),
               P ("overlays", PType::Object).props ({ P ("axes", PType::Boolean), P ("markers", PType::Boolean),
                                                      P ("selections", PType::Boolean), P ("drawings", PType::Boolean),
                                                      P ("filenameHeader", PType::Boolean) })
                   .describe ("Overlays (open app only): the spectrogram as the window shows it, with them; start/end set "
                              "the view's time window first; width/height size the plot and minFreqHz/maxFreqHz set its "
                              "frequency window (the view is left as it is)"),
               P ("confirm", PType::Boolean).describe ("Overwrite / outside the allowed folders") },
             {}, NeedsDoc | LongRunning, {}, exportSpectrogramCmd });
    r.add ({ "analysis.settings", "Read or change the Frequency Analysis panel's settings (graph, FFT size, 1/3-octave order, "
                                  "time reference, smoothing, track, level)", "analysis",
             { P ("graph", PType::String).oneOf (graphNames()), P ("fftSize", PType::Integer).range (1024, 65536),
               P ("thirdOctaveOrder", PType::Integer).range (1, 40), P ("timeReference", PType::String).oneOf (refTimeNames()),
               P ("smoothing", PType::Integer).range (0, 51), P ("track", PType::String).oneOf (trackNames()),
               P ("level", PType::String).oneOf (levelNames()).describe ("Amp vs Time level: the track, Z (flat) or A-weighted") },
             {}, None, {}, analysisSettingsCmd });
    r.add ({ "analysis.get", "One of the Frequency Analysis panel's graphs with its settings (default: the panel's graph) "
                             "over a region (default: the time selection, else the whole file)", "analysis",
             { P ("graph", PType::String).oneOf (graphNames()), P ("start", PType::Number).min (0), P ("end", PType::Number).min (0),
               P ("channels", PType::Array).items (PType::Integer, 0.0).describe ("FFT and 1/3-octave graphs (default all)"),
               P ("channel", PType::Integer).min (0).describe ("Curve graphs (default 0)"),
               fft, P ("useSpectralSelection", PType::Boolean).def (false).describe ("Curve graphs: only the spectral selection's bins") },
             {}, NeedsDoc | LongRunning | Query, {}, analysisGetCmd });
    const auto changeWindow = P ("windowMs", PType::Number).range (10, 10000).def (250)
                                  .describe ("The time compared before and after each moment");
    r.add ({ "analysis.variation", "How much the sound changes at each moment (index 0-100), over a region; evaluates given regions "
                                   "and picks the steadiest (or most changing) time segments of a minimum length", "analysis",
             { P ("start", PType::Number).min (0).describe ("Start (s), default 0"),
               P ("end", PType::Number).min (0).describe ("End (s), default the end of the file"), changeWindow,
               P ("values", PType::Boolean).def (true).describe ("Return the curve"),
               P ("stepMs", PType::Number).range (1, 60000).def (100).describe ("Spacing of the curve's values (the highest index of each step)"),
               P ("regions", PType::Array).items (PType::Object).describe ("[{start, end}] (s) to evaluate: mean and max index of each"),
               P ("minSeconds", PType::Number).min (0).describe ("Pick time segments of at least this length"),
               P ("maxIndex", PType::Number).range (0, 100).def (20).describe ("A steady segment's index stays at or below this"),
               P ("maxSegments", PType::Integer).range (1, 1000).def (5),
               P ("order", PType::String).oneOf ({ "steadiest", "changing" }).def ("steadiest") },
             {}, f, {}, variationCmd });
    auto remixPlanParams = remixParams (false);
    for (const auto& q : { P ("start", PType::Number).min (0).describe ("Start (s), default 0"),
                     P ("end", PType::Number).min (0).describe ("End (s), default the end of the file"),
                     P ("beats", PType::Boolean).def (false).describe ("Return the time of every beat") })
        remixPlanParams.push_back (q);
    r.add ({ "analysis.remixPlan", "What effect.musicRemix would do to a region: tempo, beats a bar, the passages it would leave out or "
                                   "repeat with how alike the two sides of each join are, and the duration they give", "analysis",
             remixPlanParams, {}, f, {}, remixPlanCmd });
    r.add ({ "analysis.exportVariation", "Add the CAT Variation table (Variation, Change Index) for the time selection or the whole file "
                                         "(Effects > Content Aware Time Scale > Export Variation)", "analysis",
             { changeWindow }, {}, NeedsDoc, {}, exportVariationCmd });
    r.add ({ "markers.exportCsv", "Write the markers to a CSV file", "markers",
             { P ("path", PType::String).req(), P ("confirm", PType::Boolean) }, {}, NeedsDoc, {}, markersExportCmd });
    r.add ({ "markers.importCsv", "Add markers from a CSV file (same columns as exportCsv)", "markers",
             { P ("path", PType::String).req(), P ("confirm", PType::Boolean) }, {}, NeedsDoc, {}, markersImportCmd });
}

} // namespace sc::control
