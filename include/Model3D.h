#pragma once
// SpectroCraft - 3D models placed in a sound map (the Sound Map panel's Models tab,
// include/SoundMapModels.h): a CAD model or a room's model shown with the takes, at the place,
// turn and size the user gives it. The files: STEP (.stp / .step: include/StepReader.h, its own
// unit), STL (binary or text) and OBJ (with its .mtl's colours), both without a unit (chosen; a
// guess at first). A model's Placement maps its file's coordinates into the map's metres: scaled
// (scale x unit), turned about the map's x, then y, then z axes, then moved; fitPlacement finds
// it from pairs of points (a point of the model, where it is in the map). The placed models of a
// map are listed in its folder's models.json, their files copied into its models folder, so they
// travel with the map. The mesh readers and the maths use no JUCE; the files use juce_core.
#include "Mesh3D.h"
#include "SmMath.h"
#include <JuceHeader.h>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sc::model3d
{
using Vec3 = scm::smap::Vec3;
using Mat3 = scm::smap::Mat3;

enum class Format { Unknown, Step, Stl, Obj };
Format formatOf (const juce::File&);
inline bool isModelFile (const juce::File& f) { return formatOf (f) != Format::Unknown; }
/** "*.stp;*.step;*.stl;*.obj", for a file chooser. */
const char* fileFilter() noexcept;

//==============================================================================
/** An STL file's triangles (binary, or text "solid ... facet ... vertex"). False with `error`. */
bool readStl (std::string_view data, mesh3d::Mesh& out, std::string& error);
/** An OBJ file's faces (polygons split into triangles; negative indices count back). `mtl` gives
    the text of a material library it names ("" when there is none): its Kd colours colour the
    faces. False with `error`. */
bool readObj (std::string_view text, mesh3d::Mesh& out, std::string& error,
              const std::function<std::string (const std::string&)>& mtl = {});
/** Normals for a mesh without them: shared where the faces meet at less than `creaseDeg`
    (smooth), apart across sharper edges (corners stay sharp). Vertices at the same place are
    merged first. */
void computeNormals (mesh3d::Mesh& m, double creaseDeg = 35.0);

/** A unit for a file without one, from its size: millimetres when the model spans more than 50
    of its units, else metres. */
double guessUnit (const mesh3d::Mesh&);

/** The units offered: metres per unit, and their names ("mm", "cm", "m", "in", "ft"). */
struct UnitChoice { double metres; const char* name; };
const std::vector<UnitChoice>& unitChoices();
/** "mm" for 0.001, else a number of metres ("0.3048 m" is shown as "ft"). */
juce::String unitName (double metres);

//==============================================================================
/** Where a model stands: its point p (in its file's units) goes to
    position + R (scale * unit * p), R turning about the map's x, then y, then z axes. */
struct Placement
{
    Vec3 position;             // metres
    Vec3 rotationDeg;          // about x, y, z (applied in that order)
    double scale = 1.0;
    double unitM = 0.001;      // metres per unit of the file

    double factor() const noexcept { return scale * unitM; }
    Mat3 rotation() const noexcept;
    Vec3 apply (const Vec3& p) const noexcept { return position + rotation() * (p * factor()); }
    /** The model's point at a place of the map. */
    Vec3 toModel (const Vec3& world) const noexcept;
    bool operator== (const Placement& o) const noexcept;
};

/** Angles (degrees, about x, then y, then z) of a rotation: Placement::rotation's inverse. */
Vec3 eulerDegrees (const Mat3& R) noexcept;
Mat3 rotationFromDegrees (const Vec3& deg) noexcept;

/** The placement that puts the model's points (its file's units) on the map's points (metres),
    least squares. One pair: the model moves (turn and scale kept). Two pairs, points on one line,
    or `upright`: it moves and turns about the vertical (its tilt kept). Three or more: it moves
    and turns freely. withScale (two pairs or more): its scale is fitted too. The unit is kept.
    Nothing when the pairs cannot give one (none, or two model points at the same place). `rms`:
    the distance left between the pairs (metres). */
std::optional<Placement> fitPlacement (const std::vector<Vec3>& model, const std::vector<Vec3>& map, bool withScale,
                                       const Placement& current, double* rms = nullptr, bool upright = false);

//==============================================================================
/** A model read from its file: the mesh in the file's units. */
struct Loaded
{
    mesh3d::Mesh mesh;
    double fileUnitM = 0.0;    // the unit the file gives (STEP), 0 when it gives none
    juce::String error;        // empty when it was read
    juce::String summary;      // "STEP AP214, 515 faces, 34 parts" ...
    juce::StringArray warnings;
};
/** Reads a model file. `progress` (0..1) is called now and then; false stops. */
Loaded load (const juce::File&, const std::function<bool (double)>& progress = {});

//==============================================================================
/** A pair of Align by points: a point of the model (its file's units) and where it is in the
    map (metres); either may be missing while it is being picked. */
struct PointPair
{
    std::optional<Vec3> model, map;
    bool complete() const noexcept { return model.has_value() && map.has_value(); }
};

/** A model of a map, as models.json lists it. */
struct Entry
{
    juce::String name;
    juce::String file;           // in the map's folder (models/<name>), or a full path
    Placement placement;
    juce::Colour colour { 0xffb4b9c2 };   // its faces without a colour of their own
    float opacity = 1.0f;        // 1: opaque; less: the takes inside show through
    bool visible = true;
    std::vector<PointPair> pairs;   // Align by points
    bool fitScale = false;          // its Scale too
    bool upright = true;            // and its Upright: turned about the vertical only
};

juce::File modelsJsonOf (const juce::File& mapFolder);
/** The models listed in a map's folder (none when it has no models.json). False with `error`
    when models.json cannot be read. */
bool loadEntries (const juce::File& mapFolder, std::vector<Entry>& out, juce::String& error);
bool saveEntries (const juce::File& mapFolder, const std::vector<Entry>&, juce::String& error);
/** An entry's file: in the map's folder, or its full path. */
juce::File fileOf (const juce::File& mapFolder, const Entry&);
/** Copies a model file into the map's models folder (under a name not used yet; a file already
    there with the same content is used again). The path to store: "models/<name>", or the
    file's full path when it cannot be copied (error says why). An OBJ's material library comes
    with it. */
juce::String storeInMap (const juce::File& mapFolder, const juce::File& source, juce::String& error);
} // namespace sc::model3d
