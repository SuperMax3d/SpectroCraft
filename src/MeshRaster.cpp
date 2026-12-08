// SpectroCraft - triangle meshes drawn with a depth buffer; see include/MeshRaster.h
#include "MeshRaster.h"
#include "Parallel.h"
#include <algorithm>
#include <cmath>

namespace sc::raster
{
bool View::project (const Vec3& p, double& x, double& y, double& depth) const noexcept
{
    const Vec3 v = p - eye;
    const double z = v.dot (forward);
    if (perspective && z < nearZ)
        return false;
    const double s = perspective ? focal / z : focal;
    x = 0.5 * width + v.dot (right) * s;
    y = 0.5 * height - v.dot (up) * s;
    depth = z;
    return true;
}

Vec3 View::unproject (double x, double y, double depth) const noexcept
{
    const double s = perspective ? focal / std::max (depth, 1e-9) : focal;
    return eye + forward * depth + right * ((x - 0.5 * width) / s) + up * ((0.5 * height - y) / s);
}

uint32_t shade (uint32_t argb, float light) noexcept
{
    auto c = [light] (uint32_t v) { return (uint32_t) std::min (255.0f, (float) v * light + 0.5f); };
    return (argb & 0xff000000u) | (c ((argb >> 16) & 0xff) << 16) | (c ((argb >> 8) & 0xff) << 8) | c (argb & 0xff);
}

namespace
{
using Vtx = Frame::Vertex;

constexpr float kOpaque = 0.995f;
constexpr uint32_t kRing = 0xffffb300u;

struct Corner
{
    float sx, sy, z, light;
};

/** A task's rows: blocks of 4 rows dealt in turn to the tasks. */
struct Rows
{
    int task = 0, tasks = 1;
};

struct Target
{
    const View& view;
    Frame& f;
    Rows rows;
    bool perspective;
};

uint32_t premultiplied (uint32_t rgb, float alpha) noexcept
{
    const auto a = (uint32_t) std::lround (std::clamp (alpha, 0.0f, 1.0f) * 255.0f);
    auto c = [a] (uint32_t v) { return (v * a + 127) / 255; };
    return (a << 24) | (c ((rgb >> 16) & 0xff) << 16) | (c ((rgb >> 8) & 0xff) << 8) | c (rgb & 0xff);
}

/** Fills one triangle (pixel corners) in the task's rows. Opaque: depth-tested and written;
    see-through: tested against the opaque depth and the nearest see-through one. */
template <bool Opaque>
void fill (Target& t, Corner a, Corner b, Corner c, uint32_t colour, float alpha, int id)
{
    Frame& f = t.f;
    const int W = f.width, H = f.height;
    const float minX = std::min ({ a.sx, b.sx, c.sx }), maxX = std::max ({ a.sx, b.sx, c.sx });
    const float minY = std::min ({ a.sy, b.sy, c.sy }), maxY = std::max ({ a.sy, b.sy, c.sy });
    if (! (maxX >= 0.0f) || ! (minX <= (float) W) || ! (maxY >= 0.0f) || ! (minY <= (float) H))
        return;   // off the picture (or NaN)
    const int x0 = std::max (0, (int) std::ceil (minX - 0.5f)), x1 = std::min (W - 1, (int) std::floor (maxX - 0.5f));
    const int y0 = std::max (0, (int) std::ceil (minY - 0.5f)), y1 = std::min (H - 1, (int) std::floor (maxY - 0.5f));
    if (x0 > x1 || y0 > y1)
        return;
    double area = ((double) b.sx - a.sx) * ((double) c.sy - a.sy) - ((double) b.sy - a.sy) * ((double) c.sx - a.sx);
    if (! (std::abs (area) > 1e-12))
        return;
    if (area < 0.0)
    {
        std::swap (b, c);
        area = -area;
    }
    const double inv = 1.0 / area;
    const double eps = -1e-7 * area;
    // edge functions: e0 opposite a, e1 opposite b, e2 opposite c
    const double a0 = -((double) c.sy - b.sy), b0 = (double) c.sx - b.sx;
    const double a1 = -((double) a.sy - c.sy), b1 = (double) a.sx - c.sx;
    const double a2 = -((double) b.sy - a.sy), b2 = (double) b.sx - a.sx;
    const double qa = t.perspective ? 1.0 / a.z : a.z, qb = t.perspective ? 1.0 / b.z : b.z, qc = t.perspective ? 1.0 / c.z : c.z;
    const uint32_t rgb = colour & 0x00ffffffu;
    const int firstBlock = y0 >> 2, lastBlock = y1 >> 2;
    int block = firstBlock + ((t.rows.task - firstBlock % t.rows.tasks) + t.rows.tasks) % t.rows.tasks;
    for (; block <= lastBlock; block += t.rows.tasks)
    {
        const int ya = std::max (y0, block * 4), yb = std::min (y1, block * 4 + 3);
        for (int y = ya; y <= yb; ++y)
        {
            const double py = y + 0.5, px = x0 + 0.5;
            double e0 = a0 * (px - b.sx) + b0 * (py - b.sy);
            double e1 = a1 * (px - c.sx) + b1 * (py - c.sy);
            double e2 = a2 * (px - a.sx) + b2 * (py - a.sy);
            const int row = y * W;
            for (int x = x0; x <= x1; ++x, e0 += a0, e1 += a1, e2 += a2)
            {
                if (e0 < eps || e1 < eps || e2 < eps)
                    continue;
                const double w0 = e0 * inv, w1 = e1 * inv, w2 = e2 * inv;
                const double q = w0 * qa + w1 * qb + w2 * qc;
                const float z = (float) (t.perspective ? 1.0 / q : q);
                const int i = row + x;
                if (! (z < f.depth[(size_t) i]))
                    continue;
                const float light = (float) (w0 * a.light + w1 * b.light + w2 * c.light);
                if constexpr (Opaque)
                {
                    f.depth[(size_t) i] = z;
                    f.pixels[(size_t) i] = shade (0xff000000u | rgb, light);
                }
                else
                {
                    if (! (z < f.tDepth_[(size_t) i]))
                        continue;
                    f.tDepth_[(size_t) i] = z;
                    f.tPixels_[(size_t) i] = premultiplied (shade (rgb, light), alpha);
                }
                if (z < f.anyDepth[(size_t) i])
                {
                    f.anyDepth[(size_t) i] = z;
                    f.anyId[(size_t) i] = id;
                }
            }
        }
    }
}

Corner cornerOf (const Vtx& v) noexcept
{
    return { v.sx, v.sy, v.z, v.light };
}

/** One mesh triangle: clipped at the near plane when it crosses it, then filled. */
template <bool Opaque>
void triangle (Target& t, const Vtx& a, const Vtx& b, const Vtx& c, uint32_t colour, float alpha, int id)
{
    if (! t.perspective)
    {
        fill<Opaque> (t, cornerOf (a), cornerOf (b), cornerOf (c), colour, alpha, id);
        return;
    }
    const float nz = (float) t.view.nearZ;
    const int inside = (a.z >= nz) + (b.z >= nz) + (c.z >= nz);
    if (inside == 3)
    {
        fill<Opaque> (t, cornerOf (a), cornerOf (b), cornerOf (c), colour, alpha, id);
        return;
    }
    if (inside == 0)
        return;
    const Vtx* in[3] = { &a, &b, &c };
    Corner out[4];
    int n = 0;
    const double cx = 0.5 * t.view.width, cy = 0.5 * t.view.height, focal = t.view.focal;
    auto project = [&] (float x, float y, float z, float light)
    {
        return Corner { (float) (cx + x * focal / z), (float) (cy - y * focal / z), z, light };
    };
    for (int i = 0; i < 3; ++i)
    {
        const Vtx& p = *in[i];
        const Vtx& q = *in[(i + 1) % 3];
        const bool pin = p.z >= nz, qin = q.z >= nz;
        if (pin)
            out[n++] = cornerOf (p);
        if (pin != qin)
        {
            const float s = (nz - p.z) / (q.z - p.z);
            out[n++] = project (p.x + (q.x - p.x) * s, p.y + (q.y - p.y) * s, nz, p.light + (q.light - p.light) * s);
        }
    }
    for (int k = 2; k < n; ++k)
        fill<Opaque> (t, out[0], out[k - 1], out[k], colour, alpha, id);
}
} // namespace

void render (const View& view, const std::vector<Item>& items, Frame& f)
{
    const int W = std::max (0, view.width), H = std::max (0, view.height);
    f.width = W;
    f.height = H;
    f.triangles = 0;
    f.drawnX0 = f.drawnY0 = f.drawnX1 = f.drawnY1 = 0;
    const size_t n = (size_t) W * (size_t) H;
    f.pixels.assign (n, 0u);
    f.depth.assign (n, Frame::kNone);
    f.anyDepth.assign (n, Frame::kNone);
    f.anyId.assign (n, -1);
    if (n == 0)
        return;

    // every vertex seen from the eye
    size_t total = 0;
    bool anySeeThrough = false;
    std::vector<size_t> offset;
    std::vector<uint8_t> seeThrough, opaque;
    for (const auto& it : items)
    {
        offset.push_back (total);
        bool st = false, op = false;
        if (it.mesh != nullptr)
        {
            total += it.mesh->numVertices();
            const bool own = it.opacity < kOpaque;
            for (size_t k = 0; k < it.mesh->numTriangles(); ++k)
            {
                const uint32_t c = k < it.mesh->colours.size() ? it.mesh->colours[k] : 0u;
                const float a = (c >> 24) == 0 ? 1.0f : (float) (c >> 24) / 255.0f;
                ((own || a < kOpaque) ? st : op) = true;
                if (st && op)
                    break;
            }
        }
        seeThrough.push_back (st ? 1 : 0);
        opaque.push_back (op ? 1 : 0);
        anySeeThrough = anySeeThrough || st;
    }
    if (anySeeThrough)
    {
        f.tPixels_.assign (n, 0u);
        f.tDepth_.assign (n, Frame::kNone);
    }
    f.verts_.resize (total);
    Vtx* verts = f.verts_.data();
    const Vec3 light = (-view.forward + view.up * 0.35 + view.right * 0.2).normalised();
    for (size_t k = 0; k < items.size(); ++k)
    {
        const Item& it = items[k];
        if (it.mesh == nullptr)
            continue;
        const auto& m = *it.mesh;
        const bool normals = m.normals.size() >= m.positions.size();
        Vtx* out = verts + offset[k];
        sc::par::forRange ((int64_t) m.numVertices(), [&] (int64_t b, int64_t e)
        {
            for (int64_t i = b; i < e; ++i)
            {
                const size_t j = (size_t) i * 3;
                const Vec3 p { m.positions[j], m.positions[j + 1], m.positions[j + 2] };
                const Vec3 v = it.m * p + it.t - view.eye;
                Vtx& o = out[i];
                o.x = (float) v.dot (view.right);
                o.y = (float) v.dot (view.up);
                o.z = (float) v.dot (view.forward);
                const double s = view.perspective ? (o.z > 0.0f ? view.focal / o.z : 0.0) : view.focal;
                o.sx = (float) (0.5 * W + o.x * s);
                o.sy = (float) (0.5 * H - o.y * s);
                float l = 0.75f;
                if (normals)
                {
                    const Vec3 nw = (it.m * Vec3 { m.normals[j], m.normals[j + 1], m.normals[j + 2] }).normalised();
                    if (nw.norm() > 0.5)
                        l = 0.22f + 0.78f * (float) std::abs (nw.dot (light));
                }
                o.light = l;
            }
        }, 8192);
    }

    // the triangles, rows shared between the tasks
    const int tasks = std::max (1, std::min (sc::par::workers(), H / 8));
    std::vector<size_t> drawn ((size_t) tasks, 0);
    sc::par::forRange (tasks, [&] (int64_t tb, int64_t te)
    {
        for (int64_t task = tb; task < te; ++task)
        {
            Target t { view, f, { (int) task, tasks }, view.perspective };
            for (int pass = 0; pass < 2; ++pass)
            {
                if (pass == 1 && ! anySeeThrough)
                    break;
                for (size_t k = 0; k < items.size(); ++k)
                {
                    const Item& it = items[k];
                    if (it.mesh == nullptr || ! (pass == 0 ? opaque[k] : seeThrough[k]))
                        continue;
                    const auto& m = *it.mesh;
                    const Vtx* vs = verts + offset[k];
                    const uint32_t base = it.colour;
                    const size_t nv = m.numVertices();
                    for (size_t tri = 0, nt = m.numTriangles(); tri < nt; ++tri)
                    {
                        const uint32_t i0 = m.indices[tri * 3], i1 = m.indices[tri * 3 + 1], i2 = m.indices[tri * 3 + 2];
                        if (i0 >= nv || i1 >= nv || i2 >= nv)
                            continue;
                        const uint32_t own = tri < m.colours.size() ? m.colours[tri] : 0u;
                        const uint32_t colour = (own >> 24) == 0 ? base : own;
                        const float alpha = it.opacity * ((own >> 24) == 0 ? 1.0f : (float) (own >> 24) / 255.0f);
                        const bool isOpaque = alpha >= kOpaque;
                        if (isOpaque != (pass == 0))
                            continue;
                        if (task == 0 && (! view.perspective || vs[i0].z > 0.0f || vs[i1].z > 0.0f || vs[i2].z > 0.0f))
                            ++drawn[0];
                        if (isOpaque)
                            triangle<true> (t, vs[i0], vs[i1], vs[i2], colour, 1.0f, it.id);
                        else
                            triangle<false> (t, vs[i0], vs[i1], vs[i2], colour, alpha, it.id);
                    }
                }
            }
        }
    }, 1);
    f.triangles = drawn[0];

    // the picture: see-through over opaque, outlines where the depth jumps, the chosen model ringed
    int ringed = -1;
    for (const auto& it : items)
        if (it.ringed)
            ringed = it.id;
    const float jump = view.perspective ? 0.03f : 0.02f;
    std::vector<uint32_t> out (n, 0u);
    struct Box { int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1; };
    const int chunks = std::max (1, std::min (sc::par::workers(), H / 16));
    std::vector<Box> boxes ((size_t) chunks);
    sc::par::forRange (chunks, [&] (int64_t cb, int64_t ce)
    {
        for (int64_t chunk = cb; chunk < ce; ++chunk)
        {
            const int ya = (int) ((int64_t) H * chunk / chunks), yb = (int) ((int64_t) H * (chunk + 1) / chunks);
            Box& box = boxes[(size_t) chunk];
            for (int y = ya; y < yb; ++y)
                for (int x = 0; x < W; ++x)
                {
                    const size_t i = (size_t) y * (size_t) W + (size_t) x;
                    uint32_t c = f.pixels[i];
                    const float d = f.depth[i];
                    if (c != 0 && d < Frame::kNone)
                    {
                        // the silhouette: a neighbour much farther, or nothing there
                        const auto far = [&] (int xx, int yy)
                        {
                            if (xx < 0 || yy < 0 || xx >= W || yy >= H) return false;
                            const float dn = f.depth[(size_t) yy * (size_t) W + (size_t) xx];
                            return dn > d * (1.0f + jump) + 1e-4f;
                        };
                        if (far (x + 1, y) || far (x - 1, y) || far (x, y + 1) || far (x, y - 1))
                            c = shade (c, 0.55f);
                    }
                    if (anySeeThrough && f.tDepth_[i] < d)
                    {
                        const uint32_t s = f.tPixels_[i];
                        const uint32_t a = s >> 24;
                        auto over = [a] (uint32_t top, uint32_t under) { return std::min<uint32_t> (255, top + (under * (255 - a) + 127) / 255); };
                        c = (over (a, c >> 24) << 24) | (over ((s >> 16) & 0xff, (c >> 16) & 0xff) << 16)
                            | (over ((s >> 8) & 0xff, (c >> 8) & 0xff) << 8) | over (s & 0xff, c & 0xff);
                    }
                    if (ringed >= 0 && f.anyId[i] == ringed)
                    {
                        bool edge = false;
                        for (int r = 1; r <= 2 && ! edge; ++r)
                        {
                            const int nx[4] = { x + r, x - r, x, x }, ny[4] = { y, y, y + r, y - r };
                            for (int k = 0; k < 4 && ! edge; ++k)
                                edge = nx[k] < 0 || ny[k] < 0 || nx[k] >= W || ny[k] >= H
                                       || f.anyId[(size_t) ny[k] * (size_t) W + (size_t) nx[k]] != ringed;
                        }
                        if (edge)
                            c = kRing;
                    }
                    out[i] = c;
                    if (c != 0)
                    {
                        box.x0 = std::min (box.x0, x);
                        box.x1 = std::max (box.x1, x);
                        box.y0 = std::min (box.y0, y);
                        box.y1 = std::max (box.y1, y);
                    }
                }
        }
    }, 1);
    f.pixels.swap (out);
    Box all;
    for (const auto& b : boxes)
        if (b.x1 >= 0)
        {
            all.x0 = std::min (all.x0, b.x0);
            all.y0 = std::min (all.y0, b.y0);
            all.x1 = std::max (all.x1, b.x1);
            all.y1 = std::max (all.y1, b.y1);
        }
    if (all.x1 >= 0)
    {
        f.drawnX0 = all.x0;
        f.drawnY0 = all.y0;
        f.drawnX1 = all.x1 + 1;
        f.drawnY1 = all.y1 + 1;
    }
}
} // namespace sc::raster
