#pragma once
// SpectroCraft - a 3D model read from a STEP file (.stp / .step; AP203, AP214, AP242) for the
// Sound Map panel: the B-rep solids' and shells' faces (planes, cylinders, cones, spheres, tori,
// B-splines, surfaces of revolution and extrusion: include/StepGeometry.h) tessellated, faceted
// shapes and AP242 triangulated ones too, placed by the assembly's transforms (products'
// NEXT_ASSEMBLY_USAGE_OCCURRENCE with CONTEXT_DEPENDENT_SHAPE_REPRESENTATION, mapped items), each
// part in its own length unit, in metres in the end, with the faces' colours (STYLED_ITEM; items
// marked INVISIBILITY left out). An item placed several times is tessellated once. No JUCE
// dependency.
#include "Mesh3D.h"
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace sc::step
{
struct ReadOptions
{
    /** The largest distance between the triangles and the true surface, as a fraction of the
        model's size (its bounding box's diagonal). */
    double relativeTolerance = 0.001;
    /** Triangles kept at most (a larger model is cut, with a warning). */
    size_t maxTriangles = 8'000'000;
};

struct ReadResult
{
    mesh3d::Mesh mesh;              // metres, in the file's axes
    std::string error;              // empty when the file was read
    std::string schema, name, originatingSystem;
    double lengthUnit = 0.001;      // metres per file unit (the first part's)
    int faces = 0;                  // faces tessellated
    int failedFaces = 0;            // faces that gave no triangle
    int instances = 0;              // shapes placed
    int skippedEntities = 0;        // instances the parser could not read
    std::vector<std::string> warnings;
};

/** Reads a STEP file's text. `progress` (0..1) is called now and then from the calling thread;
    returning false stops (error "Stopped."). */
ReadResult readText (std::string_view text, const ReadOptions& options = {},
                     const std::function<bool (double)>& progress = {});
} // namespace sc::step
