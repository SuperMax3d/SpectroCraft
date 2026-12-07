// SpectroCraft - File > Open Sound Map...: a phone's sound map in 3D; see include/SoundMapWindow.h
#include "SoundMapWindow.h"
#include "FileDialogs.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

using namespace scm::smap;

namespace
{
const juce::Colour kBg (45, 45, 48), kInk (225, 225, 230), kDim (150, 150, 158), kPanel (35, 35, 38), kLine (72, 72, 78);
const juce::Colour kViewBg (24, 24, 27), kGrid (95, 95, 105), kWarn (255, 179, 0), kSelected (255, 255, 255), kTag (255, 179, 0);
constexpr double kSoundSpeed = 343.0;   // m/s, for a reflection's extra path

bool isSoundMapJson (const juce::String& text)
{
    juce::var v;
    return juce::JSON::parse (text, v).wasOk() && v["format"].toString() == "spectrocraft-sound-map";
}

/** The entry of the map's project.json: at the ZIP's top or in one folder (as the phone writes it). -1: none. */
int projectEntry (const juce::ZipFile& z)
{
    for (int i = 0; i < z.getNumEntries(); ++i)
    {
        const auto name = z.getEntry (i)->filename.replaceCharacter ('\\', '/');
        if (name.startsWith ("__MACOSX/")) continue;   // the Finder's resource forks
        if (name == "project.json") return i;
        if (name.endsWith ("/project.json") && ! name.dropLastCharacters (13).containsChar ('/') && name.length() > 13)
            return i;
    }
    return -1;
}

juce::String entryText (juce::ZipFile& z, int index)
{
    std::unique_ptr<juce::InputStream> in (z.createStreamForEntry (index));
    return in != nullptr ? in->readEntireStreamAsString() : juce::String();
}

/** The map in `dir`: it, or one folder in it, holds a sound map's project.json. */
juce::File findMapIn (const juce::File& dir)
{
    if (! dir.isDirectory()) return {};
    if (isSoundMapJson (dir.getChildFile ("project.json").loadFileAsString())) return dir;
    for (const auto& sub : dir.findChildFiles (juce::File::findDirectories, false))
        if (sub.getFileName() != "__MACOSX" && isSoundMapJson (sub.getChildFile ("project.json").loadFileAsString()))
            return sub;
    return {};
}

juce::String hzText (double hz)
{
    if (hz >= 1000.0) return bandLabel (hz).dropLastCharacters (1) + " kHz";
    return bandLabel (hz) + " Hz";
}

juce::String bandText (sc::soundmap::Quantity q, double band)
{
    using Q = sc::soundmap::Quantity;
    if (q == Q::Reflection) return "whole response";
    if (q == Q::Level) return band < 0.0 ? "LAeq" : band == 0.0 ? "LZeq" : hzText (band);
    return band <= 0.0 ? "whole response" : hzText (band) + " octave";
}

/** The list's value column: "T20 1 kHz (s)", "LAeq (dB-SPL)", "Reflection (dB)". */
juce::String columnTitle (sc::soundmap::Quantity q, double band, const juce::String& unit)
{
    using Q = sc::soundmap::Quantity;
    juce::String t = q == Q::Reflection ? juce::String ("Reflection") : q == Q::Level ? juce::String() : sc::soundmap::quantityName (q) + " ";
    if (q == Q::Level) t << (band < 0.0 ? "LAeq" : band == 0.0 ? "LZeq" : hzText (band));
    else if (q != Q::Reflection) t << (band <= 0.0 ? "all" : hzText (band));
    return t + " (" + unit + ")";
}

juce::String kindName (PointKind k)
{
    switch (k)
    {
        case PointKind::Background: return "Background";
        case PointKind::Reference:  return "Reference";
        case PointKind::Reverb:     return "Reverberation";
        case PointKind::Point:      break;
    }
    return "Map point";
}

int kindIndex (PointKind k) noexcept { return juce::jlimit (0, 3, (int) k); }
} // namespace

//==============================================================================
namespace sc::soundmap
{
bool isSoundMapZip (const juce::File& zip)
{
    if (! zip.existsAsFile() || ! zip.hasFileExtension ("zip")) return false;
    juce::ZipFile z (zip);
    const int e = projectEntry (z);
    return e >= 0 && isSoundMapJson (entryText (z, e));
}

juce::File unpackFolderFor (const juce::File& zip)
{
    auto dir = zip.getParentDirectory();
    if (! dir.hasWriteAccess())
        dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("SpectroCraft").getChildFile ("Sound Maps");
    juce::String project;
    {
        juce::ZipFile z (zip);
        const int e = projectEntry (z);
        if (e >= 0) project = entryText (z, e);
    }
    const auto base = juce::File::createLegalFileName (zip.getFileNameWithoutExtension());
    for (int i = 1;; ++i)
    {
        const auto f = dir.getChildFile (i == 1 ? base : base + " (" + juce::String (i) + ")");
        if (! f.exists()) return f;
        const auto map = findMapIn (f);
        if (map != juce::File() && project.isNotEmpty() && map.getChildFile ("project.json").loadFileAsString() == project)
            return f;   // unpacked from this ZIP before: used again
    }
}

juce::File unpackZip (const juce::File& zip, juce::String& error, const std::function<bool (double)>& progress)
{
    juce::ZipFile z (zip);
    const int e = projectEntry (z);
    if (e < 0 || ! isSoundMapJson (entryText (z, e)))
    {
        error = zip.getFileName() + " holds no sound map (no project.json from the app's Export map).";
        return {};
    }
    const auto dest = unpackFolderFor (zip);
    if (! dest.createDirectory())
    {
        error = "Cannot create " + dest.getFullPathName() + ".";
        return {};
    }
    const int n = z.getNumEntries();
    for (int i = 0; i < n; ++i)
    {
        if (progress && ! progress ((double) i / (double) juce::jmax (1, n)))
        {
            error = "Stopped.";
            return {};
        }
        if (z.getEntry (i)->filename.replaceCharacter ('\\', '/').startsWith ("__MACOSX/")) continue;
        // a file already there (unpacked before, maybe edited since) is kept as it is
        const auto r = z.uncompressEntry (i, dest, juce::ZipFile::OverwriteFiles::no, juce::ZipFile::FollowSymlinks::no);
        if (r.failed())
        {
            error = "Cannot unpack " + zip.getFileName() + ": " + r.getErrorMessage();
            return {};
        }
    }
    if (progress) progress (1.0);
    const auto map = findMapIn (dest);
    if (map == juce::File()) error = "No project.json after unpacking " + zip.getFileName() + ".";
    return map;
}

juce::File mapFolderFor (const juce::File& f, juce::String& error, const std::function<bool (double)>& progress)
{
    if (f.isDirectory())
    {
        const auto map = findMapIn (f);
        if (map == juce::File()) error = f.getFileName() + " holds no sound map (no project.json).";
        return map;
    }
    if (! f.existsAsFile())
    {
        error = f.getFileName() + " is not there.";
        return {};
    }
    if (f.getFileName().equalsIgnoreCase ("project.json"))
    {
        if (isSoundMapJson (f.loadFileAsString())) return f.getParentDirectory();
        error = f.getFileName() + " is not a sound map's.";
        return {};
    }
    if (f.hasFileExtension ("zip")) return unpackZip (f, error, progress);
    error = "Open the ZIP the phone exports (Map, Menu > Export map), a map's folder or its project.json.";
    return {};
}

juce::File takeFile (const SoundMapProject& project, const MapPoint& p)
{
    if (p.wav.isEmpty()) return {};
    if (! juce::File::isAbsolutePath (p.wav))
        if (const auto f = project.file (p.wav); f.existsAsFile()) return f;
    // a path from the phone: the ZIP puts a take kept outside the map in points/
    const auto name = p.wav.replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false);
    if (const auto f = project.folder.getChildFile ("points").getChildFile (name); name.isNotEmpty() && f.existsAsFile())
        return f;
    return {};
}

juce::String quantityName (Quantity q)
{
    switch (q)
    {
        case Quantity::T20:        return "T20";
        case Quantity::Edt:        return "EDT";
        case Quantity::C50:        return "C50";
        case Quantity::Reflection: return "Strongest reflection";
        case Quantity::Level:      break;
    }
    return "Level";
}

std::optional<std::pair<double, bool>> valueOf (const MapPoint& p, Quantity q, double band)
{
    if (p.pending) return std::nullopt;
    if (q == Quantity::Level)
    {
        if (p.kind == PointKind::Reverb) return std::nullopt;   // the sweep's level, not one of the map
        const double v = SoundMapProject::levelOf (p, band);
        if (v < -250.0) return std::nullopt;
        return std::make_pair (v, true);
    }
    const auto what = q == Quantity::Edt ? ReverbValue::Edt : q == Quantity::C50 ? ReverbValue::C50
                    : q == Quantity::Reflection ? ReverbValue::Reflection : ReverbValue::T20;
    return SoundMapProject::reverbValue (p, what, band);
}

Camera::Axes Camera::axes() const noexcept
{
    const double az = juce::degreesToRadians (azimuthDeg);
    const double el = juce::degreesToRadians (juce::jlimit (-90.0, 90.0, elevationDeg));
    const Vec3 toEye { std::cos (el) * std::cos (az), std::cos (el) * std::sin (az), std::sin (el) };
    Axes a;
    a.forward = -toEye;
    a.right = { -std::sin (az), std::cos (az), 0.0 };   // horizontal whatever the elevation: no flip at 90 degrees
    a.up = a.right.cross (a.forward);
    return a;
}

Vec3 Camera::eye() const noexcept
{
    return target - axes().forward * distance;
}

double Camera::pixelsPerMetre (double depth, float width, float height) const noexcept
{
    const double f = 0.5 * (double) juce::jmin (width, height) / std::tan (juce::degreesToRadians (0.5 * fovDeg));
    return f / juce::jmax (1.0e-3, perspective ? depth : distance);
}

std::optional<juce::Point<float>> Camera::project (const Vec3& p, float width, float height, double* depth) const noexcept
{
    const auto a = axes();
    const Vec3 v = p - eye();
    const double z = v.dot (a.forward);
    if (perspective && z < 0.05) return std::nullopt;
    const double s = pixelsPerMetre (z, width, height);
    if (depth != nullptr) *depth = z;
    return juce::Point<float> ((float) (0.5 * width + v.dot (a.right) * s), (float) (0.5 * height - v.dot (a.up) * s));
}
} // namespace sc::soundmap

//==============================================================================
SoundMap3DView::SoundMap3DView()
{
    setOpaque (true);
    setComponentID ("sound-map-3d");
    setWantsKeyboardFocus (false);
}

juce::Colour SoundMap3DView::colourFor (double t)
{
    static const juce::Colour stops[] = { juce::Colour (0xff440154), juce::Colour (0xff3b528b), juce::Colour (0xff21918c),
                                          juce::Colour (0xff5ec962), juce::Colour (0xfffde725) };
    t = juce::jlimit (0.0, 1.0, std::isnan (t) ? 0.0 : t) * 4.0;
    const int i = juce::jlimit (0, 3, (int) t);
    return stops[i].interpolatedWith (stops[i + 1], (float) (t - i));
}

void SoundMap3DView::setScene (Scene s, bool frame)
{
    scene_ = std::move (s);
    bool found = false;
    for (const auto& p : scene_.points) found = found || p.number == selected_;
    if (! found) selected_ = -1;
    if (frame) frameAll();
    repaint();
}

void SoundMap3DView::showPreset (Preset p)
{
    switch (p)
    {
        case Preset::Top:         camera_.azimuthDeg = -90.0; camera_.elevationDeg = 90.0; break;
        case Preset::Front:       camera_.azimuthDeg = -90.0; camera_.elevationDeg = 0.0;  break;
        case Preset::Side:        camera_.azimuthDeg = 0.0;   camera_.elevationDeg = 0.0;  break;
        case Preset::Perspective: camera_.azimuthDeg = -60.0; camera_.elevationDeg = 28.0; break;
    }
    frameAll();
}

void SoundMap3DView::frameAll()
{
    using sc::soundmap::Vec3;
    Vec3 lo { 1e9, 1e9, 1e9 }, hi { -1e9, -1e9, -1e9 };
    const auto grow = [&lo, &hi] (const Vec3& v)
    {
        lo = { juce::jmin (lo.x, v.x), juce::jmin (lo.y, v.y), juce::jmin (lo.z, v.z) };
        hi = { juce::jmax (hi.x, v.x), juce::jmax (hi.y, v.y), juce::jmax (hi.z, v.z) };
    };
    for (const auto& t : scene_.tags) grow (t.mapFromTag.t);
    for (const auto& p : scene_.points) grow (p.position);
    if (lo.x > hi.x)   // nothing: a few metres around the origin
    {
        lo = { -2.0, -2.0, scene_.floorZ };
        hi = { 2.0, 2.0, scene_.floorZ + 2.0 };
    }
    if (scene_.circleRadius > 0.0)
    {
        grow ({ -scene_.circleRadius, -scene_.circleRadius, scene_.floorZ });
        grow ({ scene_.circleRadius, scene_.circleRadius, scene_.floorZ });
    }
    grow ({ lo.x, lo.y, scene_.floorZ });
    camera_.target = (lo + hi) * 0.5;
    const double radius = juce::jmax (0.5, 0.5 * (hi - lo).norm() + scene_.tagSizeM);
    camera_.distance = radius / std::sin (juce::degreesToRadians (0.5 * camera_.fovDeg)) * 1.05;
    repaint();
}

void SoundMap3DView::setPerspective (bool on)
{
    camera_.perspective = on;
    repaint();
}

void SoundMap3DView::setShowLabels (bool on)
{
    labels_ = on;
    repaint();
}

void SoundMap3DView::setSelected (int n)
{
    selected_ = n;
    repaint();
}

float SoundMap3DView::pointRadius (double depth) const
{
    const double px = 0.06 * camera_.pixelsPerMetre (depth, (float) getWidth(), (float) getHeight());
    return (float) juce::jlimit (5.0, 14.0, px);
}

std::optional<juce::Point<float>> SoundMap3DView::screenPositionOf (int n) const
{
    for (const auto& p : scene_.points)
        if (p.number == n) return camera_.project (p.position, (float) getWidth(), (float) getHeight());
    return std::nullopt;
}

int SoundMap3DView::pointAt (juce::Point<float> at) const
{
    int best = -1;
    double bestDepth = std::numeric_limits<double>::max();
    for (const auto& p : scene_.points)
    {
        double depth = 0.0;
        const auto s = camera_.project (p.position, (float) getWidth(), (float) getHeight(), &depth);
        if (! s) continue;
        if (s->getDistanceFrom (at) <= pointRadius (depth) + 4.0f && depth < bestDepth)
        {
            bestDepth = depth;
            best = p.number;
        }
    }
    return best;
}

void SoundMap3DView::drawFloor (juce::Graphics& g)
{
    using sc::soundmap::Vec3;
    const float w = (float) getWidth(), h = (float) getHeight();
    const double z = scene_.floorZ;
    double extent = juce::jmax (1.0, scene_.circleRadius);
    for (const auto& t : scene_.tags) extent = juce::jmax (extent, std::abs (t.mapFromTag.t.x), std::abs (t.mapFromTag.t.y));
    for (const auto& p : scene_.points) extent = juce::jmax (extent, std::abs (p.position.x), std::abs (p.position.y));
    const double step = extent < 2.5 ? 0.5 : 1.0;
    extent = std::ceil ((extent + 0.5) / step) * step;
    const auto line = [&] (const Vec3& a, const Vec3& b, float thickness)
    {
        const auto pa = camera_.project (a, w, h), pb = camera_.project (b, w, h);
        if (pa && pb) g.drawLine ({ *pa, *pb }, thickness);
    };

    // the grid, in short pieces so that what is behind the eye drops out piece by piece
    g.setColour (kGrid.withAlpha (0.35f));
    const int n = (int) std::round (extent / step);
    for (int i = -n; i <= n; ++i)
        for (int j = -n; j < n; ++j)
        {
            const double u = i * step, v0 = j * step, v1 = (j + 1) * step;
            line ({ u, v0, z }, { u, v1, z }, 1.0f);
            line ({ v0, u, z }, { v1, u, z }, 1.0f);
        }
    // the tags' circle on the floor
    if (scene_.circleRadius > 0.0)
    {
        g.setColour (kDim.withAlpha (0.6f));
        constexpr int seg = 96;
        for (int i = 0; i < seg; ++i)
        {
            const double a0 = juce::MathConstants<double>::twoPi * i / seg, a1 = juce::MathConstants<double>::twoPi * (i + 1) / seg;
            line ({ scene_.circleRadius * std::cos (a0), scene_.circleRadius * std::sin (a0), z },
                  { scene_.circleRadius * std::cos (a1), scene_.circleRadius * std::sin (a1), z }, 1.2f);
        }
    }
    // the axes at the origin, 1 m long
    const std::pair<Vec3, juce::Colour> axes[] = { { { 1.0, 0.0, 0.0 }, juce::Colour (230, 80, 80) },
                                                   { { 0.0, 1.0, 0.0 }, juce::Colour (90, 200, 90) },
                                                   { { 0.0, 0.0, 1.0 }, juce::Colour (90, 140, 255) } };
    const char* names[] = { "x", "y", "z" };
    g.setFont (juce::FontOptions (12.0f));
    for (int i = 0; i < 3; ++i)
    {
        const Vec3 o { 0.0, 0.0, z }, end = o + axes[i].first;
        g.setColour (axes[i].second);
        line (o, end, 2.0f);
        if (const auto p = camera_.project (end, w, h))
            g.drawText (names[i], juce::Rectangle<float> (p->x + 3.0f, p->y - 14.0f, 12.0f, 14.0f), juce::Justification::centredLeft);
    }
    // each tag's and each point's drop to the floor, and its shadow there: where it stands
    for (const auto& t : scene_.tags)
    {
        g.setColour (kTag.withAlpha (0.3f));
        line (t.mapFromTag.t, { t.mapFromTag.t.x, t.mapFromTag.t.y, z }, 1.0f);
    }
    for (const auto& p : scene_.points)
    {
        const Vec3 foot { p.position.x, p.position.y, z };
        g.setColour (kDim.withAlpha (0.45f));
        if (std::abs (p.position.z - z) > 0.02) line (p.position, foot, 1.0f);
        if (const auto f = camera_.project (foot, w, h))
            g.fillEllipse (juce::Rectangle<float> (5.0f, 3.0f).withCentre (*f));
    }
}

void SoundMap3DView::drawLegend (juce::Graphics& g)
{
    auto area = getLocalBounds().toFloat().reduced (10.0f).removeFromRight (150.0f);
    g.setFont (juce::FontOptions (13.0f));
    g.setColour (kInk);
    bool any = false;
    for (const auto& p : scene_.points) any = any || p.value.has_value();
    g.drawFittedText (scene_.legendTitle, area.removeFromTop (34.0f).toNearestInt(), juce::Justification::topRight, 2);
    if (! any)
    {
        g.setColour (kDim);
        g.drawFittedText ("No value here for these takes.", area.removeFromTop (34.0f).toNearestInt(), juce::Justification::topRight, 2);
        return;
    }
    auto bar = area.removeFromTop (juce::jmin (220.0f, area.getHeight() * 0.5f)).removeFromRight (14.0f);
    for (int y = 0; y < (int) bar.getHeight(); ++y)
    {
        g.setColour (colourFor (1.0 - (double) y / juce::jmax (1.0, (double) bar.getHeight() - 1.0)));
        g.fillRect (bar.getX(), bar.getY() + (float) y, bar.getWidth(), 1.0f);
    }
    g.setColour (kInk);
    const auto label = [&] (double v, float y)
    {
        g.drawText (juce::String (v, scene_.valueDecimals) + " " + scene_.unit,
                    juce::Rectangle<float> (bar.getX() - 130.0f, y - 8.0f, 124.0f, 16.0f), juce::Justification::centredRight);
    };
    label (scene_.hi, bar.getY() + 6.0f);
    label (0.5 * (scene_.lo + scene_.hi), bar.getCentreY());
    label (scene_.lo, bar.getBottom() - 6.0f);
    g.setColour (kDim);
    g.setFont (juce::FontOptions (12.0f));
    g.drawFittedText ("Hollow: not reliable\nGrey: no value", area.withTrimmedTop (8.0f).removeFromTop (34.0f).toNearestInt(),
                      juce::Justification::topRight, 2);
}

void SoundMap3DView::paint (juce::Graphics& g)
{
    using sc::soundmap::Vec3;
    g.fillAll (kViewBg);
    const float w = (float) getWidth(), h = (float) getHeight();
    if (w < 10.0f || h < 10.0f) return;
    drawFloor (g);

    // the tags and the points, the farthest first
    struct Item { double depth; bool tag; size_t index; };
    std::vector<Item> items;
    const Vec3 eye = camera_.eye();
    const auto fwd = camera_.axes().forward;
    for (size_t i = 0; i < scene_.tags.size(); ++i)
        items.push_back ({ (scene_.tags[i].mapFromTag.t - eye).dot (fwd), true, i });
    for (size_t i = 0; i < scene_.points.size(); ++i)
        items.push_back ({ (scene_.points[i].position - eye).dot (fwd), false, i });
    std::sort (items.begin(), items.end(), [] (const Item& a, const Item& b) { return a.depth > b.depth; });

    const auto quad = [&] (const Pose& pose, double half) -> std::optional<juce::Path>
    {
        juce::Path path;
        const Vec3 corners[] = { { -half, -half, 0.0 }, { half, -half, 0.0 }, { half, half, 0.0 }, { -half, half, 0.0 } };
        for (int i = 0; i < 4; ++i)
        {
            const auto s = camera_.project (pose * corners[i], w, h);
            if (! s) return std::nullopt;
            if (i == 0) path.startNewSubPath (*s); else path.lineTo (*s);
        }
        path.closeSubPath();
        return path;
    };

    for (const auto& it : items)
    {
        if (it.tag)
        {
            const auto& t = scene_.tags[it.index];
            const double half = 0.5 * scene_.tagSizeM;
            // the printed face looks along the tag's z (x right, y up as printed)
            const bool facing = t.mapFromTag.R.col (2).dot (eye - t.mapFromTag.t) > 0.0;
            const auto board = quad (t.mapFromTag, half * 1.25);
            if (! board) continue;
            const auto bounds = board->getBounds();
            if (! facing)
            {
                g.setColour (juce::Colour (120, 120, 128));
                g.fillPath (*board);
                g.setColour (kLine);
                g.strokePath (*board, juce::PathStrokeType (1.0f));
            }
            else
            {
                g.setColour (juce::Colours::white);
                g.fillPath (*board);
                if (const auto black = quad (t.mapFromTag, half)) { g.setColour (juce::Colours::black); g.fillPath (*black); }
                if (const auto inner = quad (t.mapFromTag, half * 0.62)) { g.setColour (juce::Colours::white); g.fillPath (*inner); }
                if (bounds.getHeight() > 28.0f)   // close enough to read its number on it
                {
                    g.setColour (juce::Colours::black);
                    g.setFont (juce::FontOptions (juce::jmin (16.0f, bounds.getHeight() * 0.32f), juce::Font::bold));
                    g.drawText (juce::String (t.id), bounds, juce::Justification::centred);
                }
            }
            if (labels_)
            {
                g.setColour (kTag);
                g.setFont (juce::FontOptions (11.0f));
                g.drawText ("T" + juce::String (t.id), juce::Rectangle<float> (bounds.getCentreX() - 20.0f, bounds.getY() - 14.0f, 40.0f, 13.0f),
                            juce::Justification::centredBottom);
            }
            continue;
        }

        const auto& p = scene_.points[it.index];
        double depth = 0.0;
        const auto s = camera_.project (p.position, w, h, &depth);
        if (! s) continue;
        const float r = pointRadius (depth);
        const auto colour = p.value ? colourFor ((*p.value - scene_.lo) / juce::jmax (1e-9, scene_.hi - scene_.lo))
                                    : juce::Colour (110, 110, 118);
        juce::Path shape;
        const auto box = juce::Rectangle<float> (2.0f * r, 2.0f * r).withCentre (*s);
        switch (p.kind)
        {
            case PointKind::Background: shape.addRectangle (box.reduced (r * 0.12f)); break;
            case PointKind::Reference:
                shape.addQuadrilateral (s->x, s->y - r, s->x + r, s->y, s->x, s->y + r, s->x - r, s->y);
                break;
            case PointKind::Point:
            case PointKind::Reverb:     shape.addEllipse (box); break;
        }
        if (p.value && p.reliable)
        {
            g.setColour (colour);
            g.fillPath (shape);
            g.setColour (kViewBg.withAlpha (0.8f));
            g.strokePath (shape, juce::PathStrokeType (1.0f));
        }
        else
        {
            g.setColour (kViewBg);
            g.fillPath (shape);
            g.setColour (colour);
            g.strokePath (shape, juce::PathStrokeType (2.2f));
        }
        if (p.kind == PointKind::Reverb)   // a ring around the reverberation takes
        {
            g.setColour (kInk.withAlpha (0.7f));
            g.drawEllipse (box.expanded (2.5f), 1.0f);
        }
        if (p.number == selected_)
        {
            g.setColour (kSelected);
            g.drawEllipse (box.expanded (5.0f), 2.0f);
        }
        if (labels_ || p.number == selected_)
        {
            g.setColour (p.number == selected_ ? kSelected : kInk.withAlpha (0.85f));
            g.setFont (juce::FontOptions (12.0f));
            g.drawText ("P" + juce::String (p.number), juce::Rectangle<float> (s->x + r + 3.0f, s->y - 8.0f, 60.0f, 16.0f),
                        juce::Justification::centredLeft);
        }
    }

    drawLegend (g);
    g.setColour (kDim);
    g.setFont (juce::FontOptions (12.0f));
    g.drawText ("Drag: turn   Shift+drag or right drag: move   Wheel or pinch: zoom   Double-click: fit",
                getLocalBounds().reduced (10, 6).removeFromBottom (16), juce::Justification::bottomLeft);
}

void SoundMap3DView::mouseDown (const juce::MouseEvent&)
{
    dragStart_ = camera_;
    dragged_ = false;
}

void SoundMap3DView::mouseDrag (const juce::MouseEvent& e)
{
    const auto d = e.getOffsetFromDragStart().toDouble();
    if (! dragged_ && d.getDistanceFromOrigin() < 3.0) return;
    dragged_ = true;
    if (e.mods.isShiftDown() || e.mods.isRightButtonDown() || e.mods.isMiddleButtonDown())
    {
        const double ppm = dragStart_.pixelsPerMetre (dragStart_.distance, (float) getWidth(), (float) getHeight());
        const auto a = dragStart_.axes();
        camera_.target = dragStart_.target - a.right * (d.x / ppm) + a.up * (d.y / ppm);
    }
    else
    {
        camera_.azimuthDeg = dragStart_.azimuthDeg - 0.4 * d.x;
        camera_.elevationDeg = juce::jlimit (-90.0, 90.0, dragStart_.elevationDeg + 0.4 * d.y);
    }
    repaint();
}

void SoundMap3DView::mouseUp (const juce::MouseEvent& e)
{
    if (dragged_ || e.mods.isPopupMenu()) return;
    const int n = pointAt (e.position);
    setSelected (n);
    if (onPointPicked) onPointPicked (n);
}

void SoundMap3DView::mouseDoubleClick (const juce::MouseEvent&)
{
    frameAll();
}

void SoundMap3DView::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    camera_.distance = juce::jlimit (0.3, 500.0, camera_.distance * std::exp (-2.0 * (double) wheel.deltaY));
    repaint();
}

void SoundMap3DView::mouseMagnify (const juce::MouseEvent&, float scale)
{
    if (scale > 0.0f) camera_.distance = juce::jlimit (0.3, 500.0, camera_.distance / (double) scale);
    repaint();
}

//==============================================================================
SoundMapViewer::SoundMapViewer() : juce::Thread ("Sound map unpacking")
{
    using sc::soundmap::Quantity;
    setComponentID ("sound-map-viewer");
    for (auto q : { Quantity::Level, Quantity::T20, Quantity::Edt, Quantity::C50, Quantity::Reflection })
        quantityBox_.addItem (sc::soundmap::quantityName (q), (int) q + 1);
    quantityBox_.setSelectedId ((int) quantity_ + 1, juce::dontSendNotification);
    quantityBox_.onChange = [this] { setQuantity ((Quantity) (quantityBox_.getSelectedId() - 1)); };
    bandBox_.onChange = [this]
    {
        const int i = bandBox_.getSelectedItemIndex();
        if (juce::isPositiveAndBelow (i, (int) bands_.size())) setBand (bands_[(size_t) i]);
    };
    for (auto* l : { &quantityLabel_, &bandLabel_, &info_, &status_ })
    {
        l->setColour (juce::Label::textColourId, kInk);
        l->setFont (juce::FontOptions (13.0f));
        addAndMakeVisible (*l);
    }
    for (auto* l : { &info_, &status_ })
    {
        l->setJustificationType (juce::Justification::topLeft);
        l->setMinimumHorizontalScale (1.0f);
    }
    status_.setColour (juce::Label::textColourId, kDim);
    const std::pair<juce::ToggleButton*, PointKind> kinds[] = { { &showPoints_, PointKind::Point }, { &showReverb_, PointKind::Reverb },
                                                                { &showBackground_, PointKind::Background }, { &showReference_, PointKind::Reference } };
    for (const auto& [b, k] : kinds)
    {
        b->setToggleState (true, juce::dontSendNotification);
        b->onClick = [this, button = b, kind = k] { setKindShown (kind, button->getToggleState()); };
    }
    labels_.setToggleState (true, juce::dontSendNotification);
    labels_.onClick = [this] { view3d_.setShowLabels (labels_.getToggleState()); };
    perspective_.setToggleState (true, juce::dontSendNotification);
    perspective_.onClick = [this] { view3d_.setPerspective (perspective_.getToggleState()); };
    for (auto* b : { &showPoints_, &showReverb_, &showBackground_, &showReference_, &labels_, &perspective_ })
    {
        b->setColour (juce::ToggleButton::textColourId, kInk);
        addAndMakeVisible (*b);
    }
    open_.onClick = [this] { chooseMap(); };
    view3dButton_.onClick = [this] { view3d_.showPreset (SoundMap3DView::Preset::Perspective); };
    topButton_.onClick = [this] { view3d_.showPreset (SoundMap3DView::Preset::Top); };
    frontButton_.onClick = [this] { view3d_.showPreset (SoundMap3DView::Preset::Front); };
    sideButton_.onClick = [this] { view3d_.showPreset (SoundMap3DView::Preset::Side); };
    openTake_.onClick = [this] { openSelectedTake(); };
    analyse_.onClick = [this] { analyseSelectedTake(); };
    showFolder_.onClick = [this] { if (project_) sc::files::revealInFileBrowser (project_->folder.getChildFile ("project.json")); };
    close_.onClick = [this] { if (onClose) onClose(); };
    for (auto* c : std::initializer_list<juce::Component*> { &quantityBox_, &bandBox_, &open_, &view3dButton_, &topButton_, &frontButton_,
                                                             &sideButton_, &openTake_, &analyse_, &showFolder_, &close_, &table_, &view3d_ })
        addAndMakeVisible (*c);
    view3dButton_.setTooltip ("Look from above and aside, the whole map in view");
    topButton_.setTooltip ("Look straight down: x to the right, y up");
    frontButton_.setTooltip ("Look along +y: x to the right, z up");
    sideButton_.setTooltip ("Look along -x: y to the right, z up");
    view3d_.onPointPicked = [this] (int n) { select (n); };

    table_.setModel (this);
    table_.setColour (juce::ListBox::backgroundColourId, kPanel);
    table_.setRowHeight (20);
    auto& h = table_.getHeader();
    const int fixed = juce::TableHeaderComponent::visible;
    h.addColumn ("Take", 1, 54, 40, 80, fixed);
    h.addColumn ("Kind", 2, 96, 60, 140, fixed);
    h.addColumn ("x (m)", 3, 56, 40, 80, fixed);
    h.addColumn ("y (m)", 4, 56, 40, 80, fixed);
    h.addColumn ("z (m)", 5, 56, 40, 80, fixed);
    h.addColumn ("+/- (mm)", 6, 60, 40, 80, fixed);
    h.addColumn ("Value", 7, 90, 60, 200, fixed);
    h.setStretchToFitActive (true);

    status_.setText ("Open a sound map: the ZIP the phone exports (Map, Menu > Export map), or a map folder's project.json.",
                     juce::dontSendNotification);
    fillBands();
    updateInfo();
}

SoundMapViewer::~SoundMapViewer()
{
    stopThread (20000);
    table_.setModel (nullptr);
}

const MapPoint* SoundMapViewer::point (int number) const
{
    if (! project_) return nullptr;
    for (const auto& p : project_->points)
        if (p.number == number && ! p.pending) return &p;
    return nullptr;
}

bool SoundMapViewer::openMap (const juce::File& f)
{
    juce::String err;
    const auto folder = sc::soundmap::mapFolderFor (f, err);
    if (folder == juce::File())
    {
        status_.setText (err, juce::dontSendNotification);
        return false;
    }
    return load (folder, f.getFileName());
}

void SoundMapViewer::openMapAsync (const juce::File& f)
{
    if (! f.hasFileExtension ("zip") || ! f.existsAsFile())
    {
        openMap (f);
        return;
    }
    if (isThreadRunning())
    {
        status_.setText ("Still unpacking the previous map.", juce::dontSendNotification);
        return;
    }
    {
        const juce::ScopedLock sl (pendingLock_);
        pendingZip_ = f;
    }
    status_.setText ("Unpacking " + f.getFileName() + " ...", juce::dontSendNotification);
    startThread();
}

void SoundMapViewer::run()
{
    juce::File zip;
    {
        const juce::ScopedLock sl (pendingLock_);
        zip = pendingZip_;
    }
    juce::Component::SafePointer<SoundMapViewer> safe (this);
    int shownPercent = -1;
    juce::String err;
    const auto folder = sc::soundmap::unpackZip (zip, err, [this, safe, zip, &shownPercent] (double done)
    {
        if (threadShouldExit()) return false;
        const int percent = juce::roundToInt (done * 100.0);
        if (percent != shownPercent)
        {
            shownPercent = percent;
            juce::MessageManager::callAsync ([safe, zip, percent]
            {
                if (safe != nullptr)
                    safe->status_.setText ("Unpacking " + zip.getFileName() + ": " + juce::String (percent) + " %", juce::dontSendNotification);
            });
        }
        return true;
    });
    if (threadShouldExit()) return;
    juce::MessageManager::callAsync ([safe, folder, err, zip]
    {
        if (safe == nullptr) return;
        if (folder == juce::File()) safe->status_.setText (err, juce::dontSendNotification);
        else safe->load (folder, zip.getFileName());
    });
}

void SoundMapViewer::chooseMap()
{
    auto start = project_ ? project_->folder.getParentDirectory() : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    chooser_ = std::make_unique<juce::FileChooser> ("Open a sound map (the phone's ZIP, or a map folder's project.json)", start,
                                                    "*.zip;project.json", sc::files::useNativeDialogs());
    juce::Component::SafePointer<SoundMapViewer> safe (this);
    chooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                           [safe] (const juce::FileChooser& fc)
    {
        if (safe == nullptr) return;
        const auto f = fc.getResult();
        if (f != juce::File()) safe->openMapAsync (f);
    });
}

bool SoundMapViewer::load (const juce::File& folder, const juce::String& from)
{
    using sc::soundmap::Quantity;
    juce::String err;
    auto p = SoundMapProject::load (folder, err);
    if (! p)
    {
        status_.setText (from + ": " + err, juce::dontSendNotification);
        return false;
    }
    project_ = std::move (*p);
    selected_ = -1;
    // a map with reverberation takes opens on their T20, else on the levels
    quantity_ = project_->hasReverb() ? Quantity::T20 : Quantity::Level;
    band_ = quantity_ == Quantity::Level ? -1.0 : 1000.0;
    quantityBox_.setSelectedId ((int) quantity_ + 1, juce::dontSendNotification);
    fillBands();

    int counts[4] = {}, unlocated = 0, missing = 0;
    for (const auto& q : project_->points)
    {
        if (q.pending) continue;
        ++counts[kindIndex (q.kind)];
        if (! q.located) ++unlocated;
        if (sc::soundmap::takeFile (*project_, q) == juce::File()) ++missing;
    }
    juce::String s;
    s << project_->name << ": " << (int) project_->map.tags.size() << " tags, " << counts[0] << (counts[0] == 1 ? " map point" : " map points");
    if (counts[3] > 0) s << ", " << counts[3] << (counts[3] == 1 ? " reverberation take" : " reverberation takes");
    if (counts[1] > 0) s << ", " << counts[1] << " background";
    if (counts[2] > 0) s << ", " << counts[2] << " reference";
    s << ".";
    if (! project_->map.built) s << " The map was not built on the phone: nothing has a position.";
    else if (unlocated > 0) s << " " << unlocated << (unlocated == 1 ? " take has" : " takes have") << " no position.";
    if (missing > 0) s << " " << missing << (missing == 1 ? " WAV is" : " WAVs are") << " not in the map.";
    if (! project_->map.warnings.isEmpty()) s << " " << project_->map.warnings[0];
    s << "\n" << folder.getFullPathName();
    status_.setText (s, juce::dontSendNotification);

    rebuild (true);
    updateInfo();
    if (onMapChanged) onMapChanged (project_->name);
    return true;
}

void SoundMapViewer::fillBands()
{
    using sc::soundmap::Quantity;
    bands_.clear();
    std::set<double> found;
    if (project_)
        for (const auto& p : project_->points)
        {
            if (p.pending) continue;
            if (quantity_ == Quantity::Level && p.kind != PointKind::Reverb)
                for (double hz : p.levels.centresHz) found.insert (nominalFor (hz));
            if (quantity_ != Quantity::Level && quantity_ != Quantity::Reflection)
                for (const auto& r : p.reverb)
                    if (r.hz > 0.0) found.insert (r.hz);
        }
    if (quantity_ == Quantity::Level) bands_ = { -1.0, 0.0 };
    else bands_ = { 0.0 };
    if (quantity_ != Quantity::Reflection) bands_.insert (bands_.end(), found.begin(), found.end());

    if (std::find (bands_.begin(), bands_.end(), band_) == bands_.end())
    {
        // the nearest offered band (log scale), else the first
        double best = bands_.front(), bestRatio = 1e9;
        for (double b : bands_)
            if (b > 0.0 && band_ > 0.0 && std::abs (std::log2 (b / band_)) < bestRatio) { bestRatio = std::abs (std::log2 (b / band_)); best = b; }
        band_ = bestRatio < 1.5 ? best : bands_.front();
    }
    bandBox_.clear (juce::dontSendNotification);
    for (size_t i = 0; i < bands_.size(); ++i)
        bandBox_.addItem (bandText (quantity_, bands_[i]), (int) i + 1);
    const auto at = std::find (bands_.begin(), bands_.end(), band_);
    bandBox_.setSelectedItemIndex ((int) (at - bands_.begin()), juce::dontSendNotification);
    bandBox_.setEnabled (bands_.size() > 1);
}

void SoundMapViewer::setQuantity (sc::soundmap::Quantity q)
{
    quantity_ = q;
    quantityBox_.setSelectedId ((int) q + 1, juce::dontSendNotification);
    if (q != sc::soundmap::Quantity::Level && band_ < 0.0) band_ = 1000.0;
    fillBands();
    rebuild (false);
    updateInfo();
}

void SoundMapViewer::setBand (double b)
{
    band_ = b;
    fillBands();
    rebuild (false);
    updateInfo();
}

void SoundMapViewer::setKindShown (PointKind k, bool shown)
{
    kindShown_[kindIndex (k)] = shown;
    juce::ToggleButton* buttons[] = { &showPoints_, &showBackground_, &showReference_, &showReverb_ };
    buttons[kindIndex (k)]->setToggleState (shown, juce::dontSendNotification);
    rebuild (false);
}

void SoundMapViewer::rebuild (bool frame)
{
    using sc::soundmap::Quantity;
    SoundMap3DView::Scene s;
    rows_.clear();
    if (project_)
    {
        const auto& pr = *project_;
        s.tagSizeM = pr.settings.tagSizeMm / 1000.0;
        s.circleRadius = pr.map.radius;
        if (pr.map.built)
            for (const auto& [id, pose] : pr.map.tags) s.tags.push_back ({ id, pose });

        // the floor: z = 0 once the tag centres' height is set, and when every tag lies face up
        // (on the floor: z = 0 is the plane of their centres then, as on the phone); else just
        // under the lowest tag (its board's lowest corner) or point
        const bool tagsLieFlat = ! s.tags.empty()
            && std::all_of (s.tags.begin(), s.tags.end(), [] (const SoundMap3DView::Tag& t)
                            { return t.mapFromTag.R (2, 2) > 0.87; });   // the printed face within 30 degrees of up
        double lowest = std::numeric_limits<double>::max();
        const double boardHalf = 0.625 * s.tagSizeM;   // the board drawn around the tag
        for (const auto& t : s.tags)
            lowest = juce::jmin (lowest, t.mapFromTag.t.z
                                             - boardHalf * (std::abs (t.mapFromTag.R (2, 0)) + std::abs (t.mapFromTag.R (2, 1))));
        for (const auto& p : pr.points)
        {
            if (p.pending) continue;
            rows_.push_back (p.number);
            if (! p.located || ! pr.map.built) continue;
            lowest = juce::jmin (lowest, p.position.z);
            if (! kindShown_[kindIndex (p.kind)]) continue;
            SoundMap3DView::Point q;
            q.number = p.number;
            q.kind = p.kind;
            q.position = p.position;
            if (const auto v = sc::soundmap::valueOf (p, quantity_, band_))
            {
                q.value = v->first;
                q.reliable = v->second;
            }
            s.points.push_back (q);
        }
        s.floorZ = pr.settings.tagCentreHeightCm > 0.0 || tagsLieFlat ? 0.0 : (lowest < 1e300 ? lowest - 0.1 : 0.0);
        std::sort (rows_.begin(), rows_.end());

        // the colour scale: the map points' values when there are some (the background's levels
        // would squeeze it), else every value shown
        double lo = 1e300, hi = -1e300;
        for (int pass = 0; pass < 2 && lo > hi; ++pass)
            for (const auto& q : s.points)
                if (q.value && (pass == 1 || quantity_ != Quantity::Level || q.kind == PointKind::Point))
                {
                    lo = juce::jmin (lo, *q.value);
                    hi = juce::jmax (hi, *q.value);
                }
        const double minSpan = quantity_ == Quantity::T20 || quantity_ == Quantity::Edt ? 0.05 : 1.0;
        if (lo > hi) { lo = 0.0; hi = 1.0; }
        if (hi - lo < minSpan) { const double c = 0.5 * (lo + hi); lo = c - 0.5 * minSpan; hi = c + 0.5 * minSpan; }
        s.lo = lo;
        s.hi = hi;
        s.legendTitle = sc::soundmap::quantityName (quantity_) + ", " + bandText (quantity_, band_);
        switch (quantity_)
        {
            case Quantity::Level:      s.unit = pr.mapUnit().isNotEmpty() ? pr.mapUnit() : juce::String ("dB"); s.valueDecimals = 1; break;
            case Quantity::T20:
            case Quantity::Edt:        s.unit = "s"; s.valueDecimals = 2; break;
            case Quantity::C50:        s.unit = "dB"; s.valueDecimals = 1; break;
            case Quantity::Reflection: s.unit = "dB"; s.valueDecimals = 1; s.legendTitle = "Strongest reflection, dB re the direct sound"; break;
        }
    }
    view3d_.setScene (std::move (s), frame);
    table_.getHeader().setColumnName (7, project_ ? columnTitle (quantity_, band_, view3d_.scene().unit) : juce::String ("Value"));
    table_.updateContent();
    table_.repaint();
    select (point (selected_) != nullptr ? selected_ : -1);
}

void SoundMapViewer::select (int n)
{
    selected_ = point (n) != nullptr ? n : -1;
    view3d_.setSelected (selected_);
    const juce::ScopedValueSetter<bool> svs (syncingSelection_, true);
    const auto it = std::find (rows_.begin(), rows_.end(), selected_);
    if (selected_ >= 0 && it != rows_.end())
    {
        table_.selectRow ((int) (it - rows_.begin()));
        table_.scrollToEnsureRowIsOnscreen ((int) (it - rows_.begin()));
    }
    else
        table_.deselectAllRows();
    updateInfo();
}

void SoundMapViewer::selectedRowsChanged (int lastRow)
{
    if (syncingSelection_) return;
    select (juce::isPositiveAndBelow (lastRow, (int) rows_.size()) ? rows_[(size_t) lastRow] : -1);
}

void SoundMapViewer::updateInfo()
{
    using sc::soundmap::Quantity;
    const auto* p = point (selected_);
    const bool hasWav = p != nullptr && sc::soundmap::takeFile (*project_, *p) != juce::File();
    openTake_.setEnabled (hasWav);
    analyse_.setEnabled (hasWav && p->kind == PointKind::Reverb);
    showFolder_.setEnabled (project_.has_value());
    if (p == nullptr)
    {
        info_.setText (project_ ? "Pick a take in the view or the list." : juce::String(), juce::dontSendNotification);
        return;
    }
    juce::String s = project_->positionText (*p).fromFirstOccurrenceOf (", ", false, false);   // "P012 (point): x ..."
    s << "\n";
    if (p->kind == PointKind::Reverb)
    {
        if (p->reverb.empty())
            s << "No reverberation result (the sweep was not found in the take).";
        else
        {
            const double b = quantity_ == Quantity::Level || quantity_ == Quantity::Reflection ? 1000.0 : band_;
            const auto shown = [&] (Quantity q, int decimals, const juce::String& unit)
            {
                const auto v = sc::soundmap::valueOf (*p, q, b);
                return sc::soundmap::quantityName (q) + " " + (v ? juce::String (v->first, decimals) + " " + unit + (v->second ? "" : " (not reliable)") : juce::String ("-"));
            };
            s << shown (Quantity::T20, 2, "s") << ", " << shown (Quantity::Edt, 2, "s") << ", " << shown (Quantity::C50, 1, "dB")
              << " (" << bandText (Quantity::T20, b) << ")\n";
            const auto* whole = SoundMapProject::reverbBandFor (*p, 0.0);
            if (whole == nullptr || ! whole->reflectionMeasured)
                s << "Strongest reflection: not measured (a take analysed before reflections were).";
            else if (! whole->hasReflection)
                s << "No reflection stands out above the diffuse sound.";
            else
                s << "Strongest reflection: " << juce::String (whole->reflectionMs, 1) << " ms after the direct sound, "
                  << juce::String (whole->reflectionDb, 1) << " dB re it (" << juce::String (whole->reflectionMs * 1.0e-3 * kSoundSpeed, 2)
                  << " m more path).";
        }
    }
    else
    {
        const auto unit = p->levels.unit.isNotEmpty() ? p->levels.unit : juce::String ("dB");
        const auto level = [&] (double band)
        {
            const double v = SoundMapProject::levelOf (*p, band);
            return v > -250.0 ? juce::String (v, 1) : juce::String ("-");
        };
        s << "LAeq " << level (-1.0) << ", LZeq " << level (0.0);
        if (quantity_ == Quantity::Level && band_ > 0.0) s << ", " << hzText (band_) << " " << level (band_);
        s << " " << unit;
    }
    const auto wav = sc::soundmap::takeFile (*project_, *p);
    s << "\nWAV: " << (wav != juce::File() ? wav.getRelativePathFrom (project_->folder).replaceCharacter ('\\', '/') : juce::String ("not in this map"));
    info_.setText (s, juce::dontSendNotification);
}

juce::String SoundMapViewer::cellText (int row, int column) const
{
    if (! juce::isPositiveAndBelow (row, (int) rows_.size())) return {};
    const auto* p = point (rows_[(size_t) row]);
    if (p == nullptr) return {};
    const bool at = p->located && project_->map.built;
    switch (column)
    {
        case 1: return "P" + juce::String (p->number).paddedLeft ('0', 3);
        case 2: return kindName (p->kind);
        case 3: return at ? juce::String (p->position.x, 2) : juce::String ("-");
        case 4: return at ? juce::String (p->position.y, 2) : juce::String ("-");
        case 5: return at ? juce::String (p->position.z, 2) : juce::String ("-");
        case 6: return at ? juce::String (juce::roundToInt (p->sigmaM * 1000.0)) : juce::String ("-");
        case 7:
        {
            const auto v = sc::soundmap::valueOf (*p, quantity_, band_);
            if (! v) return "-";
            const int decimals = quantity_ == sc::soundmap::Quantity::T20 || quantity_ == sc::soundmap::Quantity::Edt ? 2 : 1;
            return juce::String (v->first, decimals) + (v->second ? "" : " ?");
        }
        default: break;
    }
    return {};
}

void SoundMapViewer::paintRowBackground (juce::Graphics& g, int row, int, int, bool selected)
{
    g.fillAll (selected ? juce::Colour (45, 116, 218).withAlpha (0.55f) : (row % 2 == 0 ? kPanel : kPanel.brighter (0.05f)));
}

void SoundMapViewer::paintCell (juce::Graphics& g, int row, int column, int width, int height, bool)
{
    const auto text = cellText (row, column);
    g.setColour (column == 7 && text.endsWith ("?") ? kWarn : kInk);
    g.setFont (juce::FontOptions (13.0f));
    g.drawText (text, 6, 0, width - 8, height, column <= 2 ? juce::Justification::centredLeft : juce::Justification::centredRight, true);
}

bool SoundMapViewer::openSelectedTake()
{
    const auto* p = point (selected_);
    if (p == nullptr) return false;
    const auto wav = sc::soundmap::takeFile (*project_, *p);
    if (wav == juce::File()) return false;
    if (onOpenTake) onOpenTake (wav);
    return true;
}

bool SoundMapViewer::analyseSelectedTake()
{
    const auto* p = point (selected_);
    if (p == nullptr || p->kind != PointKind::Reverb) return false;
    const auto wav = sc::soundmap::takeFile (*project_, *p);
    if (wav == juce::File()) return false;
    if (onAnalyseReverb) onAnalyseReverb (wav);
    return true;
}

void SoundMapViewer::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
}

void SoundMapViewer::resized()
{
    auto r = getLocalBounds().reduced (10);
    auto row = r.removeFromTop (24);
    open_.setBounds (row.removeFromLeft (110));
    row.removeFromLeft (14);
    quantityLabel_.setBounds (row.removeFromLeft (42));
    quantityBox_.setBounds (row.removeFromLeft (170));
    row.removeFromLeft (10);
    bandLabel_.setBounds (row.removeFromLeft (40));
    bandBox_.setBounds (row.removeFromLeft (170));
    row.removeFromLeft (14);
    for (auto* b : { &view3dButton_, &topButton_, &frontButton_, &sideButton_ })
    {
        b->setBounds (row.removeFromLeft (52));
        row.removeFromLeft (4);
    }
    r.removeFromTop (6);
    row = r.removeFromTop (24);
    for (auto* b : { &showPoints_, &showReverb_, &showBackground_, &showReference_ })
        b->setBounds (row.removeFromLeft (b == &showReverb_ ? 120 : 104));
    row.removeFromLeft (14);
    labels_.setBounds (row.removeFromLeft (72));
    perspective_.setBounds (row.removeFromLeft (110));
    r.removeFromTop (6);

    auto buttons = r.removeFromBottom (28);
    close_.setBounds (buttons.removeFromRight (90));
    buttons.removeFromRight (8);
    showFolder_.setBounds (buttons.removeFromRight (110));
    openTake_.setBounds (buttons.removeFromLeft (110));
    buttons.removeFromLeft (8);
    analyse_.setBounds (buttons.removeFromLeft (190));
    r.removeFromBottom (6);
    status_.setBounds (r.removeFromBottom (36));
    r.removeFromBottom (4);

    auto side = r.removeFromRight (juce::jlimit (300, 470, r.getWidth() * 2 / 5));
    r.removeFromRight (8);
    view3d_.setBounds (r);
    info_.setBounds (side.removeFromBottom (86));
    side.removeFromBottom (6);
    table_.setBounds (side);
}

//==============================================================================
SoundMapWindow::SoundMapWindow()
    : juce::DocumentWindow ("Sound Map", kBg, juce::DocumentWindow::closeButton)
{
    viewer_ = std::make_unique<SoundMapViewer>();
    viewer_->onClose = [this] { if (onCloseRequested) onCloseRequested(); };
    viewer_->onMapChanged = [this] (const juce::String& name) { setName (name.isEmpty() ? juce::String ("Sound Map") : "Sound Map - " + name); };
    setUsingNativeTitleBar (true);
    setContentNonOwned (viewer_.get(), false);
    setResizable (true, false);
    centreWithSize (1240, 800);
    setVisible (true);
}

SoundMapWindow::~SoundMapWindow()
{
    clearContentComponent();
}

void SoundMapWindow::closeButtonPressed()
{
    if (onCloseRequested) onCloseRequested();
}
