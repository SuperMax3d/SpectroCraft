#pragma once
// SpectroCraft - triangles for a 2D region (the STEP reader's faces in their surface's
// parameters, include/StepReader.h): a constrained Delaunay triangulation of the region bounded
// by closed polygons (even-odd: an outer boundary and its holes, in any orientation), with
// extra points inside (where a curved surface needs them). Points are inserted one by one with
// Lawson flips, the polygons' sides then forced in by flipping (Sloan), the triangles outside
// dropped. No JUCE dependency.
#include <array>
#include <vector>

namespace sc::tri
{
struct P2
{
    double x = 0.0, y = 0.0;
};

struct Result
{
    /** Counter-clockwise, indices into the points as given: every loop's points in order, then
        the extra points. A point equal to an earlier one is merged into it (not referenced). */
    std::vector<std::array<int, 3>> triangles;
    /** Polygon sides that could not be forced in (crossing another side). */
    int missedSides = 0;
};

/** The region inside `loops` (even-odd), triangulated with `extra` points (those outside it or
    on its boundary are left out by the caller: see BoundaryIndex). */
Result triangulate (const std::vector<std::vector<P2>>& loops, const std::vector<P2>& extra);

/** Twice the signed area of a polygon (positive: counter-clockwise). */
double signedArea2 (const std::vector<P2>& loop) noexcept;

/** Fast questions about polygons' sides: is a point inside (even-odd), is it near a side. */
class BoundaryIndex
{
public:
    explicit BoundaryIndex (const std::vector<std::vector<P2>>& loops);
    bool inside (P2 p) const;
    /** True when a side passes within `d` of p. */
    bool nearSide (P2 p, double d) const;
    double minX() const noexcept { return x0_; }
    double minY() const noexcept { return y0_; }
    double maxX() const noexcept { return x1_; }
    double maxY() const noexcept { return y1_; }

private:
    struct Seg { P2 a, b; };
    std::vector<Seg> segs_;
    double x0_ = 0, y0_ = 0, x1_ = 0, y1_ = 0, cellW_ = 1, cellH_ = 1;
    int nx_ = 1, ny_ = 1;
    std::vector<std::vector<int>> rows_, cells_;
};
} // namespace sc::tri
