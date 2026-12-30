// SpectroCraft - the Sound Map panel: a phone's sound map in 3D; see include/SoundMapPanel.h
#include "SoundMapPanel.h"
#include "FileDialogs.h"
#include "SmInterp.h"        // the phone's interpolation, in space for the Surface (issue #146)
#include "SoundMapModels.h"   // the Models tab
#include "SplitterStyle.h"   // the shared separator bar
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <tuple>
#include <utility>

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

juce::String quantityTip (Quantity q)
{
    switch (q)
    {
        case Quantity::T20:
            return "T20: the reverberation time, in seconds - how long the sound takes to fade by 60 dB, from the slope "
                   "of its decay between -5 and -25 dB. Measured on the reverberation takes (the sweep). Longer: a more "
                   "reverberant place.";
        case Quantity::Edt:
            return "EDT (early decay time): the reverberation time from the first 10 dB of the decay, in seconds. Closer "
                   "to the reverberation heard while the sound runs than T20. Reverberation takes only.";
        case Quantity::C50:
            return "C50 (clarity): the sound energy of the first 50 ms after the direct sound against the energy that comes "
                   "later, in dB. Higher: clearer speech. Reverberation takes only.";
        case Quantity::Reflection:
            return "Strongest reflection: the loudest single echo found in the response, in dB relative to the direct "
                   "sound (0 dB: as loud as it). The whole response, whatever the band. Reverberation takes only.";
        case Quantity::Level:
            break;
    }
    return "Level: the sound level each take measured, in the chosen band (LAeq, LZeq or a 1/3 octave); dB-SPL when "
           "the phone was calibrated, dB re 1 g (dB/g) for accelerometer takes.";
}

juce::String bandTip (Quantity q, double band)
{
    const auto edge = [] (double hz)
    {
        if (hz < 100.0) return juce::String (hz, 1) + " Hz";   // the accelerometer's low bands (issue #229)
        if (hz < 1000.0) return juce::String (juce::roundToInt (hz)) + " Hz";
        auto k = juce::String (hz / 1000.0, hz < 10000.0 ? 2 : 1);
        if (k.containsChar ('.')) k = k.trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
        return k + " kHz";
    };
    const auto edges = [&edge] (double hz, double halfOctaves)
    {
        return edge (hz * std::pow (2.0, -halfOctaves)) + " to " + edge (hz * std::pow (2.0, halfOctaves));
    };
    if (q == Quantity::Reflection) return "The whole response: every frequency together.";
    if (q == Quantity::Level)
    {
        if (band < 0.0) return "LAeq: the equivalent level over the take, A-weighted (each frequency counted as the ear "
                               "hears it: the lows and the highest count less).";
        if (band == 0.0) return "LZeq: the equivalent level over the take, unweighted (Z): every frequency counted alike.";
        return "The 1/3-octave band centred on " + hzText (band) + " (" + edges (band, 1.0 / 6.0) + ").";
    }
    if (band <= 0.0) return "The whole response: every frequency together, no band filter.";
    return "The octave band centred on " + hzText (band) + " (" + edges (band, 0.5) + ").";
}

Vec3 Plane::normal() const noexcept
{
    const double tilt = juce::degreesToRadians (juce::jlimit (0.0, 90.0, tiltDeg)), turn = juce::degreesToRadians (turnDeg);
    return { std::sin (tilt) * std::cos (turn), std::sin (tilt) * std::sin (turn), std::cos (tilt) };
}

std::pair<Vec3, Vec3> Plane::axes() const noexcept
{
    const Vec3 n = normal();
    Vec3 u = n.cross ({ 0.0, 0.0, 1.0 });
    if (u.norm() < 1e-6) u = { 1.0, 0.0, 0.0 };   // horizontal: x and y
    else u = u * (1.0 / u.norm());
    if (u.x < -1e-9 || (std::abs (u.x) <= 1e-9 && u.y < 0.0)) u = -u;   // toward +x (then +y): reads left to right from the front
    Vec3 v = n.cross (u);
    return { u, v * (1.0 / juce::jmax (1e-12, v.norm())) };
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
namespace
{
/** One choice of a TipComboBox's open list: drawn as a menu item, with its tooltip. */
class TipItem : public juce::PopupMenu::CustomComponent, public juce::SettableTooltipClient
{
public:
    TipItem (juce::String t, bool ticked, const juce::String& tip)
        : juce::PopupMenu::CustomComponent (true), text_ (std::move (t)), ticked_ (ticked)
    {
        setTooltip (tip);
    }
    void getIdealSize (int& w, int& h) override
    {
        getLookAndFeel().getIdealPopupMenuItemSize (text_, false, -1, w, h);
    }
    void paint (juce::Graphics& g) override
    {
        getLookAndFeel().drawPopupMenuItem (g, getLocalBounds(), false, true, isItemHighlighted(), ticked_, false, text_, {}, nullptr, nullptr);
    }

private:
    juce::String text_;
    bool ticked_ = false;
};
} // namespace

juce::PopupMenu TipComboBox::buildPopup()
{
    juce::PopupMenu menu;
    for (int i = 0; i < getNumItems(); ++i)
    {
        const int id = getItemId (i);
        juce::PopupMenu::Item item (getItemText (i));
        item.itemID = id;
        item.isEnabled = isItemEnabled (id);
        item.isTicked = id == getSelectedId();
        const auto tip = itemTip ? itemTip (id) : juce::String();
        if (tip.isNotEmpty()) item.customComponent = new TipItem (item.text, item.isTicked, tip);
        menu.addItem (std::move (item));
    }
    return menu;
}

void TipComboBox::showPopup()
{
    if (! isEnabled() || getNumItems() == 0 || ! itemTip)
    {
        juce::ComboBox::showPopup();
        return;
    }
    auto menu = buildPopup();
    menu.setLookAndFeel (&getLookAndFeel());
    juce::Component::SafePointer<TipComboBox> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withItemThatMustBeVisible (getSelectedId())
                            .withInitiallySelectedItem (getSelectedId()).withMinimumWidth (getWidth()).withMaximumNumColumns (1)
                            .withStandardItemHeight (juce::jmax (16, getHeight() - 2)),
                        [safe] (int result)
                        {
                            if (safe == nullptr) return;
                            safe->hidePopup();
                            if (result != 0) safe->setSelectedId (result);
                        });
}

//==============================================================================
sc::soundmap::Vec3 SoundMap3DView::Surface::cellCentre (int iu, int iv) const noexcept
{
    const double du = 2.0 * halfU / juce::jmax (1, nu), dv = 2.0 * halfV / juce::jmax (1, nv);
    return origin + u * (-halfU + (iu + 0.5) * du) + v * (-halfV + (iv + 0.5) * dv);
}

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
    for (const auto& m : models_)
        if (m.mesh != nullptr && ! m.mesh->empty())
            for (const auto& c : cornersOf (m)) grow (c);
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

//==============================================================================
// the 3D models

void SoundMap3DView::setModels (std::vector<Model> models)
{
    models_ = std::move (models);
    ++modelsVersion_;
    if (std::none_of (models_.begin(), models_.end(), [this] (const Model& m) { return m.id == chosenModel_; }))
        chosenModel_ = -1;
    repaint();
}

void SoundMap3DView::setChosenModel (int id)
{
    if (chosenModel_ == id) return;
    chosenModel_ = id;
    repaint();
}

std::array<sc::soundmap::Vec3, 8> SoundMap3DView::cornersOf (const Model& m)
{
    std::array<sc::soundmap::Vec3, 8> c;
    for (size_t i = 0; i < 8; ++i)
        c[i] = m.placement.apply ({ (i & 1) != 0 ? m.hi.x : m.lo.x, (i & 2) != 0 ? m.hi.y : m.lo.y, (i & 4) != 0 ? m.hi.z : m.lo.z });
    return c;
}

double SoundMap3DView::focalPx() const
{
    return 0.5 * (double) juce::jmin (getWidth(), getHeight()) / std::tan (juce::degreesToRadians (0.5 * camera_.fovDeg));
}

SoundMap3DView::Ray SoundMap3DView::rayAt (juce::Point<float> p) const
{
    const auto a = camera_.axes();
    const double f = juce::jmax (1.0e-9, focalPx());
    const double dx = (double) p.x - 0.5 * getWidth(), dy = 0.5 * getHeight() - (double) p.y;
    if (camera_.perspective)
        return { camera_.eye(), a.forward + a.right * (dx / f) + a.up * (dy / f) };
    const double s = f / juce::jmax (1.0e-3, camera_.distance);
    return { camera_.eye() + a.right * (dx / s) + a.up * (dy / s), a.forward };
}

sc::raster::View SoundMap3DView::rasterView (float density) const
{
    sc::raster::View v;
    const auto a = camera_.axes();
    v.eye = camera_.eye();
    v.right = a.right;
    v.up = a.up;
    v.forward = a.forward;
    v.perspective = camera_.perspective;
    v.focal = (camera_.perspective ? focalPx() : focalPx() / juce::jmax (1.0e-3, camera_.distance)) * (double) density;
    v.nearZ = 0.05;   // as Camera::project
    v.width = juce::jmax (1, juce::roundToInt ((float) getWidth() * density));
    v.height = juce::jmax (1, juce::roundToInt ((float) getHeight() * density));
    return v;
}

bool SoundMap3DView::FrameKey::operator== (const FrameKey& o) const noexcept
{
    return std::tie (target.x, target.y, target.z, azimuth, elevation, distance, fov, perspective, width, height, chosen, density, version)
        == std::tie (o.target.x, o.target.y, o.target.z, o.azimuth, o.elevation, o.distance, o.fov, o.perspective, o.width, o.height,
                     o.chosen, o.density, o.version);
}

SoundMap3DView::FrameKey SoundMap3DView::frameKey() const
{
    FrameKey k;
    k.target = camera_.target;
    k.azimuth = camera_.azimuthDeg;
    k.elevation = camera_.elevationDeg;
    k.distance = camera_.distance;
    k.fov = camera_.fovDeg;
    k.perspective = camera_.perspective;
    k.width = getWidth();
    k.height = getHeight();
    k.chosen = chosenModel_;
    k.version = modelsVersion_;
    return k;
}

void SoundMap3DView::updateModelFrame (float density) const
{
    if (density <= 0.0f) density = frameValid_ ? frameDensity_ : 1.0f;   // as last drawn
    auto key = frameKey();
    key.density = density;
    if (frameValid_ && key == drawnKey_) return;
    drawnKey_ = key;
    frameValid_ = true;
    frameDensity_ = density;
    frameView_ = rasterView (density);
    modelImage_ = juce::Image();

    std::vector<sc::raster::Item> items;
    for (const auto& m : models_)
    {
        if (m.mesh == nullptr || m.mesh->empty() || m.opacity <= 0.0f) continue;
        sc::raster::Item it;
        it.mesh = m.mesh.get();
        it.m = m.placement.rotation() * m.placement.factor();
        it.t = m.placement.position;
        it.colour = m.colour.getARGB();
        it.opacity = m.opacity;
        it.id = m.id;
        it.ringed = m.id == chosenModel_;
        items.push_back (it);
    }
    if (items.empty() || getWidth() <= 0 || getHeight() <= 0)
    {
        frame_.width = frame_.height = 0;
        frame_.pixels.clear();
        frame_.depth.clear();
        frame_.anyDepth.clear();
        frame_.anyId.clear();
        frame_.triangles = 0;
        frame_.drawnX0 = frame_.drawnY0 = frame_.drawnX1 = frame_.drawnY1 = 0;
        return;
    }
    sc::raster::render (frameView_, items, frame_);
    if (frame_.empty()) return;

    // the drawn part, as a picture (both premultiplied ARGB)
    const int x0 = frame_.drawnX0, y0 = frame_.drawnY0, w = frame_.drawnX1 - x0, h = frame_.drawnY1 - y0;
    juce::Image img (juce::Image::ARGB, w, h, false);
    {
        const juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < h; ++y)
        {
            const uint32_t* src = frame_.pixels.data() + frame_.index (x0, y0 + y);
            for (int x = 0; x < w; ++x)
            {
                const uint32_t c = src[x];
                reinterpret_cast<juce::PixelARGB*> (bd.getPixelPointer (x, y))
                    ->setARGB ((juce::uint8) (c >> 24), (juce::uint8) (c >> 16), (juce::uint8) (c >> 8), (juce::uint8) c);
            }
        }
    }
    modelImage_ = img;
    modelImageAt_ = { x0, y0 };
}

void SoundMap3DView::drawModels (juce::Graphics& g)
{
    if (models_.empty()) return;
    // at the screen's pixel density (4 million pixels at most), one per point while the mouse turns the view
    float density = interacting_ ? 1.0f : juce::jlimit (1.0f, 2.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const double area = juce::jmax (1.0, (double) getWidth() * (double) getHeight());
    if (area * density * density > 4.0e6) density = (float) juce::jmax (1.0, std::sqrt (4.0e6 / area));
    updateModelFrame (density);
    if (modelImage_.isNull()) return;
    g.drawImageTransformed (modelImage_, juce::AffineTransform::translation ((float) modelImageAt_.x, (float) modelImageAt_.y)
                                             .scaled (1.0f / frameDensity_));
}

bool SoundMap3DView::hiddenByModel (const sc::soundmap::Vec3& p) const
{
    if (models_.empty()) return false;
    updateModelFrame (-1.0f);
    double x = 0.0, y = 0.0, depth = 0.0;
    if (frame_.width <= 0 || ! frameView_.project (p, x, y, depth)) return false;
    const int ix = (int) std::floor (x), iy = (int) std::floor (y);
    if (! frame_.inside (ix, iy)) return false;
    const float nearest = frame_.depth[(size_t) frame_.index (ix, iy)];
    return nearest < sc::raster::Frame::kNone && depth > (double) nearest + juce::jmax (0.01, 0.002 * depth);
}

std::optional<SoundMap3DView::ModelHit> SoundMap3DView::modelAt (juce::Point<float> p, float snapPx, int onlyId) const
{
    if (models_.empty()) return std::nullopt;
    updateModelFrame (-1.0f);
    if (frame_.width <= 0) return std::nullopt;
    const double density = frameDensity_, fx = (double) p.x * density, fy = (double) p.y * density;
    const double reach = juce::jmax (0.0, (double) snapPx) * density;
    // the model's pixel nearest to p
    int bestId = -1;
    size_t bestPixel = 0;
    double bestD2 = (reach + 0.75) * (reach + 0.75);
    const int cx = (int) std::floor (fx), cy = (int) std::floor (fy), r = (int) std::ceil (reach);
    for (int y = cy - r; y <= cy + r; ++y)
        for (int x = cx - r; x <= cx + r; ++x)
        {
            if (! frame_.inside (x, y)) continue;
            const size_t i = (size_t) frame_.index (x, y);
            const int id = frame_.anyId[i];
            if (id < 0 || (onlyId >= 0 && id != onlyId)) continue;
            const double d2 = juce::square (x + 0.5 - fx) + juce::square (y + 0.5 - fy);
            if (d2 <= bestD2)
            {
                bestD2 = d2;
                bestId = id;
                bestPixel = i;
            }
        }
    const auto model = std::find_if (models_.begin(), models_.end(), [bestId] (const Model& m) { return m.id == bestId; });
    if (bestId < 0 || model == models_.end()) return std::nullopt;
    ModelHit hit;
    hit.id = bestId;
    const int px = (int) (bestPixel % (size_t) frame_.width), py = (int) (bestPixel / (size_t) frame_.width);
    hit.world = frameView_.unproject (px + 0.5, py + 0.5, (double) frame_.anyDepth[bestPixel]);
    hit.local = model->placement.toModel (hit.world);
    if (reach <= 0.0 || model->mesh == nullptr) return hit;

    // its vertex nearest to p in view (not behind another surface), within reach
    const auto m = model->placement.rotation() * model->placement.factor();
    const auto& pos = model->mesh->positions;
    double best = reach * reach;
    size_t found = pos.size();
    for (size_t i = 0; i + 2 < pos.size(); i += 3)
    {
        const sc::soundmap::Vec3 local { pos[i], pos[i + 1], pos[i + 2] };
        double x = 0.0, y = 0.0, depth = 0.0;
        if (! frameView_.project (m * local + model->placement.position, x, y, depth)) continue;
        const double d2 = juce::square (x - fx) + juce::square (y - fy);
        if (d2 > best) continue;
        const int ix = (int) std::floor (x), iy = (int) std::floor (y);
        if (! frame_.inside (ix, iy)) continue;
        const float nearest = frame_.anyDepth[(size_t) frame_.index (ix, iy)];
        if (nearest < sc::raster::Frame::kNone && depth > (double) nearest + juce::jmax (0.005, 0.004 * depth)) continue;
        best = d2;
        found = i;
    }
    if (found < pos.size())
    {
        hit.local = { pos[found], pos[found + 1], pos[found + 2] };
        hit.world = model->placement.apply (hit.local);
        hit.vertex = true;
    }
    return hit;
}

int SoundMap3DView::tagAt (juce::Point<float> p) const
{
    const float w = (float) getWidth(), h = (float) getHeight();
    const double half = 0.625 * scene_.tagSizeM;   // the board drawn around the tag
    int best = -1;
    double bestDepth = std::numeric_limits<double>::max();
    for (size_t i = 0; i < scene_.tags.size(); ++i)
    {
        const auto& pose = scene_.tags[i].mapFromTag;
        juce::Path board;
        bool ok = true;
        const sc::soundmap::Vec3 corners[] = { { -half, -half, 0.0 }, { half, -half, 0.0 }, { half, half, 0.0 }, { -half, half, 0.0 } };
        for (int k = 0; k < 4 && ok; ++k)
        {
            const auto s = camera_.project (pose * corners[k], w, h);
            ok = s.has_value();
            if (! ok) break;
            if (k == 0) board.startNewSubPath (*s); else board.lineTo (*s);
        }
        double depth = 0.0;
        if (! ok || ! camera_.project (pose.t, w, h, &depth)) continue;
        board.closeSubPath();
        if (board.contains (p) && depth < bestDepth)
        {
            bestDepth = depth;
            best = (int) i;
        }
    }
    return best;
}

std::optional<sc::soundmap::Vec3> SoundMap3DView::floorAt (juce::Point<float> p) const
{
    const auto r = rayAt (p);
    if (std::abs (r.dir.z) < 1.0e-9) return std::nullopt;
    const double d = (scene_.floorZ - r.origin.z) / r.dir.z;
    if (camera_.perspective && d < 0.05) return std::nullopt;
    return r.origin + r.dir * d;
}

void SoundMap3DView::setPickMode (PickMode mode, int modelId)
{
    pick_ = mode;
    pickModel_ = modelId;
    updateMouseCursor();
    repaint();
}

std::optional<SoundMap3DView::Picked> SoundMap3DView::pickAt (juce::Point<float> p) const
{
    switch (pick_)
    {
        case PickMode::ModelPoint:
            if (const auto hit = modelAt (p, 10.0f, pickModel_))
                return Picked { hit->world, hit->local, hit->vertex ? "a vertex of the model" : "a point of the model's surface" };
            return std::nullopt;
        case PickMode::MapPoint:
        {
            if (const int n = pointAt (p); n >= 0)
                for (const auto& q : scene_.points)
                    if (q.number == n) return Picked { q.position, q.position, "take P" + juce::String (n).paddedLeft ('0', 3) };
            if (const int t = tagAt (p); t >= 0)
                return Picked { scene_.tags[(size_t) t].mapFromTag.t, scene_.tags[(size_t) t].mapFromTag.t,
                                "tag " + juce::String (scene_.tags[(size_t) t].id) };
            if (const auto f = floorAt (p)) return Picked { *f, *f, "a spot of the floor" };
            return std::nullopt;
        }
        case PickMode::None:
            break;
    }
    return std::nullopt;
}

void SoundMap3DView::setPairMarks (std::vector<PairMark> marks)
{
    pairMarks_ = std::move (marks);
    repaint();
}

bool SoundMap3DView::startModelMove (juce::Point<float> at, bool vertical)
{
    const auto hit = modelAt (at);
    if (! hit) return false;
    for (const auto& m : models_)
        if (m.id == hit->id) moveStart_ = m.placement;
    moving_ = hit->id;
    moveVertical_ = vertical;
    grab_ = hit->world;
    grabAt_ = at;
    if (chosenModel_ != hit->id)
    {
        setChosenModel (hit->id);
        if (onModelPicked) onModelPicked (hit->id);
    }
    return true;
}

void SoundMap3DView::moveModelTo (juce::Point<float> p)
{
    using sc::soundmap::Vec3;
    const auto model = std::find_if (models_.begin(), models_.end(), [this] (const Model& m) { return m.id == moving_; });
    if (model == models_.end()) return;
    const auto r = rayAt (p);
    Vec3 delta;
    if (moveVertical_)
    {
        // on an upright plane through the grabbed point, facing the eye
        const auto fwd = camera_.axes().forward;
        const Vec3 n { fwd.x, fwd.y, 0.0 };
        if (n.norm() < 0.05)   // looking straight down: up the screen is up
        {
            double depth = 0.0;
            camera_.project (grab_, (float) getWidth(), (float) getHeight(), &depth);
            delta = { 0.0, 0.0, (double) (grabAt_.y - p.y) / camera_.pixelsPerMetre (depth, (float) getWidth(), (float) getHeight()) };
        }
        else
        {
            const Vec3 nn = n.normalised();
            const double den = r.dir.dot (nn);
            if (std::abs (den) < 1.0e-9) return;
            const Vec3 at = r.origin + r.dir * ((grab_ - r.origin).dot (nn) / den);
            delta = { 0.0, 0.0, at.z - grab_.z };
        }
    }
    else
    {
        // across the horizontal plane through the grabbed point
        if (std::abs (r.dir.z) < 1.0e-9) return;
        const double d = (grab_.z - r.origin.z) / r.dir.z;
        if (camera_.perspective && d < 0.05) return;   // the plane is not in front of the eye there
        const Vec3 at = r.origin + r.dir * d;
        delta = { at.x - grab_.x, at.y - grab_.y, 0.0 };
    }
    const double reach = 10.0 * camera_.distance;   // a grazing view: not beyond reach at once
    if (delta.norm() > reach) delta = delta * (reach / delta.norm());
    model->placement = moveStart_;
    model->placement.position = moveStart_.position + delta;
    ++modelsVersion_;
    repaint();
    if (onModelMoved) onModelMoved (model->id, model->placement);
}

bool SoundMap3DView::dragModel (juce::Point<float> from, juce::Point<float> to, bool vertical)
{
    if (! startModelMove (from, vertical)) return false;
    const int id = moving_;
    moveModelTo (to);
    moving_ = -1;
    if (onModelMoveEnded) onModelMoveEnded (id);
    return true;
}

void SoundMap3DView::drawPairMarks (juce::Graphics& g)
{
    const float w = (float) getWidth(), h = (float) getHeight();
    const juce::Colour onModel (255, 140, 0), inMap (0, 200, 255);
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    for (const auto& m : pairMarks_)
    {
        const auto a = m.onModel ? camera_.project (*m.onModel, w, h) : std::nullopt;
        const auto b = m.inMap ? camera_.project (*m.inMap, w, h) : std::nullopt;
        const float thick = m.chosen ? 2.5f : 1.5f;
        if (a && b)
        {
            juce::Path line;
            line.startNewSubPath (*a);
            line.lineTo (*b);
            juce::Path dashed;
            const float dashes[] = { 5.0f, 4.0f };
            juce::PathStrokeType (1.2f).createDashedStroke (dashed, line, dashes, 2);
            g.setColour (kInk.withAlpha (0.8f));
            g.fillPath (dashed);
        }
        if (b)
        {
            g.setColour (inMap);
            g.drawEllipse (juce::Rectangle<float> (13.0f, 13.0f).withCentre (*b), thick);
            g.drawText (juce::String (m.number), juce::Rectangle<float> (b->x + 8.0f, b->y + 2.0f, 24.0f, 14.0f), juce::Justification::centredLeft);
        }
        if (a)
        {
            g.setColour (onModel);
            g.drawRect (juce::Rectangle<float> (9.0f, 9.0f).withCentre (*a), thick);
            g.drawText (juce::String (m.number), juce::Rectangle<float> (a->x + 7.0f, a->y - 16.0f, 24.0f, 14.0f), juce::Justification::centredLeft);
        }
    }
}

juce::MouseCursor SoundMap3DView::getMouseCursor()
{
    return pick_ != PickMode::None ? juce::MouseCursor::CrosshairCursor : juce::MouseCursor::NormalCursor;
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
    for (const auto& m : models_)   // (a model far away does not spread the grid beyond 100 m)
        if (m.mesh != nullptr)
            for (const auto& c : cornersOf (m)) extent = juce::jmax (extent, juce::jmin (100.0, juce::jmax (std::abs (c.x), std::abs (c.y))));
    const double step = extent < 2.5 ? 0.5 : extent <= 30.0 ? 1.0 : 5.0;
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

void SoundMap3DView::drawSurface (juce::Graphics& g)
{
    if (! scene_.surface || scene_.surface->nu <= 0 || scene_.surface->nv <= 0) return;
    const auto& sf = *scene_.surface;
    const float w = (float) getWidth(), h = (float) getHeight();
    const double du = sf.halfU / sf.nu, dv = sf.halfV / sf.nv;   // half a cell
    // one path per colour step: neighbouring cells of a step fill as one shape (no seams between them)
    constexpr int kSteps = 64;
    std::vector<juce::Path> paths ((size_t) kSteps);
    const double span = juce::jmax (1e-9, scene_.hi - scene_.lo);
    for (int iv = 0; iv < sf.nv; ++iv)
        for (int iu = 0; iu < sf.nu; ++iu)
        {
            const size_t i = (size_t) iv * (size_t) sf.nu + (size_t) iu;
            if (i >= sf.valid.size() || ! sf.valid[i]) continue;
            const auto c = sf.cellCentre (iu, iv);
            const sc::soundmap::Vec3 corners[] = { c - sf.u * du - sf.v * dv, c + sf.u * du - sf.v * dv,
                                                   c + sf.u * du + sf.v * dv, c - sf.u * du + sf.v * dv };
            juce::Point<float> at[4];
            bool ok = true;
            for (int k = 0; k < 4 && ok; ++k)
            {
                const auto p = camera_.project (corners[k], w, h);
                ok = p.has_value();
                if (ok) at[k] = *p;
            }
            if (! ok) continue;
            // half a pixel larger on every side: neighbouring steps overlap instead of leaving a seam
            const auto mid = (at[0] + at[1] + at[2] + at[3]) * 0.25f;
            for (auto& p : at)
            {
                const auto d = p - mid;
                const float len = d.getDistanceFromOrigin();
                if (len > 1.0e-3f) p += d * (0.7f / len);
            }
            const double t = juce::jlimit (0.0, 1.0, ((double) sf.values[i] - scene_.lo) / span);
            paths[(size_t) juce::jlimit (0, kSteps - 1, (int) (t * kSteps))]
                .addQuadrilateral (at[0].x, at[0].y, at[1].x, at[1].y, at[2].x, at[2].y, at[3].x, at[3].y);
        }
    // opaque on a picture of its own, then laid on the view see-through as one (the phone's 0.85)
    // (at the screen's pixel density, sharp on a high-resolution display)
    // (only where it is drawn, at the screen's pixel density: sharp on a high-resolution display)
    juce::Rectangle<float> drawn;
    for (const auto& path : paths)
        if (! path.isEmpty()) drawn = drawn.isEmpty() ? path.getBounds() : drawn.getUnion (path.getBounds());
    const auto area = drawn.getSmallestIntegerContainer().expanded (1).getIntersection (getLocalBounds());
    if (! area.isEmpty())
    {
        const float density = juce::jlimit (1.0f, 4.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
        juce::Image picture (juce::Image::ARGB, juce::jmax (1, juce::roundToInt ((float) area.getWidth() * density)),
                             juce::jmax (1, juce::roundToInt ((float) area.getHeight() * density)), true);
        {
            juce::Graphics pg (picture);
            pg.addTransform (juce::AffineTransform::translation ((float) -area.getX(), (float) -area.getY()).scaled (density));
            for (int b = 0; b < kSteps; ++b)
                if (! paths[(size_t) b].isEmpty())
                {
                    pg.setColour (colourFor ((b + 0.5) / kSteps));
                    pg.fillPath (paths[(size_t) b]);
                }
        }
        // cut where an opaque 3D model stands in front of the plane
        if (! models_.empty())
        {
            updateModelFrame (-1.0f);
            if (frame_.width > 0 && ! frame_.empty())
            {
                const auto axes = camera_.axes();
                const auto eye = camera_.eye();
                const double f = juce::jmax (1.0e-9, focalPx()), s = f / juce::jmax (1.0e-3, camera_.distance);
                const auto normal = sf.u.cross (sf.v);
                const juce::Image::BitmapData bd (picture, juce::Image::BitmapData::readWrite);
                for (int y = 0; y < picture.getHeight(); ++y)
                    for (int x = 0; x < picture.getWidth(); ++x)
                    {
                        auto* px = reinterpret_cast<juce::PixelARGB*> (bd.getPixelPointer (x, y));
                        if (px->getAlpha() == 0) continue;
                        const double cx = area.getX() + (x + 0.5) / density, cy = area.getY() + (y + 0.5) / density;
                        const int fx = (int) (cx * frameDensity_), fy = (int) (cy * frameDensity_);
                        if (! frame_.inside (fx, fy)) continue;
                        const float nearest = frame_.depth[(size_t) frame_.index (fx, fy)];
                        if (! (nearest < sc::raster::Frame::kNone)) continue;
                        // the plane's depth there: the line of sight meets it
                        const double dx = cx - 0.5 * getWidth(), dy = 0.5 * getHeight() - cy;
                        const auto origin = camera_.perspective ? eye : eye + axes.right * (dx / s) + axes.up * (dy / s);
                        const auto dir = camera_.perspective ? axes.forward + axes.right * (dx / f) + axes.up * (dy / f) : axes.forward;
                        const double den = dir.dot (normal);
                        if (std::abs (den) < 1.0e-12) continue;
                        const double depth = (sf.origin - origin).dot (normal) / den;
                        if ((double) nearest < depth - juce::jmax (0.002, 0.001 * depth)) px->setARGB (0, 0, 0, 0);
                    }
            }
        }
        g.setOpacity (0.85f);
        g.drawImageTransformed (picture, juce::AffineTransform::scale (1.0f / density).translated ((float) area.getX(), (float) area.getY()));
        g.setOpacity (1.0f);
    }
    // the plane's edge, so it shows where it holds no value too
    const sc::soundmap::Vec3 edge[] = { sf.origin - sf.u * sf.halfU - sf.v * sf.halfV, sf.origin + sf.u * sf.halfU - sf.v * sf.halfV,
                                        sf.origin + sf.u * sf.halfU + sf.v * sf.halfV, sf.origin - sf.u * sf.halfU + sf.v * sf.halfV };
    g.setColour (kInk.withAlpha (0.45f));
    for (int k = 0; k < 4; ++k)
    {
        // in pieces, so that a part behind the eye drops out alone
        constexpr int pieces = 16;
        for (int j = 0; j < pieces; ++j)
        {
            const auto a = edge[k] + (edge[(k + 1) % 4] - edge[k]) * ((double) j / pieces);
            const auto b = edge[k] + (edge[(k + 1) % 4] - edge[k]) * ((double) (j + 1) / pieces);
            const auto pa = camera_.project (a, w, h), pb = camera_.project (b, w, h);
            if (pa && pb) g.drawLine ({ *pa, *pb }, 1.0f);
        }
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
    drawModels (g);    // they cut the Surface; the tags and takes behind them are drawn faint
    drawSurface (g);   // under the tags and the takes: they stay in view
    constexpr float kHidden = 0.3f;   // a tag's or a take's opacity behind an opaque model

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
            const float dim = hiddenByModel (t.mapFromTag.t) ? kHidden : 1.0f;
            const auto ink = [dim] (juce::Colour c) { return c.withMultipliedAlpha (dim); };
            const double half = 0.5 * scene_.tagSizeM;
            // the printed face looks along the tag's z (x right, y up as printed)
            const bool facing = t.mapFromTag.R.col (2).dot (eye - t.mapFromTag.t) > 0.0;
            const auto board = quad (t.mapFromTag, half * 1.25);
            if (! board) continue;
            const auto bounds = board->getBounds();
            if (! facing)
            {
                g.setColour (ink (juce::Colour (120, 120, 128)));
                g.fillPath (*board);
                g.setColour (ink (kLine));
                g.strokePath (*board, juce::PathStrokeType (1.0f));
            }
            else
            {
                g.setColour (ink (juce::Colours::white));
                g.fillPath (*board);
                if (const auto black = quad (t.mapFromTag, half)) { g.setColour (ink (juce::Colours::black)); g.fillPath (*black); }
                if (const auto inner = quad (t.mapFromTag, half * 0.62)) { g.setColour (ink (juce::Colours::white)); g.fillPath (*inner); }
                if (bounds.getHeight() > 28.0f)   // close enough to read its number on it
                {
                    g.setColour (ink (juce::Colours::black));
                    g.setFont (juce::FontOptions (juce::jmin (16.0f, bounds.getHeight() * 0.32f), juce::Font::bold));
                    g.drawText (juce::String (t.id), bounds, juce::Justification::centred);
                }
            }
            if (labels_)
            {
                g.setColour (ink (kTag));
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
        const float dim = hiddenByModel (p.position) ? kHidden : 1.0f;
        const auto ink = [dim] (juce::Colour c) { return c.withMultipliedAlpha (dim); };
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
            g.setColour (ink (colour));
            g.fillPath (shape);
            g.setColour (ink (kViewBg.withAlpha (0.8f)));
            g.strokePath (shape, juce::PathStrokeType (1.0f));
        }
        else
        {
            g.setColour (ink (kViewBg));
            g.fillPath (shape);
            g.setColour (ink (colour));
            g.strokePath (shape, juce::PathStrokeType (2.2f));
        }
        if (p.kind == PointKind::Reverb)   // a ring around the reverberation takes
        {
            g.setColour (ink (kInk.withAlpha (0.7f)));
            g.drawEllipse (box.expanded (2.5f), 1.0f);
        }
        if (p.number == selected_)
        {
            g.setColour (kSelected);
            g.drawEllipse (box.expanded (5.0f), 2.0f);
        }
        if (labels_ || p.number == selected_)
        {
            g.setColour (p.number == selected_ ? kSelected : ink (kInk.withAlpha (0.85f)));
            g.setFont (juce::FontOptions (12.0f));
            g.drawText ("P" + juce::String (p.number), juce::Rectangle<float> (s->x + r + 3.0f, s->y - 8.0f, 60.0f, 16.0f),
                        juce::Justification::centredLeft);
        }
    }

    drawPairMarks (g);
    drawLegend (g);
    g.setColour (kDim);
    g.setFont (juce::FontOptions (12.0f));
    if (scene_.note.isNotEmpty())
        g.drawFittedText (scene_.note, getLocalBounds().reduced (10, 8).withTrimmedRight (170).removeFromTop (32),
                          juce::Justification::topLeft, 2);
    juce::String help ("Drag: turn   Shift+drag or right drag: move   Wheel or pinch: zoom   Double-click: fit");
    if (! models_.empty())
       #if JUCE_MAC
        help << "   Cmd+drag a model: move it (with Shift: up and down)";
       #else
        help << "   Ctrl+drag a model: move it (with Shift: up and down)";
       #endif
    g.drawText (help, getLocalBounds().reduced (10, 6).removeFromBottom (16), juce::Justification::bottomLeft);

    if (pick_ != PickMode::None)
    {
        const juce::String text = pick_ == PickMode::ModelPoint
                                      ? "Click a point of the model (its corners and edges snap).   Right-click: cancel"
                                      : "Click a take, a tag or a spot of the floor.   Right-click: cancel";
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        const auto band = getLocalBounds().reduced (10, 0).withTrimmedTop (40).removeFromTop (24)
                              .withSizeKeepingCentre (juce::jmin (getWidth() - 20, 560), 24).toFloat();
        g.setColour (juce::Colours::black.withAlpha (0.7f));
        g.fillRoundedRectangle (band, 4.0f);
        g.setColour (juce::Colour (0, 200, 255));
        g.drawFittedText (text, band.toNearestInt().reduced (8, 0), juce::Justification::centred, 1);
    }
}

void SoundMap3DView::mouseDown (const juce::MouseEvent& e)
{
    dragStart_ = camera_;
    dragged_ = false;
    moving_ = -1;
    // Ctrl (Cmd) + drag on a model moves it (with Shift: up and down)
    if (pick_ == PickMode::None && e.mods.isCommandDown() && ! e.mods.isPopupMenu())
        startModelMove (e.position, e.mods.isShiftDown());
}

void SoundMap3DView::mouseDrag (const juce::MouseEvent& e)
{
    const auto d = e.getOffsetFromDragStart().toDouble();
    if (! dragged_ && d.getDistanceFromOrigin() < 3.0) return;
    dragged_ = true;
    if (moving_ >= 0)
    {
        moveModelTo (e.position);
        return;
    }
    interacting_ = true;   // the models drawn faster while the view turns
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
    if (std::exchange (interacting_, false)) repaint();   // the models at full density again
    if (moving_ >= 0)
    {
        const int id = std::exchange (moving_, -1);
        if (dragged_ && onModelMoveEnded) onModelMoveEnded (id);
        return;
    }
    if (dragged_) return;
    if (pick_ != PickMode::None)
    {
        if (e.mods.isPopupMenu())
        {
            setPickMode (PickMode::None);
            if (onPickCancelled) onPickCancelled();
        }
        else if (const auto picked = pickAt (e.position))
        {
            setPickMode (PickMode::None);
            if (onPicked) onPicked (*picked);
        }
        return;
    }
    if (e.mods.isPopupMenu()) return;
    int n = pointAt (e.position);
    // a model, unless a take in view is drawn there (a take behind an opaque model gives way to it)
    if (const auto hit = modelAt (e.position))
    {
        bool takeInView = false;
        for (const auto& q : scene_.points)
            if (q.number == n) takeInView = ! hiddenByModel (q.position);
        if (! takeInView)
        {
            setChosenModel (hit->id);
            if (onModelPicked) onModelPicked (hit->id);
            return;
        }
    }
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
namespace
{
/** The bar between the 3D view and the list (the shared separator style): drag it to give one
    of them more room. Reports the drag's horizontal distance from where it started. */
class ListSeparator : public juce::Component, public juce::SettableTooltipClient
{
public:
    std::function<void()> onPress;
    std::function<void (int dx)> onDrag;

    void paint (juce::Graphics& g) override { sc::ui::drawSplitterGrip (g, getLocalBounds().toFloat(), true); }
    juce::MouseCursor getMouseCursor() override { return juce::MouseCursor::LeftRightResizeCursor; }
    void mouseDown (const juce::MouseEvent&) override { if (onPress) onPress(); }
    void mouseDrag (const juce::MouseEvent& e) override { if (onDrag) onDrag (e.getDistanceFromDragStartX()); }
};

const char* const kQuantityTip = "What colours the takes: their sound level, or a value of the reverberation measured "
                                 "on the reverberation takes. Hover a choice in the open list for what it means.";
const char* const kBandTip = "The frequency band the values are read in: for the level, LAeq, LZeq or a 1/3 octave; for "
                             "T20, EDT and C50, an octave band or the whole response. The strongest reflection is always "
                             "read on the whole response.";
const char* const kDisplayTip = "3D: each take is a coloured point. Surface: a plane coloured by the values interpolated "
                                "between the takes too, as on the phone's map; turn and move it with Tilt, Turn and Offset.";
} // namespace

SoundMapViewer::SoundMapViewer() : juce::Thread ("Sound map unpacking")
{
    using sc::soundmap::Quantity;
    using sc::soundmap::Display;
    setComponentID ("sound-map-viewer");
    for (auto q : { Quantity::Level, Quantity::T20, Quantity::Edt, Quantity::C50, Quantity::Reflection })
        quantityBox_.addItem (sc::soundmap::quantityName (q), (int) q + 1);
    quantityBox_.setSelectedId ((int) quantity_ + 1, juce::dontSendNotification);
    quantityBox_.onChange = [this] { setQuantity ((Quantity) (quantityBox_.getSelectedId() - 1)); };
    quantityBox_.itemTip = [] (int id) { return sc::soundmap::quantityTip ((Quantity) juce::jlimit (0, 4, id - 1)); };
    bandBox_.onChange = [this]
    {
        const int i = bandBox_.getSelectedItemIndex();
        if (juce::isPositiveAndBelow (i, (int) bands_.size())) setBand (bands_[(size_t) i]);
    };
    bandBox_.itemTip = [this] (int id)
    {
        return juce::isPositiveAndBelow (id - 1, (int) bands_.size()) ? sc::soundmap::bandTip (quantity_, bands_[(size_t) (id - 1)]) : juce::String();
    };
    displayBox_.addItem ("3D", 1);
    displayBox_.addItem ("Surface", 2);
    displayBox_.setSelectedId (1, juce::dontSendNotification);
    displayBox_.onChange = [this] { setDisplay (displayBox_.getSelectedId() == 2 ? Display::Surface : Display::Points); };
    displayBox_.itemTip = [] (int id)
    {
        return id == 2 ? juce::String ("Surface: a plane through the takes, coloured by the values interpolated between them "
                                       "as on the phone's map (levels averaged as energy). Horizontal and centred first; Tilt, "
                                       "Turn and Offset move it, Top, Front and Side put it across an axis. It stays empty "
                                       "far from the takes.")
                       : juce::String ("3D: each take is a point coloured by its value.");
    };
    displayBox_.setTooltip (kDisplayTip);

    for (auto* l : { &quantityLabel_, &bandLabel_, &displayLabel_, &tiltLabel_, &turnLabel_, &offsetLabel_, &info_, &status_ })
    {
        l->setColour (juce::Label::textColourId, kInk);
        l->setFont (juce::FontOptions (13.0f));
        addAndMakeVisible (*l);
    }
    quantityLabel_.setTooltip (kQuantityTip);
    bandLabel_.setTooltip (kBandTip);
    displayLabel_.setTooltip (kDisplayTip);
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

    // the Surface's plane
    tilt_.setRange (0.0, 90.0, 1.0);
    tilt_.setTextValueSuffix (" deg");
    tilt_.setTooltip ("How far the plane leans from horizontal: 0 deg lies flat, 90 deg stands upright.");
    turn_.setRange (-180.0, 180.0, 1.0);
    turn_.setTextValueSuffix (" deg");
    turn_.setTooltip ("Which way the plane leans, seen from above (from +x toward +y): at 90 deg of Tilt, 0 deg faces x "
                      "(as Side shows it) and 90 deg faces y (as Front shows it).");
    offset_.setRange (-planeReach_, planeReach_, 0.01);
    offset_.setTextValueSuffix (" m");
    offset_.setTooltip ("Moves the plane along its normal, in metres from the middle of the takes (0: centred).");
    for (auto* sl : { &tilt_, &turn_, &offset_ })
    {
        sl->setSliderStyle (juce::Slider::LinearHorizontal);
        sl->setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 20);
        sl->setColour (juce::Slider::textBoxTextColourId, kInk);
        sl->setDoubleClickReturnValue (true, 0.0);
        addChildComponent (*sl);
    }
    tilt_.onValueChange = [this] { auto p = plane_; p.tiltDeg = tilt_.getValue(); setPlane (p); };
    turn_.onValueChange = [this] { auto p = plane_; p.turnDeg = turn_.getValue(); setPlane (p); };
    offset_.onValueChange = [this] { auto p = plane_; p.offset = offset_.getValue(); setPlane (p); };
    for (auto* l : { &tiltLabel_, &turnLabel_, &offsetLabel_ }) l->setVisible (false);

    open_.onClick = [this] { chooseMap(); };
    view3dButton_.onClick = [this] { showPreset (SoundMap3DView::Preset::Perspective); };
    topButton_.onClick = [this] { showPreset (SoundMap3DView::Preset::Top); };
    frontButton_.onClick = [this] { showPreset (SoundMap3DView::Preset::Front); };
    sideButton_.onClick = [this] { showPreset (SoundMap3DView::Preset::Side); };
    analyse_.onClick = [this] { analyseSelectedTake(); };

    auto separator = std::make_unique<ListSeparator>();
    separator->setTooltip ("Drag to share the room between the view and the list of takes.");
    auto dragStart = std::make_shared<int> (0);
    separator->onPress = [this, dragStart] { *dragStart = listWidth(); };
    separator->onDrag = [this, dragStart] (int dx) { setListWidth (*dragStart - dx); };
    separator_ = std::move (separator);

    for (auto* c : std::initializer_list<juce::Component*> { &quantityBox_, &bandBox_, &displayBox_, &open_, &view3dButton_, &topButton_,
                                                             &frontButton_, &sideButton_, &analyse_, &table_, &view3d_, separator_.get() })
        addAndMakeVisible (*c);
    view3dButton_.setTooltip ("Look from above and aside, the whole map in view");
    topButton_.setTooltip ("Look straight down: x to the right, y up (with the Surface: a horizontal plane, centred)");
    frontButton_.setTooltip ("Look along +y: x to the right, z up (with the Surface: an upright plane facing y, centred)");
    sideButton_.setTooltip ("Look along -x: y to the right, z up (with the Surface: an upright plane facing x, centred)");
    view3d_.onPointPicked = [this] (int n) { select (n); };

    // beside the view: the takes' list or the Models tab
    modelsPane_ = std::make_unique<SoundMapModelsPane> (view3d_);
    addChildComponent (*modelsPane_);
    modelsPane_->onWantsShowing = [this] { showModelsTab (true); };
    for (auto* b : { &takesTab_, &modelsTab_ })
    {
        b->setClickingTogglesState (true);
        b->setRadioGroupId (0x5d3a);
        b->setColour (juce::TextButton::buttonOnColourId, juce::Colour (45, 116, 218).withAlpha (0.75f));
        addAndMakeVisible (*b);
    }
    takesTab_.setToggleState (true, juce::dontSendNotification);
    takesTab_.setTooltip ("The takes of the map: where they are and their values.");
    modelsTab_.setTooltip ("3D models placed in the map (STEP, STL, OBJ): add them, move, turn and scale them, or align them "
                           "on the takes and tags by pairs of points.");
    takesTab_.onClick = [this] { showModelsTab (false); };
    modelsTab_.onClick = [this] { showModelsTab (true); };

    table_.setModel (this);
    table_.setColour (juce::ListBox::backgroundColourId, kPanel);
    table_.setRowHeight (20);
    table_.setTooltip ("Right-click a take: Open Take, Reverberation Analysis..., Open Containing Folder, Copy Full Filename. Double-click opens it.");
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
    updateTips();
    syncPlaneControls();
    updateInfo();
}

SoundMapViewer::~SoundMapViewer()
{
    stopThread (20000);
    table_.setModel (nullptr);
    modelsPane_.reset();   // before the view it draws in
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
    mapComing_ = true;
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
        safe->mapComing_ = false;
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
        else safe->pendingModels_.clear();   // no map: the models dropped for it go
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
    updateTips();
    centrePlane();

    int counts[4] = {}, unlocated = 0, missing = 0, grid = 0, tracked = 0, placed = 0;
    for (const auto& q : project_->points)
    {
        if (q.pending) continue;
        ++counts[kindIndex (q.kind)];
        if (! q.located) ++unlocated;
        if (q.placement == Placement::Grid) ++grid;
        if (q.placement == Placement::Ar) ++tracked;   // issue #149: the phone's own tracking
        if (project_->hasPosition (q)) ++placed;
        if (sc::soundmap::takeFile (*project_, q) == juce::File()) ++missing;
    }
    juce::String s;
    s << project_->name << ": " << (int) project_->map.tags.size() << " tags, " << counts[0] << (counts[0] == 1 ? " map point" : " map points");
    if (counts[3] > 0) s << ", " << counts[3] << (counts[3] == 1 ? " reverberation take" : " reverberation takes");
    if (counts[1] > 0) s << ", " << counts[1] << " background";
    if (counts[2] > 0) s << ", " << counts[2] << " reference";
    s << ".";
    if (grid > 0) s << " " << grid << (grid == 1 ? " take is on a grid spot." : " takes are on grid spots.");
    if (tracked > 0) s << " " << tracked << (tracked == 1 ? " take was placed" : " takes were placed")
                       << " by the phone's tracking (AR, origin where it started).";
    if (! project_->map.built && placed == 0) s << " The map was not built on the phone: nothing has a position.";
    else if (unlocated > 0) s << " " << unlocated << (unlocated == 1 ? " take has" : " takes have") << " no position.";
    if (missing > 0) s << " " << missing << (missing == 1 ? " WAV is" : " WAVs are") << " not in the map.";
    if (! project_->map.warnings.isEmpty()) s << " " << project_->map.warnings[0];
    s << "\n" << folder.getFullPathName();
    status_.setText (s, juce::dontSendNotification);

    rebuild (true);
    updateInfo();
    // its 3D models (models.json), and the model files that waited for a map
    modelsPane_->setMapFolder (folder);
    if (! pendingModels_.isEmpty())
    {
        const auto waiting = pendingModels_;
        pendingModels_.clear();
        addModelFiles (waiting);
    }
    if (onMapChanged) onMapChanged (project_->name);
    return true;
}

void SoundMapViewer::showModelsTab (bool on)
{
    if (! on) modelsPane_->cancelPick();
    modelsShown_ = on;
    takesTab_.setToggleState (! on, juce::dontSendNotification);
    modelsTab_.setToggleState (on, juce::dontSendNotification);
    table_.setVisible (! on);
    info_.setVisible (! on);
    modelsPane_->setVisible (on);
    resized();
}

void SoundMapViewer::addModelFiles (const juce::Array<juce::File>& files)
{
    if (files.isEmpty()) return;
    if (! project_ || isUnpacking() || mapComing_)
    {
        for (const auto& f : files) pendingModels_.addIfNotAlreadyThere (f);
        status_.setText (juce::String (pendingModels_.size()) + (pendingModels_.size() == 1 ? " model waits" : " models wait")
                             + " for a sound map: they are placed in the map opened next.",
                         juce::dontSendNotification);
        if (! isUnpacking() && ! mapComing_) chooseMap();
        return;
    }
    showModelsTab (true);
    for (const auto& f : files) modelsPane_->addModel (f);
}

bool SoundMapViewer::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& path : files)
    {
        const juce::File f (path);
        if (sc::model3d::isModelFile (f) || f.getFileName().equalsIgnoreCase ("project.json")
            || (f.hasFileExtension ("zip") && sc::soundmap::isSoundMapZip (f)))
            return true;
    }
    return false;
}

void SoundMapViewer::filesDropped (const juce::StringArray& files, int, int)
{
    juce::Array<juce::File> models;
    juce::File map;
    for (const auto& path : files)
    {
        const juce::File f (path);
        if (sc::model3d::isModelFile (f)) models.add (f);
        else if (map == juce::File() && (f.getFileName().equalsIgnoreCase ("project.json")
                                         || (f.hasFileExtension ("zip") && sc::soundmap::isSoundMapZip (f))))
            map = f;
    }
    if (map != juce::File())
    {
        // the models go into the map dropped with them, once it is open (SoundMapViewer::load)
        for (const auto& f : models) pendingModels_.addIfNotAlreadyThere (f);
        openMapAsync (map);
        return;
    }
    addModelFiles (models);
}

void SoundMapViewer::fillBands()
{
    using sc::soundmap::Quantity;
    bands_.clear();
    std::set<double> found;
    bool levels = false, aWeighted = false;   // accelerometer takes (issue #229) have no LAeq
    if (project_)
        for (const auto& p : project_->points)
        {
            if (p.pending) continue;
            if (quantity_ == Quantity::Level && p.kind != PointKind::Reverb)
                for (double hz : p.levels.centresHz) found.insert (nominalFor (hz));
            if (p.levels.valid()) { levels = true; aWeighted = aWeighted || p.levels.laeq > -250.0; }
            if (quantity_ != Quantity::Level && quantity_ != Quantity::Reflection)
                for (const auto& r : p.reverb)
                    if (r.hz > 0.0) found.insert (r.hz);
        }
    if (quantity_ == Quantity::Level) bands_ = aWeighted || ! levels ? std::vector<double> { -1.0, 0.0 } : std::vector<double> { 0.0 };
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
    updateTips();
    rebuild (false);
    updateInfo();
}

void SoundMapViewer::setBand (double b)
{
    band_ = b;
    fillBands();
    updateTips();
    rebuild (false);
    updateInfo();
}

void SoundMapViewer::updateTips()
{
    // the closed boxes: what the setting is, then what the current choice means
    quantityBox_.setTooltip (juce::String (kQuantityTip) + "\n\n" + sc::soundmap::quantityTip (quantity_));
    bandBox_.setTooltip (juce::String (kBandTip) + "\n\n" + sc::soundmap::bandTip (quantity_, band_));
}

void SoundMapViewer::setDisplay (sc::soundmap::Display d)
{
    display_ = d;
    displayBox_.setSelectedId (d == sc::soundmap::Display::Surface ? 2 : 1, juce::dontSendNotification);
    const bool surface = d == sc::soundmap::Display::Surface;
    for (auto* c : std::initializer_list<juce::Component*> { &tiltLabel_, &tilt_, &turnLabel_, &turn_, &offsetLabel_, &offset_ })
        c->setVisible (surface);
    resized();
    rebuild (false);
}

void SoundMapViewer::setPlane (const sc::soundmap::Plane& p)
{
    plane_ = p;
    plane_.tiltDeg = juce::jlimit (0.0, 90.0, plane_.tiltDeg);
    plane_.offset = juce::jlimit (-planeReach_, planeReach_, plane_.offset);
    syncPlaneControls();
    if (display_ == sc::soundmap::Display::Surface) rebuild (false);
}

void SoundMapViewer::centrePlane()
{
    // the middle of the takes with a position (else of the tags): the plane's default place
    sc::soundmap::Vec3 lo { 1e300, 1e300, 1e300 }, hi { -1e300, -1e300, -1e300 };
    const auto grow = [&lo, &hi] (const sc::soundmap::Vec3& v)
    {
        lo = { juce::jmin (lo.x, v.x), juce::jmin (lo.y, v.y), juce::jmin (lo.z, v.z) };
        hi = { juce::jmax (hi.x, v.x), juce::jmax (hi.y, v.y), juce::jmax (hi.z, v.z) };
    };
    if (project_)
    {
        for (const auto& p : project_->points)
            if (! p.pending && project_->hasPosition (p)) grow (p.position);
        if (lo.x > hi.x && project_->map.built)
            for (const auto& [id, pose] : project_->map.tags) grow (pose.t);
    }
    if (lo.x > hi.x) lo = hi = {};
    plane_.centre = (lo + hi) * 0.5;
    plane_.offset = 0.0;
    planeReach_ = juce::jmax (1.0, std::ceil ((0.5 * (hi - lo).norm() + 0.5) * 10.0) / 10.0);
    syncPlaneControls();
}

void SoundMapViewer::syncPlaneControls()
{
    offset_.setRange (-planeReach_, planeReach_, 0.01);
    tilt_.setValue (plane_.tiltDeg, juce::dontSendNotification);
    turn_.setValue (plane_.turnDeg, juce::dontSendNotification);
    offset_.setValue (plane_.offset, juce::dontSendNotification);
}

void SoundMapViewer::showPreset (SoundMap3DView::Preset preset)
{
    using P = SoundMap3DView::Preset;
    if (display_ == sc::soundmap::Display::Surface && preset != P::Perspective)
    {
        auto p = plane_;
        p.offset = 0.0;
        p.tiltDeg = preset == P::Top ? 0.0 : 90.0;
        p.turnDeg = preset == P::Front ? 90.0 : 0.0;   // Front: facing y; Side (and Top): x
        plane_ = p;
        syncPlaneControls();
        rebuild (false);
    }
    view3d_.showPreset (preset);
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
            if (! pr.hasPosition (p)) continue;   // the tags' map, or a grid spot (issue #149)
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
        // (a grid's heights are from the floor: z = 0 there)
        s.floorZ = pr.settings.tagCentreHeightCm > 0.0
                   || pr.settings.placement == Placement::Grid
                   || tagsLieFlat ? 0.0 : (lowest < 1e300 ? lowest - 0.1 : 0.0);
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
        computeSurface (s);
        if (s.surface)
            for (size_t i = 0; i < s.surface->values.size(); ++i)
                if (s.surface->valid[i])
                {
                    lo = juce::jmin (lo, (double) s.surface->values[i]);
                    hi = juce::jmax (hi, (double) s.surface->values[i]);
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

void SoundMapViewer::computeSurface (SoundMap3DView::Scene& s)
{
    using sc::soundmap::Quantity;
    surfaceSources_ = 0;
    if (display_ != sc::soundmap::Display::Surface || ! project_) return;
    const auto& pr = *project_;
    const bool levels = quantity_ == Quantity::Level;
    bool anyPlaced = false;
    for (const auto& p : pr.points) anyPlaced = anyPlaced || (! p.pending && pr.hasPosition (p));
    if (! anyPlaced)
    {
        s.note = "No surface: no take has a position (the map was not built on the phone).";
        return;
    }
    // the values it is interpolated from: the phone's map takes only (levels: the map points with a
    // checked position, in the map's unit, at least 3 dB above the background; else the
    // reverberation takes with a value)
    const auto unit = pr.mapUnit();
    std::vector<scm::smap::SpaceInterpolator::P3> xyz;
    std::vector<double> values;
    for (const auto& p : pr.points)
    {
        if (p.pending || ! pr.hasPosition (p)) continue;
        const auto v = sc::soundmap::valueOf (p, quantity_, band_);
        if (! v) continue;
        if (levels ? (p.kind != PointKind::Point || ! p.good() || p.levels.unit != unit || pr.snrDb (p, band_) < 3.0)
                   : p.kind != PointKind::Reverb)
            continue;
        xyz.push_back ({ p.position.x, p.position.y, p.position.z });
        values.push_back (v->first);
    }
    if (xyz.size() < 3)
    {
        s.note = levels ? "No surface: it needs 3 map points or more with a checked position and a level in this band."
                        : "No surface: it needs 3 reverberation takes or more with a value in this band.";
        return;
    }
    const scm::smap::SpaceInterpolator interp (xyz, values, levels);

    // the plane spans every take with a position, 0.4 m beyond as on the phone's map
    SoundMap3DView::Surface sf;
    std::tie (sf.u, sf.v) = plane_.axes();
    sf.origin = plane_.origin();
    sf.halfU = sf.halfV = 0.5;
    for (const auto& p : pr.points)
        if (! p.pending && pr.hasPosition (p))
        {
            const auto d = p.position - sf.origin;
            sf.halfU = juce::jmax (sf.halfU, std::abs (d.dot (sf.u)) + 0.4);
            sf.halfV = juce::jmax (sf.halfV, std::abs (d.dot (sf.v)) + 0.4);
        }
    sf.nu = juce::jlimit (8, 96, (int) std::ceil (2.0 * sf.halfU / 0.05));
    sf.nv = juce::jlimit (8, 96, (int) std::ceil (2.0 * sf.halfV / 0.05));
    sf.values.assign ((size_t) (sf.nu * sf.nv), 0.0f);
    sf.valid.assign ((size_t) (sf.nu * sf.nv), 0);
    int filled = 0;
    for (int iv = 0; iv < sf.nv; ++iv)
        for (int iu = 0; iu < sf.nu; ++iu)
        {
            const auto c = sf.cellCentre (iu, iv);
            double value = 0.0;
            if (! interp.valueAt ({ c.x, c.y, c.z }, value)) continue;
            const size_t i = (size_t) iv * (size_t) sf.nu + (size_t) iu;
            sf.values[i] = (float) value;
            sf.valid[i] = 1;
            ++filled;
        }
    surfaceSources_ = (int) xyz.size();
    s.note = filled == 0 ? juce::String ("The plane passes too far from the takes: nothing to interpolate there (Offset moves it).")
                         : "Surface: interpolated from " + juce::String (surfaceSources_) + (levels ? " map points." : " reverberation takes.");
    s.surface = std::move (sf);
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
    analyse_.setEnabled (hasWav && p->kind == PointKind::Reverb);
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
    const bool at = project_->hasPosition (*p);
    switch (column)
    {
        case 1: return "P" + juce::String (p->number).paddedLeft ('0', 3);
        case 2: return kindName (p->kind);
        case 3: return at ? juce::String (p->position.x, 2) : juce::String ("-");
        case 4: return at ? juce::String (p->position.y, 2) : juce::String ("-");
        case 5: return at ? juce::String (p->position.z, 2) : juce::String ("-");
        case 6: return at && p->placement == Placement::Tags ? juce::String (juce::roundToInt (p->sigmaM * 1000.0)) : juce::String ("-");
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

int SoundMapViewer::pointOfRow (int row) const noexcept
{
    return juce::isPositiveAndBelow (row, (int) rows_.size()) ? rows_[(size_t) row] : -1;
}

juce::PopupMenu SoundMapViewer::takeMenu (int n) const
{
    juce::PopupMenu m;
    if (const auto* p = point (n))
    {
        const bool hasWav = sc::soundmap::takeFile (*project_, *p) != juce::File();
        m.addItem (menuOpenTake, "Open Take", hasWav);
        m.addItem (menuAnalyse, "Reverberation Analysis...", hasWav && p->kind == PointKind::Reverb);
        m.addSeparator();
        m.addItem (menuRevealTake, "Open Containing Folder", hasWav);
        m.addItem (menuCopyTakeName, "Copy Full Filename", hasWav);   // issue #315
    }
    if (project_) m.addItem (menuRevealMap, "Show Map Folder", true);
    else m.addItem (menuOpenMap, "Open Map...", true);
    return m;
}

bool SoundMapViewer::runTakeMenu (int item, int n)
{
    const auto reveal = [this] (const juce::File& f)
    {
        if (onReveal) onReveal (f);
        else sc::files::revealInFileBrowser (f);
        return true;
    };
    switch (item)
    {
        case menuOpenTake:
            select (n);
            return selected_ == n && openSelectedTake();
        case menuAnalyse:
            select (n);
            return selected_ == n && analyseSelectedTake();
        case menuRevealTake:
            if (const auto* p = point (n))
                if (const auto wav = sc::soundmap::takeFile (*project_, *p); wav != juce::File()) return reveal (wav);
            return false;
        case menuCopyTakeName:
            if (const auto* p = point (n))
                return sc::files::copyFullFilenames ({ sc::soundmap::takeFile (*project_, *p) }).isNotEmpty();
            return false;
        case menuRevealMap:
            return project_ && reveal (project_->folder.getChildFile ("project.json"));
        case menuOpenMap:
            chooseMap();
            return true;
        default:
            break;
    }
    return false;
}

void SoundMapViewer::showTakeMenu (int n)
{
    juce::Component::SafePointer<SoundMapViewer> safe (this);
    takeMenu (n).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&table_).withMousePosition(),
                                [safe, n] (int r) { if (safe != nullptr && r != 0) safe->runTakeMenu (r, n); });
}

void SoundMapViewer::cellClicked (int row, int, const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu()) return;
    const int n = pointOfRow (row);
    if (n != selected_) select (n);   // a right-click on another take picks it first
    showTakeMenu (n);
}

void SoundMapViewer::cellDoubleClicked (int row, int, const juce::MouseEvent&)
{
    select (pointOfRow (row));
    openSelectedTake();
}

void SoundMapViewer::backgroundClicked (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) showTakeMenu (-1);
}

int SoundMapViewer::listWidth() const noexcept
{
    const int room = getWidth() - 20 - sc::ui::kSplitterH - 2;   // the view keeps 160 px at least
    const int w = listWidth_ >= 0 ? listWidth_ : juce::jlimit (300, 470, room * 2 / 5);
    return juce::jmax (120, juce::jmin (w, room - 160));
}

void SoundMapViewer::setListWidth (int px)
{
    listWidth_ = juce::jmax (120, px);
    listWidth_ = listWidth();   // within what the panel's width allows now
    resized();
}

void SoundMapViewer::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
}

void SoundMapViewer::resized()
{
    auto r = getLocalBounds().reduced (10);
    // the controls flow in rows, wrapped where the panel is narrow; a label stays with its box
    struct Item { juce::Component* c; int width, gapAfter; bool withNext; };
    std::vector<Item> items {
        { &open_, 110, 14, false },
        { &quantityLabel_, 42, 0, true }, { &quantityBox_, 170, 10, false },
        { &bandLabel_, 40, 0, true }, { &bandBox_, 150, 10, false },
        { &displayLabel_, 56, 0, true }, { &displayBox_, 100, 14, false },
        { &view3dButton_, 52, 4, false }, { &topButton_, 52, 4, false }, { &frontButton_, 52, 4, false }, { &sideButton_, 52, 14, false },
        { &showPoints_, 104, 0, false }, { &showReverb_, 120, 0, false }, { &showBackground_, 104, 0, false }, { &showReference_, 104, 14, false },
        { &labels_, 72, 0, false }, { &perspective_, 110, 14, false },
    };
    if (display_ == sc::soundmap::Display::Surface)
        items.insert (items.end(), { { &tiltLabel_, 30, 0, true }, { &tilt_, 180, 12, false },
                                     { &turnLabel_, 36, 0, true }, { &turn_, 200, 12, false },
                                     { &offsetLabel_, 48, 0, true }, { &offset_, 200, 0, false } });
    constexpr int rowH = 24, rowGap = 6;
    int x = r.getX(), y = r.getY();
    for (size_t i = 0; i < items.size();)
    {
        size_t j = i;
        int groupW = items[i].width;
        while (items[j].withNext && j + 1 < items.size())
        {
            groupW += items[j].gapAfter + items[j + 1].width;
            ++j;
        }
        if (x > r.getX() && x + groupW > r.getRight())
        {
            x = r.getX();
            y += rowH + rowGap;
        }
        for (size_t k = i; k <= j; ++k)
        {
            items[k].c->setBounds (x, y, items[k].width, rowH);
            x += items[k].width + items[k].gapAfter;
        }
        i = j + 1;
    }
    r.setTop (y + rowH + rowGap);

    auto buttons = r.removeFromBottom (28);
    analyse_.setBounds (buttons.removeFromLeft (190));
    r.removeFromBottom (6);
    status_.setBounds (r.removeFromBottom (36));
    r.removeFromBottom (4);

    auto side = r.removeFromRight (listWidth());
    separator_->setBounds (r.removeFromRight (sc::ui::kSplitterH));
    r.removeFromRight (2);
    view3d_.setBounds (r);
    // the tabs over the side: the takes' list and its values, or the Models tab
    auto tabs = side.removeFromTop (24);
    const int tabW = juce::jmin (110, tabs.getWidth() / 2);
    takesTab_.setBounds (tabs.removeFromLeft (tabW));
    tabs.removeFromLeft (2);
    modelsTab_.setBounds (tabs.removeFromLeft (tabW));
    side.removeFromTop (4);
    modelsPane_->setBounds (side);
    info_.setBounds (side.removeFromBottom (86));
    side.removeFromBottom (6);
    table_.setBounds (side);
}
