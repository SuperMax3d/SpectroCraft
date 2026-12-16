#include "SmProject.h"
#include "FileDoc.h"
#include "RiffInfo.h"
#include "FileMeta.h"
#include "FileWatch.h"
#include "ScttChunk.h"
#include <cstring>
#include <limits>
#include <set>

namespace scm::smap
{
namespace
{
juce::var arr (std::initializer_list<double> v)
{
    juce::Array<juce::var> a;
    for (double d : v) a.add (d);
    return a;
}

juce::var vecVar (const Vec3& v) { return arr ({ v.x, v.y, v.z }); }

Vec3 varVec (const juce::var& v)
{
    if (! v.isArray() || v.size() < 3) return {};
    return { (double) v[0], (double) v[1], (double) v[2] };
}

juce::var poseVar (const Pose& p)
{
    auto* o = new juce::DynamicObject();
    juce::Array<juce::var> r;
    for (double d : p.R.m) r.add (d);
    o->setProperty ("R", r);
    o->setProperty ("t", vecVar (p.t));
    return o;
}

Pose varPose (const juce::var& v)
{
    Pose p;
    const auto r = v["R"];
    if (r.isArray() && r.size() == 9)
        for (int i = 0; i < 9; ++i) p.R.m[(size_t) i] = (double) r[i];
    p.t = varVec (v["t"]);
    return p;
}

juce::var obsVar (const TagObservation& o)
{
    auto* d = new juce::DynamicObject();
    d->setProperty ("id", o.id);
    juce::Array<juce::var> c;
    for (const auto& p : o.corners) { c.add (p.u); c.add (p.v); }
    d->setProperty ("c", c);
    d->setProperty ("m", o.margin);
    d->setProperty ("h", o.hamming);
    return d;
}

TagObservation varObs (const juce::var& v)
{
    TagObservation o;
    o.id = (int) v["id"];
    const auto c = v["c"];
    if (c.isArray() && c.size() == 8)
        for (int i = 0; i < 4; ++i) o.corners[(size_t) i] = { (double) c[2 * i], (double) c[2 * i + 1] };
    o.margin = (double) v["m"];
    o.hamming = (int) v["h"];
    return o;
}

juce::var obsListVar (const std::vector<TagObservation>& list)
{
    juce::Array<juce::var> a;
    for (const auto& o : list) a.add (obsVar (o));
    return a;
}

std::vector<TagObservation> varObsList (const juce::var& v)
{
    std::vector<TagObservation> out;
    if (auto* a = v.getArray())
        for (const auto& e : *a) out.push_back (varObs (e));
    return out;
}

juce::var levelsVar (const BandLevels& l)
{
    auto* o = new juce::DynamicObject();
    juce::Array<juce::var> f, d;
    for (double x : l.centresHz) f.add (x);
    for (double x : l.db) d.add (x);
    o->setProperty ("f", f);
    o->setProperty ("db", d);
    o->setProperty ("unit", l.unit);
    o->setProperty ("lzeq", l.lzeq);
    o->setProperty ("laeq", l.laeq);
    o->setProperty ("seconds", l.seconds);
    o->setProperty ("calibrated", l.calibrated);
    o->setProperty ("sampleRate", l.sampleRate);
    o->setProperty ("pipeline", l.pipeline);
    return o;
}

BandLevels varLevels (const juce::var& v)
{
    BandLevels l;
    if (auto* f = v["f"].getArray())
        for (const auto& x : *f) l.centresHz.push_back ((double) x);
    if (auto* d = v["db"].getArray())
        for (const auto& x : *d) l.db.push_back ((double) x);
    if (l.db.size() != l.centresHz.size()) { l.db.clear(); l.centresHz.clear(); }
    l.unit = v["unit"].toString();
    l.lzeq = v.hasProperty ("lzeq") ? (double) v["lzeq"] : -300.0;
    l.laeq = v.hasProperty ("laeq") ? (double) v["laeq"] : -300.0;
    l.seconds = (double) v["seconds"];
    l.calibrated = (bool) v["calibrated"];
    l.sampleRate = (double) v["sampleRate"];
    l.pipeline = v["pipeline"].toString();
    return l;
}

juce::var fixVar (const Fix& f)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("ok", f.ok);
    o->setProperty ("mic", vecVar (f.mic));
    o->setProperty ("pose", poseVar (f.camFromMap));
    o->setProperty ("tags", f.tags);
    o->setProperty ("rmsPx", f.rmsPx);
    o->setProperty ("sigmaM", f.sigmaM);
    if (f.problem.isNotEmpty()) o->setProperty ("problem", f.problem);
    return o;
}

Fix varFix (const juce::var& v)
{
    Fix f;
    f.ok = (bool) v["ok"];
    f.mic = varVec (v["mic"]);
    f.camFromMap = varPose (v["pose"]);
    f.tags = (int) v["tags"];
    f.rmsPx = (double) v["rmsPx"];
    f.sigmaM = (double) v["sigmaM"];
    f.problem = v["problem"].toString();
    return f;
}

double num (const juce::var& v, const char* key, double fallback)
{
    return v.hasProperty (key) ? (double) v[key] : fallback;
}

/** Energy sum of the bands from 250 Hz to 2 kHz: a broadband level that random
    errors and the room's low-frequency modes disturb little. */
double midBandsDb (const BandLevels& l) noexcept
{
    double e = 0.0;
    for (size_t i = 0; i < l.centresHz.size(); ++i)
    {
        const double n = nominalFor (l.centresHz[i]);
        if (n >= 250.0 && n <= 2000.0) e += std::pow (10.0, l.db[i] / 10.0);
    }
    return e > 0.0 ? 10.0 * std::log10 (e) : -300.0;
}
} // namespace

Hold holdFromDisplay (juce::Desktop::DisplayOrientation o) noexcept
{
    switch (o)
    {
        case juce::Desktop::upsideDown:           return Hold::PortraitUpsideDown;
        case juce::Desktop::rotatedClockwise:     return Hold::LandscapeTopRight;   // iOS LandscapeLeft, Android ROTATION_270
        case juce::Desktop::rotatedAntiClockwise: return Hold::LandscapeTopLeft;    // iOS LandscapeRight, Android ROTATION_90
        case juce::Desktop::upright:
        case juce::Desktop::allOrientations:
        default:                                  return Hold::Portrait;
    }
}

juce::String GridSpot::name() const
{
    return "X" + juce::String (ix + 1) + ", Y" + juce::String (iy + 1) + ", Z" + juce::String (iz + 1);
}

int MapSettings::gridCount() const noexcept
{
    return juce::jmax (1, gridSteps[0]) * juce::jmax (1, gridSteps[1]) * juce::jmax (1, gridSteps[2]);
}

GridSpot MapSettings::gridSpot (int index) const
{
    const int nx = juce::jmax (1, gridSteps[0]), ny = juce::jmax (1, gridSteps[1]);
    const int n = ((index % gridCount()) + gridCount()) % gridCount();
    GridSpot g;
    g.iz = n / (nx * ny);
    const int inLayer = n % (nx * ny), row = inLayer / nx, along = inLayer % nx;
    g.iy = g.iz % 2 == 0 ? row : ny - 1 - row;                       // the rows back and forth on each layer
    g.ix = (g.iz * ny + row) % 2 == 0 ? along : nx - 1 - along;      // and each row back and forth
    g.position = { (g.ix - 0.5 * (nx - 1)) * gridSpacingM.x, (g.iy - 0.5 * (ny - 1)) * gridSpacingM.y,
                   gridFirstHeightM + g.iz * gridSpacingM.z };
    return g;
}

juce::String placementText (Placement p) noexcept
{
    return p == Placement::Grid ? "grid" : p == Placement::Ar ? "ar" : "tags";
}

Placement placementFromText (const juce::String& s) noexcept
{
    return s == "grid" ? Placement::Grid : s == "ar" ? Placement::Ar : Placement::Tags;
}

Vec3 arMicPosition (const float m[16], const Vec3& micOffsetCm) noexcept
{
    // The offset in the camera frame: the phone on its side, top to the left (body x -> camera y,
    // body y -> camera -x, body z -> camera z), then into the world.
    const Vec3 b = micOffsetCm / 100.0;
    const Vec3 c { -b.y, b.x, b.z };
    const Vec3 w { m[0] * c.x + m[4] * c.y + m[8]  * c.z + m[12],
                   m[1] * c.x + m[5] * c.y + m[9]  * c.z + m[13],
                   m[2] * c.x + m[6] * c.y + m[10] * c.z + m[14] };
    return { w.x, -w.z, w.y };   // world y up -> map z up
}

void MapPoint::updatePosition()
{
    if (placement == Placement::Grid) return;   // a grid spot: its position was given, not measured
    if (placement == Placement::Ar)
    {
        // The phone's tracking at the start and the end of the take: their mean, no uncertainty estimate.
        located = before.ok || after.ok;
        position = before.ok && after.ok ? (before.mic + after.mic) * 0.5
                 : before.ok ? before.mic : after.ok ? after.mic : Vec3 {};
        sigmaM = 0.0;
        movedM = before.ok && after.ok ? (before.mic - after.mic).norm() : 0.0;
        return;
    }
    Vec3 sum;
    double wSum = 0.0;
    for (const Fix* f : { &before, &after })
    {
        if (! f->ok) continue;
        const double s = std::max (f->sigmaM, 1e-4);
        const double w = 1.0 / (s * s);
        sum += f->mic * w;
        wSum += w;
    }
    located = wSum > 0.0;
    position = located ? sum / wSum : Vec3 {};
    sigmaM = located ? 1.0 / std::sqrt (wSum) : 0.0;
    movedM = before.ok && after.ok ? (before.mic - after.mic).norm() : 0.0;
}

std::optional<SoundMapProject> SoundMapProject::load (const juce::File& folder, juce::String& error)
{
    const auto f = folder.getChildFile ("project.json");
    juce::var v;
    const auto parsed = juce::JSON::parse (f.loadFileAsString(), v);
    if (parsed.failed() || ! v.isObject())
    {
        error = "The map's file could not be read.";
        return std::nullopt;
    }
    return fromVar (v, folder, error);
}

bool SoundMapProject::save (juce::String& error) const
{
    folder.getChildFile ("survey").createDirectory();
    folder.getChildFile ("points").createDirectory();
    juce::TemporaryFile tmp (folder.getChildFile ("project.json"));
    if (! tmp.getFile().replaceWithText (juce::JSON::toString (toVar(), false)) || ! tmp.overwriteTargetFileWithTemporary())
    {
        error = "The map could not be saved.";
        return false;
    }
    return true;
}

juce::File SoundMapProject::nextSurveyPictureFile() const
{
    for (int n = (int) survey.size() + 1;; ++n)
    {
        const auto f = folder.getChildFile ("survey").getChildFile ("S" + juce::String (n).paddedLeft ('0', 3) + ".jpg");
        if (! f.exists()) return f;
    }
}

int SoundMapProject::nextPointNumber() const
{
    int n = 0;
    for (const auto& p : points) n = std::max (n, p.number);
    for (++n; pointFile (n, {}, "wav").exists(); ++n) {}
    return n;
}

juce::File SoundMapProject::pointFile (int number, const juce::String& suffix, const juce::String& ext) const
{
    return folder.getChildFile ("points").getChildFile ("P" + juce::String (number).paddedLeft ('0', 3) + suffix + "." + ext);
}

MapPoint* SoundMapProject::point (int number) noexcept
{
    for (auto& p : points)
        if (p.number == number) return &p;
    return nullptr;
}

std::vector<SurveyPhoto> SoundMapProject::surveyPhotos (bool withPoints) const
{
    std::vector<SurveyPhoto> out;
    auto add = [this, &out] (int w, int h, int hold, const std::vector<TagObservation>& tags)
    {
        SurveyPhoto p;
        p.width = w;
        p.height = h;
        p.hold = holdFromInt (hold);
        for (const auto& t : tags)
            if (t.id < settings.tagCount) p.tags.push_back (t);
        if (p.tags.size() >= 2 && w > 0 && h > 0) out.push_back (std::move (p));
    };
    for (const auto& s : survey) add (s.width, s.height, s.hold, s.tags);
    if (withPoints)
        for (const auto& p : points)
        {
            add (p.width, p.height, p.hold, p.tagsBefore);
            add (p.width, p.height, p.hold, p.tagsAfter);
        }
    return out;
}

SurveySettings SoundMapProject::surveySettings() const
{
    SurveySettings s;
    s.tagSize = settings.tagSizeMm / 1000.0;
    s.lens.fRel = settings.lensFRel;
    s.tagCentreHeight = settings.tagCentreHeightCm / 100.0;
    return s;
}

void SoundMapProject::setMap (const SurveyResult& r)
{
    map = {};
    map.built = r.ok;
    map.lens = r.lens;
    map.tags = r.tags;
    map.rmsPx = r.rmsPx;
    map.picturesUsed = (int) std::count (r.photoUsed.begin(), r.photoUsed.end(), true);
    map.radius = r.frame.circle ? r.frame.radius : 0.0;
    for (const auto& w : r.warnings) map.warnings.add (w);
    map.builtAt = juce::Time::getCurrentTime();
    relocatePoints();
}

void SoundMapProject::relocatePoints()
{
    for (auto& p : points)
    {
        if (p.placement != Placement::Tags) continue;   // no pictures: it stays at its spot / tracked place
        p.before = p.tagsBefore.empty() ? Fix {} : locate (p.tagsBefore, p.width, p.height, p.hold);
        p.after = p.tagsAfter.empty() ? Fix {} : locate (p.tagsAfter, p.width, p.height, p.hold);
        p.updatePosition();
    }
}

bool SoundMapProject::hasPosition (const MapPoint& p) const noexcept
{
    return p.located && (map.built || p.placement != Placement::Tags);
}

int SoundMapProject::nextGridSpot (PointKind kind) const
{
    for (int i = 0; i < settings.gridCount(); ++i)
    {
        const auto spot = settings.gridSpot (i);
        bool taken = false;
        for (const auto& p : points)
            taken = taken || (p.placement == Placement::Grid && ! p.pending && p.kind == kind && p.grid[0] == spot.ix
                              && p.grid[1] == spot.iy && p.grid[2] == spot.iz && (p.position - spot.position).norm() < 1e-6);
        if (! taken) return i;
    }
    return 0;
}

MapPoint SoundMapProject::arPoint (int number, PointKind kind, const Vec3& micAtStart) const
{
    MapPoint p;
    p.number = number;
    p.kind = kind;
    p.pending = true;
    p.placement = Placement::Ar;
    p.before.ok = true;
    p.before.mic = micAtStart;
    p.time = juce::Time::getCurrentTime();
    p.updatePosition();
    return p;
}

MapPoint SoundMapProject::gridPoint (int number, PointKind kind, int index) const
{
    const auto spot = settings.gridSpot (index);
    MapPoint p;
    p.number = number;
    p.kind = kind;
    p.pending = true;
    p.placement = Placement::Grid;
    p.grid[0] = spot.ix;
    p.grid[1] = spot.iy;
    p.grid[2] = spot.iz;
    p.position = spot.position;
    p.located = true;
    p.sigmaM = 0.0;
    p.time = juce::Time::getCurrentTime();
    return p;
}

double SoundMapProject::levelOf (const MapPoint& p, double band) noexcept
{
    if (! p.levels.valid()) return -300.0;
    if (band == 0.0) return p.levels.lzeq;
    if (band < 0.0) return p.levels.laeq;
    const int i = p.levels.bandFor (band);
    return i >= 0 ? p.levels.db[(size_t) i] : -300.0;
}

juce::String SoundMapProject::mapUnit() const
{
    std::map<juce::String, int> count;
    for (const auto& p : points)
        if (p.kind == PointKind::Point && ! p.pending && p.levels.valid()) ++count[p.levels.unit];
    juce::String best;
    int n = 0;
    for (const auto& [u, k] : count)
        if (k > n) { n = k; best = u; }
    return best;
}

double SoundMapProject::snrDb (const MapPoint& p, double band) const noexcept
{
    const MapPoint* bg = nullptr;
    double best = 1e300;
    for (const auto& q : points)
    {
        if (q.kind != PointKind::Background || q.pending || levelOf (q, band) < -250.0) continue;
        if (q.levels.unit != p.levels.unit) continue;
        const double dt = std::abs ((double) (q.time - p.time).inSeconds());
        if (dt < best) { best = dt; bg = &q; }
    }
    if (bg == nullptr) return std::numeric_limits<double>::infinity();
    return levelOf (p, band) - levelOf (*bg, band);
}

std::vector<std::pair<juce::Time, double>> SoundMapProject::drift (double band) const
{
    std::vector<const MapPoint*> refs;
    for (const auto& q : points)
        if (q.kind == PointKind::Reference && ! q.pending && q.levels.valid()) refs.push_back (&q);
    std::sort (refs.begin(), refs.end(), [] (const MapPoint* a, const MapPoint* b) { return a->time < b->time; });
    std::vector<std::pair<juce::Time, double>> out;
    if (refs.empty()) return out;
    const auto value = [band] (const MapPoint& q) { return band > 0.0 ? levelOf (q, band) : midBandsDb (q.levels); };
    const double first = value (*refs.front());
    for (const auto* q : refs)
        if (value (*q) > -250.0 && first > -250.0 && q->levels.unit == refs.front()->levels.unit)
            out.push_back ({ q->time, value (*q) - first });
    return out;
}

Fix SoundMapProject::locate (const std::vector<TagObservation>& tags, int width, int height, int hold) const
{
    Fix f;
    if (! map.built) { f.problem = "Build the map first."; return f; }
    const auto K = Intrinsics::forPicture (map.lens, width, height, holdFromInt (hold));
    const auto r = resect (tags, map.tags, settings.tagSizeMm / 1000.0, K);
    f.tags = r.tagsUsed;
    f.rmsPx = r.rmsPx;
    f.sigmaM = r.positionSigma;
    f.camFromMap = r.camFromWorld;
    f.ok = r.ok;
    f.problem = r.problem;
    if (r.tagsUsed > 0)
    {
        const Vec3 offsetCam = bodyToCamera (settings.micOffsetCm / 100.0, holdFromInt (hold));
        f.mic = r.camFromWorld.inverse() * offsetCam;
    }
    return f;
}

juce::String kindText (PointKind k) noexcept
{
    switch (k)
    {
        case PointKind::Background: return "background";
        case PointKind::Reference:  return "reference";
        case PointKind::Reverb:     return "reverb";
        case PointKind::Point:      break;
    }
    return "point";
}

// ------------------------------------------------------------ reverberation

std::vector<ReverbBand> SoundMapProject::measureReverb (const juce::File& wav, const sc::room::SweepSpec& spec, juce::String& error)
{
    FileDoc doc;
    if (! loadTake (doc, wav, error)) return {};
    return measureReverb (doc, spec, error);
}

std::vector<ReverbBand> SoundMapProject::measureReverb (const FileDoc& doc, const sc::room::SweepSpec& spec, juce::String& error)
{
    std::vector<ReverbBand> out;
    if (! doc.engine.isFileLoaded() || doc.engine.numSamples() <= 0)
    {
        error = "The take is empty.";
        return out;
    }
    const auto& eng = doc.engine;
    std::vector<float> samples ((size_t) eng.numSamples());
    eng.readSamples (0, 0, eng.numSamples(), samples.data());
    auto used = spec;   // the take names the sweep it holds (the map's settings may have changed since)
    sc::room::SweepSpec::fromVar (doc.soundMapPoint["sweep"], used);
    const auto ir = sc::room::fromSweep (samples.data(), (juce::int64) samples.size(), eng.sampleRate(), used);
    if (! ir.ok())
    {
        error = ir.problem;
        return out;
    }
    const auto seconds = [] (const sc::room::Fit& f) { return f.measured() ? f.seconds : 0.0; };
    for (const auto& b : sc::room::analyse (ir))
    {
        ReverbBand r;
        r.hz = b.nominalHz;
        r.edt = seconds (b.edt);
        r.t20 = seconds (b.t20);
        r.t30 = seconds (b.t30);
        r.c50 = std::isnan (b.c50) ? 0.0 : b.c50;
        r.inrDb = b.inrDb;
        r.edtOk = b.edt.reliable;
        r.t20Ok = b.t20.reliable;
        r.t30Ok = b.t30.reliable;
        out.push_back (r);
    }
    if (out.empty()) { error = "No band could be analysed."; return out; }
    const auto reflections = sc::room::findReflections (ir);
    for (auto& r : out)
        if (r.hz == 0.0)
        {
            r.reflectionMeasured = true;
            if (const auto* top = reflections.strongest())
            {
                r.hasReflection = true;
                r.reflectionMs = top->delayMs;
                r.reflectionDb = top->levelDb;
            }
        }
    return out;
}

bool SoundMapProject::lacksReflection (const MapPoint& p) noexcept
{
    if (p.kind != PointKind::Reverb || p.reverb.empty()) return false;
    for (const auto& r : p.reverb)
        if (r.hz == 0.0) return ! r.reflectionMeasured;
    return false;
}

const ReverbBand* SoundMapProject::reverbBandFor (const MapPoint& p, double band) noexcept
{
    const ReverbBand* best = nullptr;
    double bestRatio = 1.0e9;
    for (const auto& r : p.reverb)
    {
        if (band <= 0.0) { if (r.hz == 0.0) return &r; continue; }
        if (r.hz <= 0.0) continue;
        const double ratio = std::abs (std::log2 (r.hz / band));
        if (ratio < bestRatio) { bestRatio = ratio; best = &r; }
    }
    return bestRatio <= 0.51 ? best : nullptr;   // inside that octave
}

std::optional<std::pair<double, bool>> SoundMapProject::reverbValue (const MapPoint& p, ReverbValue what, double band) noexcept
{
    const auto* r = reverbBandFor (p, what == ReverbValue::Reflection ? 0.0 : band);
    if (r == nullptr) return std::nullopt;
    switch (what)
    {
        case ReverbValue::T20: if (r->t20 > 0.0) return std::make_pair (r->t20, r->t20Ok); break;
        case ReverbValue::Edt: if (r->edt > 0.0) return std::make_pair (r->edt, r->edtOk); break;
        case ReverbValue::C50: if (r->t20 > 0.0 || r->edt > 0.0) return std::make_pair (r->c50, r->edtOk); break;
        case ReverbValue::Reflection: if (r->hasReflection) return std::make_pair (r->reflectionDb, true); break;
    }
    return std::nullopt;
}

bool SoundMapProject::hasReverb() const noexcept
{
    for (const auto& p : points)
        if (p.kind == PointKind::Reverb && ! p.reverb.empty()) return true;
    return false;
}

juce::String SoundMapProject::toReverbCsv() const
{
    if (! hasReverb()) return {};
    juce::String s = "point,x_m,y_m,z_m,located,band_hz,EDT_s,T20_s,T30_s,C50_dB,INR_dB,EDT_ok,T20_ok,T30_ok,wav,"
                     "strongest_reflection_ms,strongest_reflection_dB\n";
    const auto time = [] (double v) { return v > 0.0 ? juce::String (v, 3) : juce::String(); };
    for (const auto& p : points)
        for (const auto& r : p.reverb)
            s << p.number << "," << juce::String (p.position.x, 3) << "," << juce::String (p.position.y, 3) << ","
              << juce::String (p.position.z, 3) << "," << (p.located ? 1 : 0) << ","
              << (r.hz > 0.0 ? bandLabel (r.hz) : juce::String ("all")) << "," << time (r.edt) << "," << time (r.t20) << ","
              << time (r.t30) << "," << juce::String (r.c50, 1) << "," << juce::String (juce::roundToInt (r.inrDb)) << ","
              << (r.edtOk ? 1 : 0) << "," << (r.t20Ok ? 1 : 0) << "," << (r.t30Ok ? 1 : 0) << "," << p.wav << ","
              << (r.hasReflection ? juce::String (r.reflectionMs, 2) + "," + juce::String (r.reflectionDb, 2) : juce::String (",")) << "\n";
    return s;
}

juce::var SoundMapProject::positionVar (const MapPoint& p) const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("map", name);
    o->setProperty ("point", p.number);
    o->setProperty ("kind", kindText (p.kind));
    if (p.kind == PointKind::Reverb) o->setProperty ("sweep", settings.sweep().toVar());   // what the analysis needs
    o->setProperty ("located", p.located);
    if (p.located)   // no position: no numbers that could pass for one
    {
        o->setProperty ("x", p.position.x);
        o->setProperty ("y", p.position.y);
        o->setProperty ("z", p.position.z);
        o->setProperty ("sigma", p.sigmaM);
        o->setProperty ("checked", p.checked());
        o->setProperty ("moved", p.movedM);
    }
    o->setProperty ("unit", "m");
    juce::String frame;
    if (p.placement == Placement::Grid)
    {
        frame << "a grid placed by hand (" << GridSpot { p.grid[0], p.grid[1], p.grid[2], p.position }.name()
              << "): origin at the grid's middle, z up from the floor";
        auto* g = new juce::DynamicObject();
        g->setProperty ("x", p.grid[0] + 1);
        g->setProperty ("y", p.grid[1] + 1);
        g->setProperty ("z", p.grid[2] + 1);
        o->setProperty ("grid", g);
    }
    else if (p.placement == Placement::Ar)
        frame << "the phone's own tracking (AR): origin where the tracking started, z up";
    else
    {
        frame << (map.radius > 0.0 ? "origin at the centre of the tags' circle" : "origin at the centroid of the tags");
        frame << ", z up (z = 0 the set tag height below the tag centres)";
        if (! map.tags.empty()) frame << ", x toward tag " << map.tags.begin()->first;
    }
    o->setProperty ("frame", frame);
    o->setProperty ("updated", juce::Time::getCurrentTime().toISO8601 (true));
    return o;
}

juce::String SoundMapProject::positionText (const MapPoint& p) const
{
    juce::String s = "Sound map " + name + ", P" + juce::String (p.number).paddedLeft ('0', 3) + " ("
                     + kindText (p.kind) + "): ";
    if (! p.located) return s + "no position";
    s << "x " << juce::String (p.position.x, 3) << " m, y " << juce::String (p.position.y, 3) << " m, z "
      << juce::String (p.position.z, 3) << " m";
    if (p.placement == Placement::Grid) return s + ", grid " + GridSpot { p.grid[0], p.grid[1], p.grid[2], p.position }.name();
    if (p.placement == Placement::Ar) s << ", AR";
    else s << ", +/- " << juce::roundToInt (p.sigmaM * 1000.0) << " mm";
    if (! p.checked()) s << ", not checked";
    else if (p.moved()) s << ", moved " << juce::String (p.movedM * 100.0, 1) << " cm";
    return s;
}

void SoundMapProject::stampDocument (FileDoc& d, const MapPoint& p) const
{
    d.soundMapPoint = positionVar (p);
    // the app's line is the comment's first line: replace it, keep the rest as it is
    juce::String rest = d.riffInfo["ICMT"];
    if (rest.startsWith ("Sound map " + name + ", P")) rest = rest.fromFirstOccurrenceOf ("\n", false, false);
    d.riffInfo["ICMT"] = positionText (p) + (rest.isNotEmpty() ? "\n" + rest : juce::String());
}

bool SoundMapProject::writeStamp (const FileDoc& d, const juce::File& wav, juce::String& error)
{
    // a .meta.json sidecar holds the metadata when it exists (it wins on load)
    const auto sidecar = sc::fileMetaSidecarPath (wav);
    const bool external = sidecar.existsAsFile();
    if (external)
    {
        sc::files::ScopedWrite guard (sidecar);
        if (! d.writeMetaSidecar (wav)) { error = "The take's metadata file could not be written."; return false; }
    }
    std::vector<RiffPatchEntry> entries;
    if (! external)
    {
        RiffPatchEntry e;
        std::memcpy (e.fourcc, "SCMD", 4);
        e.payload = d.buildScmdJson();
        e.present = ! e.payload.empty();
        entries.push_back (e);
    }
    RiffPatchEntry info;
    std::memcpy (info.fourcc, "LIST", 4);
    std::memcpy (info.listType, "INFO", 4);
    info.payload = sc::riffinfo::buildInfoListPayload (d.riffInfo);
    info.present = ! info.payload.empty();
    entries.push_back (info);
    RiffPatchEntry disp;
    std::memcpy (disp.fourcc, "DISP", 4);
    disp.payload = sc::riffinfo::buildDispPayload (d.riffInfo);
    disp.present = ! disp.payload.empty();
    entries.push_back (disp);
    std::string err;
    if (! patchRiffChunks (wav, entries, &err))
    {
        error = "The take's metadata could not be written.";
        return false;
    }
    return true;
}

bool SoundMapProject::stampWav (const MapPoint& p, juce::String& error) const
{
    const auto wav = file (p.wav);
    if (! wav.existsAsFile()) { error = "The take is missing."; return false; }
    FileDoc d;
    if (! loadTake (d, wav, error)) return false;
    stampDocument (d, p);
    return writeStamp (d, wav, error);
}

juce::String SoundMapProject::toCsv() const
{
    std::set<double> bands;
    for (const auto& p : points)
        for (double c : p.levels.centresHz)
            if (const double n = nominalFor (c); n > 0.0) bands.insert (n);
    juce::String s = "point,kind,x_m,y_m,z_m,located,moved_cm,tags,rms_px,sigma_cm,unit,LZeq,LAeq";
    for (double b : bands) s << ",L_" << bandLabel (b) << "Hz";
    s << ",wav\n";
    auto fmt = [] (double v, int d) { return juce::String (v, d); };
    for (const auto& p : points)
    {
        s << p.number << "," << kindText (p.kind)
          << "," << fmt (p.position.x, 3) << "," << fmt (p.position.y, 3) << "," << fmt (p.position.z, 3) << ","
          << (p.located ? 1 : 0) << "," << fmt (p.movedM * 100.0, 1) << "," << p.before.tags << "," << fmt (p.before.rmsPx, 2) << ","
          << fmt (p.sigmaM * 100.0, 1) << "," << p.levels.unit << ","
          << (p.levels.lzeq > -250.0 ? fmt (p.levels.lzeq, 1) : juce::String()) << ","
          << (p.levels.laeq > -250.0 ? fmt (p.levels.laeq, 1) : juce::String());
        for (double b : bands)
        {
            const int i = p.levels.bandFor (b);
            s << "," << (i >= 0 ? fmt (p.levels.db[(size_t) i], 1) : juce::String());
        }
        s << "," << p.wav << "\n";
    }
    return s;
}

juce::String sizeText (juce::int64 bytes)
{
    const double b = (double) std::max ((juce::int64) 0, bytes);
    if (b < 1.0e6) return juce::String (std::max (1, juce::roundToInt (b / 1.0e3))) + " KB";
    if (b < 1.0e7) return juce::String (b / 1.0e6, 1) + " MB";
    if (b < 1.0e9) return juce::String (juce::roundToInt (b / 1.0e6)) + " MB";
    return juce::String (b / 1.0e9, 1) + " GB";
}

SoundMapProject::ExportPlan SoundMapProject::exportPlan() const
{
    ExportPlan plan;
    plan.root = juce::File::createLegalFileName (name.isNotEmpty() ? name : folder.getFileName());
    plan.csv = toCsv();
    plan.reverbCsv = toReverbCsv();
    plan.readme
        << "SpectroCraft sound map \"" << name << "\", exported " << juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H:%M") << "\n"
        << "\n"
        << "export.csv     one row per take: point, kind (point, background, reference), x_m, y_m, z_m,\n"
        << "               the checks, LZeq, LAeq and every 1/3-octave band (dB, unit in the \"unit\"\n"
        << "               column), and the take's WAV (the \"wav\" column)\n"
        << "reverb.csv     (with reverberation takes) one row per take and octave: EDT, T20, T30 (s), C50 (dB),\n"
        << "               the response above the noise (INR, dB) and whether each time is reliable; on the\n"
        << "               whole response's row (\"all\"), its strongest reflection: delay after the direct\n"
        << "               sound (ms) and level re the direct sound (dB)\n"
        << "project.json   everything the app knows: settings, lens, tags, the pictures' detected tags, points\n"
        << "points/        the takes (P001.wav ...); P001a.jpg and P001b.jpg, the pictures before and\n"
        << "               after the take, when they were exported\n"
        << "survey/        the survey pictures, when they were exported\n"
        << "\n"
        << "Positions are in metres in the map's frame: the origin at the centre of the circle through\n"
        << "the tag centres, z up (z = 0 the set height of the tag centres below them), x toward tag 0,\n"
        << "y counter-clockwise seen from above (a grid map: the origin at the grid's middle on the floor;\n"
        << "an AR map: the origin where the phone's tracking started, z up). Every WAV also carries its position: the metadata key\n"
        << "\"soundMapPoint\" and the first line of its INFO comment.\n";

    std::set<juce::String> taken { "README.txt", "export.csv", "reverb.csv" };   // paths in the ZIP
    const auto add = [&] (ExportPart& part, const juce::File& f)
    {
        if (! f.existsAsFile()) return false;
        const auto path = f.isAChildOf (folder) ? relative (f) : "points/" + f.getFileName();
        if (! taken.insert (path).second) return false;
        part.files.emplace_back (path, f);
        part.bytes += f.getSize();
        return true;
    };
    const auto fileOf = [this] (const juce::String& stored)
    {
        return stored.isEmpty() ? juce::File() : juce::File::isAbsolutePath (stored) ? juce::File (stored) : file (stored);
    };

    plan.takes.bytes = (juce::int64) (plan.readme.getNumBytesAsUTF8() + plan.csv.getNumBytesAsUTF8()
                                      + plan.reverbCsv.getNumBytesAsUTF8());
    add (plan.takes, file ("project.json"));
    for (const auto& p : points)
    {
        const auto wav = fileOf (p.wav);
        if (wav != juce::File() && add (plan.takes, wav))
        {
            ++plan.wavCount;
            add (plan.takes, sc::fileMetaSidecarPath (wav));
        }
        add (plan.pointPictures, fileOf (p.pictureBefore));
        add (plan.pointPictures, fileOf (p.pictureAfter));
    }
    for (const auto& s : survey)
        add (plan.surveyPictures, fileOf (s.image));
    return plan;
}

bool SoundMapProject::writeExportZip (const ExportPlan& plan, bool withPointPictures, bool withSurveyPictures,
                                      const juce::File& zip, juce::String& error, juce::int64 maxBytes)
{
    const auto total = plan.bytes (withPointPictures, withSurveyPictures);
    if (total > maxBytes)
    {
        error = "Too large for one ZIP (" + sizeText (total) + ", at most " + sizeText (maxBytes) + "): leave out pictures.";
        return false;
    }
    juce::ZipFile::Builder builder;
    const auto inRoot = [&plan] (const juce::String& path) { return plan.root + "/" + path; };
    const auto now = juce::Time::getCurrentTime();
    for (const auto* text : { &plan.readme, &plan.csv, &plan.reverbCsv })
        if (text->isNotEmpty())
            builder.addEntry (std::make_unique<juce::MemoryInputStream> (text->toRawUTF8(), text->getNumBytesAsUTF8(), true), 9,
                              inRoot (text == &plan.readme ? "README.txt" : text == &plan.csv ? "export.csv" : "reverb.csv"), now);
    const auto addPart = [&] (const ExportPart& part)
    {
        for (const auto& [path, f] : part.files)
            builder.addFile (f, path.endsWithIgnoreCase (".json") ? 9 : 0, inRoot (path));   // WAV, JPEG: stored
    };
    addPart (plan.takes);
    if (withPointPictures) addPart (plan.pointPictures);
    if (withSurveyPictures) addPart (plan.surveyPictures);

    zip.deleteFile();
    zip.getParentDirectory().createDirectory();
    juce::String err;
    {
        juce::FileOutputStream out (zip);
        if (! out.openedOk())
            err = "Cannot write " + zip.getFileName() + ": " + out.getStatus().getErrorMessage();
        else if (! builder.writeToStream (out, nullptr))
            err = "A file of the map could not be read.";
        else
        {
            out.flush();
            if (out.getStatus().failed()) err = "Cannot write " + zip.getFileName() + ": " + out.getStatus().getErrorMessage();
        }
    }
    if (err.isNotEmpty())
    {
        zip.deleteFile();
        error = err;
        return false;
    }
    return true;
}

juce::var SoundMapProject::toVar() const
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("format", "spectrocraft-sound-map");
    root->setProperty ("version", 1);
    root->setProperty ("name", name);

    auto* st = new juce::DynamicObject();
    st->setProperty ("tagFamily", "tag36h11");
    st->setProperty ("tagSizeMm", settings.tagSizeMm);
    st->setProperty ("tagCount", settings.tagCount);
    st->setProperty ("takeSeconds", settings.takeSeconds);
    st->setProperty ("countdownSeconds", settings.countdownSeconds);
    st->setProperty ("micOffsetCm", vecVar (settings.micOffsetCm));
    st->setProperty ("tagCentreHeightCm", settings.tagCentreHeightCm);
    st->setProperty ("lensFRel", settings.lensFRel);
    st->setProperty ("sweepSeconds", settings.sweepSeconds);
    st->setProperty ("sweepSilenceSeconds", settings.sweepSilenceSeconds);
    st->setProperty ("placement", placementText (settings.placement));
    st->setProperty ("autoStart", settings.autoStart);
    st->setProperty ("gridSteps", arr ({ (double) settings.gridSteps[0], (double) settings.gridSteps[1], (double) settings.gridSteps[2] }));
    st->setProperty ("gridSpacingM", vecVar (settings.gridSpacingM));
    st->setProperty ("gridFirstHeightM", settings.gridFirstHeightM);
    root->setProperty ("settings", st);

    juce::Array<juce::var> sv;
    for (const auto& s : survey)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("image", s.image);
        o->setProperty ("width", s.width);
        o->setProperty ("height", s.height);
        o->setProperty ("hold", s.hold);
        o->setProperty ("tags", obsListVar (s.tags));
        sv.add (o);
    }
    root->setProperty ("survey", sv);

    auto* m = new juce::DynamicObject();
    m->setProperty ("built", map.built);
    auto* lens = new juce::DynamicObject();
    lens->setProperty ("fRel", map.lens.fRel);
    lens->setProperty ("k1", map.lens.k1);
    lens->setProperty ("k2", map.lens.k2);
    lens->setProperty ("ppx", map.lens.ppx);
    lens->setProperty ("ppy", map.lens.ppy);
    m->setProperty ("lens", lens);
    juce::Array<juce::var> tags;
    for (const auto& [id, p] : map.tags)
    {
        auto* t = new juce::DynamicObject();
        t->setProperty ("id", id);
        t->setProperty ("pose", poseVar (p));
        tags.add (t);
    }
    m->setProperty ("tags", tags);
    m->setProperty ("rmsPx", map.rmsPx);
    m->setProperty ("picturesUsed", map.picturesUsed);
    m->setProperty ("radius", map.radius);
    m->setProperty ("warnings", map.warnings);
    m->setProperty ("builtAt", map.builtAt.toISO8601 (true));
    root->setProperty ("map", m);

    juce::Array<juce::var> pts;
    for (const auto& p : points)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("number", p.number);
        o->setProperty ("kind", (int) p.kind);
        o->setProperty ("pending", p.pending);
        o->setProperty ("wav", p.wav);
        o->setProperty ("pictureBefore", p.pictureBefore);
        o->setProperty ("pictureAfter", p.pictureAfter);
        o->setProperty ("time", p.time.toISO8601 (true));
        o->setProperty ("hold", p.hold);
        o->setProperty ("width", p.width);
        o->setProperty ("height", p.height);
        o->setProperty ("tagsBefore", obsListVar (p.tagsBefore));
        o->setProperty ("tagsAfter", obsListVar (p.tagsAfter));
        o->setProperty ("before", fixVar (p.before));
        o->setProperty ("after", fixVar (p.after));
        o->setProperty ("position", vecVar (p.position));
        o->setProperty ("located", p.located);
        o->setProperty ("sigmaM", p.sigmaM);
        o->setProperty ("movedM", p.movedM);
        if (p.placement == Placement::Grid)
        {
            o->setProperty ("placement", "grid");
            o->setProperty ("grid", arr ({ (double) p.grid[0], (double) p.grid[1], (double) p.grid[2] }));
        }
        else if (p.placement == Placement::Ar)
            o->setProperty ("placement", "ar");   // its two positions are in before / after
        if (p.input.isNotEmpty()) o->setProperty ("input", p.input);
        o->setProperty ("levels", levelsVar (p.levels));
        if (! p.reverb.empty())
        {
            juce::Array<juce::var> bands;
            for (const auto& r : p.reverb)
            {
                auto* rb = new juce::DynamicObject();
                rb->setProperty ("hz", r.hz);
                rb->setProperty ("edt", r.edt);
                rb->setProperty ("t20", r.t20);
                rb->setProperty ("t30", r.t30);
                rb->setProperty ("c50", r.c50);
                rb->setProperty ("inr", r.inrDb);
                rb->setProperty ("edtOk", r.edtOk);
                rb->setProperty ("t20Ok", r.t20Ok);
                rb->setProperty ("t30Ok", r.t30Ok);
                if (r.reflectionMeasured)   // the whole response: its strongest reflection, when one stands out
                {
                    rb->setProperty ("reflMeasured", true);
                    if (r.hasReflection)
                    {
                        rb->setProperty ("reflMs", r.reflectionMs);
                        rb->setProperty ("reflDb", r.reflectionDb);
                    }
                }
                bands.add (rb);
            }
            o->setProperty ("reverb", bands);
        }
        if (p.note.isNotEmpty()) o->setProperty ("note", p.note);
        pts.add (o);
    }
    root->setProperty ("points", pts);
    return root;
}

std::optional<SoundMapProject> SoundMapProject::fromVar (const juce::var& v, const juce::File& folder, juce::String& error)
{
    if (v["format"].toString() != "spectrocraft-sound-map")
    {
        error = "This is not a sound map.";
        return std::nullopt;
    }
    SoundMapProject p;
    p.folder = folder;
    p.name = v["name"].toString();
    if (p.name.isEmpty()) p.name = folder.getFileName();

    const auto st = v["settings"];
    p.settings.tagSizeMm = num (st, "tagSizeMm", 160.0);
    p.settings.tagCount = juce::jlimit (1, 587, (int) num (st, "tagCount", 24.0));
    p.settings.takeSeconds = num (st, "takeSeconds", 10.0);
    p.settings.countdownSeconds = num (st, "countdownSeconds", 3.0);
    p.settings.micOffsetCm = varVec (st["micOffsetCm"]);
    p.settings.tagCentreHeightCm = num (st, "tagCentreHeightCm", 0.0);
    p.settings.lensFRel = num (st, "lensFRel", 0.75);
    p.settings.sweepSeconds = juce::jlimit (1.0, 60.0, num (st, "sweepSeconds", 8.0));
    p.settings.sweepSilenceSeconds = juce::jlimit (1.0, 60.0, num (st, "sweepSilenceSeconds", 6.0));
    p.settings.placement = placementFromText (st["placement"].toString());
    p.settings.autoStart = st.hasProperty ("autoStart") ? (bool) st["autoStart"] : true;
    if (const auto steps = st["gridSteps"]; steps.isArray() && steps.size() >= 3)
        for (int i = 0; i < 3; ++i) p.settings.gridSteps[i] = juce::jlimit (1, 50, (int) steps[i]);
    if (st.hasProperty ("gridSpacingM")) p.settings.gridSpacingM = varVec (st["gridSpacingM"]);
    p.settings.gridFirstHeightM = num (st, "gridFirstHeightM", 1.2);

    if (auto* a = v["survey"].getArray())
        for (const auto& e : *a)
        {
            SurveyPicture s;
            s.image = e["image"].toString();
            s.width = (int) e["width"];
            s.height = (int) e["height"];
            s.hold = (int) num (e, "hold", (double) (int) Hold::LandscapeTopLeft);
            s.tags = varObsList (e["tags"]);
            p.survey.push_back (std::move (s));
        }

    const auto m = v["map"];
    p.map.built = (bool) m["built"];
    p.map.lens.fRel = num (m["lens"], "fRel", 0.75);
    p.map.lens.k1 = num (m["lens"], "k1", 0.0);
    p.map.lens.k2 = num (m["lens"], "k2", 0.0);
    p.map.lens.ppx = num (m["lens"], "ppx", 0.0);
    p.map.lens.ppy = num (m["lens"], "ppy", 0.0);
    if (auto* a = m["tags"].getArray())
        for (const auto& t : *a) p.map.tags[(int) t["id"]] = varPose (t["pose"]);
    p.map.rmsPx = num (m, "rmsPx", 0.0);
    p.map.picturesUsed = (int) num (m, "picturesUsed", 0.0);
    p.map.radius = num (m, "radius", 0.0);
    if (auto* a = m["warnings"].getArray())
        for (const auto& w : *a) p.map.warnings.add (w.toString());
    p.map.builtAt = juce::Time::fromISO8601 (m["builtAt"].toString());
    if (p.map.built && p.map.tags.size() < 2) p.map.built = false;

    if (auto* a = v["points"].getArray())
        for (const auto& e : *a)
        {
            MapPoint q;
            q.number = (int) e["number"];
            q.kind = (PointKind) juce::jlimit (0, 3, (int) e["kind"]);
            q.pending = (bool) e["pending"];
            q.wav = e["wav"].toString();
            q.pictureBefore = e["pictureBefore"].toString();
            q.pictureAfter = e["pictureAfter"].toString();
            q.time = juce::Time::fromISO8601 (e["time"].toString());
            q.hold = (int) num (e, "hold", (double) (int) Hold::LandscapeTopLeft);
            q.width = (int) e["width"];
            q.height = (int) e["height"];
            q.tagsBefore = varObsList (e["tagsBefore"]);
            q.tagsAfter = varObsList (e["tagsAfter"]);
            q.before = varFix (e["before"]);
            q.after = varFix (e["after"]);
            q.position = varVec (e["position"]);
            q.located = (bool) e["located"];
            q.sigmaM = (double) e["sigmaM"];
            q.movedM = (double) e["movedM"];
            if (e["placement"].toString() == "grid")
            {
                q.placement = Placement::Grid;
                if (const auto g = e["grid"]; g.isArray() && g.size() >= 3)
                    for (int i = 0; i < 3; ++i) q.grid[i] = (int) g[i];
            }
            else if (e["placement"].toString() == "ar")
                q.placement = Placement::Ar;
            q.input = e["input"].toString();
            q.levels = varLevels (e["levels"]);
            if (auto* bands = e["reverb"].getArray())
                for (const auto& rb : *bands)
                {
                    ReverbBand r;
                    r.hz = (double) rb["hz"];
                    r.edt = (double) rb["edt"];
                    r.t20 = (double) rb["t20"];
                    r.t30 = (double) rb["t30"];
                    r.c50 = (double) rb["c50"];
                    r.inrDb = (double) rb["inr"];
                    r.edtOk = (bool) rb["edtOk"];
                    r.t20Ok = (bool) rb["t20Ok"];
                    r.t30Ok = (bool) rb["t30Ok"];
                    r.reflectionMeasured = (bool) rb["reflMeasured"];
                    r.hasReflection = r.reflectionMeasured && rb.hasProperty ("reflMs") && rb.hasProperty ("reflDb");
                    if (r.hasReflection)
                    {
                        r.reflectionMs = (double) rb["reflMs"];
                        r.reflectionDb = (double) rb["reflDb"];
                    }
                    q.reverb.push_back (r);
                }
            q.note = e["note"].toString();
            p.points.push_back (std::move (q));
        }
    return p;
}
} // namespace scm::smap
