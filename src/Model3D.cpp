// SpectroCraft - 3D models placed in a sound map; see include/Model3D.h
#include "Model3D.h"
#include "StepReader.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_map>

namespace sc::model3d
{
namespace
{
constexpr double kPi = scm::smap::kPi;

/** A number at p (sign, digits, point, exponent), p moved past it. False when there is none. */
bool parseNumber (const char*& p, const char* end, double& out) noexcept
{
    const char* s = p;
    bool neg = false;
    if (s < end && (*s == '+' || *s == '-'))
        neg = *s++ == '-';
    uint64_t mant = 0;
    int exp10 = 0, digits = 0;
    bool any = false;
    for (; s < end && *s >= '0' && *s <= '9'; ++s, any = true)
    {
        if (digits < 18) { mant = mant * 10 + (uint64_t) (*s - '0'); if (mant != 0) ++digits; }
        else ++exp10;
    }
    if (s < end && *s == '.')
        for (++s; s < end && *s >= '0' && *s <= '9'; ++s, any = true)
            if (digits < 18) { mant = mant * 10 + (uint64_t) (*s - '0'); --exp10; if (mant != 0) ++digits; }
    if (! any)
    {
        // inf / nan written by some tools: not a usable coordinate
        return false;
    }
    if (s < end && (*s == 'e' || *s == 'E'))
    {
        const char* e = s + 1;
        bool eneg = false;
        if (e < end && (*e == '+' || *e == '-'))
            eneg = *e++ == '-';
        int ev = 0;
        bool edig = false;
        for (; e < end && *e >= '0' && *e <= '9'; ++e, edig = true)
            ev = std::min (ev * 10 + (*e - '0'), 10000);
        if (edig)
        {
            exp10 += eneg ? -ev : ev;
            s = e;
        }
    }
    double v = (double) mant;
    if (exp10 != 0)
        v *= std::pow (10.0, (double) exp10);
    out = neg ? -v : v;
    p = s;
    return std::isfinite (out);
}

bool isSpace (char c) noexcept { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }

void skipSpaces (const char*& p, const char* end) noexcept
{
    while (p < end && isSpace (*p))
        ++p;
}

std::string_view word (const char*& p, const char* end) noexcept
{
    skipSpaces (p, end);
    const char* s = p;
    while (p < end && ! isSpace (*p))
        ++p;
    return { s, (size_t) (p - s) };
}

bool startsWithNoCase (std::string_view s, std::string_view prefix) noexcept
{
    if (s.size() < prefix.size())
        return false;
    for (size_t i = 0; i < prefix.size(); ++i)
        if (std::tolower ((unsigned char) s[i]) != std::tolower ((unsigned char) prefix[i]))
            return false;
    return true;
}

void addTriangle (mesh3d::Mesh& m, const Vec3& a, const Vec3& b, const Vec3& c, uint32_t colour)
{
    const auto base = (uint32_t) m.numVertices();
    for (const Vec3* v : { &a, &b, &c })
        m.positions.insert (m.positions.end(), { (float) v->x, (float) v->y, (float) v->z });
    m.indices.insert (m.indices.end(), { base, base + 1, base + 2 });
    m.colours.push_back (colour);
}

uint32_t argbOf (double r, double g, double b, double a) noexcept
{
    auto c = [] (double v) { return (uint32_t) std::lround (std::clamp (std::isfinite (v) ? v : 0.0, 0.0, 1.0) * 255.0); };
    return (std::max<uint32_t> (c (a), 1) << 24) | (c (r) << 16) | (c (g) << 8) | c (b);
}

double wrapDegrees (double d) noexcept
{
    d = std::fmod (d, 360.0);
    if (d > 180.0) d -= 360.0;
    if (d <= -180.0) d += 360.0;
    return std::abs (d) < 1e-9 ? 0.0 : d;
}

juce::var vecVar (const Vec3& v)
{
    juce::Array<juce::var> a { v.x, v.y, v.z };
    return a;
}

Vec3 varVec (const juce::var& v, const Vec3& fallback)
{
    if (! v.isArray() || v.size() < 3)
        return fallback;
    const Vec3 r { (double) v[0], (double) v[1], (double) v[2] };
    return std::isfinite (r.x) && std::isfinite (r.y) && std::isfinite (r.z) ? r : fallback;
}

juce::String schemaName (const std::string& schema)
{
    const juce::String s = juce::String (schema).toUpperCase();
    if (s.startsWith ("AUTOMOTIVE_DESIGN")) return "AP214";
    if (s.startsWith ("CONFIG_CONTROL_DESIGN") || s.startsWith ("AP203")) return "AP203";
    if (s.startsWith ("AP242")) return "AP242";
    if (s.startsWith ("AP214")) return "AP214";
    return s.upToFirstOccurrenceOf (" ", false, false).upToFirstOccurrenceOf ("{", false, false).trim();
}
} // namespace

//==============================================================================
Format formatOf (const juce::File& f)
{
    const auto ext = f.getFileExtension().toLowerCase();
    if (ext == ".stp" || ext == ".step") return Format::Step;
    if (ext == ".stl") return Format::Stl;
    if (ext == ".obj") return Format::Obj;
    return Format::Unknown;
}

const char* fileFilter() noexcept
{
    return "*.stp;*.step;*.stl;*.obj;*.STP;*.STEP;*.STL;*.OBJ";
}

//==============================================================================
bool readStl (std::string_view data, mesh3d::Mesh& out, std::string& error)
{
    out.clear();
    uint32_t count = 0;
    if (data.size() >= 84)
        std::memcpy (&count, data.data() + 80, 4);
    const bool exactBinary = data.size() >= 84 && (uint64_t) data.size() == 84ull + 50ull * count;
    size_t lead = 0;
    while (lead < data.size() && lead < 512 && isSpace (data[lead]))
        ++lead;
    const bool looksText = startsWithNoCase (data.substr (lead), "solid")
                           && data.substr (0, std::min<size_t> (data.size(), 2048)).find ("facet") != std::string_view::npos;
    if (exactBinary || (! looksText && data.size() >= 84 && count > 0 && 84ull + 50ull * count <= (uint64_t) data.size()))
    {
        out.positions.reserve ((size_t) count * 9);
        out.indices.reserve ((size_t) count * 3);
        out.colours.reserve (count);
        for (uint32_t t = 0; t < count; ++t)
        {
            float v[12];
            std::memcpy (v, data.data() + 84 + 50ull * t, sizeof (v));
            bool finite = true;
            for (int k = 3; k < 12; ++k)
                finite = finite && std::isfinite (v[k]);
            if (! finite)
                continue;
            addTriangle (out, { v[3], v[4], v[5] }, { v[6], v[7], v[8] }, { v[9], v[10], v[11] }, 0);
        }
    }
    else if (looksText)
    {
        const char* p = data.data();
        const char* end = p + data.size();
        std::vector<Vec3> facet;
        while (p < end)
        {
            const auto w = word (p, end);
            if (w.empty())
                break;
            if (w == "vertex")
            {
                double c[3];
                bool ok = true;
                for (double& x : c)
                {
                    skipSpaces (p, end);
                    ok = ok && parseNumber (p, end, x);
                }
                if (! ok)
                {
                    error = "This STL file has a vertex that cannot be read.";
                    out.clear();
                    return false;
                }
                facet.push_back ({ c[0], c[1], c[2] });
            }
            else if (w == "endloop" || w == "endfacet")
            {
                for (size_t k = 2; k < facet.size(); ++k)
                    addTriangle (out, facet[0], facet[k - 1], facet[k], 0);
                facet.clear();
            }
        }
    }
    else
    {
        error = "This is not an STL file.";
        return false;
    }
    if (out.empty())
    {
        error = "This STL file holds no triangle.";
        return false;
    }
    computeNormals (out);
    return true;
}

//==============================================================================
namespace
{
struct ObjMaterial
{
    uint32_t colour = 0;
};

void readMtl (std::string_view text, std::unordered_map<std::string, ObjMaterial>& out)
{
    const char* p = text.data();
    const char* end = p + text.size();
    std::string current;
    double kd[3] = { 0.8, 0.8, 0.8 }, alpha = 1.0;
    bool hasKd = false;
    auto flush = [&]
    {
        if (! current.empty() && hasKd)
            out[current].colour = argbOf (kd[0], kd[1], kd[2], alpha);
    };
    while (p < end)
    {
        const char* lineEnd = std::find (p, end, '\n');
        const char* q = p;
        const auto key = word (q, lineEnd);
        if (key == "newmtl")
        {
            flush();
            skipSpaces (q, lineEnd);
            const char* e = lineEnd;
            while (e > q && isSpace (e[-1])) --e;
            current.assign (q, (size_t) (e - q));
            hasKd = false;
            alpha = 1.0;
        }
        else if (key == "Kd")
        {
            hasKd = true;
            for (double& c : kd)
            {
                skipSpaces (q, lineEnd);
                if (! parseNumber (q, lineEnd, c)) c = 0.8;
            }
        }
        else if (key == "d" || key == "Tr")
        {
            double v = 1.0;
            skipSpaces (q, lineEnd);
            if (parseNumber (q, lineEnd, v))
                alpha = key == "d" ? v : 1.0 - v;
        }
        p = lineEnd < end ? lineEnd + 1 : end;
    }
    flush();
}

/** An OBJ index (1-based, negative: from the end) into [0, count). -1 when out of range. */
int64_t objIndex (int64_t i, size_t count) noexcept
{
    const int64_t r = i > 0 ? i - 1 : (int64_t) count + i;
    return r >= 0 && r < (int64_t) count ? r : -1;
}
} // namespace

bool readObj (std::string_view text, mesh3d::Mesh& out, std::string& error, const std::function<std::string (const std::string&)>& mtl)
{
    out.clear();
    std::vector<Vec3> v, vn;
    std::vector<uint32_t> vcolour;
    bool anyVertexColour = false;
    struct Corner { int64_t v, n; };
    struct Face { std::vector<Corner> corners; uint32_t colour; };
    std::vector<Face> faces;
    std::unordered_map<std::string, ObjMaterial> materials;
    uint32_t currentColour = 0;
    bool allNormals = true;
    const char* p = text.data();
    const char* end = p + text.size();
    while (p < end)
    {
        const char* lineEnd = std::find (p, end, '\n');
        const char* q = p;
        const auto key = word (q, lineEnd);
        if (key == "v")
        {
            double c[6] = { 0, 0, 0, -1, -1, -1 };
            int n = 0;
            for (; n < 6; ++n)
            {
                skipSpaces (q, lineEnd);
                if (! parseNumber (q, lineEnd, c[n]))
                    break;
            }
            if (n < 3)
            {
                error = "This OBJ file has a vertex that cannot be read.";
                return false;
            }
            v.push_back ({ c[0], c[1], c[2] });
            const bool coloured = n == 6 && c[3] >= 0.0 && c[4] >= 0.0 && c[5] >= 0.0;
            vcolour.push_back (coloured ? argbOf (c[3], c[4], c[5], 1.0) : 0);
            anyVertexColour = anyVertexColour || coloured;
        }
        else if (key == "vn")
        {
            double c[3] = { 0, 0, 0 };
            for (double& x : c)
            {
                skipSpaces (q, lineEnd);
                if (! parseNumber (q, lineEnd, x)) x = 0.0;
            }
            vn.push_back ({ c[0], c[1], c[2] });
        }
        else if (key == "f")
        {
            Face face;
            face.colour = currentColour;
            for (;;)
            {
                const auto tok = word (q, lineEnd);
                if (tok.empty())
                    break;
                const char* t = tok.data();
                const char* te = t + tok.size();
                double iv = 0.0;
                if (! parseNumber (t, te, iv))
                    break;
                Corner c { (int64_t) iv, 0 };
                // v/vt/vn, v//vn, v/vt
                if (t < te && *t == '/')
                {
                    ++t;
                    double skip = 0.0;
                    if (t < te && *t != '/')
                        parseNumber (t, te, skip);
                    if (t < te && *t == '/')
                    {
                        ++t;
                        double in = 0.0;
                        if (parseNumber (t, te, in))
                            c.n = (int64_t) in;
                    }
                }
                face.corners.push_back (c);
            }
            if (face.corners.size() >= 3)
            {
                for (const auto& c : face.corners)
                    allNormals = allNormals && c.n != 0;
                faces.push_back (std::move (face));
            }
        }
        else if (key == "usemtl")
        {
            skipSpaces (q, lineEnd);
            const char* e = lineEnd;
            while (e > q && isSpace (e[-1])) --e;
            const auto it = materials.find (std::string (q, (size_t) (e - q)));
            currentColour = it != materials.end() ? it->second.colour : 0;
        }
        else if (key == "mtllib" && mtl)
        {
            for (;;)
            {
                const auto name = word (q, lineEnd);
                if (name.empty())
                    break;
                const auto lib = mtl (std::string (name));
                if (! lib.empty())
                    readMtl (lib, materials);
            }
        }
        p = lineEnd < end ? lineEnd + 1 : end;
    }
    if (faces.empty())
    {
        error = v.empty() ? "This is not an OBJ file (no vertex, no face)." : "This OBJ file holds no face.";
        return false;
    }

    allNormals = allNormals && ! vn.empty();
    std::unordered_map<uint64_t, uint32_t> vertexOf;   // (v, vn) -> vertex, with the file's normals
    for (const auto& face : faces)
    {
        std::vector<int64_t> pi, ni;
        for (const auto& c : face.corners)
        {
            pi.push_back (objIndex (c.v, v.size()));
            ni.push_back (allNormals ? objIndex (c.n, vn.size()) : -1);
        }
        uint32_t colour = face.colour;
        if (colour == 0 && anyVertexColour)
        {
            // the face's vertices' mean colour
            uint32_t r = 0, g = 0, b = 0, k = 0;
            for (int64_t i : pi)
                if (i >= 0 && vcolour[(size_t) i] != 0)
                {
                    r += (vcolour[(size_t) i] >> 16) & 0xff;
                    g += (vcolour[(size_t) i] >> 8) & 0xff;
                    b += vcolour[(size_t) i] & 0xff;
                    ++k;
                }
            if (k > 0)
                colour = 0xff000000u | ((r / k) << 16) | ((g / k) << 8) | (b / k);
        }
        for (size_t k = 2; k < pi.size(); ++k)
        {
            const int64_t a[3] = { pi[0], pi[k - 1], pi[k] };
            const int64_t an[3] = { ni[0], ni[k - 1], ni[k] };
            if (a[0] < 0 || a[1] < 0 || a[2] < 0)
                continue;
            if (! allNormals)
            {
                addTriangle (out, v[(size_t) a[0]], v[(size_t) a[1]], v[(size_t) a[2]], colour);
                continue;
            }
            for (int c = 0; c < 3; ++c)
            {
                const uint64_t key = ((uint64_t) a[c] << 32) ^ (uint64_t) (an[c] + 1);
                auto [it, fresh] = vertexOf.try_emplace (key, (uint32_t) out.numVertices());
                if (fresh)
                {
                    const Vec3& pos = v[(size_t) a[c]];
                    const Vec3 nrm = an[c] >= 0 ? vn[(size_t) an[c]].normalised() : Vec3 {};
                    out.positions.insert (out.positions.end(), { (float) pos.x, (float) pos.y, (float) pos.z });
                    out.normals.insert (out.normals.end(), { (float) nrm.x, (float) nrm.y, (float) nrm.z });
                }
                out.indices.push_back (it->second);
            }
            out.colours.push_back (colour);
        }
    }
    if (out.empty())
    {
        error = "This OBJ file's faces point to vertices it does not have.";
        return false;
    }
    if (! allNormals)
        computeNormals (out);
    return true;
}

//==============================================================================
void computeNormals (mesh3d::Mesh& m, double creaseDeg)
{
    const size_t nt = m.numTriangles();
    // the corners' places, merged
    struct Key
    {
        uint32_t x, y, z;
        bool operator== (const Key& o) const noexcept { return x == o.x && y == o.y && z == o.z; }
    };
    struct KeyHash
    {
        size_t operator() (const Key& k) const noexcept { return (size_t) (k.x * 73856093u) ^ (size_t) (k.y * 19349663u) ^ (size_t) (k.z * 83492791u); }
    };
    auto bits = [] (float f) { f += 0.0f; uint32_t u; std::memcpy (&u, &f, 4); return u; };
    std::unordered_map<Key, uint32_t, KeyHash> placeOf;
    placeOf.reserve (m.numVertices());
    std::vector<uint32_t> place (m.numVertices());
    std::vector<Vec3> places;
    for (size_t i = 0; i < m.numVertices(); ++i)
    {
        const Key k { bits (m.positions[i * 3]), bits (m.positions[i * 3 + 1]), bits (m.positions[i * 3 + 2]) };
        auto [it, fresh] = placeOf.try_emplace (k, (uint32_t) places.size());
        if (fresh)
            places.push_back ({ m.positions[i * 3], m.positions[i * 3 + 1], m.positions[i * 3 + 2] });
        place[i] = it->second;
    }
    // the faces' normals (length: twice the area) and each place's faces
    std::vector<Vec3> fn (nt);
    std::vector<uint32_t> start (places.size() + 1, 0), list (nt * 3);
    for (size_t t = 0; t < nt; ++t)
    {
        const Vec3& a = places[place[m.indices[t * 3]]];
        const Vec3& b = places[place[m.indices[t * 3 + 1]]];
        const Vec3& c = places[place[m.indices[t * 3 + 2]]];
        fn[t] = (b - a).cross (c - a);
        for (size_t k = 0; k < 3; ++k)
            ++start[place[m.indices[t * 3 + k]] + 1];
    }
    for (size_t i = 0; i < places.size(); ++i)
        start[i + 1] += start[i];
    {
        std::vector<uint32_t> fill (start.begin(), start.end() - 1);
        for (size_t t = 0; t < nt; ++t)
            for (size_t k = 0; k < 3; ++k)
                list[fill[place[m.indices[t * 3 + k]]]++] = (uint32_t) t;
    }
    const double cosCrease = std::cos (creaseDeg * kPi / 180.0);
    mesh3d::Mesh r;
    r.colours = m.colours;
    r.indices.resize (nt * 3);
    // per place, the vertices made so far (normal, index)
    std::vector<std::vector<std::pair<Vec3, uint32_t>>> made (places.size());
    for (size_t t = 0; t < nt; ++t)
    {
        const Vec3 n0 = fn[t].normalised();
        for (size_t k = 0; k < 3; ++k)
        {
            const uint32_t pl = place[m.indices[t * 3 + k]];
            Vec3 sum;
            for (uint32_t j = start[pl]; j < start[pl + 1]; ++j)
            {
                const Vec3& other = fn[list[j]];
                const Vec3 on = other.normalised();
                if (n0.norm() == 0.0 || on.dot (n0) >= cosCrease)
                    sum += other;
            }
            Vec3 n = sum.normalised();
            if (n.norm() == 0.0)
                n = n0;
            uint32_t id = 0;
            bool found = false;
            for (const auto& [nn, idx] : made[pl])
                if (nn.dot (n) > 0.99999)
                {
                    id = idx;
                    found = true;
                    break;
                }
            if (! found)
            {
                id = (uint32_t) r.numVertices();
                const Vec3& p = places[pl];
                r.positions.insert (r.positions.end(), { (float) p.x, (float) p.y, (float) p.z });
                r.normals.insert (r.normals.end(), { (float) n.x, (float) n.y, (float) n.z });
                made[pl].push_back ({ n, id });
            }
            r.indices[t * 3 + k] = id;
        }
    }
    m = std::move (r);
}

double guessUnit (const mesh3d::Mesh& m)
{
    std::array<double, 3> lo {}, hi {};
    if (! m.bounds (lo, hi))
        return 0.001;
    const double d = std::sqrt ((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) + (hi[2] - lo[2]) * (hi[2] - lo[2]));
    return d > 50.0 ? 0.001 : 1.0;
}

const std::vector<UnitChoice>& unitChoices()
{
    static const std::vector<UnitChoice> c { { 0.001, "mm" }, { 0.01, "cm" }, { 1.0, "m" }, { 0.0254, "in" }, { 0.3048, "ft" } };
    return c;
}

juce::String unitName (double metres)
{
    for (const auto& u : unitChoices())
        if (std::abs (metres - u.metres) <= 1e-9 * u.metres)
            return u.name;
    return juce::String (metres, 6).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " m";
}

//==============================================================================
Mat3 rotationFromDegrees (const Vec3& deg) noexcept
{
    const double a = deg.x * kPi / 180.0, b = deg.y * kPi / 180.0, g = deg.z * kPi / 180.0;
    const double ca = std::cos (a), sa = std::sin (a), cb = std::cos (b), sb = std::sin (b), cg = std::cos (g), sg = std::sin (g);
    Mat3 r;
    r.m = { cg * cb, cg * sb * sa - sg * ca, cg * sb * ca + sg * sa,
            sg * cb, sg * sb * sa + cg * ca, sg * sb * ca - cg * sa,
            -sb,     cb * sa,                cb * ca };
    return r;
}

Vec3 eulerDegrees (const Mat3& R) noexcept
{
    const double sb = std::clamp (-R (2, 0), -1.0, 1.0);
    const double b = std::asin (sb);
    double a = 0.0, g = 0.0;
    if (std::abs (std::cos (b)) > 1e-9)
    {
        a = std::atan2 (R (2, 1), R (2, 2));
        g = std::atan2 (R (1, 0), R (0, 0));
    }
    else
        g = std::atan2 (-R (0, 1), R (1, 1));
    const double k = 180.0 / kPi;
    return { wrapDegrees (a * k), wrapDegrees (b * k), wrapDegrees (g * k) };
}

Mat3 Placement::rotation() const noexcept
{
    return rotationFromDegrees (rotationDeg);
}

Vec3 Placement::toModel (const Vec3& world) const noexcept
{
    const double f = factor();
    return rotation().transposed() * (world - position) * (f != 0.0 ? 1.0 / f : 0.0);
}

bool Placement::operator== (const Placement& o) const noexcept
{
    return position.x == o.position.x && position.y == o.position.y && position.z == o.position.z
        && rotationDeg.x == o.rotationDeg.x && rotationDeg.y == o.rotationDeg.y && rotationDeg.z == o.rotationDeg.z
        && scale == o.scale && unitM == o.unitM;
}

std::optional<Placement> fitPlacement (const std::vector<Vec3>& model, const std::vector<Vec3>& map, bool withScale,
                                       const Placement& current, double* rms, bool upright)
{
    const size_t n = std::min (model.size(), map.size());
    const double f = current.factor();
    if (n == 0 || ! (f > 0.0))
        return std::nullopt;
    const Mat3 R0 = current.rotation();
    std::vector<Vec3> q (n), p (map.begin(), map.begin() + (std::ptrdiff_t) n);
    Vec3 qc, pc;
    for (size_t i = 0; i < n; ++i)
    {
        q[i] = R0 * (model[i] * f);
        qc += q[i];
        pc += p[i];
    }
    qc = qc / (double) n;
    pc = pc / (double) n;
    Placement out = current;
    if (n == 1)
    {
        out.position = p[0] - q[0];
    }
    else
    {
        double spread = 0.0;
        std::vector<double> cov (9, 0.0);
        for (size_t i = 0; i < n; ++i)
        {
            const Vec3 d = q[i] - qc;
            spread += d.dot (d);
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c)
                    cov[(size_t) (r * 3 + c)] += d[r] * d[c];
        }
        const double size = std::max ({ qc.norm(), std::sqrt (spread), 1e-300 });
        if (spread <= 1e-20 * size * size)
            return std::nullopt;   // every model point at one place
        const auto eig = scm::smap::symmetricEigen (cov, 3);
        const bool line = upright || n == 2 || eig.values[1] <= 1e-9 * eig.values[2];
        Mat3 turn;
        if (line)
        {
            double a = 0.0, b = 0.0;
            for (size_t i = 0; i < n; ++i)
            {
                const Vec3 dq = q[i] - qc, dp = p[i] - pc;
                a += dq.x * dp.x + dq.y * dp.y;
                b += dq.x * dp.y - dq.y * dp.x;
            }
            const double psi = (a == 0.0 && b == 0.0) ? 0.0 : std::atan2 (b, a);
            turn = rotationFromDegrees ({ 0.0, 0.0, psi * 180.0 / kPi });
        }
        else
        {
            Mat3 M = Mat3::zero();
            for (size_t i = 0; i < n; ++i)
            {
                const Vec3 dq = q[i] - qc, dp = p[i] - pc;
                for (int r = 0; r < 3; ++r)
                    for (int c = 0; c < 3; ++c)
                        M (r, c) += dp[r] * dq[c];
            }
            turn = scm::smap::nearestRotation (M);
        }
        double s = 1.0;
        if (withScale)
        {
            double num = 0.0;
            for (size_t i = 0; i < n; ++i)
                num += (turn * (q[i] - qc)).dot (p[i] - pc);
            s = num / spread;
            if (! (s > 1e-9) || ! std::isfinite (s))
                return std::nullopt;
        }
        out.rotationDeg = eulerDegrees (turn * R0);
        out.scale = current.scale * s;
        // from the angles (rounded) the position, so that the centroids meet exactly
        const Vec3 qcNow = out.rotation() * (R0.transposed() * qc) * s;
        out.position = pc - qcNow;
    }
    if (rms != nullptr)
    {
        double e = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const Vec3 d = out.apply (model[i]) - map[i];
            e += d.dot (d);
        }
        *rms = std::sqrt (e / (double) n);
    }
    return out;
}

//==============================================================================
Loaded load (const juce::File& file, const std::function<bool (double)>& progress)
{
    Loaded r;
    const auto format = formatOf (file);
    if (format == Format::Unknown)
    {
        r.error = file.getFileName() + ": not a 3D model SpectroCraft reads (STEP .stp / .step, STL or OBJ).";
        return r;
    }
    if (! file.existsAsFile())
    {
        r.error = file.getFileName() + " is not there.";
        return r;
    }
    juce::MemoryBlock data;
    if (! file.loadFileAsData (data))
    {
        r.error = "Cannot read " + file.getFileName() + ".";
        return r;
    }
    const std::string_view text (static_cast<const char*> (data.getData()), data.getSize());
    std::string error;
    switch (format)
    {
        case Format::Step:
        {
            auto s = sc::step::readText (text, {}, progress);
            if (! s.error.empty())
            {
                r.error = file.getFileName() + ": " + juce::String (s.error);
                return r;
            }
            r.mesh = std::move (s.mesh);
            r.fileUnitM = s.lengthUnit > 0.0 ? s.lengthUnit : 0.001;
            const float k = (float) (1.0 / r.fileUnitM);
            for (auto& v : r.mesh.positions)
                v *= k;
            r.summary << "STEP " << schemaName (s.schema) << ", " << s.faces << (s.faces == 1 ? " face" : " faces");
            if (s.instances > 1)
                r.summary << ", " << s.instances << " parts";
            r.summary << ", in " << unitName (r.fileUnitM);
            if (s.failedFaces > 0)
                r.warnings.add (juce::String (s.failedFaces) + (s.failedFaces == 1 ? " face" : " faces") + " could not be drawn.");
            for (const auto& w : s.warnings)
                r.warnings.add (juce::String (w));
            break;
        }
        case Format::Stl:
            if (! readStl (text, r.mesh, error))
            {
                r.error = file.getFileName() + ": " + juce::String (error);
                return r;
            }
            r.summary << "STL";
            break;
        case Format::Obj:
        {
            const auto dir = file.getParentDirectory();
            if (! readObj (text, r.mesh, error, [&dir] (const std::string& name)
                           {
                               const auto f = dir.getChildFile (juce::String (name).replaceCharacter ('\\', '/'));
                               return f.existsAsFile() && f.getSize() < 64 * 1024 * 1024 ? f.loadFileAsString().toStdString() : std::string();
                           }))
            {
                r.error = file.getFileName() + ": " + juce::String (error);
                return r;
            }
            r.summary << "OBJ";
            break;
        }
        case Format::Unknown:
            break;
    }
    r.summary << ", " << (int) r.mesh.numTriangles() << (r.mesh.numTriangles() == 1 ? " triangle" : " triangles");
    return r;
}

//==============================================================================
juce::File modelsJsonOf (const juce::File& mapFolder)
{
    return mapFolder.getChildFile ("models.json");
}

bool loadEntries (const juce::File& mapFolder, std::vector<Entry>& out, juce::String& error)
{
    out.clear();
    const auto f = modelsJsonOf (mapFolder);
    if (! f.existsAsFile())
        return true;
    juce::var root;
    const auto parsed = juce::JSON::parse (f.loadFileAsString(), root);
    if (parsed.failed() || root["format"].toString() != "spectrocraft-sound-map-models")
    {
        error = "models.json cannot be read" + (parsed.failed() ? ": " + parsed.getErrorMessage() : juce::String (".")) ;
        return false;
    }
    if (const auto* models = root["models"].getArray())
        for (const auto& m : *models)
        {
            Entry e;
            e.name = m["name"].toString();
            e.file = m["file"].toString();
            if (e.file.isEmpty())
                continue;
            if (e.name.isEmpty())
                e.name = juce::File::createFileWithoutCheckingPath (e.file).getFileNameWithoutExtension();
            auto& pl = e.placement;
            pl.position = varVec (m["position"], {});
            pl.rotationDeg = varVec (m["rotation"], {});
            pl.scale = m.hasProperty ("scale") ? (double) m["scale"] : 1.0;
            pl.unitM = m.hasProperty ("unit") ? (double) m["unit"] : 0.001;
            if (! (pl.scale > 0.0) || ! std::isfinite (pl.scale)) pl.scale = 1.0;
            if (! (pl.unitM > 0.0) || ! std::isfinite (pl.unitM)) pl.unitM = 0.001;
            if (m.hasProperty ("colour"))
                e.colour = juce::Colour::fromString (m["colour"].toString()).withAlpha ((juce::uint8) 255);
            e.opacity = m.hasProperty ("opacity") ? juce::jlimit (0.05f, 1.0f, (float) (double) m["opacity"]) : 1.0f;
            e.visible = m.hasProperty ("visible") ? (bool) m["visible"] : true;
            if (const auto* pairs = m["pairs"].getArray())
                for (const auto& pv : *pairs)
                {
                    PointPair pair;
                    if (pv["model"].isArray()) pair.model = varVec (pv["model"], {});
                    if (pv["map"].isArray()) pair.map = varVec (pv["map"], {});
                    e.pairs.push_back (pair);
                }
            e.fitScale = m.hasProperty ("fitScale") && (bool) m["fitScale"];
            e.upright = ! m.hasProperty ("upright") || (bool) m["upright"];
            out.push_back (std::move (e));
        }
    return true;
}

bool saveEntries (const juce::File& mapFolder, const std::vector<Entry>& entries, juce::String& error)
{
    const auto f = modelsJsonOf (mapFolder);
    if (entries.empty() && ! f.existsAsFile())
        return true;
    juce::Array<juce::var> list;
    for (const auto& e : entries)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("name", e.name);
        o->setProperty ("file", e.file);
        o->setProperty ("position", vecVar (e.placement.position));
        o->setProperty ("rotation", vecVar (e.placement.rotationDeg));
        o->setProperty ("scale", e.placement.scale);
        o->setProperty ("unit", e.placement.unitM);
        o->setProperty ("colour", e.colour.toDisplayString (false));
        o->setProperty ("opacity", (double) e.opacity);
        o->setProperty ("visible", e.visible);
        if (! e.pairs.empty())
        {
            juce::Array<juce::var> pairs;
            for (const auto& pair : e.pairs)
            {
                auto* po = new juce::DynamicObject();
                if (pair.model) po->setProperty ("model", vecVar (*pair.model));
                if (pair.map) po->setProperty ("map", vecVar (*pair.map));
                pairs.add (juce::var (po));
            }
            o->setProperty ("pairs", pairs);
        }
        if (e.fitScale) o->setProperty ("fitScale", true);
        if (! e.upright) o->setProperty ("upright", false);
        list.add (juce::var (o));
    }
    auto* root = new juce::DynamicObject();
    root->setProperty ("format", "spectrocraft-sound-map-models");
    root->setProperty ("version", 1);
    root->setProperty ("models", list);
    if (! f.replaceWithText (juce::JSON::toString (juce::var (root), false) + "\n"))
    {
        error = "Cannot write " + f.getFullPathName() + ".";
        return false;
    }
    return true;
}

juce::File fileOf (const juce::File& mapFolder, const Entry& e)
{
    if (juce::File::isAbsolutePath (e.file))
        return juce::File (e.file);
    return mapFolder.getChildFile (e.file.replaceCharacter ('\\', '/'));
}

juce::String storeInMap (const juce::File& mapFolder, const juce::File& source, juce::String& error)
{
    const auto dir = mapFolder.getChildFile ("models");
    if (source.isAChildOf (dir))
        return source.getRelativePathFrom (mapFolder).replaceCharacter ('\\', '/');
    if (! dir.createDirectory())
    {
        error = "Cannot create " + dir.getFullPathName() + ": the model stays where it is.";
        return source.getFullPathName();
    }
    const auto sameContent = [] (const juce::File& a, const juce::File& b)
    {
        if (a.getSize() != b.getSize())
            return false;
        juce::MemoryBlock ma, mb;
        return a.loadFileAsData (ma) && b.loadFileAsData (mb) && ma == mb;
    };
    const auto base = juce::File::createLegalFileName (source.getFileNameWithoutExtension());
    const auto ext = source.getFileExtension();
    juce::File target;
    for (int i = 1; i < 1000; ++i)
    {
        const auto f = dir.getChildFile ((i == 1 ? base : base + " (" + juce::String (i) + ")") + ext);
        if (! f.exists())
        {
            if (! source.copyFileTo (f))
            {
                error = "Cannot copy " + source.getFileName() + " into the map's folder: the model stays where it is.";
                return source.getFullPathName();
            }
            target = f;
            break;
        }
        if (sameContent (f, source))
        {
            target = f;
            break;
        }
    }
    if (target == juce::File())
    {
        error = "Too many models named " + source.getFileName() + " in the map's folder.";
        return source.getFullPathName();
    }
    if (formatOf (source) == Format::Obj)
    {
        // its material libraries, beside it
        juce::StringArray lines;
        lines.addLines (source.loadFileAsString());
        for (const auto& line : lines)
            if (line.trimStart().startsWith ("mtllib"))
            {
                juce::StringArray names;
                names.addTokens (line.trimStart().fromFirstOccurrenceOf ("mtllib", false, false), " \t", "");
                for (const auto& n : names)
                {
                    const auto lib = source.getParentDirectory().getChildFile (n.replaceCharacter ('\\', '/'));
                    const auto copy = target.getParentDirectory().getChildFile (n.replaceCharacter ('\\', '/'));
                    if (n.isNotEmpty() && lib.existsAsFile() && ! copy.exists())
                    {
                        copy.getParentDirectory().createDirectory();
                        lib.copyFileTo (copy);
                    }
                }
            }
    }
    return target.getRelativePathFrom (mapFolder).replaceCharacter ('\\', '/');
}
} // namespace sc::model3d
