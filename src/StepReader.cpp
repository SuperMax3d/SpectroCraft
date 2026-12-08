// SpectroCraft - a 3D model read from a STEP file (include/StepReader.h).
#include "StepReader.h"
#include "Parallel.h"
#include "StepFile.h"
#include "StepGeometry.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <exception>
#include <memory>
#include <mutex>
#include <new>
#include <thread>
#include <unordered_map>
#include <unordered_set>

// The switches on an entity's type handle the types each step looks at, the others in their
// default: -Wswitch-enum would list the rest of the hundred types at each of them.
#if defined(__GNUC__)
 #pragma GCC diagnostic ignored "-Wswitch-enum"
#endif

namespace sc::step
{
namespace
{
// the entity types the reader looks at
#define SC_STEP_TYPES(X) \
    X (CARTESIAN_POINT) X (DIRECTION) X (VECTOR) X (AXIS2_PLACEMENT_3D) X (AXIS1_PLACEMENT) \
    X (LINE) X (CIRCLE) X (ELLIPSE) X (B_SPLINE_CURVE) X (B_SPLINE_CURVE_WITH_KNOTS) X (BEZIER_CURVE) \
    X (QUASI_UNIFORM_CURVE) X (UNIFORM_CURVE) X (RATIONAL_B_SPLINE_CURVE) X (POLYLINE) X (TRIMMED_CURVE) \
    X (SURFACE_CURVE) X (SEAM_CURVE) X (INTERSECTION_CURVE) \
    X (PLANE) X (CYLINDRICAL_SURFACE) X (CONICAL_SURFACE) X (SPHERICAL_SURFACE) X (TOROIDAL_SURFACE) \
    X (DEGENERATE_TOROIDAL_SURFACE) X (B_SPLINE_SURFACE) X (B_SPLINE_SURFACE_WITH_KNOTS) X (BEZIER_SURFACE) \
    X (QUASI_UNIFORM_SURFACE) X (UNIFORM_SURFACE) X (RATIONAL_B_SPLINE_SURFACE) X (SURFACE_OF_REVOLUTION) \
    X (SURFACE_OF_LINEAR_EXTRUSION) X (OFFSET_SURFACE) X (RECTANGULAR_TRIMMED_SURFACE) X (CURVE_BOUNDED_SURFACE) \
    X (MANIFOLD_SOLID_BREP) X (BREP_WITH_VOIDS) X (FACETED_BREP) X (SHELL_BASED_SURFACE_MODEL) \
    X (FACE_BASED_SURFACE_MODEL) X (CLOSED_SHELL) X (OPEN_SHELL) X (CONNECTED_FACE_SET) \
    X (ORIENTED_CLOSED_SHELL) X (ORIENTED_OPEN_SHELL) X (ADVANCED_FACE) X (FACE_SURFACE) X (ORIENTED_FACE) \
    X (FACE_BOUND) X (FACE_OUTER_BOUND) X (EDGE_LOOP) X (POLY_LOOP) X (VERTEX_LOOP) X (ORIENTED_EDGE) \
    X (EDGE_CURVE) X (VERTEX_POINT) \
    X (TESSELLATED_SOLID) X (TESSELLATED_SHELL) X (TRIANGULATED_FACE) X (TRIANGULATED_SURFACE_SET) \
    X (COMPLEX_TRIANGULATED_FACE) X (COMPLEX_TRIANGULATED_SURFACE_SET) \
    X (MAPPED_ITEM) X (REPRESENTATION_MAP) X (REPRESENTATION) X (REPRESENTATION_RELATIONSHIP) \
    X (REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION) X (SHAPE_REPRESENTATION_RELATIONSHIP) \
    X (ITEM_DEFINED_TRANSFORMATION) X (CARTESIAN_TRANSFORMATION_OPERATOR_3D) \
    X (PRODUCT_DEFINITION) X (PRODUCT_DEFINITION_WITH_ASSOCIATED_DOCUMENTS) X (PRODUCT_DEFINITION_SHAPE) \
    X (SHAPE_DEFINITION_REPRESENTATION) X (CONTEXT_DEPENDENT_SHAPE_REPRESENTATION) \
    X (NEXT_ASSEMBLY_USAGE_OCCURRENCE) X (ASSEMBLY_COMPONENT_USAGE) \
    X (GLOBAL_UNIT_ASSIGNED_CONTEXT) X (LENGTH_UNIT) X (PLANE_ANGLE_UNIT) X (SI_UNIT) X (CONVERSION_BASED_UNIT) \
    X (MEASURE_WITH_UNIT) X (LENGTH_MEASURE_WITH_UNIT) X (PLANE_ANGLE_MEASURE_WITH_UNIT) \
    X (STYLED_ITEM) X (OVER_RIDING_STYLED_ITEM) X (CONTEXT_DEPENDENT_OVER_RIDING_STYLED_ITEM) X (INVISIBILITY) \
    X (COLOUR_RGB) X (DRAUGHTING_PRE_DEFINED_COLOUR) X (SURFACE_STYLE_TRANSPARENT) X (CURVE_STYLE)

enum class T : uint16_t
{
    None,
#define SC_STEP_ENUM(n) n,
    SC_STEP_TYPES (SC_STEP_ENUM)
#undef SC_STEP_ENUM
    Count
};

const char* const kTypeNames[] = {
    "",
#define SC_STEP_NAME(n) #n,
    SC_STEP_TYPES (SC_STEP_NAME)
#undef SC_STEP_NAME
};

/** Runs job (i) for every i in [0, n) on worker threads, each taking the next index when it is
    done (faces take very different times); the calling thread reports progress (0..1) meanwhile.
    False when progress asked to stop. An exception in a job is rethrown here. */
bool runJobs (size_t n, const std::function<void (size_t)>& job, const std::function<bool (double)>& progress)
{
    if (n == 0)
        return true;
    std::atomic<size_t> next { 0 }, done { 0 };
    std::atomic<bool> stop { false };
    std::exception_ptr error;
    std::mutex lock;
    std::condition_variable finished;
    const int threads = (int) std::min<size_t> ((size_t) std::max (1, sc::par::workers()), n);
    int active = threads;
    auto work = [&]
    {
        while (! stop.load (std::memory_order_relaxed))
        {
            const size_t i = next.fetch_add (1);
            if (i >= n)
                break;
            try
            {
                job (i);
            }
            catch (...)
            {
                const std::lock_guard<std::mutex> l (lock);
                if (! error)
                    error = std::current_exception();
                stop = true;
            }
            done.fetch_add (1);
        }
        const std::lock_guard<std::mutex> l (lock);
        if (--active == 0)
            finished.notify_all();
    };
    std::vector<std::thread> pool;
    pool.reserve ((size_t) threads);
    for (int t = 0; t < threads; ++t)
        pool.emplace_back (work);
    bool stopped = false;
    {
        std::unique_lock<std::mutex> l (lock);
        while (! finished.wait_for (l, std::chrono::milliseconds (40), [&] { return active == 0; }))
        {
            l.unlock();
            if (progress && ! stopped && ! progress ((double) done.load() / (double) n))
            {
                stopped = true;
                stop = true;
            }
            l.lock();
        }
    }
    for (auto& t : pool)
        t.join();
    if (error)
        std::rethrow_exception (error);
    if (progress && ! stopped && ! progress (1.0))
        stopped = true;
    return ! stopped;
}

uint32_t argb (double r, double g, double b, double a) noexcept
{
    auto c = [] (double v) { return (uint32_t) std::lround (std::clamp (v, 0.0, 1.0) * 255.0); };
    return (c (a) << 24) | (c (r) << 16) | (c (g) << 8) | c (b);
}

struct Units
{
    double length = 0.001, angle = 1.0;
    bool hasLength = false, hasAngle = false;
};

struct CurveRef
{
    std::shared_ptr<const Curve> curve;
    bool reversed = false;   // the referring curve runs against this one (TRIMMED_CURVE)
};

struct SurfaceRef
{
    std::shared_ptr<const Surface> surface;
    bool flipped = false;    // its Su x Sv is opposite to the file's surface normal
};

struct Instance
{
    const Entity* item = nullptr;
    Affine toWorld;          // the item's coordinates in metres -> the model's
    Units units;
    uint32_t colour = 0;
    bool tessellated = false;
};

struct EdgeJob
{
    CurveRef curve;
    Vec3 p0, p1;
    bool sameSense = true, closed = false;
    double tol = 0.0;
    std::vector<Vec3> pts;
};

struct LoopSpec
{
    int kind = 0;   // 0 edges, 1 points (POLY_LOOP), 2 a vertex
    bool reversed = false;
    std::vector<std::pair<int, bool>> edges;   // edge job, forward
    std::vector<Vec3> points;
};

struct FaceJob
{
    const Entity* face = nullptr;
    bool tessellated = false;
    bool reversed = false;
    uint32_t colour = 0;
    SurfaceRef surface;
    bool sameSense = true, unknownSurface = false;
    std::vector<LoopSpec> loops;
    double tol = 0.0;
    FaceMesh mesh;
    bool ok = false;
};

struct ItemData
{
    std::vector<size_t> faces;
    Vec3 lo { 1e300, 1e300, 1e300 }, hi { -1e300, -1e300, -1e300 };
    bool any = false;
    double unit = 0.001;

    void grow (const Vec3& p)
    {
        lo = { std::min (lo.x, p.x), std::min (lo.y, p.y), std::min (lo.z, p.z) };
        hi = { std::max (hi.x, p.x), std::max (hi.y, p.y), std::max (hi.z, p.z) };
        any = true;
    }
};

class Reader
{
public:
    Reader (const File& file, const ReadOptions& options, ReadResult& result) : f (file), opt (options), res (result)
    {
        size_t maxId = 0;
        std::vector<uint32_t> ids;
        for (int i = 1; i < (int) T::Count; ++i)
        {
            const uint32_t id = f.keyword (kTypeNames[i]);
            ids.push_back (id);
            if (id != File::kNoKeyword)
                maxId = std::max (maxId, (size_t) id);
        }
        types.assign (maxId + 1, T::None);
        for (int i = 1; i < (int) T::Count; ++i)
            if (ids[(size_t) i - 1] != File::kNoKeyword)
                types[ids[(size_t) i - 1]] = (T) i;
    }

    bool run (const std::function<bool (double)>& progress)
    {
        auto report = [&] (double from, double to)
        {
            return [&progress, from, to] (double x) { return ! progress || progress (from + (to - from) * x); };
        };
        readStyles();
        collectInstances();
        if (instances.empty())
        {
            res.error = "No 3D shape in this file.";
            return false;
        }
        res.instances = (int) instances.size();
        res.lengthUnit = instances.front().units.length;
        for (const auto& in : instances)
            prepareItem (in);
        if (! report (0.36, 0.4) (1.0))
            return stopped();

        // the chord tolerance from the whole model's size
        Vec3 lo { 1e300, 1e300, 1e300 }, hi { -1e300, -1e300, -1e300 };
        bool any = false;
        for (const auto& in : instances)
        {
            const ItemData& it = itemData[itemIndex.at (in.item->number)];
            if (! it.any)
                continue;
            for (int c = 0; c < 8; ++c)
            {
                const Vec3 corner { (c & 1) ? it.hi.x : it.lo.x, (c & 2) ? it.hi.y : it.lo.y, (c & 4) ? it.hi.z : it.lo.z };
                const Vec3 w = in.toWorld.apply (corner * in.units.length);
                lo = { std::min (lo.x, w.x), std::min (lo.y, w.y), std::min (lo.z, w.z) };
                hi = { std::max (hi.x, w.x), std::max (hi.y, w.y), std::max (hi.z, w.z) };
                any = true;
            }
        }
        const double size = any ? (hi - lo).norm() : 1.0;
        const double tolMetres = std::max (opt.relativeTolerance * (size > 0.0 ? size : 1.0), 1e-9);
        for (auto& it : itemData)
            for (size_t fi : it.faces)
            {
                FaceJob& fj = faces[fi];
                fj.tol = tolMetres / it.unit;
                if (fj.tessellated)
                    continue;
                for (const auto& L : fj.loops)
                    for (const auto& [e, fwd] : L.edges)
                        if (edges[(size_t) e].tol == 0.0)
                            edges[(size_t) e].tol = fj.tol;
            }

        if (! runJobs (edges.size(), [this] (size_t i) { sampleEdgeJob (edges[i]); }, report (0.4, 0.5)))
            return stopped();
        if (! runJobs (faces.size(), [this] (size_t i) { faceJob (faces[i]); }, report (0.5, 0.97)))
            return stopped();

        int unknownSurfaces = 0;
        for (const auto& fj : faces)
        {
            ++res.faces;
            if (! fj.ok)
                ++res.failedFaces;
            if (fj.unknownSurface)
                ++unknownSurfaces;
        }
        if (unknownSurfaces > 0)
            res.warnings.push_back (std::to_string (unknownSurfaces) + " face(s) on surfaces of a kind SpectroCraft does not read were drawn flat.");
        if (unknownCurves > 0)
            res.warnings.push_back (std::to_string (unknownCurves) + " edge(s) on curves of a kind SpectroCraft does not read were drawn straight.");
        assemble();
        if (res.mesh.empty())
        {
            res.error = "The file's shapes gave no triangle.";
            return false;
        }
        return true;
    }

private:
    const File& f;
    const ReadOptions& opt;
    ReadResult& res;
    std::vector<T> types;
    std::unordered_map<int64_t, uint32_t> colourOf;
    std::unordered_set<int64_t> hidden;
    std::unordered_map<int64_t, Units> unitsOfContext;
    std::unordered_map<int64_t, CurveRef> curves;
    std::unordered_map<int64_t, SurfaceRef> surfaces;
    static constexpr size_t kMaxInstances = 200000;
    std::vector<Instance> instances;
    std::unordered_map<int64_t, size_t> itemIndex;
    std::vector<ItemData> itemData;
    std::unordered_map<int64_t, int> edgeIndex;
    std::vector<EdgeJob> edges;
    std::vector<FaceJob> faces;
    int unknownCurves = 0;

    bool stopped()
    {
        res.error = "Stopped.";
        return false;
    }

    //==========================================================================
    T typeOf (const Part& p) const noexcept { return p.type < types.size() ? types[p.type] : T::None; }
    T typeOf (const Entity& e) const noexcept { return f.isComplex (e) ? T::None : typeOf (f.firstPart (e)); }
    const Part* partOf (const Entity& e, T t) const noexcept
    {
        for (uint32_t i = 0; i < e.numParts; ++i)
            if (typeOf (f.parts[e.firstPart + i]) == t)
                return &f.parts[e.firstPart + i];
        return nullptr;
    }
    bool has (const Entity& e, T t) const noexcept { return partOf (e, t) != nullptr; }
    const Value& arg (const Entity& e, size_t i) const noexcept { return f.param (f.firstPart (e), i); }
    const Entity* refArg (const Entity& e, size_t i) const { return f.entity (arg (e, i)); }
    const Entity* refItem (const Value& list, size_t i) const { return f.entity (f.item (list, i)); }
    double num (const Value& v, double fallback = 0.0) const noexcept { return f.number (v, fallback); }

    bool point (const Entity* e, Vec3& p) const
    {
        if (e == nullptr || typeOf (*e) != T::CARTESIAN_POINT)
            return false;
        const Value& c = arg (*e, 1);
        const size_t n = f.size (c);
        if (n < 2)
            return false;
        p = { num (f.item (c, 0)), num (f.item (c, 1)), n > 2 ? num (f.item (c, 2)) : 0.0 };
        return std::isfinite (p.x) && std::isfinite (p.y) && std::isfinite (p.z);
    }

    bool direction (const Entity* e, Vec3& d) const
    {
        if (e == nullptr)
            return false;
        if (typeOf (*e) == T::VECTOR)
        {
            Vec3 dir;
            if (! direction (refArg (*e, 1), dir))
                return false;
            d = dir.normalised() * num (arg (*e, 2), 1.0);
            return true;
        }
        if (typeOf (*e) != T::DIRECTION)
            return false;
        const Value& c = arg (*e, 1);
        const size_t n = f.size (c);
        if (n < 2)
            return false;
        d = { num (f.item (c, 0)), num (f.item (c, 1)), n > 2 ? num (f.item (c, 2)) : 0.0 };
        return std::isfinite (d.x) && std::isfinite (d.y) && std::isfinite (d.z);
    }

    bool vertex (const Entity* e, Vec3& p) const
    {
        if (e == nullptr)
            return false;
        if (typeOf (*e) == T::VERTEX_POINT)
            return point (refArg (*e, 1), p);
        return point (e, p);
    }

    /** An AXIS2_PLACEMENT_3D, its location times `scale`. */
    bool placement (const Entity* e, double scale, Frame& out) const
    {
        if (e == nullptr || typeOf (*e) != T::AXIS2_PLACEMENT_3D)
            return false;
        Vec3 o, axis, ref;
        if (! point (refArg (*e, 1), o))
            return false;
        const bool hasAxis = direction (refArg (*e, 2), axis) && axis.norm() > 0.0;
        const bool hasRef = direction (refArg (*e, 3), ref) && ref.norm() > 0.0;
        out = Frame::make (o * scale, hasAxis ? &axis : nullptr, hasRef ? &ref : nullptr);
        return true;
    }

    //==========================================================================
    // presentation: colours, hidden items
    void colourOfStyles (const Value& v, int depth, int& visits, double& alpha, bool& found, uint32_t& rgb) const
    {
        if (depth > 12 || ++visits > 400)
            return;
        if (v.isList())
        {
            for (size_t i = 0, n = f.size (v); i < n; ++i)
                colourOfStyles (f.item (v, i), depth + 1, visits, alpha, found, rgb);
            return;
        }
        const Entity* e = f.entity (v);
        if (e == nullptr)
            return;
        const T t = typeOf (*e);
        if (t == T::CURVE_STYLE)
            return;
        if (t == T::COLOUR_RGB)
        {
            if (! found)
            {
                double r = num (arg (*e, 1)), g = num (arg (*e, 2)), b = num (arg (*e, 3));
                if (r > 1.0 || g > 1.0 || b > 1.0)
                {
                    r /= 255.0;
                    g /= 255.0;
                    b /= 255.0;
                }
                rgb = argb (r, g, b, 1.0) & 0xffffffu;
                found = true;
            }
            return;
        }
        if (t == T::DRAUGHTING_PRE_DEFINED_COLOUR)
        {
            if (! found)
            {
                static const std::pair<const char*, uint32_t> named[] = {
                    { "red", 0xff0000 }, { "green", 0x00ff00 }, { "blue", 0x0000ff }, { "yellow", 0xffff00 },
                    { "magenta", 0xff00ff }, { "cyan", 0x00ffff }, { "black", 0x000000 }, { "white", 0xffffff } };
                std::string name = f.text (arg (*e, 0));
                for (auto& c : name)
                    c = (char) std::tolower ((unsigned char) c);
                for (const auto& [n, c] : named)
                    if (name == n)
                    {
                        rgb = c;
                        found = true;
                    }
            }
            return;
        }
        if (t == T::SURFACE_STYLE_TRANSPARENT)
        {
            alpha = 1.0 - std::clamp (num (arg (*e, 0)), 0.0, 1.0);
            return;
        }
        for (uint32_t pi = 0; pi < e->numParts; ++pi)
        {
            const Part& p = f.parts[e->firstPart + pi];
            for (uint32_t k = 0; k < p.count; ++k)
            {
                const Value& a = f.param (p, k);
                if (a.isRef() || a.isList())
                    colourOfStyles (a, depth + 1, visits, alpha, found, rgb);
            }
        }
    }

    void readStyles()
    {
        // plain styled items first, the overriding ones after them
        for (int pass = 0; pass < 2; ++pass)
            for (const Entity& e : f.entities)
            {
                const T t = typeOf (e);
                const bool over = t == T::OVER_RIDING_STYLED_ITEM || t == T::CONTEXT_DEPENDENT_OVER_RIDING_STYLED_ITEM;
                if (! (pass == 0 ? t == T::STYLED_ITEM : over))
                    continue;
                const Entity* item = refArg (e, 2);
                if (item == nullptr)
                    continue;
                int visits = 0;
                double alpha = 1.0;
                bool found = false;
                uint32_t rgb = 0;
                colourOfStyles (arg (e, 1), 0, visits, alpha, found, rgb);
                if (found)
                    colourOf[item->number] = rgb | (argb (0, 0, 0, std::max (alpha, 0.05)) & 0xff000000u);
            }
        for (const Entity& e : f.entities)
        {
            if (typeOf (e) != T::INVISIBILITY)
                continue;
            const Value& list = arg (e, 0);
            for (size_t i = 0, n = f.size (list); i < n; ++i)
            {
                const Entity* s = refItem (list, i);
                if (s == nullptr)
                    continue;
                const T t = typeOf (*s);
                if (t == T::STYLED_ITEM || t == T::OVER_RIDING_STYLED_ITEM || t == T::CONTEXT_DEPENDENT_OVER_RIDING_STYLED_ITEM)
                {
                    if (const Entity* item = refArg (*s, 2))
                        hidden.insert (item->number);
                }
                else
                    hidden.insert (s->number);
            }
        }
    }

    uint32_t colourFor (const Entity& e, uint32_t inherited) const
    {
        const auto it = colourOf.find (e.number);
        return it != colourOf.end() ? it->second : inherited;
    }

    //==========================================================================
    // units
    double unitFactor (const Entity* u, int depth) const
    {
        if (u == nullptr || depth > 6)
            return 1.0;
        if (const Part* si = partOf (*u, T::SI_UNIT))
        {
            const size_t base = si->count >= 3 ? 1 : 0;
            const std::string& prefix = f.text (f.param (*si, base));
            static const std::pair<const char*, double> prefixes[] = {
                { "EXA", 1e18 }, { "PETA", 1e15 }, { "TERA", 1e12 }, { "GIGA", 1e9 }, { "MEGA", 1e6 }, { "KILO", 1e3 },
                { "HECTO", 1e2 }, { "DECA", 1e1 }, { "DECI", 1e-1 }, { "CENTI", 1e-2 }, { "MILLI", 1e-3 },
                { "MICRO", 1e-6 }, { "NANO", 1e-9 }, { "PICO", 1e-12 }, { "FEMTO", 1e-15 }, { "ATTO", 1e-18 } };
            for (const auto& [n, k] : prefixes)
                if (prefix == n)
                    return k;
            return 1.0;
        }
        if (const Part* cb = partOf (*u, T::CONVERSION_BASED_UNIT))
        {
            // complex: (name, conversion_factor); simple: (dimensions, name, conversion_factor)
            const Entity* m = f.entity (f.param (*cb, f.isComplex (*u) ? 1 : 2));
            if (m == nullptr)
                return 1.0;
            const Part* mp = f.isComplex (*m) ? partOf (*m, T::MEASURE_WITH_UNIT) : &f.firstPart (*m);
            if (mp == nullptr || mp->count < 2)
                return 1.0;
            const double value = num (f.param (*mp, 0), 1.0);
            return value * unitFactor (f.entity (f.param (*mp, 1)), depth + 1);
        }
        return 1.0;
    }

    /** An SI_UNIT's name (METRE, RADIAN...), "" for other units. */
    const std::string& siUnitName (const Entity& u) const
    {
        static const std::string none;
        const Part* si = partOf (u, T::SI_UNIT);
        return si != nullptr ? f.text (f.param (*si, si->count >= 3 ? 2 : 1)) : none;
    }

    Units unitsOf (const Entity* rep)
    {
        Units u;
        const Entity* ctx = nullptr;
        repItems (rep, &ctx);
        if (ctx == nullptr)
            return u;
        if (const auto it = unitsOfContext.find (ctx->number); it != unitsOfContext.end())
            return it->second;
        const Value* list = nullptr;
        if (const Part* p = partOf (*ctx, T::GLOBAL_UNIT_ASSIGNED_CONTEXT))
            list = f.isComplex (*ctx) ? &f.param (*p, 0) : &f.param (*p, 2);
        if (list != nullptr)
            for (size_t i = 0, n = f.size (*list); i < n; ++i)
            {
                const Entity* unit = refItem (*list, i);
                if (unit == nullptr)
                    continue;
                const std::string& siName = siUnitName (*unit);
                if ((has (*unit, T::LENGTH_UNIT) || siName == "METRE") && ! u.hasLength)
                {
                    const double k = unitFactor (unit, 0);
                    if (k > 0.0 && std::isfinite (k))
                    {
                        u.length = k;
                        u.hasLength = true;
                    }
                }
                else if ((has (*unit, T::PLANE_ANGLE_UNIT) || siName == "RADIAN") && ! u.hasAngle)
                {
                    const double k = unitFactor (unit, 0);
                    if (k > 0.0 && std::isfinite (k))
                    {
                        u.angle = k;
                        u.hasAngle = true;
                    }
                }
            }
        unitsOfContext[ctx->number] = u;
        return u;
    }

    /** A representation's items (and its context). */
    const Value* repItems (const Entity* rep, const Entity** context) const
    {
        if (rep == nullptr)
            return nullptr;
        const Part* p = f.isComplex (*rep) ? partOf (*rep, T::REPRESENTATION) : &f.firstPart (*rep);
        if (p == nullptr || p->count < 3)
            return nullptr;
        if (context != nullptr)
            *context = f.entity (f.param (*p, 2));
        const Value& items = f.param (*p, 1);
        return items.isList() ? &items : nullptr;
    }

    //==========================================================================
    // placements between representations
    Affine frameAffine (const Entity* placementEntity, double unit) const
    {
        Frame fr;
        if (placement (placementEntity, unit, fr))
            return fr.toAffine();
        return Affine::identity();
    }

    /** item1 -> item2 as STEP readers have it: the transform taking a point given in item2's
        frame to item1's frame of reference (OCCT's convention). */
    static Affine between (const Affine& m1, const Affine& m2) { return m1.inverse() * m2; }

    /** True when `item` is one of the representation's items. */
    bool inItems (const Entity* rep, const Entity* item) const
    {
        const Value* items = repItems (rep, nullptr);
        if (items == nullptr || item == nullptr)
            return false;
        for (size_t i = 0, n = f.size (*items); i < n; ++i)
            if (refItem (*items, i) == item)
                return true;
        return false;
    }

    /** The transform taking rep1's coordinates (metres) into rep2's. */
    Affine operatorAffine (const Entity* op, const Entity* rep1, const Entity* rep2)
    {
        if (op == nullptr)
            return Affine::identity();
        const double unit1 = unitsOf (rep1).length, unit2 = unitsOf (rep2).length;
        const T t = typeOf (*op);
        if (t == T::ITEM_DEFINED_TRANSFORMATION)
        {
            const Entity* a1 = refArg (*op, 2);
            const Entity* a2 = refArg (*op, 3);
            // placements written the other way round (each in the other representation)
            if (! inItems (rep1, a1) && ! inItems (rep2, a2) && (inItems (rep1, a2) || inItems (rep2, a1)))
                std::swap (a1, a2);
            return between (frameAffine (a1, unit1), frameAffine (a2, unit2));
        }
        if (t == T::CARTESIAN_TRANSFORMATION_OPERATOR_3D)
        {
            // (names..., axis1, axis2, local_origin, scale, axis3): the last five
            const size_t count = f.firstPart (*op).count;
            if (count < 5)
                return Affine::identity();
            const size_t b = count - 5;
            Vec3 a1 { 1, 0, 0 }, a2 { 0, 1, 0 }, a3 { 0, 0, 1 }, o;
            const bool h1 = direction (refArg (*op, b), a1) && a1.norm() > 0.0;
            const bool h2 = direction (refArg (*op, b + 1), a2) && a2.norm() > 0.0;
            bool h3 = direction (refArg (*op, b + 4), a3) && a3.norm() > 0.0;
            point (refArg (*op, b + 2), o);
            const double s = num (arg (*op, b + 3), 1.0);
            if (! h3 && h1 && h2 && a1.cross (a2).norm() > 0.0)
            {
                a3 = a1.cross (a2);
                h3 = true;
            }
            Affine a = Frame::make ({}, h3 ? &a3 : nullptr, h1 ? &a1 : nullptr).toAffine();
            a.m = a.m * (s > 0.0 ? s : 1.0);
            a.t = o * unit2;
            return a;
        }
        return Affine::identity();
    }

    /** A relationship with a transform: its representations and the transform taking rep_1's
        coordinates (metres) into rep_2's. */
    bool relTransform (const Entity& rel, const Entity*& rep1, const Entity*& rep2, Affine& t)
    {
        const Part* rr = f.isComplex (rel) ? partOf (rel, T::REPRESENTATION_RELATIONSHIP) : &f.firstPart (rel);
        if (rr == nullptr || rr->count < 4)
            return false;
        rep1 = f.entity (f.param (*rr, 2));
        rep2 = f.entity (f.param (*rr, 3));
        const Entity* op = nullptr;
        if (const Part* w = partOf (rel, T::REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION))
            op = f.entity (f.param (*w, f.isComplex (rel) ? 0 : 4));
        t = operatorAffine (op, rep1, rep2);
        return op != nullptr;
    }

    //==========================================================================
    // the product structure: which shapes, where
    struct Graph
    {
        std::unordered_map<int64_t, std::vector<const Entity*>> pdReps;
        std::unordered_map<int64_t, int64_t> repOwner;
        std::unordered_map<int64_t, std::vector<std::pair<const Entity*, const Entity*>>> children;   // PD -> (NAUO, child PD)
        std::unordered_set<int64_t> isChild;
        std::unordered_map<int64_t, const Entity*> nauoRel;
        std::unordered_map<int64_t, std::vector<int64_t>> links;   // representations in one space
        std::unordered_map<int64_t, std::vector<const Entity*>> repChildren;   // rep_2 -> relationships placing rep_1 in it
        std::vector<const Entity*> pds;
    };
    Graph graph;

    bool isGeometryItem (const Entity& e, bool& tessellated) const
    {
        tessellated = false;
        if (f.isComplex (e))
            return has (e, T::MANIFOLD_SOLID_BREP) || has (e, T::BREP_WITH_VOIDS);
        switch (typeOf (e))
        {
            case T::MANIFOLD_SOLID_BREP: case T::BREP_WITH_VOIDS: case T::FACETED_BREP:
            case T::SHELL_BASED_SURFACE_MODEL: case T::FACE_BASED_SURFACE_MODEL: case T::CLOSED_SHELL:
            case T::OPEN_SHELL: case T::ADVANCED_FACE: case T::FACE_SURFACE:
                return true;
            case T::TESSELLATED_SOLID: case T::TESSELLATED_SHELL: case T::TRIANGULATED_FACE:
            case T::TRIANGULATED_SURFACE_SET: case T::COMPLEX_TRIANGULATED_FACE: case T::COMPLEX_TRIANGULATED_SURFACE_SET:
                tessellated = true;
                return true;
            default:
                return false;
        }
    }

    void collectInstances()
    {
        std::vector<const Entity*> relsWithTransform;
        std::unordered_set<int64_t> cdsrRels;
        for (const Entity& e : f.entities)
        {
            if (f.isComplex (e))
            {
                if (has (e, T::REPRESENTATION_RELATIONSHIP))
                {
                    if (has (e, T::REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION))
                        relsWithTransform.push_back (&e);
                    else if (const Part* rr = partOf (e, T::REPRESENTATION_RELATIONSHIP); rr != nullptr && rr->count >= 4)
                        link (f.entity (f.param (*rr, 2)), f.entity (f.param (*rr, 3)));
                }
                continue;
            }
            switch (typeOf (e))
            {
                case T::PRODUCT_DEFINITION:
                case T::PRODUCT_DEFINITION_WITH_ASSOCIATED_DOCUMENTS:
                    graph.pds.push_back (&e);
                    break;
                case T::SHAPE_DEFINITION_REPRESENTATION:
                {
                    const Entity* pds = refArg (e, 0);
                    const Entity* rep = refArg (e, 1);
                    const Entity* def = pds != nullptr && typeOf (*pds) == T::PRODUCT_DEFINITION_SHAPE ? refArg (*pds, 2) : nullptr;
                    if (def == nullptr || rep == nullptr)
                        break;
                    const T dt = typeOf (*def);
                    if (dt != T::PRODUCT_DEFINITION && dt != T::PRODUCT_DEFINITION_WITH_ASSOCIATED_DOCUMENTS)
                        break;
                    graph.pdReps[def->number].push_back (rep);
                    graph.repOwner.emplace (rep->number, def->number);
                    break;
                }
                case T::NEXT_ASSEMBLY_USAGE_OCCURRENCE:
                case T::ASSEMBLY_COMPONENT_USAGE:
                {
                    const Entity* parent = refArg (e, 3);
                    const Entity* child = refArg (e, 4);
                    if (parent == nullptr || child == nullptr)
                        break;
                    graph.children[parent->number].push_back ({ &e, child });
                    graph.isChild.insert (child->number);
                    break;
                }
                case T::CONTEXT_DEPENDENT_SHAPE_REPRESENTATION:
                {
                    const Entity* rel = refArg (e, 0);
                    const Entity* pds = refArg (e, 1);
                    const Entity* nauo = pds != nullptr && typeOf (*pds) == T::PRODUCT_DEFINITION_SHAPE ? refArg (*pds, 2) : nullptr;
                    if (rel == nullptr || nauo == nullptr)
                        break;
                    graph.nauoRel.emplace (nauo->number, rel);
                    cdsrRels.insert (rel->number);
                    break;
                }
                case T::SHAPE_REPRESENTATION_RELATIONSHIP:
                case T::REPRESENTATION_RELATIONSHIP:
                    link (refArg (e, 2), refArg (e, 3));
                    break;
                case T::REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION:
                    relsWithTransform.push_back (&e);
                    break;
                default:
                    break;
            }
        }
        for (const Entity* rel : relsWithTransform)
        {
            if (cdsrRels.count (rel->number))
                continue;
            const Entity *r1 = nullptr, *r2 = nullptr;
            Affine t;
            if (relTransform (*rel, r1, r2, t) && r1 != nullptr && r2 != nullptr)
                graph.repChildren[r2->number].push_back (rel);
        }

        for (const Entity* pd : graph.pds)
            if (! graph.isChild.count (pd->number))
            {
                std::vector<int64_t> path;
                visitPd (*pd, Affine::identity(), path);
            }
        if (instances.empty())
        {
            // no product structure: every representation holding shapes, placed as it is
            std::unordered_set<int64_t> mapped;
            for (const Entity& e : f.entities)
                if (typeOf (e) == T::REPRESENTATION_MAP)
                    if (const Entity* r = refArg (e, 1))
                        mapped.insert (r->number);
            std::unordered_set<int64_t> placed;
            for (const auto& [parent, rels] : graph.repChildren)
                for (const Entity* rel : rels)
                {
                    const Entity *r1 = nullptr, *r2 = nullptr;
                    Affine t;
                    if (relTransform (*rel, r1, r2, t) && r1 != nullptr)
                        placed.insert (r1->number);
                }
            for (const Entity& e : f.entities)
            {
                const std::string& name = f.keywordName (f.firstPart (e).type);
                const bool isRep = f.isComplex (e) ? has (e, T::REPRESENTATION)
                                                   : name.size() >= 14 && name.compare (name.size() - 14, 14, "REPRESENTATION") == 0;
                if (! isRep || mapped.count (e.number) || placed.count (e.number))
                    continue;
                std::vector<Instance> local;
                visitRep (e, Affine::identity(), 0, 0, local);
                keepBrepOverTessellated (local);
            }
        }
        if (instances.empty())
        {
            // bare shapes
            for (const Entity& e : f.entities)
            {
                bool tess = false;
                const T t = typeOf (e);
                if ((t == T::MANIFOLD_SOLID_BREP || t == T::BREP_WITH_VOIDS || t == T::FACETED_BREP || t == T::SHELL_BASED_SURFACE_MODEL)
                    && isGeometryItem (e, tess) && ! hidden.count (e.number))
                    instances.push_back ({ &e, Affine::identity(), Units {}, 0, false });
            }
        }
    }

    void link (const Entity* a, const Entity* b)
    {
        if (a == nullptr || b == nullptr)
            return;
        graph.links[a->number].push_back (b->number);
        graph.links[b->number].push_back (a->number);
    }

    /** A product's representations: its own and those in the same space (plain relationships),
        never another product's. */
    std::vector<const Entity*> closure (int64_t pd) const
    {
        std::vector<const Entity*> out;
        const auto it = graph.pdReps.find (pd);
        if (it == graph.pdReps.end())
            return out;
        std::unordered_set<int64_t> seen;
        std::vector<const Entity*> stack (it->second.begin(), it->second.end());
        while (! stack.empty())
        {
            const Entity* r = stack.back();
            stack.pop_back();
            if (! seen.insert (r->number).second)
                continue;
            out.push_back (r);
            if (const auto l = graph.links.find (r->number); l != graph.links.end())
                for (int64_t n : l->second)
                {
                    const auto owner = graph.repOwner.find (n);
                    if (owner != graph.repOwner.end() && owner->second != pd)
                        continue;
                    if (const Entity* e = f.entity (n))
                        stack.push_back (e);
                }
        }
        return out;
    }

    void keepBrepOverTessellated (std::vector<Instance>& local)
    {
        const bool anyBrep = std::any_of (local.begin(), local.end(), [] (const Instance& i) { return ! i.tessellated; });
        for (auto& in : local)
            if (! anyBrep || ! in.tessellated)
                instances.push_back (in);
    }

    void visitPd (const Entity& pd, const Affine& t, std::vector<int64_t>& path)
    {
        if (path.size() > 64 || std::find (path.begin(), path.end(), pd.number) != path.end())
            return;
        path.push_back (pd.number);
        const auto reps = closure (pd.number);
        std::vector<Instance> local;
        for (const Entity* rep : reps)
            visitRep (*rep, t, 0, 0, local);
        keepBrepOverTessellated (local);
        if (const auto it = graph.children.find (pd.number); it != graph.children.end())
            for (const auto& [nauo, child] : it->second)
            {
                Affine tc = Affine::identity();
                if (const auto r = graph.nauoRel.find (nauo->number); r != graph.nauoRel.end())
                {
                    const Entity *r1 = nullptr, *r2 = nullptr;
                    if (relTransform (*r->second, r1, r2, tc))
                    {
                        // rep_1 should be the component's; a file with them the other way round
                        const auto childReps = closure (child->number);
                        const bool r1Child = std::find (childReps.begin(), childReps.end(), r1) != childReps.end();
                        const bool r2Child = std::find (childReps.begin(), childReps.end(), r2) != childReps.end();
                        if (! r1Child && r2Child)
                            tc = tc.inverse();
                    }
                }
                visitPd (*child, t * tc, path);
            }
        path.pop_back();
    }

    void visitRep (const Entity& rep, const Affine& t, int depth, uint32_t colour, std::vector<Instance>& out)
    {
        if (depth > 32 || hidden.count (rep.number) || instances.size() + out.size() >= kMaxInstances)
            return;
        colour = colourFor (rep, colour);
        const Value* items = repItems (&rep, nullptr);
        const Units units = unitsOf (&rep);
        if (items != nullptr)
            for (size_t i = 0, n = f.size (*items); i < n; ++i)
            {
                const Entity* e = refItem (*items, i);
                if (e == nullptr || hidden.count (e->number))
                    continue;
                if (typeOf (*e) == T::MAPPED_ITEM)
                {
                    const Entity* source = refArg (*e, 1);
                    if (source == nullptr || typeOf (*source) != T::REPRESENTATION_MAP)
                        continue;
                    const Entity* mapped = refArg (*source, 1);
                    if (mapped == nullptr)
                        continue;
                    const Affine m = between (frameAffine (refArg (*source, 0), unitsOf (mapped).length),
                                              frameAffine (refArg (*e, 2), units.length));
                    visitRep (*mapped, t * m, depth + 1, colourFor (*e, colour), out);
                    continue;
                }
                bool tess = false;
                if (isGeometryItem (*e, tess))
                    out.push_back ({ e, t, units, colourFor (*e, colour), tess });
            }
        if (const auto it = graph.repChildren.find (rep.number); it != graph.repChildren.end())
            for (const Entity* rel : it->second)
            {
                const Entity *r1 = nullptr, *r2 = nullptr;
                Affine tc;
                if (relTransform (*rel, r1, r2, tc) && r1 != nullptr)
                    visitRep (*r1, t * tc, depth + 1, colour, out);
            }
    }

    //==========================================================================
    // geometry
    std::vector<double> knotVector (const Value& mults, const Value& knots) const
    {
        std::vector<double> k;
        const size_t n = std::min (f.size (mults), f.size (knots));
        for (size_t i = 0; i < n; ++i)
        {
            const int m = (int) num (f.item (mults, i));
            const double v = num (f.item (knots, i));
            for (int j = 0; j < m && k.size() < 100000; ++j)
                k.push_back (v);
        }
        return k;
    }

    /** Knots for the B-spline forms without explicit ones. */
    static std::vector<double> implicitKnots (T form, int n, int p)
    {
        std::vector<double> k;
        if (form == T::BEZIER_CURVE || form == T::BEZIER_SURFACE)
        {
            const int segs = p > 0 && (n - 1) % p == 0 ? (n - 1) / p : 1;
            for (int j = 0; j <= p; ++j) k.push_back (0.0);
            for (int s = 1; s < segs; ++s)
                for (int j = 0; j < p; ++j) k.push_back (s);
            for (int j = 0; j <= p; ++j) k.push_back (segs);
        }
        else if (form == T::QUASI_UNIFORM_CURVE || form == T::QUASI_UNIFORM_SURFACE)
        {
            for (int j = 0; j <= p; ++j) k.push_back (0.0);
            for (int s = 1; s < n - p; ++s) k.push_back (s);
            for (int j = 0; j <= p; ++j) k.push_back (std::max (1, n - p));
        }
        else
            for (int i = 0; i < n + p + 1; ++i)
                k.push_back (i);
        return k;
    }

    std::shared_ptr<const Curve> bsplineCurve (const Entity& e) const
    {
        int degree = 0;
        const Value* ctrl = nullptr;
        const Value* mults = nullptr;
        const Value* knots = nullptr;
        const Value* weights = nullptr;
        T form = T::B_SPLINE_CURVE_WITH_KNOTS;
        if (f.isComplex (e))
        {
            const Part* bs = partOf (e, T::B_SPLINE_CURVE);
            if (bs == nullptr)
                return nullptr;
            degree = (int) num (f.param (*bs, 0));
            ctrl = &f.param (*bs, 1);
            if (const Part* k = partOf (e, T::B_SPLINE_CURVE_WITH_KNOTS))
            {
                mults = &f.param (*k, 0);
                knots = &f.param (*k, 1);
            }
            else
                for (T t : { T::BEZIER_CURVE, T::QUASI_UNIFORM_CURVE, T::UNIFORM_CURVE })
                    if (has (e, t))
                        form = t;
            if (const Part* w = partOf (e, T::RATIONAL_B_SPLINE_CURVE))
                weights = &f.param (*w, 0);
        }
        else
        {
            form = typeOf (e);
            degree = (int) num (arg (e, 1));
            ctrl = &arg (e, 2);
            if (form == T::B_SPLINE_CURVE_WITH_KNOTS)
            {
                mults = &arg (e, 6);
                knots = &arg (e, 7);
            }
        }
        std::vector<Vec3> pts;
        for (size_t i = 0, n = f.size (*ctrl); i < n; ++i)
        {
            Vec3 p;
            if (! point (refItem (*ctrl, i), p))
                return nullptr;
            pts.push_back (p);
        }
        BSplineBasis basis;
        basis.degree = degree;
        basis.knots = mults != nullptr ? knotVector (*mults, *knots) : implicitKnots (form, (int) pts.size(), degree);
        std::vector<double> w;
        if (weights != nullptr)
            for (size_t i = 0, n = f.size (*weights); i < n; ++i)
                w.push_back (num (f.item (*weights, i), 1.0));
        if (basis.degree < 1 || basis.degree > BSplineBasis::kMaxDegree || basis.knots.size() != pts.size() + (size_t) degree + 1)
            return nullptr;
        auto c = std::make_shared<BSplineCurve> (std::move (basis), std::move (pts), std::move (w));
        return c->valid() ? c : nullptr;
    }

    CurveRef curve (const Entity* e, int depth = 0)
    {
        if (e == nullptr || depth > 8)
            return {};
        if (const auto it = curves.find (e->number); it != curves.end())
            return it->second;
        CurveRef r = makeCurve (*e, depth);
        curves.emplace (e->number, r);
        return r;
    }

    CurveRef makeCurve (const Entity& e, int depth)
    {
        if (f.isComplex (e))
            return { has (e, T::B_SPLINE_CURVE) ? bsplineCurve (e) : nullptr, false };
        switch (typeOf (e))
        {
            case T::LINE:
            {
                Vec3 p, d;
                if (point (refArg (e, 1), p) && direction (refArg (e, 2), d) && d.norm() > 0.0)
                    return { std::make_shared<LineCurve> (p, d), false };
                return {};
            }
            case T::CIRCLE:
            case T::ELLIPSE:
            {
                Frame fr;
                if (! placement (refArg (e, 1), 1.0, fr))
                    return {};
                const double a = num (arg (e, 2)), b = typeOf (e) == T::CIRCLE ? a : num (arg (e, 3));
                if (! (a > 0.0) || ! (b > 0.0))
                    return {};
                return { std::make_shared<ConicCurve> (fr, a, b), false };
            }
            case T::B_SPLINE_CURVE_WITH_KNOTS:
            case T::BEZIER_CURVE:
            case T::QUASI_UNIFORM_CURVE:
            case T::UNIFORM_CURVE:
                return { bsplineCurve (e), false };
            case T::POLYLINE:
            {
                std::vector<Vec3> pts;
                const Value& list = arg (e, 1);
                for (size_t i = 0, n = f.size (list); i < n; ++i)
                {
                    Vec3 p;
                    if (point (refItem (list, i), p))
                        pts.push_back (p);
                }
                if (pts.size() < 2)
                    return {};
                return { std::make_shared<PolylineCurve> (std::move (pts)), false };
            }
            case T::TRIMMED_CURVE:
            {
                CurveRef b = curve (refArg (e, 1), depth + 1);
                if (! f.logical (arg (e, 4), true))
                    b.reversed = ! b.reversed;
                return b;
            }
            case T::SURFACE_CURVE:
            case T::SEAM_CURVE:
            case T::INTERSECTION_CURVE:
                return curve (refArg (e, 1), depth + 1);
            default:
                return {};
        }
    }

    std::shared_ptr<const Surface> bsplineSurface (const Entity& e) const
    {
        int du = 0, dv = 0;
        const Value* ctrl = nullptr;
        const Value *um = nullptr, *vm = nullptr, *uk = nullptr, *vk = nullptr, *weights = nullptr;
        T form = T::B_SPLINE_SURFACE_WITH_KNOTS;
        if (f.isComplex (e))
        {
            const Part* bs = partOf (e, T::B_SPLINE_SURFACE);
            if (bs == nullptr)
                return nullptr;
            du = (int) num (f.param (*bs, 0));
            dv = (int) num (f.param (*bs, 1));
            ctrl = &f.param (*bs, 2);
            if (const Part* k = partOf (e, T::B_SPLINE_SURFACE_WITH_KNOTS))
            {
                um = &f.param (*k, 0);
                vm = &f.param (*k, 1);
                uk = &f.param (*k, 2);
                vk = &f.param (*k, 3);
            }
            else
                for (T t : { T::BEZIER_SURFACE, T::QUASI_UNIFORM_SURFACE, T::UNIFORM_SURFACE })
                    if (has (e, t))
                        form = t;
            if (const Part* w = partOf (e, T::RATIONAL_B_SPLINE_SURFACE))
                weights = &f.param (*w, 0);
        }
        else
        {
            form = typeOf (e);
            du = (int) num (arg (e, 1));
            dv = (int) num (arg (e, 2));
            ctrl = &arg (e, 3);
            if (form == T::B_SPLINE_SURFACE_WITH_KNOTS)
            {
                um = &arg (e, 8);
                vm = &arg (e, 9);
                uk = &arg (e, 10);
                vk = &arg (e, 11);
            }
        }
        const size_t nu = f.size (*ctrl);
        const size_t nv = nu > 0 ? f.size (f.item (*ctrl, 0)) : 0;
        if (nu < 2 || nv < 2)
            return nullptr;
        std::vector<Vec3> pts;
        pts.reserve (nu * nv);
        for (size_t i = 0; i < nu; ++i)
        {
            const Value& row = f.item (*ctrl, i);
            if (f.size (row) != nv)
                return nullptr;
            for (size_t j = 0; j < nv; ++j)
            {
                Vec3 p;
                if (! point (refItem (row, j), p))
                    return nullptr;
                pts.push_back (p);
            }
        }
        BSplineBasis bu, bv;
        bu.degree = du;
        bv.degree = dv;
        bu.knots = um != nullptr ? knotVector (*um, *uk) : implicitKnots (form, (int) nu, du);
        bv.knots = vm != nullptr ? knotVector (*vm, *vk) : implicitKnots (form, (int) nv, dv);
        if (bu.knots.size() != nu + (size_t) du + 1 || bv.knots.size() != nv + (size_t) dv + 1)
            return nullptr;
        std::vector<double> w;
        if (weights != nullptr)
        {
            for (size_t i = 0; i < f.size (*weights); ++i)
            {
                const Value& row = f.item (*weights, i);
                for (size_t j = 0; j < f.size (row); ++j)
                    w.push_back (num (f.item (row, j), 1.0));
            }
            if (w.size() != pts.size())
                w.clear();
        }
        auto s = std::make_shared<BSplineSurface> (std::move (bu), std::move (bv), std::move (pts), std::move (w));
        return s->valid() ? s : nullptr;
    }

    SurfaceRef surface (const Entity* e, double angleUnit, int depth = 0)
    {
        if (e == nullptr || depth > 8)
            return {};
        if (const auto it = surfaces.find (e->number); it != surfaces.end())
            return it->second;
        SurfaceRef r = makeSurface (*e, angleUnit, depth);
        surfaces.emplace (e->number, r);
        return r;
    }

    SurfaceRef makeSurface (const Entity& e, double angleUnit, int depth)
    {
        if (f.isComplex (e))
            return { has (e, T::B_SPLINE_SURFACE) ? bsplineSurface (e) : nullptr, false };
        Frame fr;
        switch (typeOf (e))
        {
            case T::PLANE:
                if (placement (refArg (e, 1), 1.0, fr))
                    return { std::make_shared<PlaneSurface> (fr), false };
                return {};
            case T::CYLINDRICAL_SURFACE:
                if (placement (refArg (e, 1), 1.0, fr) && num (arg (e, 2)) > 0.0)
                    return { std::make_shared<ConeSurface> (fr, num (arg (e, 2)), 0.0), false };
                return {};
            case T::CONICAL_SURFACE:
            {
                if (! placement (refArg (e, 1), 1.0, fr))
                    return {};
                double a = num (arg (e, 3)) * angleUnit;
                if (std::abs (a) >= 0.5 * scm::smap::kPi)   // an angle in degrees read as radians
                    a = num (arg (e, 3)) * scm::smap::kPi / 180.0;
                if (! (std::abs (a) < 0.5 * scm::smap::kPi))
                    return {};
                return { std::make_shared<ConeSurface> (fr, num (arg (e, 2)), a), false };
            }
            case T::SPHERICAL_SURFACE:
                if (placement (refArg (e, 1), 1.0, fr) && num (arg (e, 2)) > 0.0)
                    return { std::make_shared<SphereSurface> (fr, num (arg (e, 2))), false };
                return {};
            case T::TOROIDAL_SURFACE:
            case T::DEGENERATE_TOROIDAL_SURFACE:
                if (placement (refArg (e, 1), 1.0, fr) && num (arg (e, 3)) > 0.0)
                    return { std::make_shared<TorusSurface> (fr, num (arg (e, 2)), num (arg (e, 3))), false };
                return {};
            case T::B_SPLINE_SURFACE_WITH_KNOTS:
            case T::BEZIER_SURFACE:
            case T::QUASI_UNIFORM_SURFACE:
            case T::UNIFORM_SURFACE:
                return { bsplineSurface (e), false };
            case T::SURFACE_OF_REVOLUTION:
            {
                const CurveRef c = curve (refArg (e, 1));
                const Entity* ax = refArg (e, 2);
                Vec3 o, a { 0, 0, 1 };
                if (c.curve == nullptr || ax == nullptr || ! point (refArg (*ax, 1), o))
                    return {};
                direction (refArg (*ax, 2), a);
                return { std::make_shared<RevolutionSurface> (c.curve, o, a), c.reversed };
            }
            case T::SURFACE_OF_LINEAR_EXTRUSION:
            {
                const CurveRef c = curve (refArg (e, 1));
                Vec3 d;
                if (c.curve == nullptr || ! direction (refArg (e, 2), d) || ! (d.norm() > 0.0))
                    return {};
                return { std::make_shared<ExtrusionSurface> (c.curve, d), c.reversed };
            }
            case T::OFFSET_SURFACE:
            {
                const SurfaceRef b = surface (refArg (e, 1), angleUnit, depth + 1);
                if (b.surface == nullptr)
                    return {};
                const double d = num (arg (e, 2));
                return { std::make_shared<OffsetSurface> (b.surface, b.flipped ? -d : d), b.flipped };
            }
            case T::RECTANGULAR_TRIMMED_SURFACE:
            case T::CURVE_BOUNDED_SURFACE:
                return surface (refArg (e, 1), angleUnit, depth + 1);
            default:
                return {};
        }
    }

    //==========================================================================
    // the items' faces
    void prepareItem (const Instance& in)
    {
        if (itemIndex.count (in.item->number))
            return;
        itemIndex[in.item->number] = itemData.size();
        itemData.emplace_back();
        itemData.back().unit = in.units.length;
        walk (itemData.size() - 1, *in.item, false, colourFor (*in.item, 0), in.units.angle, 0);
    }

    void walkList (size_t item, const Value& list, bool reversed, uint32_t colour, double angle, int depth)
    {
        for (size_t i = 0, n = f.size (list); i < n; ++i)
            if (const Entity* e = refItem (list, i))
                walk (item, *e, reversed, colour, angle, depth + 1);
    }

    void walk (size_t item, const Entity& e, bool reversed, uint32_t colour, double angle, int depth)
    {
        if (depth > 16 || hidden.count (e.number))
            return;
        colour = colourFor (e, colour);
        if (f.isComplex (e))
        {
            if (const Part* p = partOf (e, T::MANIFOLD_SOLID_BREP))
                if (const Entity* s = f.entity (f.param (*p, 0)))
                    walk (item, *s, reversed, colour, angle, depth + 1);
            if (const Part* p = partOf (e, T::BREP_WITH_VOIDS))
                walkList (item, f.param (*p, 0), reversed, colour, angle, depth);
            return;
        }
        switch (typeOf (e))
        {
            case T::MANIFOLD_SOLID_BREP:
            case T::FACETED_BREP:
                if (const Entity* s = refArg (e, 1))
                    walk (item, *s, reversed, colour, angle, depth + 1);
                break;
            case T::BREP_WITH_VOIDS:
                if (const Entity* s = refArg (e, 1))
                    walk (item, *s, reversed, colour, angle, depth + 1);
                walkList (item, arg (e, 2), reversed, colour, angle, depth);
                break;
            case T::SHELL_BASED_SURFACE_MODEL:
            case T::FACE_BASED_SURFACE_MODEL:
            case T::CLOSED_SHELL:
            case T::OPEN_SHELL:
            case T::CONNECTED_FACE_SET:
            case T::TESSELLATED_SOLID:
            case T::TESSELLATED_SHELL:
                walkList (item, arg (e, 1), reversed, colour, angle, depth);
                break;
            case T::ORIENTED_CLOSED_SHELL:
            case T::ORIENTED_OPEN_SHELL:
            case T::ORIENTED_FACE:
                if (const Entity* s = refArg (e, 2))
                    walk (item, *s, reversed != ! f.logical (arg (e, 3), true), colour, angle, depth + 1);
                break;
            case T::ADVANCED_FACE:
            case T::FACE_SURFACE:
                addFace (item, e, reversed, colour, angle);
                break;
            case T::TRIANGULATED_FACE:
            case T::TRIANGULATED_SURFACE_SET:
            case T::COMPLEX_TRIANGULATED_FACE:
            case T::COMPLEX_TRIANGULATED_SURFACE_SET:
            {
                FaceJob fj;
                fj.face = &e;
                fj.tessellated = true;
                fj.reversed = reversed;
                fj.colour = colour;
                if (const Entity* coords = refArg (e, 1))
                {
                    const Value& pc = arg (*coords, 2);
                    for (size_t i = 0, n = f.size (pc); i < n; ++i)
                    {
                        const Value& c = f.item (pc, i);
                        if (f.size (c) >= 3)
                            itemData[item].grow ({ num (f.item (c, 0)), num (f.item (c, 1)), num (f.item (c, 2)) });
                    }
                }
                itemData[item].faces.push_back (faces.size());
                faces.push_back (std::move (fj));
                break;
            }
            default:
                break;
        }
    }

    int edgeJob (size_t item, const Entity& edge)
    {
        if (const auto it = edgeIndex.find (edge.number); it != edgeIndex.end())
            return it->second;
        EdgeJob ej;
        const Entity* v0 = refArg (edge, 1);
        const Entity* v1 = refArg (edge, 2);
        if (! vertex (v0, ej.p0) || ! vertex (v1, ej.p1))
            return -1;
        itemData[item].grow (ej.p0);
        itemData[item].grow (ej.p1);
        ej.closed = v0 == v1 || (ej.p0 - ej.p1).norm() == 0.0;
        const Entity* geom = refArg (edge, 3);
        ej.curve = curve (geom);
        ej.sameSense = f.logical (arg (edge, 4), true) != ej.curve.reversed;
        if (ej.curve.curve == nullptr && geom != nullptr)
            ++unknownCurves;
        const int id = (int) edges.size();
        edges.push_back (std::move (ej));
        edgeIndex[edge.number] = id;
        return id;
    }

    void addFace (size_t item, const Entity& face, bool reversed, uint32_t colour, double angle)
    {
        FaceJob fj;
        fj.face = &face;
        fj.reversed = reversed;
        fj.colour = colour;
        const Entity* geom = refArg (face, 2);
        fj.surface = surface (geom, angle);
        fj.unknownSurface = fj.surface.surface == nullptr && geom != nullptr;
        fj.sameSense = f.logical (arg (face, 3), true);
        const Value& bounds = arg (face, 1);
        for (size_t b = 0, nb = f.size (bounds); b < nb; ++b)
        {
            const Entity* bound = refItem (bounds, b);
            if (bound == nullptr)
                continue;
            const Entity* loop = refArg (*bound, 1);
            if (loop == nullptr)
                continue;
            LoopSpec L;
            L.reversed = ! f.logical (arg (*bound, 2), true);
            const T lt = typeOf (*loop);
            if (lt == T::EDGE_LOOP)
            {
                const Value& list = arg (*loop, 1);
                for (size_t i = 0, n = f.size (list); i < n; ++i)
                {
                    const Entity* oe = refItem (list, i);
                    bool forward = true;
                    for (int guard = 0; oe != nullptr && typeOf (*oe) == T::ORIENTED_EDGE && guard < 4; ++guard)
                    {
                        forward = forward == f.logical (arg (*oe, 4), true);
                        oe = refArg (*oe, 3);
                    }
                    if (oe == nullptr || typeOf (*oe) != T::EDGE_CURVE)
                        continue;
                    const int id = edgeJob (item, *oe);
                    if (id >= 0)
                        L.edges.push_back ({ id, forward });
                }
                if (L.edges.empty())
                    continue;
            }
            else if (lt == T::POLY_LOOP)
            {
                L.kind = 1;
                const Value& list = arg (*loop, 1);
                for (size_t i = 0, n = f.size (list); i < n; ++i)
                {
                    Vec3 p;
                    if (point (refItem (list, i), p))
                    {
                        if (! L.points.empty() && (p - L.points.back()).norm() == 0.0)
                            continue;
                        L.points.push_back (p);
                        itemData[item].grow (p);
                    }
                }
                if (L.points.size() > 1 && (L.points.front() - L.points.back()).norm() == 0.0)
                    L.points.pop_back();
                if (L.points.size() < 3)
                    continue;
            }
            else if (lt == T::VERTEX_LOOP)
            {
                L.kind = 2;
                Vec3 p;
                if (! vertex (refArg (*loop, 1), p))
                    continue;
                L.points.push_back (p);
                itemData[item].grow (p);
            }
            else
                continue;
            fj.loops.push_back (std::move (L));
        }
        itemData[item].faces.push_back (faces.size());
        faces.push_back (std::move (fj));
    }

    void sampleEdgeJob (EdgeJob& ej) const
    {
        ej.pts = sampleEdge (ej.curve.curve.get(), ej.p0, ej.p1, ej.sameSense, ej.closed, ej.tol > 0.0 ? ej.tol : 1e-3);
    }

    void faceJob (FaceJob& fj) const
    {
        if (fj.tessellated)
        {
            fj.ok = triangulated (*fj.face, fj.mesh);
        }
        else
        {
            std::vector<BoundaryLoop> loops;
            int use = 0;
            for (const LoopSpec& L : fj.loops)
            {
                BoundaryLoop B;
                if (L.kind == 0)
                {
                    const size_t n = L.edges.size();
                    for (size_t k = 0; k < n; ++k)
                    {
                        const auto& [id, fwd0] = L.edges[L.reversed ? n - 1 - k : k];
                        const bool fwd = fwd0 != L.reversed;
                        const auto& pts = edges[(size_t) id].pts;
                        const size_t m = pts.size();
                        for (size_t j = 0; j + 1 < m; ++j)
                        {
                            B.points.push_back (pts[fwd ? j : m - 1 - j]);
                            B.edges.push_back (id);
                            B.uses.push_back (use);
                        }
                        ++use;
                    }
                }
                else
                {
                    B.points = L.points;
                    if (L.reversed)
                        std::reverse (B.points.begin(), B.points.end());
                }
                if (! B.points.empty())
                    loops.push_back (std::move (B));
            }
            if (fj.unknownSurface)
                fj.ok = tessellateFace (nullptr, loops, true, fj.tol, fj.mesh);
            else
                fj.ok = tessellateFace (fj.surface.surface.get(), loops, fj.sameSense != fj.surface.flipped, fj.tol, fj.mesh);
        }
        if (fj.ok && fj.reversed)
        {
            for (auto& n : fj.mesh.normals)
                n = -n;
            for (auto& t : fj.mesh.triangles)
                std::swap (t[1], t[2]);
        }
    }

    bool triangulated (const Entity& e, FaceMesh& out) const
    {
        const T t = typeOf (e);
        const bool isFace = t == T::TRIANGULATED_FACE || t == T::COMPLEX_TRIANGULATED_FACE;
        const bool strips = t == T::COMPLEX_TRIANGULATED_FACE || t == T::COMPLEX_TRIANGULATED_SURFACE_SET;
        const Entity* coords = refArg (e, 1);
        if (coords == nullptr)
            return false;
        std::vector<Vec3> P;
        const Value& pc = arg (*coords, 2);
        for (size_t i = 0, n = f.size (pc); i < n; ++i)
        {
            const Value& c = f.item (pc, i);
            P.push_back ({ num (f.item (c, 0)), num (f.item (c, 1)), num (f.item (c, 2)) });
        }
        const Value& normals = arg (e, 3);
        const Value& pnindex = arg (e, isFace ? 5 : 4);
        const size_t nIdx = f.size (pnindex), nNorm = f.size (normals);
        std::unordered_map<int64_t, int> vertexOf;
        auto vertexFor = [&] (int64_t i) -> int
        {
            if (const auto it = vertexOf.find (i); it != vertexOf.end())
                return it->second;
            int64_t p = i;
            if (nIdx > 0)
                p = i >= 1 && (size_t) i <= nIdx ? (int64_t) num (f.item (pnindex, (size_t) i - 1)) : 0;
            if (p < 1 || (size_t) p > P.size())
                return -1;
            Vec3 nrm;
            const size_t ni = nNorm == 1 ? 0 : (size_t) i - 1;
            if (nNorm > 0 && ni < nNorm)
            {
                const Value& nv = f.item (normals, ni);
                nrm = Vec3 { num (f.item (nv, 0)), num (f.item (nv, 1)), num (f.item (nv, 2)) }.normalised();
            }
            const int id = (int) out.positions.size();
            out.positions.push_back (P[(size_t) p - 1]);
            out.normals.push_back (nrm);
            vertexOf[i] = id;
            return id;
        };
        auto addTri = [&] (int64_t a, int64_t b, int64_t c)
        {
            const int ia = vertexFor (a), ib = vertexFor (b), ic = vertexFor (c);
            if (ia >= 0 && ib >= 0 && ic >= 0 && ia != ib && ib != ic && ia != ic)
                out.triangles.push_back ({ ia, ib, ic });
        };
        if (! strips)
        {
            const Value& tris = arg (e, isFace ? 6 : 5);
            for (size_t i = 0, n = f.size (tris); i < n; ++i)
            {
                const Value& tr = f.item (tris, i);
                if (f.size (tr) >= 3)
                    addTri ((int64_t) num (f.item (tr, 0)), (int64_t) num (f.item (tr, 1)), (int64_t) num (f.item (tr, 2)));
            }
        }
        else
        {
            const Value& ts = arg (e, isFace ? 6 : 5);
            for (size_t i = 0, n = f.size (ts); i < n; ++i)
            {
                const Value& s = f.item (ts, i);
                for (size_t k = 2, m = f.size (s); k < m; ++k)
                {
                    const auto a = (int64_t) num (f.item (s, k - 2)), b = (int64_t) num (f.item (s, k - 1)), c = (int64_t) num (f.item (s, k));
                    if (k % 2 == 0)
                        addTri (a, b, c);
                    else
                        addTri (b, a, c);
                }
            }
            const Value& fans = arg (e, isFace ? 7 : 6);
            for (size_t i = 0, n = f.size (fans); i < n; ++i)
            {
                const Value& s = f.item (fans, i);
                for (size_t k = 2, m = f.size (s); k < m; ++k)
                    addTri ((int64_t) num (f.item (s, 0)), (int64_t) num (f.item (s, k - 1)), (int64_t) num (f.item (s, k)));
            }
        }
        // normals the file left out: from the triangles
        std::vector<Vec3> acc (out.positions.size());
        bool missing = false;
        for (const Vec3& n : out.normals)
            missing = missing || n.norm() < 0.5;
        if (missing)
        {
            for (const auto& tr : out.triangles)
            {
                const Vec3 n = (out.positions[(size_t) tr[1]] - out.positions[(size_t) tr[0]]).cross (out.positions[(size_t) tr[2]] - out.positions[(size_t) tr[0]]);
                for (int k : tr)
                    acc[(size_t) k] += n;
            }
            for (size_t i = 0; i < out.normals.size(); ++i)
                if (out.normals[i].norm() < 0.5)
                    out.normals[i] = acc[i].normalised();
        }
        return ! out.triangles.empty();
    }

    //==========================================================================
    void assemble()
    {
        auto& m = res.mesh;
        size_t total = 0;
        for (const auto& in : instances)
            for (size_t fi : itemData[itemIndex.at (in.item->number)].faces)
                total += faces[fi].mesh.triangles.size();
        bool cut = false;
        if (total > opt.maxTriangles)
            cut = true;
        m.indices.reserve (std::min (total, opt.maxTriangles) * 3);
        m.colours.reserve (std::min (total, opt.maxTriangles));
        for (const auto& in : instances)
        {
            const ItemData& it = itemData[itemIndex.at (in.item->number)];
            Affine a = in.toWorld;
            a.m = a.m * in.units.length;
            const bool mirror = a.m.determinant() < 0.0;
            for (size_t fi : it.faces)
            {
                const FaceJob& fj = faces[fi];
                if (! fj.ok)
                    continue;
                if (m.numTriangles() + fj.mesh.triangles.size() > opt.maxTriangles)
                {
                    cut = true;
                    continue;
                }
                const auto base = (uint32_t) m.numVertices();
                for (size_t i = 0; i < fj.mesh.positions.size(); ++i)
                {
                    const Vec3 p = a.apply (fj.mesh.positions[i]);
                    const Vec3 n = a.applyDir (fj.mesh.normals[i]).normalised();
                    m.positions.insert (m.positions.end(), { (float) p.x, (float) p.y, (float) p.z });
                    m.normals.insert (m.normals.end(), { (float) n.x, (float) n.y, (float) n.z });
                }
                const uint32_t colour = fj.colour != 0 ? fj.colour : in.colour;
                for (const auto& t : fj.mesh.triangles)
                {
                    m.indices.push_back (base + (uint32_t) t[0]);
                    m.indices.push_back (base + (uint32_t) (mirror ? t[2] : t[1]));
                    m.indices.push_back (base + (uint32_t) (mirror ? t[1] : t[2]));
                    m.colours.push_back (colour);
                }
            }
        }
        if (cut)
            res.warnings.push_back ("The model is very detailed: only its first " + std::to_string (m.numTriangles()) + " triangles are shown.");
    }
};
} // namespace

ReadResult readText (std::string_view text, const ReadOptions& options, const std::function<bool (double)>& progress)
{
    ReadResult res;
    try
    {
        File file;
        std::string error;
        const bool parsed = file.parse (text, error, [&progress] (double x) { return ! progress || progress (0.35 * x); });
        if (! parsed)
        {
            res.error = error.empty() ? "This is not a STEP file." : error;
            return res;
        }
        res.schema = file.schema();
        res.name = file.headerName();
        res.originatingSystem = file.originatingSystem();
        res.skippedEntities = file.numSkipped();
        if (file.numSkipped() > 0)
            res.warnings.push_back (std::to_string (file.numSkipped()) + " entity instance(s) could not be read.");
        Reader reader (file, options, res);
        if (! reader.run (progress))
            res.mesh.clear();
    }
    catch (const std::bad_alloc&)
    {
        res = {};
        res.error = "Not enough memory to read this model.";
    }
    catch (const std::exception&)
    {
        res = {};
        res.error = "This model could not be read.";
    }
    return res;
}
} // namespace sc::step
