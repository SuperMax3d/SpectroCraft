#pragma once
// SpectroCraft - triangle meshes drawn into a picture with a depth buffer, on the CPU: the 3D
// models of the Sound Map panel (include/Model3D.h). Lit from the eye (both sides of a face
// alike: a room is seen from inside too), each model in its colours, opaque or see-through (the
// nearest see-through surface over what lies behind it), outlined where the depth jumps, the
// chosen model ringed. The depth and the model at every pixel are kept for picking and for
// telling which takes a model hides. Rows are shared between threads (include/Parallel.h).
// No JUCE dependency.
#include "Mesh3D.h"
#include "SmMath.h"
#include <cstdint>
#include <limits>
#include <vector>

namespace sc::raster
{
using Vec3 = scm::smap::Vec3;
using Mat3 = scm::smap::Mat3;

/** How the scene is seen: the camera's frame, its projection, the picture's size. A point's
    depth is its distance in front of the eye along `forward`. */
struct View
{
    Vec3 eye, right { 1, 0, 0 }, up { 0, 0, 1 }, forward { 0, 1, 0 };   // unit axes
    bool perspective = true;
    double focal = 500.0;     // perspective: pixels per metre at 1 m; else pixels per metre
    double nearZ = 0.05;      // perspective: nothing nearer than this
    int width = 0, height = 0;

    /** The pixel (x right, y down, centre of the picture at width / 2) and depth of a point;
        false when it is not in front of the near plane (perspective). */
    bool project (const Vec3& p, double& x, double& y, double& depth) const noexcept;
    /** The point at a pixel and a depth. */
    Vec3 unproject (double x, double y, double depth) const noexcept;
};

/** One model to draw: its mesh's points go to m p + t (m: a turn times a scale). */
struct Item
{
    const mesh3d::Mesh* mesh = nullptr;
    Mat3 m;
    Vec3 t;
    uint32_t colour = 0xffb4b9c2;   // 0xAARRGGBB of the triangles without a colour
    float opacity = 1.0f;           // below 1: see-through
    int id = 0;                     // >= 0
    bool ringed = false;            // the chosen model: outlined
};

struct Frame
{
    int width = 0, height = 0;
    std::vector<uint32_t> pixels;   // premultiplied 0xAARRGGBB, row by row (0: nothing there)
    std::vector<float> depth;       // the nearest opaque surface's depth (infinity: none)
    std::vector<float> anyDepth;    // the nearest surface's, see-through or not
    std::vector<int32_t> anyId;     // its model's id (-1: none)
    int drawnX0 = 0, drawnY0 = 0, drawnX1 = 0, drawnY1 = 0;   // what was drawn (x1 <= x0: nothing)
    size_t triangles = 0;           // triangles drawn (in front of the eye)

    static constexpr float kNone = std::numeric_limits<float>::infinity();
    bool empty() const noexcept { return drawnX1 <= drawnX0 || drawnY1 <= drawnY0; }
    int index (int x, int y) const noexcept { return y * width + x; }
    bool inside (int x, int y) const noexcept { return x >= 0 && y >= 0 && x < width && y < height; }

    /** A vertex seen from the eye: camera coordinates, its pixel, its light (scratch). */
    struct Vertex { float x, y, z, sx, sy, light; };
    // scratch, kept between frames
    std::vector<Vertex> verts_;
    std::vector<uint32_t> tPixels_;
    std::vector<float> tDepth_;
};

/** Draws the items into `frame` (resized to the view; cleared first). */
void render (const View&, const std::vector<Item>&, Frame& frame);

/** Darkens or lightens a colour by a light level (0..~1.2). */
uint32_t shade (uint32_t argb, float light) noexcept;
} // namespace sc::raster
