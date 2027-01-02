// SpectroCraft - unified per-file metadata bundle (JSON serialisation).
#include "FileMeta.h"
#include "AudioFormats.h"
#include <JuceHeader.h>

namespace sc
{

juce::String videoRelativePath (const juce::File& video, const juce::File& audioFolder)
{
    if (video == juce::File() || audioFolder == juce::File() || !video.isAChildOf (audioFolder))
        return {};
    return video.getRelativePathFrom (audioFolder).replaceCharacter ('\\', '/');
}

void fillVideoRelativePaths (std::vector<VideoTrackData>& tracks, const juce::File& audioFolder)
{
    for (auto& t : tracks)
    {
        const auto rel = videoRelativePath (t.file, audioFolder);
        if (rel.isNotEmpty())
            t.relPath = rel;
    }
}

void resolveVideoTracks (std::vector<VideoTrackData>& tracks, const juce::File& audioFolder)
{
    if (audioFolder == juce::File())
        return;
    const auto inFolder = [&audioFolder] (const juce::String& rel)
    {
        return audioFolder.getChildFile (rel.replaceCharacter ('/', juce::File::getSeparatorChar()));
    };
    for (auto& t : tracks)
    {
        if (t.file != juce::File() && t.file.existsAsFile())
            continue;
        juce::Array<juce::File> candidates;
        if (t.relPath.isNotEmpty())
            candidates.add (inFolder (t.relPath));
        if (t.file != juce::File())
            candidates.add (audioFolder.getChildFile (t.file.getFileName()));
        else if (t.relPath.isNotEmpty())
            candidates.add (audioFolder.getChildFile (t.relPath.fromLastOccurrenceOf ("/", false, false)));
        bool found = false;
        for (const auto& c : candidates)
            if (c.existsAsFile()) { t.file = c; found = true; break; }
        if (!found && t.file == juce::File() && t.relPath.isNotEmpty())
            t.file = inFolder (t.relPath);
    }
}

bool canEmbedMetadata (const juce::File& audioFile) { return audioFile.hasFileExtension ("wav;flac;wv"); }

juce::File fileMetaSidecarPath (const juce::File& audioFile)
{
    return juce::File (audioFile.getFullPathName() + ".meta.json");
}

void readFileSelectionsAndIssues (const juce::File& f, std::vector<SavedSpectralSelection>& selections, juce::var& issues)
{
    selections.clear();
    issues = juce::var();
    if (!f.existsAsFile ())
        return;
    MetaBundle unifiedB, scmdB;
    const juce::File unified = fileMetaSidecarPath (f);
    if (unified.existsAsFile ())
        parseBundle (unified.loadFileAsString (), unifiedB);
    std::string scmdJson;
    if (canEmbedMetadata (f) && readRiffChunkPayload (f, "SCMD", scmdJson))
        parseBundle (juce::String::fromUTF8 (scmdJson.c_str ()), scmdB);
    const juce::File legacyS = savedSelectionsSidecarPath (f);
    if (unifiedB.haveSelections)
        selections = unifiedB.selections;
    else if (! (legacyS.existsAsFile () && deserialiseSavedSelections (legacyS.loadFileAsString (), selections)))
        selections = scmdB.selections;
    issues = unifiedB.haveIssues ? unifiedB.issues : scmdB.issues;
}

std::vector<Marker> readFileMarkers (const juce::File& f)
{
    std::vector<Marker> out;
    if (!f.existsAsFile ())
        return out;

    const bool embeds = canEmbedMetadata (f);

    // 1. Unified sidecar.
    const juce::File unified = fileMetaSidecarPath (f);
    if (unified.existsAsFile ())
    {
        MetaBundle b;
        if (parseBundle (unified.loadFileAsString (), b) && b.haveMarkers)
            return b.markers;
    }

    // 2. Legacy sidecar.
    MarkerManager mm;
    if (mm.loadSidecar (f))
        return mm.markers();

    if (!embeds)
        return out;

    // 3. Embedded SCMD chunk, then 4. RIFF cue/adtl chunks.
    std::string scmdJson;
    if (readRiffChunkPayload (f, "SCMD", scmdJson))
    {
        MetaBundle b;
        if (parseBundle (juce::String::fromUTF8 (scmdJson.c_str ()), b) && b.haveMarkers)
            return b.markers;
    }

    double rate = 0.0;
    {   // the cue/adtl payloads are sample-based: the file's own rate is needed
        juce::AudioFormatManager fm;
        registerAudioFormats (fm);
        if (std::unique_ptr<juce::AudioFormatReader> reader { fm.createReaderFor (f) })
            rate = reader->sampleRate;
    }
    if (rate > 0.0 && mm.loadFromWavFile (f, rate))
        return mm.markers();

    return out;
}

ScttData readFileTranscription (const juce::File& f)
{
    ScttData out;
    if (!f.existsAsFile ())
        return out;
    const juce::File unified = fileMetaSidecarPath (f);
    if (unified.existsAsFile ())
    {
        MetaBundle b;
        if (parseBundle (unified.loadFileAsString (), b) && b.haveTranscription)
            return b.transcription;
    }
    if (canEmbedMetadata (f))
        readScttChunk (f, out);   // absent / corrupt chunks leave it empty
    return out;
}

// ---------------------------------------------------------------------------
// WAV metadata-chunk scanner (header-only, constant memory).

// NOTE (this vendored JUCE build): there is no RandomAccessFile/Stream - the
// scan below uses a plain FileInputStream with setPosition().
static bool readFourCC (juce::InputStream& in, char out[4])
{
    return in.read (out, 4) == 4;
}

bool wavHasMetadataChunks (const juce::File& wav, std::string* errOut)
{
    auto fail = [errOut] (const juce::String& msg)
                { if (errOut != nullptr) *errOut = msg.toStdString(); return false; };

    const auto chunks = openRiffChunks (wav);   // the WAV, or the chunks a FLAC / WavPack file stores (issue #304)
    if (chunks == nullptr)
        return fail ("Cannot open " + wav.getFileName() + ".");
    juce::InputStream& raf = *chunks;

    char riff[4], wave[4];
    if (!readFourCC (raf, riff))
        return fail ("Not a RIFF file.");
    raf.skipNextBytes (4);   // RIFF size field
    if (!readFourCC (raf, wave))
        return fail ("Not a RIFF file.");
    if (std::memcmp (riff, "RIFF", 4) != 0 || std::memcmp (wave, "WAVE", 4) != 0)
        return fail ("Not a WAVE file.");

    const int64_t totalSize = raf.getTotalLength ();
    while (raf.getPosition() + 8 <= totalSize)
    {
        char id[4];
        if (!readFourCC (raf, id)) break;
        uint32_t size = 0;
        if (raf.read (&size, sizeof (size)) != 4) break;   // position is now at the payload start

        bool managed = false;
        if (std::memcmp (id, "cue ", 4) == 0 || std::memcmp (id, "SCTT", 4) == 0
            || std::memcmp (id, "SCMD", 4) == 0)
        {
            managed = true;
        }
        else if (std::memcmp (id, "LIST", 4) == 0 && size >= 8)
        {
            char listType[4];
            const int64_t save = raf.getPosition();
            if (readFourCC (raf, listType))
                managed = std::memcmp (listType, "adtl", 4) == 0;
            raf.setPosition (save);   // only the type was needed
        }

        if (managed) return true;

        const int64_t next = raf.getPosition() + static_cast<int64_t> (size) + (size & 1u);
        if (next <= raf.getPosition ()) break;   // corrupt: avoid infinite loop
        raf.setPosition (next);
    }

    return false;   // no managed chunks found
}

// ---------------------------------------------------------------------------
// JSON serialisation / parsing via juce::JSON.
// NOTE (this vendored build): var has conversion operators (operator int/double)
// and NamedValueSet exposes getWithDefault() - there are no getXxxValue() helpers.

static void appendMarkerObjects (const std::vector<Marker>& markers, juce::Array<juce::var>& arr)
{
    for (const auto& m : markers)
    {
        auto o = new juce::DynamicObject();
        o->setProperty ("id", static_cast<int> (m.id));
        o->setProperty ("name", m.name);
        o->setProperty ("comment", m.comment);
        o->setProperty ("start", m.start);
        o->setProperty ("end", m.end);
        const int argb = (static_cast<int> (m.colour.getAlpha())  << 24)
                       | (static_cast<int> (m.colour.getRed())     << 16)
                       | (static_cast<int> (m.colour.getGreen())   << 8)
                       |  static_cast<int> (m.colour.getBlue());
        o->setProperty ("colour", argb);
        arr.add (o);
    }
}

static void appendPointArray (const std::vector<std::pair<double, double>>& pts,
                              juce::Array<juce::var>& out)
{
    for (const auto& p : pts)
    {
        juce::Array<juce::var> pair;
        pair.add (p.first);
        pair.add (p.second);
        out.add (pair);
    }
}

static void appendSelectionObjects (const std::vector<SavedSpectralSelection>& list,
                                    juce::Array<juce::var>& arr)
{
    for (const auto& sel : list)
    {
        auto o = new juce::DynamicObject();
        o->setProperty ("name", sel.name);
        if (!sel.comment.isEmpty ())
            o->setProperty ("comment", sel.comment);
        if (sel.group != 0)
            o->setProperty ("group", sel.group);

        juce::Array<juce::var> shapes;
        for (const auto& sh : sel.data.shapes())
        {
            auto so = new juce::DynamicObject();
            switch (sh.kind)
            {
                case SpectralShape::Kind::Rect:    so->setProperty ("kind", "rect");   break;
                // A Line (issue #179) is saved as its polygon plus its bars:
                // older versions read the polygon and ignore the bars.
                case SpectralShape::Kind::Polygon:
                case SpectralShape::Kind::Line:    so->setProperty ("kind", "poly");   break;
                default:                           so->setProperty ("kind", "stroke"); break;
            }
            so->setProperty ("sub", sh.subtract ? 1 : 0);

            switch (sh.kind)
            {
                case SpectralShape::Kind::Rect:
                    so->setProperty ("t0", sh.t0);
                    so->setProperty ("t1", sh.t1);
                    so->setProperty ("f0", sh.f0);
                    so->setProperty ("f1", sh.f1);
                    break;
                case SpectralShape::Kind::Polygon:
                    break;   // pts added by the common block below
                case SpectralShape::Kind::Line:
                {
                    juce::Array<juce::var> bars;   // [[t, f, lo, hi], ...]
                    for (const auto& b : sh.bars)
                    {
                        juce::Array<juce::var> q;
                        q.add (b.t); q.add (b.f); q.add (b.lo); q.add (b.hi);
                        bars.add (q);
                    }
                    so->setProperty ("bars", bars);
                    // Issue #201: the points' half-widths in seconds, apart
                    // from "bars" so older readers keep reading it.
                    juce::Array<juce::var> widths;
                    for (const auto& b : sh.bars)
                        widths.add (b.w);
                    so->setProperty ("barw", widths);
                    if (sh.smooth)   // issue #226: a curve through the points
                        so->setProperty ("smooth", 1);
                    break;
                }
                default:   // Stroke - brush size as % of local frequency.
                {
                    so->setProperty ("pct", sh.strokeRadiusPct);
                    if (sh.strokeRadiusHz > 0.0)   // PR #203: a fixed size in Hz
                        so->setProperty ("hz", sh.strokeRadiusHz);
                    if (!sh.strokeTimeRadii.empty())
                    {
                        // Issue #201: the round brush's half-width (s) per point.
                        juce::Array<juce::var> radii;
                        for (double r : sh.strokeTimeRadii)
                            radii.add (r);
                        so->setProperty ("tr", radii);
                    }
                    break;
                }
            }

            if (sh.kind != SpectralShape::Kind::Rect)
            {
                juce::Array<juce::var> pts;
                appendPointArray (sh.pts, pts);
                so->setProperty ("pts", pts);
            }
            shapes.add (so);
        }
        o->setProperty ("shapes", shapes);
        arr.add (o);
    }
}

// NOTE (this vendored build): var is not polymorphic - use isArray()/getArray()
// and getDynamicObject() instead of dynamic_cast.
static bool readPointPair (const juce::var& v, std::pair<double, double>& out)
{
    const auto* a = v.isArray () ? v.getArray() : nullptr;
    if (a == nullptr || a->size() != 2) return false;
    // Integral values written by other tools ("[1, 200]") parse as int/int64.
    auto num = [] (const juce::var& x)
    { return (x.isDouble() || x.isInt() || x.isInt64()) ? static_cast<double> (x) : 0.0; };
    out.first  = num ((*a)[0]);
    out.second = num ((*a)[1]);
    return true;
}

/** Reads the "pts" array of a shape object into `out`. */
static bool readPtsArray (const juce::NamedValueSet& p, std::vector<std::pair<double, double>>& out)
{
    const juce::var ptsVar = p.getWithDefault ("pts", juce::var());
    const auto* pts = ptsVar.isArray () ? ptsVar.getArray() : nullptr;
    if (pts == nullptr) return false;
    for (int i = 0; i < pts->size(); ++i)
        if (!readPointPair ((*pts)[i], out.emplace_back (0.0, 0.0)))
            return false;
    return true;
}

/** Reads a flat array of numbers (issue #201: "barw" of a Line, "tr" of a
    stroke). False when absent or malformed. */
static bool readNumberArray (const juce::NamedValueSet& p, const char* key, std::vector<double>& out)
{
    const juce::var v = p.getWithDefault (key, juce::var());
    const auto* a = v.isArray () ? v.getArray() : nullptr;
    if (a == nullptr) return false;
    for (int i = 0; i < a->size(); ++i)
    {
        const auto& x = (*a)[i];
        if (!(x.isDouble() || x.isInt() || x.isInt64())) return false;
        out.push_back (static_cast<double> (x));
    }
    return true;
}

/** Reads the "bars" array of a Line (issue #179): [[t, f, lo, hi], ...].
    False when absent or malformed (the shape is then read as its polygon). */
static bool readLineBars (const juce::NamedValueSet& p, std::vector<SpectralShape::LineBar>& out)
{
    const juce::var barsVar = p.getWithDefault ("bars", juce::var());
    const auto* bars = barsVar.isArray () ? barsVar.getArray() : nullptr;
    if (bars == nullptr) return false;
    auto isNum = [] (const juce::var& x) { return x.isDouble() || x.isInt() || x.isInt64(); };
    for (int i = 0; i < bars->size(); ++i)
    {
        const auto* q = (*bars)[i].isArray () ? (*bars)[i].getArray() : nullptr;
        if (q == nullptr || q->size() != 4) return false;
        for (int k = 0; k < 4; ++k)
            if (!isNum ((*q)[k])) return false;
        out.push_back ({ static_cast<double> ((*q)[0]), static_cast<double> ((*q)[1]),
                         static_cast<double> ((*q)[2]), static_cast<double> ((*q)[3]) });
    }
    return out.size() >= 2;
}

static bool readSelectionObjects (const juce::var& v, std::vector<SavedSpectralSelection>& out)
{
    const auto* arr = v.isArray () ? v.getArray() : nullptr;
    if (arr == nullptr) return false;
    for (int i = 0; i < arr->size(); ++i)
    {
        const auto* o = (*arr)[i].getDynamicObject();
        if (o == nullptr) continue;
        SavedSpectralSelection sel;
        const auto& props = o->getProperties();
        sel.name    = props.getWithDefault ("name", "").toString();
        sel.comment = props.getWithDefault ("comment", "").toString();
        sel.group   = std::max (0, static_cast<int> (props.getWithDefault ("group", 0)));

        const auto& p = o->getProperties();
        const juce::var shapesVar = p.getWithDefault ("shapes", juce::var());
        const auto* shapes = shapesVar.isArray () ? shapesVar.getArray() : nullptr;
        if (shapes == nullptr) continue;

        for (int s = 0; s < shapes->size(); ++s)
        {
            const auto* so = (*shapes)[s].getDynamicObject();
            if (so == nullptr) return false;
            const auto& sp = so->getProperties();
            const juce::String kind = sp.getWithDefault ("kind", "rect").toString();
            const bool subtract = static_cast<int> (sp.getWithDefault ("sub", 0)) != 0;

            if (kind == "rect")
                sel.data.addRect (static_cast<double> (sp.getWithDefault ("t0", 0.0)),
                                  static_cast<double> (sp.getWithDefault ("t1", 0.0)),
                                  static_cast<double> (sp.getWithDefault ("f0", 0.0)),
                                  static_cast<double> (sp.getWithDefault ("f1", 0.0)),
                                  subtract, false);
            else if (kind == "poly")
            {
                std::vector<std::pair<double, double>> pts;
                if (!readPtsArray (sp, pts) || pts.size() < 3)
                    return false;
                if (std::vector<SpectralShape::LineBar> bars; readLineBars (sp, bars))
                {
                    // Issue #201: the points' widths (none before it).
                    if (std::vector<double> w; readNumberArray (sp, "barw", w) && w.size() == bars.size())
                        for (size_t b = 0; b < bars.size(); ++b)
                            bars[b].w = w[b];
                    // Issue #226: a smooth line (straight before it).
                    const bool smooth = (int) sp.getWithDefault ("smooth", 0) != 0;
                    sel.data.addLine (std::move (bars), subtract, false, smooth);
                }
                else
                    sel.data.addPolygon (std::move (pts), subtract, false);
            }
            else if (kind == "stroke")
            {
                double frac = -1.0;   // brush half-width as a fraction of local frequency
                std::vector<std::pair<double, double>> pts;
                if (!readPtsArray (sp, pts) || pts.empty())
                    return false;
                const juce::var pv = sp.getWithDefault ("pct", juce::var());
                if (pv.isDouble () || pv.isInt () || pv.isInt64 ())
                    frac = static_cast<double> (pv);
                else
                {
                    // Legacy format: absolute radius in Hz - convert with the
                    // median stroke frequency so old files keep their look.
                    const double radius = std::max (1.0, static_cast<double> (sp.getWithDefault ("radius", 4.0)));
                    std::vector<double> fs;
                    for (const auto& p : pts) fs.push_back (std::abs (p.second));
                    std::sort (fs.begin (), fs.end());
                    const double med = fs[fs.size() / 2];
                    frac = (med > 1e-9) ? radius / med : 0.04;
                }
                std::vector<double> timeRadii;   // issue #201: the round brush
                if (!readNumberArray (sp, "tr", timeRadii) || timeRadii.size() != pts.size())
                    timeRadii.clear();
                // PR #203: a fixed half-height in Hz, when the stroke has one.
                const juce::var hv = sp.getWithDefault ("hz", juce::var());
                const double hz = (hv.isDouble () || hv.isInt () || hv.isInt64 ()) ? static_cast<double> (hv) : 0.0;
                sel.data.addStroke (std::move (pts), std::max (1e-6, frac), subtract, false,
                                    std::move (timeRadii), hz);
            }
            else
                return false;   // unknown shape kind
        }
        out.push_back (std::move (sel));
    }
    return true;
}

static bool readMarkerObjects (const juce::var& v, std::vector<Marker>& out)
{
    const auto* arr = v.isArray () ? v.getArray() : nullptr;
    if (arr == nullptr) return false;
    for (int i = 0; i < arr->size(); ++i)
    {
        const auto* o = (*arr)[i].getDynamicObject();
        if (o == nullptr) continue;
        const auto& p = o->getProperties();
        Marker m;
        m.id      = static_cast<int> (p.getWithDefault ("id", 0));
        m.name    = p.getWithDefault ("name", "").toString();
        m.comment = p.getWithDefault ("comment", "").toString();
        m.start   = static_cast<double> (p.getWithDefault ("start", 0.0));
        m.end     = static_cast<double> (p.getWithDefault ("end", -1.0));
        m.colour  = juce::Colour (static_cast<int> (p.getWithDefault ("colour", 0)));
        out.push_back (std::move (m));
    }
    return true;
}

std::string serialiseBundle (const MetaBundle& b, bool includeTranscription, const juce::NamedValueSet* header)
{
    auto root = new juce::DynamicObject();
    if (header != nullptr)
        for (const auto& h : *header)
            root->setProperty (h.name, h.value);
    root->setProperty ("app", "SpectroCraft");
    root->setProperty ("version", 1);

    {
        juce::Array<juce::var> arr;
        appendMarkerObjects (b.markers, arr);
        root->setProperty ("markers", arr);
    }
    {
        juce::Array<juce::var> arr;
        appendSelectionObjects (b.selections, arr);
        root->setProperty ("selections", arr);
    }
    if (!b.selectionGroups.empty())
        root->setProperty ("selectionGroups", b.selectionGroups.toVar());
    if (!b.drawingGroups.empty())
        root->setProperty ("drawingGroups", b.drawingGroups.toVar());
    if (!b.drawings.empty())
    {
        juce::Array<juce::var> arr;
        for (const auto& d : b.drawings)
        {
            auto o = new juce::DynamicObject();
            o->setProperty ("kind", static_cast<int> (d.kind));
            if (!d.text.isEmpty())    o->setProperty ("text", d.text);
            if (!d.comment.isEmpty()) o->setProperty ("comment", d.comment);
            o->setProperty ("colour", d.colourARGB);
            if (d.hidden)          o->setProperty ("hidden", 1);
            if (d.group != 0)      o->setProperty ("group", d.group);
            o->setProperty ("width", d.widthPx);
            o->setProperty ("textSize", d.textSize);
            o->setProperty ("t0", d.t0);
            o->setProperty ("f0", d.f0);
            o->setProperty ("t1", d.t1);
            o->setProperty ("f1", d.f1);
            if (!d.points.empty())
            {
                juce::Array<juce::var> pts;
                for (const auto& p : d.points)
                {
                    auto po = new juce::DynamicObject();
                    po->setProperty ("t", p.first);
                    po->setProperty ("f", p.second);
                    pts.add (po);
                }
                o->setProperty ("points", pts);
            }
            arr.add (o);
        }
        root->setProperty ("drawings", arr);
    }
    if (!b.tables.empty())
        root->setProperty ("tables", sc::tables::serialiseTables (b.tables, b.tablesMode));

    if (!b.videoTracks.empty())
    {
        juce::Array<juce::var> arr;
        for (const auto& t : b.videoTracks)
        {
            auto o = new juce::DynamicObject();
            o->setProperty ("file", t.file != juce::File() ? t.file.getFullPathName() : t.relPath);
            if (t.relPath.isNotEmpty())   o->setProperty ("relFile", t.relPath);
            if (t.offsetSecs != 0.0)      o->setProperty ("offset", t.offsetSecs);
            if (!t.hasDefaultAdjustments())
            {
                o->setProperty ("zoom", t.zoom);
                o->setProperty ("panX", t.panX);
                o->setProperty ("panY", t.panY);
                o->setProperty ("rotation", t.rotation);
                o->setProperty ("contrast", t.contrast);
                o->setProperty ("brightness", t.brightness);
            }
            if (t.solo)                   o->setProperty ("solo", 1);
            arr.add (o);
        }
        root->setProperty ("videoTracks", arr);
    }

    if (!b.axes.empty())
        root->setProperty ("axes", sc::axes::toJson (b.axes));

    if (b.session.isObject())
        root->setProperty ("session", b.session);

    if (b.soundModel.isObject())
        root->setProperty ("soundModel", b.soundModel);
    if (b.musicSheet.isObject())
        root->setProperty ("musicSheet", b.musicSheet);
    if (b.issues.isObject() && b.issues.getProperty ("items", {}).size() > 0)
        root->setProperty ("issues", b.issues);   // issue #258
    if (b.sections.isObject() && b.sections.getProperty ("items", {}).size() > 0)
        root->setProperty ("collapsibleSections", b.sections);   // issue #283
    if (b.reports.isObject() && b.reports.getProperty ("items", {}).size() > 0)
        root->setProperty ("reports", b.reports);   // issue #311
    if (b.storedPlots.isArray() && b.storedPlots.size() > 0)
        root->setProperty ("storedPlots", b.storedPlots);
    if (b.soundMapPoint.isObject())
        root->setProperty ("soundMapPoint", b.soundMapPoint);
    if (b.micCompensation.isObject())
        root->setProperty ("micCompensation", b.micCompensation);

    // A default unit (issue #325) is not the file's: written as no unit.
    const ScaleCalibration own = b.scale.source == ScaleCalibration::Source::Default ? ScaleCalibration {} : b.scale;
    auto scale = new juce::DynamicObject();
    scale->setProperty ("unit", static_cast<int> (own.unit));
    scale->setProperty ("fullScaleValue", own.fullScaleValue);
    if (!own.channelFullScale.empty())
    {
        juce::Array<juce::var> arr;
        for (const double v : own.channelFullScale)
            arr.add (juce::var (v));
        scale->setProperty ("channelFullScale", arr);
    }
    if (own.isChosenNone())
        scale->setProperty ("noUnit", 1);   // chosen: no default unit either
    root->setProperty ("scale", scale);

    auto appendAltRefs = [] (const std::vector<AltScaleRefData>& list,
                             juce::Array<juce::var>& arr)
    {
        for (const auto& r : list)
        {
            auto o = new juce::DynamicObject();
            o->setProperty ("name", r.name);
            o->setProperty ("enabled", static_cast<int> (r.enabled));
            o->setProperty ("refMain", r.refMain);
            o->setProperty ("altValue", r.altValue);
            arr.add (o);
        }
    };

    auto altRef = new juce::DynamicObject();
    altRef->setProperty ("freqScaleMode", b.altRef.freqScaleMode);
    altRef->setProperty ("freqFactor", b.altRef.freqFactor);
    juce::Array<juce::var> timeRefs, freqRefs;
    appendAltRefs (b.altRef.altTimeRefs, timeRefs);
    appendAltRefs (b.altRef.altFreqRefs, freqRefs);
    altRef->setProperty ("altTimeRefs", timeRefs);
    altRef->setProperty ("altFreqRefs", freqRefs);
    root->setProperty ("altRef", altRef);

    auto fa = new juce::DynamicObject();
    fa->setProperty ("axisMode", b.freqAnalysis.axisMode);
    fa->setProperty ("fftSize", b.freqAnalysis.fftSize);
    fa->setProperty ("thirdOctOrder", b.freqAnalysis.thirdOctOrder);
    fa->setProperty ("refTime", b.freqAnalysis.refTime);
    fa->setProperty ("smooth", b.freqAnalysis.smooth);
    fa->setProperty ("track", b.freqAnalysis.track);
    root->setProperty ("freqAnalysis", fa);

    if (includeTranscription)
    {
        auto tr = new juce::DynamicObject();
        tr->setProperty ("version", b.transcription.version);
        juce::Array<juce::var> segs;
        for (const auto& s : b.transcription.segments)
        {
            auto so = new juce::DynamicObject();
            so->setProperty ("start", s.startSec);
            so->setProperty ("end", s.endSec);
            // String(const char*) is ASCII-only in this JUCE build; the text
            // is UTF-8, so decode it explicitly.
            so->setProperty ("text",
                s.text.empty () ? juce::String ()
                                : juce::String::fromUTF8 (s.text.c_str (), (int) s.text.size ()));
            segs.add (so);
        }
        tr->setProperty ("segments", segs);
        root->setProperty ("transcription", tr);
    }

    // Compact for the SCMD chunk payload; readable layout for .meta.json.
    // Force ASCII encoding: this JUCE build's JSON UTF-8 mode writes raw
    // multi-byte sequences into the MemoryOutputStream, whose toString()
    // re-reads them as Latin-1 and double-encodes any non-ASCII text.
    juce::MemoryOutputStream mo;
    juce::JSON::writeToStream (mo, juce::var (root),
        juce::JSON::FormatOptions {}
            .withSpacing (!includeTranscription ? juce::JSON::Spacing::singleLine
                                                : juce::JSON::Spacing::multiLine)
            .withMaxDecimalPlaces (9)
            .withEncoding (juce::JSON::Encoding::ascii));
    return mo.toString().toStdString();
}

bool parseBundle (const juce::String& json, MetaBundle& out, std::string* errOut)
{
    const auto v = juce::JSON::parse (json);
    if (!v.isObject())
    {
        if (errOut != nullptr) *errOut = "Not a valid JSON object.";
        return false;
    }

    const auto* root = v.getDynamicObject();
    if (root == nullptr)
    {
        if (errOut != nullptr) *errOut = "Unexpected JSON structure.";
        return false;
    }
    const auto& p = root->getProperties();

    // Each category is optional: absent keys leave the caller's values intact.
    out.haveMarkers = p.contains ("markers");
    if (out.haveMarkers)
    {
        std::vector<Marker> m;
        if (!readMarkerObjects (p.getWithDefault ("markers", juce::var()), m))
            return false;
        out.markers = std::move (m);
    }

    out.haveSelections = p.contains ("selections");
    if (out.haveSelections)
    {
        std::vector<SavedSpectralSelection> sels;
        if (!readSelectionObjects (p.getWithDefault ("selections", juce::var()), sels))
            return false;
        out.selections = std::move (sels);
    }
    if (p.contains ("selectionGroups"))
        out.selectionGroups = ItemGroupList::fromVar (p.getWithDefault ("selectionGroups", juce::var()));
    if (p.contains ("drawingGroups"))
        out.drawingGroups = ItemGroupList::fromVar (p.getWithDefault ("drawingGroups", juce::var()));

    out.haveDrawings = p.contains ("drawings");
    if (out.haveDrawings)
    {
        const juce::var dv = p.getWithDefault ("drawings", juce::var());
        if (dv.isArray())
        {
            std::vector<DrawingItem> list;
            for (const auto& item : *static_cast<const juce::Array<juce::var>*> (dv.getArray()))
            {
                const auto* o = item.getDynamicObject();
                if (o == nullptr) continue;
                const auto& op = o->getProperties();
                DrawingItem d;
                d.kind       = DrawingItem::kindFromInt (static_cast<int> (op.getWithDefault ("kind", 0)));
                d.text       = op.getWithDefault ("text", juce::var()).toString();
                d.comment    = op.getWithDefault ("comment", juce::var()).toString();
                // 0xFF00FF00 doesn't fit in a signed int: var has no unsigned ctor.
                d.colourARGB = static_cast<int> (op.getWithDefault ("colour",
                                                                   juce::var(static_cast<int> (0xFF00FF00))));
                d.hidden     = static_cast<int> (op.getWithDefault ("hidden", 0)) != 0;
                d.group      = std::max (0, static_cast<int> (op.getWithDefault ("group", 0)));
                d.widthPx    = std::max (0.5f, static_cast<float> (op.getWithDefault ("width", 2.0)));
                d.textSize   = std::clamp (static_cast<float> (op.getWithDefault ("textSize", 14.0)),
                                          6.0f, 72.0f);
                d.t0 = static_cast<double> (op.getWithDefault ("t0", 0.0));
                d.f0 = static_cast<double> (op.getWithDefault ("f0", 0.0));
                d.t1 = static_cast<double> (op.getWithDefault ("t1", 0.0));
                d.f1 = static_cast<double> (op.getWithDefault ("f1", 0.0));
                if (const juce::var pv = op.getWithDefault ("points", juce::var());
                    pv.isArray())
                {
                    for (const auto& pt : *static_cast<const juce::Array<juce::var>*> (pv.getArray()))
                    {
                        const auto* po = pt.getDynamicObject();
                        if (po == nullptr) continue;
                        const auto& pp = po->getProperties();
                        d.points.emplace_back (static_cast<double> (pp.getWithDefault ("t", 0.0)),
                                               static_cast<double> (pp.getWithDefault ("f", 0.0)));
                    }
                }
                d.normaliseBounds ();
                list.push_back (d);
            }
            out.drawings = std::move (list);
        }
    }

    out.haveTables = p.contains ("tables");
    if (out.haveTables)
    {
        const juce::var tv = p.getWithDefault ("tables", juce::var());
        if (!sc::tables::parseTables (tv, out.tables, &out.tablesMode))
            return false;
    }

    out.haveVideoTracks = p.contains ("videoTracks");
    if (out.haveVideoTracks)
    {
        const juce::var vv = p.getWithDefault ("videoTracks", juce::var());
        if (vv.isArray())
        {
            std::vector<VideoTrackData> list;
            for (const auto& item : *static_cast<const juce::Array<juce::var>*> (vv.getArray()))
            {
                const auto* o = item.getDynamicObject();
                if (o == nullptr) continue;
                const auto& op = o->getProperties();
                VideoTrackData t;
                // "file" is absolute when written by the desktop; a relative one
                // (or "relFile") is resolved against the audio file's folder by
                // resolveVideoTracks() - juce::File needs an absolute path.
                const juce::String path = op.getWithDefault ("file", juce::var()).toString();
                t.relPath     = op.getWithDefault ("relFile", juce::var()).toString();
                if (juce::File::isAbsolutePath (path))
                    t.file = juce::File (path);
                else if (t.relPath.isEmpty())
                    t.relPath = path.replaceCharacter ('\\', '/');
                t.offsetSecs  = static_cast<double> (op.getWithDefault ("offset", 0.0));
                t.zoom        = std::max (1.0f, static_cast<float> (op.getWithDefault ("zoom", 1.0)));
                t.panX        = static_cast<float> (op.getWithDefault ("panX", 0.0));
                t.panY        = static_cast<float> (op.getWithDefault ("panY", 0.0));
                t.rotation    = (((static_cast<int> (op.getWithDefault ("rotation", 0)) / 90) * 90) % 360 + 360) % 360;
                t.contrast    = std::max (1e-3, static_cast<double> (op.getWithDefault ("contrast", 1.0)));
                t.brightness  = std::clamp (static_cast<double> (op.getWithDefault ("brightness", 0.0)), -1.0, 1.0);
                t.solo        = static_cast<int> (op.getWithDefault ("solo", 0)) != 0;
                if (t.file != juce::File() || t.relPath.isNotEmpty())
                    list.push_back (std::move (t));
            }
            out.videoTracks = std::move (list);
        }
    }

    out.haveSession = p.contains ("session");
    if (out.haveSession)
        out.session = p.getWithDefault ("session", juce::var());

    out.haveSoundModel = p.contains ("soundModel");
    if (out.haveSoundModel)
        out.soundModel = p.getWithDefault ("soundModel", juce::var());

    out.haveMusicSheet = p.contains ("musicSheet");
    if (out.haveMusicSheet)
        out.musicSheet = p.getWithDefault ("musicSheet", juce::var());

    out.haveIssues = p.contains ("issues");   // issue #258
    if (out.haveIssues)
        out.issues = p.getWithDefault ("issues", juce::var());

    out.haveSections = p.contains ("collapsibleSections");   // issue #283
    if (out.haveSections)
        out.sections = p.getWithDefault ("collapsibleSections", juce::var());

    out.haveReports = p.contains ("reports");   // issue #311
    if (out.haveReports)
        out.reports = p.getWithDefault ("reports", juce::var());

    out.haveStoredPlots = p.contains ("storedPlots");
    if (out.haveStoredPlots)
        out.storedPlots = p.getWithDefault ("storedPlots", juce::var());

    out.haveSoundMapPoint = p.contains ("soundMapPoint");
    if (out.haveSoundMapPoint)
        out.soundMapPoint = p.getWithDefault ("soundMapPoint", juce::var());

    out.haveMicCompensation = p.contains ("micCompensation");
    if (out.haveMicCompensation)
        out.micCompensation = p.getWithDefault ("micCompensation", juce::var());

    out.haveScale = p.contains ("scale");
    if (const auto* scaleObj = p.getWithDefault ("scale", juce::var()).getDynamicObject())
    {
        const auto& sp = scaleObj->getProperties();
        ScaleCalibration sc;
        sc.unit = static_cast<ScaleCalibration::Unit> (static_cast<int> (sp.getWithDefault ("unit", 0)));
        sc.fullScaleValue = std::max (1e-30, static_cast<double> (sp.getWithDefault ("fullScaleValue", 1.0)));
        if (sp.contains ("channelFullScale"))
        {
            const juce::var v = sp.getWithDefault ("channelFullScale", juce::var());
            if (v.isArray())
                for (const auto& item : *static_cast<const juce::Array<juce::var>*> (v.getArray()))
                    sc.channelFullScale.push_back (std::max (1e-30, static_cast<double> (item)));
        }
        if (static_cast<int> (sp.getWithDefault ("noUnit", 0)) != 0 && ! sc.isCalibrated())
            sc.source = ScaleCalibration::Source::User;   // issue #325
        out.scale = sc;
    }

    auto readAltRefs = [] (const juce::NamedValueSet& ap, const char* key,
                           std::vector<AltScaleRefData>& list)
    {
        if (!ap.contains (key)) return false;
        const juce::var v = ap.getWithDefault (key, juce::var());
        if (!v.isArray()) return true;   // present but malformed: keep empty
        for (const auto& item : *static_cast<const juce::Array<juce::var>*> (v.getArray()))
        {
            const auto* o = item.getDynamicObject();
            if (o == nullptr) continue;
            AltScaleRefData r;
            const auto& op = o->getProperties();
            // NOTE: this vendored build has no String(var) constructor.
            r.name     = op.getWithDefault ("name", juce::var()).toString();
            r.enabled  = static_cast<int> (op.getWithDefault ("enabled", 1)) != 0;
            r.refMain  = static_cast<double> (op.getWithDefault ("refMain", 0.0));
            r.altValue = static_cast<double> (op.getWithDefault ("altValue", 0.0));
            if (!r.name.isEmpty()) list.push_back (r);
        }
        return true;
    };

    out.haveAltRef = p.contains ("altRef");
    if (const auto* altObj = p.getWithDefault ("altRef", juce::var()).getDynamicObject())
    {
        const auto& ap = altObj->getProperties();
        AltRefState ar;
        ar.freqScaleMode  = std::clamp (static_cast<int> (ap.getWithDefault ("freqScaleMode", 0)), 0, 1);
        ar.freqFactor     = std::max (1e-30, static_cast<double> (ap.getWithDefault ("freqFactor", 1.0)));

        // New array form; fall back to the legacy single-reference keys so old
        // bundles keep working (they become one "Alt 1" entry each).
        if (!readAltRefs (ap, "altTimeRefs", ar.altTimeRefs)
            || !ap.contains ("altTimeRefs"))
        {
            const bool on = static_cast<int> (ap.getWithDefault ("altTimeOn", 0)) != 0;
            if (on)
            {
                AltScaleRefData r;
                r.name     = "Alt 1";
                r.enabled  = true;
                r.refMain  = static_cast<double> (ap.getWithDefault ("altTimeRefSecs", 0.0));
                r.altValue = static_cast<double> (ap.getWithDefault ("altTimeValue", 0.0));
                ar.altTimeRefs.push_back (r);
            }
        }
        if (!readAltRefs (ap, "altFreqRefs", ar.altFreqRefs)
            || !ap.contains ("altFreqRefs"))
        {
            const bool on = static_cast<int> (ap.getWithDefault ("altFreqOn", 0)) != 0;
            if (on)
            {
                AltScaleRefData r;
                r.name     = "Alt 1";
                r.enabled  = true;
                r.refMain  = static_cast<double> (ap.getWithDefault ("altFreqRefHz", 0.0));
                r.altValue = static_cast<double> (ap.getWithDefault ("altFreqValue", 0.0));
                ar.altFreqRefs.push_back (r);
            }
        }

        out.altRef = ar;
    }

    // Axis entries of the Scale form. When the document has none, the caller
    // rebuilds them from the legacy calibration / alternative references above
    // (Application::axesOf), so files written by older versions are unchanged.
    out.haveAxes = p.contains ("axes");
    {
        std::vector<sc::axes::Entry> ax;
        bool had = false;
        if (sc::axes::fromJson (p.getWithDefault ("axes", juce::var()), ax, had) && had)
            out.axes = std::move (ax);
    }

    out.haveFreqAnalysis = p.contains ("freqAnalysis");
    if (const auto* faObj = p.getWithDefault ("freqAnalysis", juce::var()).getDynamicObject())
    {
        const auto& fp = faObj->getProperties();
        FreqAnalysisState fa;
        fa.axisMode = std::clamp (static_cast<int> (fp.getWithDefault ("axisMode", 0)), 0, 5);
        fa.fftSize  = std::clamp (static_cast<int> (fp.getWithDefault ("fftSize", 2048)), 1024, 65536);
        {
            // Normalise to one of the supported octave orders.
            static const int kOrders[9] = { 1, 2, 3, 4, 5, 10, 20, 30, 40 };
            const int ord = static_cast<int> (fp.getWithDefault ("thirdOctOrder", 40));
            fa.thirdOctOrder = 40;
            for (int i = 0; i < 9; ++i)
                if (kOrders[i] == ord) { fa.thirdOctOrder = ord; break; }
        }
        fa.refTime  = std::clamp (static_cast<int> (fp.getWithDefault ("refTime", 0)), 0, 1);
        const int sm = static_cast<int> (fp.getWithDefault ("smooth", 0));
        fa.smooth   = (sm == 3 || sm == 5 || sm == 7 || sm == 9 || sm == 11)
                      ? sm : ((sm >= 1 && sm <= 4) ? 3 : 0);
        fa.track    = std::clamp (static_cast<int> (fp.getWithDefault ("track", 0)), 0, 2);
        out.freqAnalysis = fa;
    }

    out.haveTranscription = p.contains ("transcription");
    if (const auto* trObj = p.getWithDefault ("transcription", juce::var()).getDynamicObject())
    {
        const auto& tp = trObj->getProperties();
        ScttData td;
        td.version = std::max (1, static_cast<int> (tp.getWithDefault ("version", 1)));
        const juce::var segsVar = tp.getWithDefault ("segments", juce::var());
        if (const auto* segs = segsVar.isArray () ? segsVar.getArray() : nullptr)
            for (int i = 0; i < segs->size(); ++i)
            {
                const auto* so = (*segs)[i].getDynamicObject();
                if (so == nullptr) continue;
                const auto& sp = so->getProperties();
                ScttSegment s;
                s.startSec = static_cast<double> (sp.getWithDefault ("start", 0.0));
                s.endSec   = static_cast<double> (sp.getWithDefault ("end", 0.0));
                s.text     = sp.getWithDefault ("text", "").toString().toRawUTF8();
                td.segments.push_back (std::move (s));
            }
        out.transcription = std::move (td);
    }

    return true;
}

// ---------------------------------------------------------------------------
// File-level metadata migration (used by the CLI --meta-mode option).
// ---------------------------------------------------------------------------

bool migrateFileMetadata (const juce::File& wav, MetaSaveTarget target,
                          std::string* errOut)
{
    auto fail = [errOut] (const char* msg) -> bool
    {
        if (errOut != nullptr) *errOut = msg;
        return false;
    };

    if (target == MetaSaveTarget::Auto)
        return true;   // keep whatever the file currently uses
    if (!wav.existsAsFile ())
        return fail ("file not found");
    if (target == MetaSaveTarget::Embedded
        && !canEmbedMetadata (wav))
        return fail ("only WAV, FLAC and WavPack files can carry embedded metadata");

    // ---- Gather every category from its current home ----------------------
    // Same priority as FileDoc::load: unified .meta.json > legacy sidecars >
    // embedded RIFF chunks. The unified sidecar and the SCMD chunk are parsed
    // separately: parsing both into one bundle would let SCMD override the
    // unified copy.
    const bool embeds = canEmbedMetadata (wav);
    const juce::File unified = fileMetaSidecarPath (wav);
    MetaBundle unifiedB, scmdB;
    if (unified.existsAsFile ())
        parseBundle (unified.loadFileAsString (), unifiedB);   // corrupt = partial merge

    std::string scmdJson;
    if (embeds && readRiffChunkPayload (wav, "SCMD", scmdJson))
        parseBundle (scmdJson, scmdB);

    // Categories with no legacy sidecar: unified > SCMD.
    MetaBundle b;
    b.drawings     = unifiedB.haveDrawings     ? unifiedB.drawings     : scmdB.drawings;
    b.drawingGroups = unifiedB.haveDrawings    ? unifiedB.drawingGroups : scmdB.drawingGroups;
    b.scale        = unifiedB.haveScale        ? unifiedB.scale        : scmdB.scale;
    b.altRef       = unifiedB.haveAltRef       ? unifiedB.altRef       : scmdB.altRef;
    b.freqAnalysis = unifiedB.haveFreqAnalysis ? unifiedB.freqAnalysis : scmdB.freqAnalysis;
    b.tables       = unifiedB.haveTables       ? unifiedB.tables       : scmdB.tables;
    b.tablesMode   = unifiedB.haveTables       ? unifiedB.tablesMode   : scmdB.tablesMode;
    b.soundModel   = unifiedB.haveSoundModel   ? unifiedB.soundModel   : scmdB.soundModel;
    b.musicSheet   = unifiedB.haveMusicSheet   ? unifiedB.musicSheet   : scmdB.musicSheet;
    b.issues       = unifiedB.haveIssues       ? unifiedB.issues       : scmdB.issues;   // issue #258
    b.sections     = unifiedB.haveSections     ? unifiedB.sections     : scmdB.sections;   // issue #283
    b.reports      = unifiedB.haveReports      ? unifiedB.reports      : scmdB.reports;    // issue #311
    b.storedPlots  = unifiedB.haveStoredPlots  ? unifiedB.storedPlots  : scmdB.storedPlots;
    b.soundMapPoint = unifiedB.haveSoundMapPoint ? unifiedB.soundMapPoint : scmdB.soundMapPoint;
    b.micCompensation = unifiedB.haveMicCompensation ? unifiedB.micCompensation : scmdB.micCompensation;

    // The cue/adtl payloads are sample-based: the file's rate is needed both to
    // READ them and to REBUILD them below.
    double rate = 0.0;
    int64_t frames = 0;
    if (embeds)
    {
        juce::AudioFormatManager fm;
        registerAudioFormats (fm);
        // Owned: the raw pointer used to leak the reader and its open file
        // stream on every metadata save (on Windows the open handle also
        // blocks a later rename/replace of the WAV).
        if (std::unique_ptr<juce::AudioFormatReader> reader { fm.createReaderFor (wav) })
        {
            rate   = reader->sampleRate;
            frames = reader->lengthInSamples;
        }
    }

    // The cue/adtl chunks rebuilt below are sample-based: without a readable
    // rate every marker would be written at sample 0.
    if (target == MetaSaveTarget::Embedded && !(rate > 0.0))
        return fail ("cannot read the audio format");

    const juce::File legacyM = juce::File (wav.getFullPathName() + ".markers.json");
    const juce::File legacyS = savedSelectionsSidecarPath (wav);

    // A legacy sidecar is deleted below only once its content is in the
    // bundle (or superseded by the unified sidecar, as FileDoc::load does).
    // One that exists but cannot be read stops the migration: it may be the
    // only copy of that data.
    auto unreadable = [] (const juce::File& f) { return f.existsAsFile () && f.getSize () > 0; };

    // Markers: unified > legacy .markers.json > SCMD > cue/adtl.
    if (unifiedB.haveMarkers)
        b.markers = unifiedB.markers;
    else
    {
        MarkerManager mm;
        // loadSidecar takes the AUDIO file and appends ".markers.json" itself.
        if (legacyM.existsAsFile () && mm.loadSidecar (wav))
            b.markers = mm.markers();
        else if (unreadable (legacyM))
            return fail ("the legacy .markers.json sidecar could not be read; file left unchanged");
        else if (scmdB.haveMarkers)
            b.markers = scmdB.markers;
        else if (embeds && mm.loadFromWavFile (wav, rate))
            b.markers = mm.markers();
    }

    // Selections: unified > legacy .selections.json > SCMD.
    if (unifiedB.haveSelections)
    {
        b.selections = unifiedB.selections;
        b.selectionGroups = unifiedB.selectionGroups;
    }
    else if (legacyS.existsAsFile ()
             && deserialiseSavedSelections (legacyS.loadFileAsString (), b.selections))
        ;   // filled
    else if (unreadable (legacyS))
        return fail ("the legacy .selections.json sidecar could not be read; file left unchanged");
    else if (scmdB.haveSelections)
    {
        b.selections = scmdB.selections;
        b.selectionGroups = scmdB.selectionGroups;
    }

    // Transcription: unified > SCTT chunk.
    if (unifiedB.haveTranscription)
        b.transcription = unifiedB.transcription;
    else if (embeds)
        readScttChunk (wav, b.transcription);

    // ---- Write the bundle in the requested mode ---------------------------

    auto mkEntry = [] (const char* id, bool adtlList,
                       std::string payload, bool present) -> RiffPatchEntry
    {
        RiffPatchEntry e;
        std::memcpy (e.fourcc, id, 4);
        e.adtlList = adtlList;
        e.payload  = std::move (payload);
        e.present  = present;
        return e;
    };

    if (target == MetaSaveTarget::Embedded)
    {
        const std::string cueP  = buildCueChunkPayload (b.markers, rate, frames);
        const std::string adtlP = buildAdtlListPayload (b.markers, rate, frames);
        const std::string scttP = b.transcription.empty () ? std::string()
                                                           : scttToJson (b.transcription);
        const std::string scmdP = b.hasContent () ? serialiseBundle (b, false)
                                                  : std::string();

        std::vector<RiffPatchEntry> entries;
        entries.push_back (mkEntry ("cue ", false, cueP,  !cueP.empty ()));
        entries.push_back (mkEntry ("LIST", true,  adtlP, !adtlP.empty ()));
        entries.push_back (mkEntry ("SCTT", false, scttP, !scttP.empty ()));
        entries.push_back (mkEntry ("SCMD", false, scmdP, !scmdP.empty ()));

        if (!patchRiffChunks (wav, entries, errOut))
            return false;

        // The sidecars no longer hold the authoritative copy.
        if (unified.existsAsFile())  unified.deleteFile();
        if (legacyM.existsAsFile())  legacyM.deleteFile();
        if (legacyS.existsAsFile())  legacyS.deleteFile();
    }
    else   // External
    {
        const juce::File sidecar = fileMetaSidecarPath (wav);
        if (!sidecar.replaceWithText (serialiseBundle (b, true)))
            return fail ("could not write the .meta.json sidecar");

        legacyM.deleteFile();   // consolidated into the unified sidecar
        legacyS.deleteFile();

        // Drop any stale embedded chunks so the sidecar is the only copy.
        if (embeds && wavHasMetadataChunks (wav))
        {
            std::vector<RiffPatchEntry> entries;
            entries.push_back (mkEntry ("cue ", false, {}, false));
            entries.push_back (mkEntry ("LIST", true,  {}, false));
            entries.push_back (mkEntry ("SCTT", false, {}, false));
            entries.push_back (mkEntry ("SCMD", false, {}, false));
            if (!patchRiffChunks (wav, entries, errOut))
                return false;
        }
    }

    return true;
}

} // namespace sc
