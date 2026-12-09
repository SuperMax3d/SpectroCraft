#pragma once
// SpectroCraft - a triangle mesh in metres: a 3D model shown in the Sound Map panel (read from
// STEP by include/StepReader.h, or from STL / OBJ by include/Model3D.h). Positions, normals,
// triangles and their colours. No JUCE dependency.
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace sc::mesh3d
{
struct Mesh
{
    std::vector<float> positions;   // x, y, z per vertex
    std::vector<float> normals;     // x, y, z per vertex (unit; zero when unknown)
    std::vector<uint32_t> indices;  // 3 per triangle, counter-clockwise seen from outside
    std::vector<uint32_t> colours;  // per triangle, 0xAARRGGBB (alpha 0: the model's own colour)

    size_t numVertices() const noexcept { return positions.size() / 3; }
    size_t numTriangles() const noexcept { return indices.size() / 3; }
    bool empty() const noexcept { return indices.empty(); }

    void clear()
    {
        positions.clear();
        normals.clear();
        indices.clear();
        colours.clear();
    }

    /** The smallest box holding every vertex; false when there is none. */
    bool bounds (std::array<double, 3>& lo, std::array<double, 3>& hi) const noexcept
    {
        if (positions.size() < 3)
            return false;
        lo = { positions[0], positions[1], positions[2] };
        hi = lo;
        for (size_t i = 0; i + 2 < positions.size(); i += 3)
            for (size_t k = 0; k < 3; ++k)
            {
                lo[k] = std::min (lo[k], (double) positions[i + k]);
                hi[k] = std::max (hi[k], (double) positions[i + k]);
            }
        return true;
    }

    /** Adds another mesh's vertices and triangles. */
    void append (const Mesh& m)
    {
        const auto base = (uint32_t) numVertices();
        positions.insert (positions.end(), m.positions.begin(), m.positions.end());
        normals.insert (normals.end(), m.normals.begin(), m.normals.end());
        for (uint32_t i : m.indices)
            indices.push_back (base + i);
        colours.insert (colours.end(), m.colours.begin(), m.colours.end());
    }
};
} // namespace sc::mesh3d
