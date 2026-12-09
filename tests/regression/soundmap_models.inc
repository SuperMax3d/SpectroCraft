// 3D models in a sound map (include/Model3D.h, StepReader.h, MeshRaster.h, SoundMapModels.h):
// STEP files built here entity by entity (a box with one face's plane turned inward, a cylinder
// and a sphere closed on their seams, inch units with a cone in degrees, an assembly placed twice
// with colours, AP242 triangles, mapped items, a torus and a B-spline patch with a rational arc),
// STL and OBJ files, the placement's maths and its fit from pairs of points, models.json and the
// map's models folder, the triangles drawn with a depth buffer; then the Sound Map panel's Models
// tab on a map: a model added, placed on the floor in the middle, drawn, hiding a take inside it,
// picked (its corners snap), moved with Ctrl + drag, aligned by pairs picked in the view, kept
// in models.json and read again with the map.

#include <iomanip>
#include <map>
#include <set>
#include <sstream>

namespace soundmap_models_tests
{
using Vec3 = sc::model3d::Vec3;

/** A STEP file's text, built entity by entity (AP214 by default). */
class StepText
{
public:
    std::string add (const std::string& entity)
    {
        lines_ += "#" + std::to_string (++n_) + "=" + entity + ";\n";
        return "#" + std::to_string (n_);
    }
    static std::string real (double v)
    {
        if (std::abs (v) < 1e-15) return "0.";
        std::ostringstream os;
        os << std::setprecision (15) << v;
        auto s = os.str();
        if (s.find_first_of (".eE") == std::string::npos) s += ".";
        for (auto& c : s) if (c == 'e') c = 'E';
        return s;
    }
    static std::string list (const std::vector<std::string>& items)
    {
        std::string s = "(";
        for (size_t i = 0; i < items.size(); ++i) s += (i > 0 ? "," : "") + items[i];
        return s + ")";
    }
    std::string pt (const Vec3& p) { return add ("CARTESIAN_POINT(''," + list ({ real (p.x), real (p.y), real (p.z) }) + ")"); }
    std::string dir (const Vec3& d) { return add ("DIRECTION(''," + list ({ real (d.x), real (d.y), real (d.z) }) + ")"); }
    std::string ax2 (const Vec3& o, const Vec3& z = { 0, 0, 1 }, const Vec3& x = { 1, 0, 0 })
    {
        return add ("AXIS2_PLACEMENT_3D(''," + pt (o) + "," + dir (z) + "," + dir (x) + ")");
    }
    std::string vertex (const Vec3& p) { return add ("VERTEX_POINT(''," + pt (p) + ")"); }
    std::string line (const Vec3& a, const Vec3& b)
    {
        const auto d = (b - a).normalised();
        return add ("LINE(''," + pt (a) + "," + add ("VECTOR(''," + dir (d) + ",1.)") + ")");
    }
    std::string edge (const std::string& v0, const std::string& v1, const std::string& curve, bool same = true)
    {
        return add ("EDGE_CURVE(''," + v0 + "," + v1 + "," + curve + "," + (same ? ".T." : ".F.") + ")");
    }
    std::string oe (const std::string& e, bool forward = true) { return add ("ORIENTED_EDGE('',*,*," + e + "," + (forward ? ".T." : ".F.") + ")"); }
    std::string loop (const std::vector<std::string>& oes) { return add ("EDGE_LOOP(''," + list (oes) + ")"); }
    std::string bound (const std::string& loopId, bool outer = true) { return add (std::string (outer ? "FACE_OUTER_BOUND" : "FACE_BOUND") + "(''," + loopId + ",.T.)"); }
    std::string face (const std::vector<std::string>& bounds, const std::string& surface, bool same = true)
    {
        return add ("ADVANCED_FACE(''," + list (bounds) + "," + surface + "," + (same ? ".T." : ".F.") + ")");
    }
    std::string solid (const std::vector<std::string>& faces)
    {
        return add ("MANIFOLD_SOLID_BREP(''," + add ("CLOSED_SHELL(''," + list (faces) + ")") + ")");
    }
    /** The units' context: "mm", "m" or "inch" (with angles in degrees). */
    std::string context (const std::string& unit)
    {
        std::string lu;
        if (unit == "inch")
        {
            const auto mm = add ("( LENGTH_UNIT() NAMED_UNIT(*) SI_UNIT(.MILLI.,.METRE.) )");
            const auto m = add ("LENGTH_MEASURE_WITH_UNIT(LENGTH_MEASURE(25.4)," + mm + ")");
            const auto dims = add ("DIMENSIONAL_EXPONENTS(1.,0.,0.,0.,0.,0.,0.)");
            lu = add ("( CONVERSION_BASED_UNIT('INCH'," + m + ") LENGTH_UNIT() NAMED_UNIT(" + dims + ") )");
        }
        else
            lu = add (unit == "mm" ? "( LENGTH_UNIT() NAMED_UNIT(*) SI_UNIT(.MILLI.,.METRE.) )" : "( LENGTH_UNIT() NAMED_UNIT(*) SI_UNIT($,.METRE.) )");
        const auto rad = add ("( NAMED_UNIT(*) PLANE_ANGLE_UNIT() SI_UNIT($,.RADIAN.) )");
        std::string au = rad;
        if (unit == "inch")
        {
            const auto dm = add ("PLANE_ANGLE_MEASURE_WITH_UNIT(PLANE_ANGLE_MEASURE(0.0174532925199433)," + rad + ")");
            const auto dd = add ("DIMENSIONAL_EXPONENTS(0.,0.,0.,0.,0.,0.,0.)");
            au = add ("( CONVERSION_BASED_UNIT('DEGREE'," + dm + ") NAMED_UNIT(" + dd + ") PLANE_ANGLE_UNIT() )");
        }
        const auto sr = add ("( NAMED_UNIT(*) SI_UNIT($,.STERADIAN.) SOLID_ANGLE_UNIT() )");
        const auto unc = add ("UNCERTAINTY_MEASURE_WITH_UNIT(LENGTH_MEASURE(1.E-07)," + lu + ",'distance_accuracy_value','confusion accuracy')");
        return add ("( GEOMETRIC_REPRESENTATION_CONTEXT(3) GLOBAL_UNCERTAINTY_ASSIGNED_CONTEXT((" + unc + ")) GLOBAL_UNIT_ASSIGNED_CONTEXT(("
                    + lu + "," + au + "," + sr + ")) REPRESENTATION_CONTEXT('Context #1','3D Context with UNIT and UNCERTAINTY') )");
    }
    std::string product (const std::string& name, const std::string& rep)
    {
        if (pc_.empty())
        {
            const auto app = add ("APPLICATION_CONTEXT('core data for automotive mechanical design processes')");
            add ("APPLICATION_PROTOCOL_DEFINITION('international standard','automotive_design',2000," + app + ")");
            pc_ = add ("PRODUCT_CONTEXT(''," + app + ",'mechanical')");
            pdc_ = add ("PRODUCT_DEFINITION_CONTEXT('part definition'," + app + ",'design')");
        }
        const auto prod = add ("PRODUCT('" + name + "','" + name + "','',(" + pc_ + "))");
        const auto pdf = add ("PRODUCT_DEFINITION_FORMATION('',''," + prod + ")");
        const auto pd = add ("PRODUCT_DEFINITION('design',''," + pdf + "," + pdc_ + ")");
        const auto pds = add ("PRODUCT_DEFINITION_SHAPE(''," + std::string ("''") + "," + pd + ")");
        add ("SHAPE_DEFINITION_REPRESENTATION(" + pds + "," + rep + ")");
        return pd;
    }
    std::string rep (const std::vector<std::string>& items, const std::string& ctx, const std::string& kind = "ADVANCED_BREP_SHAPE_REPRESENTATION")
    {
        return add (kind + "(''," + list (items) + "," + ctx + ")");
    }
    std::string style (const std::string& item, double r, double g, double b)
    {
        const auto col = add ("COLOUR_RGB(''," + real (r) + "," + real (g) + "," + real (b) + ")");
        const auto fac = add ("FILL_AREA_STYLE_COLOUR(''," + col + ")");
        const auto fas = add ("FILL_AREA_STYLE('',(" + fac + "))");
        const auto ssfa = add ("SURFACE_STYLE_FILL_AREA(" + fas + ")");
        const auto sss = add ("SURFACE_SIDE_STYLE('',(" + ssfa + "))");
        const auto ssu = add ("SURFACE_STYLE_USAGE(.BOTH.," + sss + ")");
        const auto psa = add ("PRESENTATION_STYLE_ASSIGNMENT((" + ssu + "))");
        return add ("STYLED_ITEM('color',(" + psa + ")," + item + ")");
    }
    std::string text (const std::string& schema = "AUTOMOTIVE_DESIGN { 1 0 10303 214 1 1 1 1 }") const
    {
        return "ISO-10303-21;\nHEADER;\nFILE_DESCRIPTION(('test'),'2;1');\nFILE_NAME('test.stp','2026-01-01T00:00:00',('a'),('b'),'t','t','');\n"
               "FILE_SCHEMA(('" + schema + "'));\nENDSEC;\nDATA;\n" + lines_ + "ENDSEC;\nEND-ISO-10303-21;\n";
    }

    /** A polyhedron's faces (vertex indices counter-clockwise seen from outside); the faces in
        `inward` get a plane facing in, and same_sense false. */
    std::vector<std::string> polyhedron (const std::vector<Vec3>& verts, const std::vector<std::vector<int>>& faces, const std::set<int>& inward = {})
    {
        std::vector<std::string> vs, out;
        for (const auto& v : verts) vs.push_back (vertex (v));
        std::map<std::pair<int, int>, std::string> edges;
        for (size_t fi = 0; fi < faces.size(); ++fi)
        {
            const auto& f = faces[fi];
            std::vector<std::string> oes;
            for (size_t k = 0; k < f.size(); ++k)
            {
                const int a = f[k], b = f[(k + 1) % f.size()];
                const auto key = std::make_pair (std::min (a, b), std::max (a, b));
                if (edges.count (key) == 0)
                    edges[key] = edge (vs[(size_t) key.first], vs[(size_t) key.second], line (verts[(size_t) key.first], verts[(size_t) key.second]));
                oes.push_back (oe (edges[key], a < b));
            }
            const auto& p0 = verts[(size_t) f[0]];
            const auto n = (verts[(size_t) f[1]] - p0).cross (verts[(size_t) f[2]] - p0).normalised();
            const auto x = (verts[(size_t) f[1]] - p0).normalised();
            const bool in = inward.count ((int) fi) > 0;
            const auto plane = add ("PLANE(''," + ax2 (p0, in ? -n : n, x) + ")");
            out.push_back (face ({ bound (loop (oes)) }, plane, ! in));
        }
        return out;
    }
    std::vector<std::string> box (double a, double b, double c, const std::set<int>& inward = {})
    {
        return polyhedron ({ { 0, 0, 0 }, { a, 0, 0 }, { a, b, 0 }, { 0, b, 0 }, { 0, 0, c }, { a, 0, c }, { a, b, c }, { 0, b, c } },
                           { { 0, 3, 2, 1 }, { 4, 5, 6, 7 }, { 0, 1, 5, 4 }, { 1, 2, 6, 5 }, { 2, 3, 7, 6 }, { 3, 0, 4, 7 } }, inward);
    }
    std::vector<std::string> cylinder (double r, double h, const Vec3& o = {})
    {
        const auto vb = vertex (o + Vec3 { r, 0, 0 }), vt = vertex (o + Vec3 { r, 0, h });
        const auto eb = edge (vb, vb, add ("CIRCLE(''," + ax2 (o) + "," + real (r) + ")"));
        const auto et = edge (vt, vt, add ("CIRCLE(''," + ax2 (o + Vec3 { 0, 0, h }) + "," + real (r) + ")"));
        const auto es = edge (vb, vt, line (o + Vec3 { r, 0, 0 }, o + Vec3 { r, 0, h }));
        const auto cyl = add ("CYLINDRICAL_SURFACE(''," + ax2 (o) + "," + real (r) + ")");
        const auto lat = face ({ bound (loop ({ oe (eb, true), oe (es, true), oe (et, false), oe (es, false) })) }, cyl, true);
        const auto bot = face ({ bound (loop ({ oe (eb, false) })) }, add ("PLANE(''," + ax2 (o) + ")"), false);
        const auto top = face ({ bound (loop ({ oe (et, true) })) }, add ("PLANE(''," + ax2 (o + Vec3 { 0, 0, h }) + ")"), true);
        return { lat, bot, top };
    }
    std::vector<std::string> sphere (double r, const Vec3& c)
    {
        const auto vs = vertex (c - Vec3 { 0, 0, r }), vn = vertex (c + Vec3 { 0, 0, r });
        const auto es = edge (vs, vn, add ("CIRCLE(''," + ax2 (c, { 0, -1, 0 }, { 1, 0, 0 }) + "," + real (r) + ")"));
        const auto sph = add ("SPHERICAL_SURFACE(''," + ax2 (c) + "," + real (r) + ")");
        return { face ({ bound (loop ({ oe (es, true), oe (es, false) })) }, sph, true) };
    }

private:
    std::string lines_, pc_, pdc_;
    int n_ = 0;
};

/** A mesh's area and enclosed volume (outward faces: positive), its box and its colours. */
struct Stats
{
    double area = 0.0, volume = 0.0;
    Vec3 lo, hi;
    std::map<uint32_t, int> colours;
    int againstNormals = 0;   // triangles turned against their vertices' normals

    int coloured (uint32_t c) const { const auto it = colours.find (c); return it == colours.end() ? 0 : it->second; }
};

static Stats statsOf (const sc::mesh3d::Mesh& m, double scale = 1.0)
{
    Stats s;
    std::array<double, 3> lo {}, hi {};
    if (m.bounds (lo, hi))
    {
        s.lo = Vec3 { lo[0], lo[1], lo[2] } * scale;
        s.hi = Vec3 { hi[0], hi[1], hi[2] } * scale;
    }
    const auto at = [&m, scale] (uint32_t i) { return Vec3 { m.positions[i * 3], m.positions[i * 3 + 1], m.positions[i * 3 + 2] } * scale; };
    for (size_t t = 0; t < m.numTriangles(); ++t)
    {
        const auto a = at (m.indices[t * 3]), b = at (m.indices[t * 3 + 1]), c = at (m.indices[t * 3 + 2]);
        const auto cr = (b - a).cross (c - a);
        s.area += 0.5 * cr.norm();
        s.volume += a.dot (b.cross (c)) / 6.0;
        if (m.normals.size() >= m.positions.size())
        {
            Vec3 n;
            for (int k = 0; k < 3; ++k)
            {
                const auto i = m.indices[t * 3 + (size_t) k];
                n += Vec3 { m.normals[i * 3], m.normals[i * 3 + 1], m.normals[i * 3 + 2] };
            }
            if (cr.dot (n) < 0.0) ++s.againstNormals;
        }
        ++s.colours[t < m.colours.size() ? m.colours[t] : 0u];
    }
    return s;
}

static bool closeTo (const Vec3& a, const Vec3& b, double tol) { return (a - b).norm() <= tol; }
static bool same (double a, double b) { return std::abs (a - b) <= 1e-12 * std::max (1.0, std::abs (b)); }
static juce::String str (const Vec3& v) { return "(" + juce::String (v.x, 4) + ", " + juce::String (v.y, 4) + ", " + juce::String (v.z, 4) + ")"; }

/** A sound map without WAVs: 8 tags on a 3 m circle 1.5 m up (the floor at z = 0), takes P1 to P3
    1.2 m up, P4 0.4 m up in the middle of where a model will stand. */
static juce::File makeMap (const juce::File& dir)
{
    using namespace scm::smap;
    SoundMapProject p;
    p.folder = dir.getChildFile ("room-map");
    p.folder.deleteRecursively();
    p.folder.createDirectory();
    p.name = "room-map";
    p.settings.tagCentreHeightCm = 150.0;
    p.map.built = true;
    p.map.radius = 3.0;
    for (int i = 0; i < 8; ++i)
    {
        const double a = juce::MathConstants<double>::twoPi * i / 8.0;
        const Vec3 z { -std::cos (a), -std::sin (a), 0.0 }, y { 0.0, 0.0, 1.0 }, x = y.cross (z);
        p.map.tags[i] = Pose { Mat3::fromColumns (x, y, z), Vec3 { 3.0 * std::cos (a), 3.0 * std::sin (a), 1.5 } };
    }
    const auto add = [&p] (int n, Vec3 at)
    {
        MapPoint q;
        q.number = n;
        q.kind = PointKind::Point;
        q.pending = false;
        q.located = true;
        q.position = at;
        q.before.ok = q.after.ok = true;
        q.before.mic = q.after.mic = at;
        q.sigmaM = 0.004;
        q.time = juce::Time (2026, 11, 7, 10, n, 0);
        p.points.push_back (q);
    };
    add (1, { 0.0, 0.0, 1.2 });
    add (2, { 1.0, 0.0, 1.2 });
    add (3, { 0.0, 1.0, 1.2 });
    add (4, { 0.5, 0.5, 0.4 });
    juce::String err;
    p.save (err);
    return p.folder;
}

/** A click (down and up, no drag) at `p` in a component. */
static void clickAt (juce::Component& c, juce::Point<float> p, juce::ModifierKeys mods = {})
{
    const auto now = juce::Time::getCurrentTime();
    const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), p, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now,
                              p, now, 1, false);
    c.mouseDown (e);
    c.mouseUp (e);
}
} // namespace soundmap_models_tests

static void testSoundMapModels()
{
    using namespace soundmap_models_tests;
    namespace m3 = sc::model3d;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File root = makeTempFile ("soundmap_models");
    root.deleteRecursively();
    root.createDirectory();

    // ---- STEP: a 10 x 20 x 30 mm box, one face's plane facing in (same_sense false)
    {
        StepText w;
        const auto ctx = w.context ("mm");
        const auto sol = w.solid (w.box (10, 20, 30, { 2 }));
        w.product ("box", w.rep ({ sol, w.ax2 ({}) }, ctx));
        const auto r = sc::step::readText (w.text());
        const auto s = statsOf (r.mesh, 1000.0);   // mm
        CHECK (r.error.empty() && same (r.lengthUnit, 0.001) && r.faces == 6 && r.failedFaces == 0 && r.mesh.numTriangles() == 12,
               "models STEP: a box's 6 faces, 12 triangles, in mm (" + juce::String (r.error) + ")");
        CHECK (std::abs (s.area - 2200.0) < 1e-3 && std::abs (s.volume - 6000.0) < 1e-3 && s.againstNormals == 0,
               "models STEP: its area and volume, every face outward (the inward plane too): " + juce::String (s.area, 6) + " mm2, "
                   + juce::String (s.volume, 6) + " mm3, " + juce::String (s.againstNormals) + " turned in");
        CHECK (closeTo (s.lo, {}, 1e-5) && closeTo (s.hi, { 10, 20, 30 }, 1e-5), "models STEP: its box " + str (s.lo) + " " + str (s.hi));
    }
    // ---- a cylinder (r 5, h 12) and a sphere (r 4), each closed on its seam
    {
        StepText w;
        const auto ctx = w.context ("mm");
        const auto s1 = w.solid (w.cylinder (5, 12));
        const auto s2 = w.solid (w.sphere (4, { 20, 0, 6 }));
        w.product ("cyl_sphere", w.rep ({ s1, s2 }, ctx));
        const auto r = sc::step::readText (w.text());
        const auto s = statsOf (r.mesh, 1000.0);
        const double pi = juce::MathConstants<double>::pi;
        const double area = 2 * pi * 5 * 12 + 2 * pi * 25 + 4 * pi * 16, volume = pi * 25 * 12 + 4.0 / 3.0 * pi * 64;
        CHECK (r.error.empty() && r.faces == 4 && r.failedFaces == 0, "models STEP: a cylinder's 3 faces and a sphere's one");
        CHECK (std::abs (s.area / area - 1.0) < 0.01 && std::abs (s.volume / volume - 1.0) < 0.01 && s.againstNormals == 0,
               "models STEP: their area and volume within 1 %: " + juce::String (s.area) + " / " + juce::String (area) + " mm2, "
                   + juce::String (s.volume) + " / " + juce::String (volume) + " mm3");
        CHECK (closeTo (s.lo, { -5, -5, 0 }, 0.05) && closeTo (s.hi, { 24, 5, 12 }, 0.05), "models STEP: their box " + str (s.lo) + " " + str (s.hi));
    }
    // ---- inches, and a cone whose angle is in degrees
    {
        StepText w;
        const auto ctx = w.context ("inch");
        const auto sol = w.solid (w.box (1, 2, 3));
        const auto vbase = w.vertex ({ 6, 0, 0 }), vapex = w.vertex ({ 5, 0, 2 });
        const auto eb = w.edge (vbase, vbase, w.add ("CIRCLE(''," + w.ax2 ({ 5, 0, 0 }) + ",1.)"));
        const auto cone = w.add ("CONICAL_SURFACE(''," + w.ax2 ({ 5, 0, 0 }) + ",1.," + StepText::real (-std::atan (0.5) * 180.0 / juce::MathConstants<double>::pi) + ")");
        const auto lat = w.face ({ w.bound (w.loop ({ w.oe (eb, true) })), w.add ("FACE_BOUND(''," + w.add ("VERTEX_LOOP(''," + vapex + ")") + ",.T.)") }, cone, true);
        const auto bot = w.face ({ w.bound (w.loop ({ w.oe (eb, false) })) }, w.add ("PLANE(''," + w.ax2 ({ 5, 0, 0 }) + ")"), false);
        const auto cs = w.solid ({ lat, bot });
        w.product ("inch", w.rep ({ sol, cs }, ctx));
        const auto r = sc::step::readText (w.text());
        const auto s = statsOf (r.mesh, 1.0 / 0.0254);   // inches
        const double volume = 6.0 + juce::MathConstants<double>::pi * 2.0 / 3.0;
        CHECK (r.error.empty() && std::abs (r.lengthUnit - 0.0254) < 1e-12 && r.failedFaces == 0,
               "models STEP: a file in inches (unit " + juce::String (r.lengthUnit, 6) + " m)");
        CHECK (std::abs (s.volume / volume - 1.0) < 0.01 && closeTo (s.hi, { 6, 2, 3 }, 0.01) && closeTo (s.lo, { 0, -1, 0 }, 0.01),
               "models STEP: a box and a cone in degrees: " + juce::String (s.volume) + " / " + juce::String (volume) + " in3, " + str (s.lo) + " " + str (s.hi));
    }
    // ---- an assembly: one part placed twice (moved; moved and turned), a red face, a blue solid
    {
        StepText w;
        const auto ctx = w.context ("mm");
        const auto faces = w.box (10, 20, 30);
        const auto sol = w.solid (faces);
        const auto origin = w.ax2 ({});
        const auto partRep = w.rep ({ sol, origin }, ctx);
        const auto partPd = w.product ("part", partRep);
        const auto p1 = w.ax2 ({ 100, 0, 0 }), p2 = w.ax2 ({ 0, 100, 0 }, { 0, 0, 1 }, { 0, 1, 0 });
        const auto asmRep = w.add ("SHAPE_REPRESENTATION('',(" + w.ax2 ({}) + "," + p1 + "," + p2 + ")," + ctx + ")");
        const auto asmPd = w.product ("asm", asmRep);
        int i = 0;
        for (const auto& p : { p1, p2 })
        {
            const auto nauo = w.add ("NEXT_ASSEMBLY_USAGE_OCCURRENCE('" + std::to_string (i++) + "','',''," + asmPd + "," + partPd + ",$)");
            const auto idt = w.add ("ITEM_DEFINED_TRANSFORMATION(''," + std::string ("''") + "," + origin + "," + p + ")");
            const auto rel = w.add ("( REPRESENTATION_RELATIONSHIP(''," + std::string ("''") + "," + partRep + "," + asmRep
                                    + ") REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION(" + idt + ") SHAPE_REPRESENTATION_RELATIONSHIP() )");
            const auto pds = w.add ("PRODUCT_DEFINITION_SHAPE(''," + std::string ("''") + "," + nauo + ")");
            w.add ("CONTEXT_DEPENDENT_SHAPE_REPRESENTATION(" + rel + "," + pds + ")");
        }
        const auto red = w.style (faces[1], 1, 0, 0), blue = w.style (sol, 0, 0, 1);
        w.add ("MECHANICAL_DESIGN_GEOMETRIC_PRESENTATION_REPRESENTATION('',(" + red + "," + blue + ")," + ctx + ")");
        const auto r = sc::step::readText (w.text());
        const auto s = statsOf (r.mesh, 1000.0);
        CHECK (r.error.empty() && r.instances == 2 && r.mesh.numTriangles() == 24 && std::abs (s.volume - 12000.0) < 1e-2,
               "models STEP: an assembly places its part twice (" + juce::String (r.instances) + " instances, "
                   + juce::String ((int) r.mesh.numTriangles()) + " triangles, " + juce::String (s.volume, 6) + " mm3)");
        CHECK (closeTo (s.lo, { -20, 0, 0 }, 1e-4) && closeTo (s.hi, { 110, 110, 30 }, 1e-4),
               "models STEP: moved, and moved and turned a quarter about z: " + str (s.lo) + " " + str (s.hi));
        CHECK (s.coloured (0xffff0000u) == 4 && s.coloured (0xff0000ffu) == 20,
               "models STEP: the red face (twice 2 triangles) over the blue solid (" + juce::String ((int) s.colours.size()) + " colours)");
    }
    // ---- AP242 triangles: a tetrahedron (TRIANGULATED_FACE), a square as a strip
    {
        StepText w;
        const auto ctx = w.context ("mm");
        const auto coords = w.add ("COORDINATES_LIST('',4,((0.,0.,0.),(10.,0.,0.),(0.,10.,0.),(0.,0.,10.)))");
        const auto tri = w.add ("TRIANGULATED_FACE(''," + coords + ",4,(),$,(),((1,3,2),(1,2,4),(2,3,4),(3,1,4)))");
        const auto shell = w.add ("TESSELLATED_SHELL('',(" + tri + "),$)");
        const auto coords2 = w.add ("COORDINATES_LIST('',4,((20.,0.,0.),(30.,0.,0.),(20.,10.,0.),(30.,10.,0.)))");
        const auto strip = w.add ("COMPLEX_TRIANGULATED_SURFACE_SET(''," + coords2 + ",4,((0.,0.,1.)),(),((1,2,3,4)),())");
        w.product ("tess", w.add ("TESSELLATED_SHAPE_REPRESENTATION('',(" + shell + "," + strip + ")," + ctx + ")"));
        const auto r = sc::step::readText (w.text ("AP242_MANAGED_MODEL_BASED_3D_ENGINEERING_MIM_LF { 1 0 10303 442 1 1 4 }"));
        const auto s = statsOf (r.mesh, 1000.0);
        CHECK (r.error.empty() && r.mesh.numTriangles() == 6 && std::abs (s.area - (150.0 + 0.5 * 100.0 * std::sqrt (3.0) + 100.0)) < 1e-3,
               "models STEP: AP242 triangles and strips (" + juce::String ((int) r.mesh.numTriangles()) + " triangles, " + juce::String (s.area) + " mm2)");
    }
    // ---- mapped items: a part placed twice without a product structure
    {
        StepText w;
        const auto ctx = w.context ("mm");
        const auto sol = w.solid (w.box (1, 2, 3));
        const auto o = w.ax2 ({});
        const auto partRep = w.rep ({ sol, o }, ctx);
        const auto map = w.add ("REPRESENTATION_MAP(" + o + "," + partRep + ")");
        const auto m1 = w.add ("MAPPED_ITEM(''," + map + "," + w.ax2 ({ 5, 0, 0 }) + ")");
        const auto m2 = w.add ("MAPPED_ITEM(''," + map + "," + w.ax2 ({ 0, 5, 0 }, { 1, 0, 0 }, { 0, 1, 0 }) + ")");
        w.add ("SHAPE_REPRESENTATION('',(" + m1 + "," + m2 + ")," + ctx + ")");
        const auto r = sc::step::readText (w.text());
        const auto s = statsOf (r.mesh, 1000.0);
        Vec3 lo { 1e9, 1e9, 1e9 }, hi { -1e9, -1e9, -1e9 };   // the second one's box (y above 4 mm)
        for (size_t i = 0; i + 2 < r.mesh.positions.size(); i += 3)
        {
            const Vec3 q = Vec3 { r.mesh.positions[i], r.mesh.positions[i + 1], r.mesh.positions[i + 2] } * 1000.0;
            if (q.y < 4.0) continue;
            for (int k = 0; k < 3; ++k) { lo[k] = std::min (lo[k], q[k]); hi[k] = std::max (hi[k], q[k]); }
        }
        CHECK (r.error.empty() && r.mesh.numTriangles() == 24 && std::abs (s.volume - 12.0) < 1e-4 && closeTo (s.lo, { 0, 0, 0 }, 1e-4)
                   && closeTo (s.hi, { 6, 6, 3 }, 1e-4) && closeTo (lo, { 0, 5, 0 }, 1e-4) && closeTo (hi, { 3, 6, 2 }, 1e-4),
               "models STEP: mapped items place a part twice, the second turned: " + str (s.lo) + " " + str (s.hi) + ", " + str (lo) + " " + str (hi));
    }
    // ---- a torus (two seams) and a B-spline patch bounded by a rational arc
    {
        StepText w;
        const auto ctx = w.context ("mm");
        const double R = 10.0, rr = 2.0;
        const auto v0 = w.vertex ({ R + rr, 0, 0 });
        const auto em = w.edge (v0, v0, w.add ("CIRCLE(''," + w.ax2 ({ R, 0, 0 }, { 0, -1, 0 }, { 1, 0, 0 }) + "," + StepText::real (rr) + ")"));
        const auto ep = w.edge (v0, v0, w.add ("CIRCLE(''," + w.ax2 ({}) + "," + StepText::real (R + rr) + ")"));
        const auto tor = w.add ("TOROIDAL_SURFACE(''," + w.ax2 ({}) + "," + StepText::real (R) + "," + StepText::real (rr) + ")");
        const auto tf = w.face ({ w.bound (w.loop ({ w.oe (ep, true), w.oe (em, true), w.oe (ep, false), w.oe (em, false) })) }, tor, true);
        const auto ts = w.add ("SHELL_BASED_SURFACE_MODEL('',(" + w.add ("OPEN_SHELL('',(" + tf + "))") + "))");
        const auto a = w.vertex ({ 0, 0, 30 }), b = w.vertex ({ 5, 0, 30 }), c = w.vertex ({ 0, 5, 30 });
        const auto la = w.edge (a, b, w.line ({ 0, 0, 30 }, { 5, 0, 30 }));
        const auto lc = w.edge (c, a, w.line ({ 0, 5, 30 }, { 0, 0, 30 }));
        const auto cp0 = w.pt ({ 5, 0, 30 }), cp1 = w.pt ({ 5, 5, 30 }), cp2 = w.pt ({ 0, 5, 30 });
        const auto arc = w.add ("( BOUNDED_CURVE() B_SPLINE_CURVE(2,(" + cp0 + "," + cp1 + "," + cp2 + "),.CIRCULAR_ARC.,.F.,.F.) "
                                "B_SPLINE_CURVE_WITH_KNOTS((3,3),(0.,1.),.PIECEWISE_BEZIER_KNOTS.) CURVE() GEOMETRIC_REPRESENTATION_ITEM() "
                                "RATIONAL_B_SPLINE_CURVE((1.," + StepText::real (std::sqrt (0.5)) + ",1.)) REPRESENTATION_ITEM('') )");
        const auto eb = w.edge (b, c, arc);
        const auto s00 = w.pt ({ 0, 0, 30 }), s01 = w.pt ({ 0, 5, 30 }), s10 = w.pt ({ 5, 0, 30 }), s11 = w.pt ({ 5, 5, 30 });
        const auto bss = w.add ("B_SPLINE_SURFACE_WITH_KNOTS('',1,1,((" + s00 + "," + s01 + "),(" + s10 + "," + s11
                                + ")),.UNSPECIFIED.,.F.,.F.,.F.,(2,2),(2,2),(0.,1.),(0.,1.),.UNSPECIFIED.)");
        const auto qf = w.face ({ w.bound (w.loop ({ w.oe (la), w.oe (eb), w.oe (lc) })) }, bss, true);
        const auto qs = w.add ("SHELL_BASED_SURFACE_MODEL('',(" + w.add ("OPEN_SHELL('',(" + qf + "))") + "))");
        w.product ("torus", w.rep ({ ts, qs }, ctx, "MANIFOLD_SURFACE_SHAPE_REPRESENTATION"));
        const auto r = sc::step::readText (w.text());
        double torus = 0.0, quarter = 0.0;
        for (size_t t = 0; t < r.mesh.numTriangles(); ++t)
        {
            const auto at = [&r] (uint32_t i) { return Vec3 { r.mesh.positions[i * 3], r.mesh.positions[i * 3 + 1], r.mesh.positions[i * 3 + 2] } * 1000.0; };
            const auto p = at (r.mesh.indices[t * 3]), q = at (r.mesh.indices[t * 3 + 1]), u = at (r.mesh.indices[t * 3 + 2]);
            (p.z > 20.0 ? quarter : torus) += 0.5 * (q - p).cross (u - p).norm();
        }
        const double pi = juce::MathConstants<double>::pi;
        CHECK (r.error.empty() && r.failedFaces == 0 && std::abs (torus / (4 * pi * pi * R * rr) - 1.0) < 0.01
                   && std::abs (quarter / (pi * 25.0 / 4.0) - 1.0) < 0.01,
               "models STEP: a torus and a quarter disc bounded by a rational arc: " + juce::String (torus) + " / "
                   + juce::String (4 * pi * pi * R * rr) + ", " + juce::String (quarter) + " / " + juce::String (pi * 25.0 / 4.0) + " mm2");
    }
    // ---- what is not a STEP file, and a cancelled read
    {
        CHECK (! sc::step::readText ("solid nothing\nendsolid\n").error.empty(), "models STEP: another file is refused with a reason");
        StepText w;
        const auto ctx = w.context ("mm");
        w.product ("box", w.rep ({ w.solid (w.box (1, 1, 1)) }, ctx));
        const auto r = sc::step::readText (w.text(), {}, [] (double) { return false; });
        CHECK (! r.error.empty() && r.mesh.empty(), "models STEP: a read stopped by its progress gives nothing: " + juce::String (r.error));
    }

    // ---- STL: binary and text
    {
        const Vec3 v[] = { { 0, 0, 0 }, { 10, 0, 0 }, { 0, 10, 0 }, { 0, 0, 10 } };
        const int f[4][3] = { { 0, 2, 1 }, { 0, 1, 3 }, { 1, 2, 3 }, { 2, 0, 3 } };
        juce::MemoryOutputStream bin;
        for (int i = 0; i < 80; ++i) bin.writeByte (0);
        bin.writeInt (4);
        std::string ascii = "solid tetra\n";
        for (const auto& t : f)
        {
            for (int k = 0; k < 3; ++k) bin.writeFloat (0.0f);
            ascii += " facet normal 0 0 0\n  outer loop\n";
            for (int k : t)
            {
                for (int c = 0; c < 3; ++c) bin.writeFloat ((float) v[k][c]);
                ascii += "   vertex " + std::to_string (v[k].x) + " " + std::to_string (v[k].y) + " " + std::to_string (v[k].z) + "\n";
            }
            bin.writeShort (0);
            ascii += "  endloop\n endfacet\n";
        }
        ascii += "endsolid tetra\n";
        sc::mesh3d::Mesh a, b;
        std::string err;
        const bool okBin = m3::readStl (std::string_view (static_cast<const char*> (bin.getData()), bin.getDataSize()), a, err);
        const bool okText = m3::readStl (ascii, b, err);
        const auto sa = statsOf (a), sb = statsOf (b);
        CHECK (okBin && okText && a.numTriangles() == 4 && b.numTriangles() == 4 && std::abs (sa.volume - 1000.0 / 6.0) < 1e-3
                   && std::abs (sb.volume - sa.volume) < 1e-3 && sa.againstNormals == 0 && a.normals.size() == a.positions.size(),
               "models STL: binary and text, the same tetrahedron, its normals made (" + juce::String (err) + ")");
        CHECK (same (m3::guessUnit (a), 1.0), "models STL: a model 17 units across is taken in metres");
        sc::mesh3d::Mesh c;
        CHECK (! m3::readStl ("hello", c, err) && ! err.empty(), "models STL: a file that is none is refused: " + juce::String (err));
    }
    // ---- OBJ: a cube of quads (negative indices too), its MTL colours
    {
        const std::string obj = "mtllib cube.mtl\n"
                                "v 0 0 0\nv 1000 0 0\nv 1000 1000 0\nv 0 1000 0\nv 0 0 1000\nv 1000 0 1000\nv 1000 1000 1000\nv 0 1000 1000\n"
                                "usemtl red\nf 1 4 3 2\nf 5 6 7 8\nusemtl green\nf 1 2 6 5\nf 2 3 7 6\nf -6 -5 -1 -2\nf 4 1 5 8\n";
        sc::mesh3d::Mesh m;
        std::string err;
        const bool ok = m3::readObj (obj, m, err, [] (const std::string& name)
                                     { return name == "cube.mtl" ? std::string ("newmtl red\nKd 1 0 0\nnewmtl green\nKd 0 1 0\n") : std::string(); });
        const auto s = statsOf (m);
        CHECK (ok && m.numTriangles() == 12 && std::abs (s.volume - 1.0e9) < 1.0 && s.coloured (0xffff0000u) == 4 && s.coloured (0xff00ff00u) == 8,
               "models OBJ: quads in triangles, negative indices, the materials' colours (" + juce::String (err) + ")");
        CHECK (same (m3::guessUnit (m), 0.001), "models OBJ: a model 1700 units across is taken in millimetres");
    }

    // ---- the placement: angles, its inverse, a fit from pairs of points
    {
        juce::Random rng (146);
        bool roundTrip = true;
        for (int i = 0; i < 200; ++i)
        {
            const Vec3 deg { rng.nextDouble() * 360.0 - 180.0, rng.nextDouble() * 170.0 - 85.0, rng.nextDouble() * 360.0 - 180.0 };
            const auto back = m3::eulerDegrees (m3::rotationFromDegrees (deg));
            const auto r1 = m3::rotationFromDegrees (deg), r2 = m3::rotationFromDegrees (back);
            for (int k = 0; k < 9; ++k) roundTrip = roundTrip && std::abs (r1.m[(size_t) k] - r2.m[(size_t) k]) < 1e-9;
        }
        CHECK (roundTrip, "models placement: angles from a turn give that turn back");
        const auto rz = m3::rotationFromDegrees ({ 0, 0, 90 });
        CHECK (closeTo (rz * Vec3 { 1, 0, 0 }, { 0, 1, 0 }, 1e-12) && closeTo (m3::rotationFromDegrees ({ 90, 0, 0 }) * Vec3 { 0, 1, 0 }, { 0, 0, 1 }, 1e-12),
               "models placement: about z, x goes to y; about x, y goes to z (an OBJ's y up becomes z up)");
        m3::Placement p;
        p.position = { 1, 2, 3 };
        p.rotationDeg = { 10, -20, 30 };
        p.scale = 2.0;
        p.unitM = 0.001;
        CHECK (closeTo (p.toModel (p.apply ({ 100, 200, 300 })), { 100, 200, 300 }, 1e-9) && closeTo (p.apply ({}), p.position, 1e-12),
               "models placement: a model's point placed and back");

        // a true placement, then its points seen in the map
        m3::Placement truth;
        truth.position = { 2.5, -1.0, 0.25 };
        truth.rotationDeg = { 4.0, -7.0, 123.0 };
        truth.scale = 1.0;
        truth.unitM = 0.001;
        const std::vector<Vec3> model { { 0, 0, 0 }, { 1000, 0, 0 }, { 0, 600, 0 }, { 0, 0, 800 }, { 1000, 600, 800 } };
        std::vector<Vec3> map;
        for (const auto& q : model) map.push_back (truth.apply (q));
        m3::Placement start;
        start.unitM = 0.001;
        double rms = 1.0;
        const auto one = m3::fitPlacement ({ model[0] }, { map[0] }, false, start, &rms);
        CHECK (one && closeTo (one->position, map[0], 1e-12) && std::abs (one->rotationDeg.z) < 1e-12 && rms < 1e-12, "models fit: one pair moves the model");
        const auto three = m3::fitPlacement (model, map, false, start, &rms, false);
        bool all = three.has_value();
        if (three)
            for (size_t i = 0; i < model.size(); ++i) all = all && closeTo (three->apply (model[i]), map[i], 1e-9);
        CHECK (all && rms < 1e-9 && three && closeTo (three->rotationDeg, truth.rotationDeg, 1e-6),
               "models fit: five pairs give the turn back: " + (three ? str (three->rotationDeg) : juce::String ("none")));
        // upright: the tilt is kept (none here), the turn about z found
        m3::Placement flat = truth;
        flat.rotationDeg = { 0, 0, -40 };
        std::vector<Vec3> flatMap;
        for (const auto& q : model) flatMap.push_back (flat.apply (q));
        const auto up = m3::fitPlacement (model, flatMap, false, start, &rms, true);
        CHECK (up && std::abs (up->rotationDeg.z + 40.0) < 1e-6 && std::abs (up->rotationDeg.x) < 1e-9 && rms < 1e-9,
               "models fit: Upright turns about the vertical only");
        const auto two = m3::fitPlacement ({ model[0], model[1] }, { flatMap[0], flatMap[1] }, false, start, &rms);
        CHECK (two && closeTo (two->apply (model[1]), flatMap[1], 1e-9), "models fit: two pairs move and turn about the vertical");
        // its scale: the same points twice as far apart
        std::vector<Vec3> big;
        for (const auto& q : flatMap) big.push_back (flatMap[0] + (q - flatMap[0]) * 2.0);
        const auto scaled = m3::fitPlacement (model, big, true, start, &rms, true);
        CHECK (scaled && std::abs (scaled->scale - 2.0) < 1e-9 && rms < 1e-9 && same (scaled->unitM, 0.001),
               "models fit: Scale too finds the size (the unit kept)");
        CHECK (! m3::fitPlacement ({ model[1], model[1] }, { map[0], map[1] }, false, start).has_value() && ! m3::fitPlacement ({}, {}, false, start),
               "models fit: nothing from pairs at one point of the model, or none");
    }

    // ---- models.json and the map's models folder
    {
        const auto mapDir = root.getChildFile ("json-map");
        mapDir.createDirectory();
        const auto cad = root.getChildFile ("cad");
        cad.createDirectory();
        const auto stl = cad.getChildFile ("part.stl");
        stl.replaceWithText ("solid t\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\nvertex 1 0 0\nvertex 0 1 0\nendloop\nendfacet\nendsolid t\n");
        juce::String err;
        const auto stored = m3::storeInMap (mapDir, stl, err);
        CHECK (stored == "models/part.stl" && mapDir.getChildFile ("models/part.stl").existsAsFile() && err.isEmpty(),
               "models.json: a model is copied into the map's models folder: " + stored);
        CHECK (m3::storeInMap (mapDir, stl, err) == "models/part.stl", "models.json: the same file again is not copied twice");
        const auto other = cad.getChildFile ("other").getChildFile ("part.stl");
        other.getParentDirectory().createDirectory();
        other.replaceWithText ("solid u\nendsolid u\n");
        CHECK (m3::storeInMap (mapDir, other, err) == "models/part (2).stl", "models.json: another file of that name is kept beside it");
        const auto obj = cad.getChildFile ("room.obj");
        obj.replaceWithText ("mtllib room.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
        cad.getChildFile ("room.mtl").replaceWithText ("newmtl a\nKd 1 1 1\n");
        CHECK (m3::storeInMap (mapDir, obj, err) == "models/room.obj" && mapDir.getChildFile ("models/room.mtl").existsAsFile(),
               "models.json: an OBJ comes with its material library");

        std::vector<m3::Entry> entries (2);
        entries[0].name = "part";
        entries[0].file = "models/part.stl";
        entries[0].placement.position = { 1, 2, 3 };
        entries[0].placement.rotationDeg = { 0, 0, 45 };
        entries[0].placement.scale = 1.5;
        entries[0].placement.unitM = 0.0254;
        entries[0].colour = juce::Colour (0xffb08050);
        entries[0].opacity = 0.4f;
        entries[0].pairs.push_back ({ Vec3 { 1, 2, 3 }, Vec3 { 4, 5, 6 } });
        entries[0].pairs.push_back ({ Vec3 { 7, 8, 9 }, std::nullopt });
        entries[0].fitScale = true;
        entries[0].upright = false;
        entries[1].name = "room";
        entries[1].file = obj.getFullPathName();
        entries[1].visible = false;
        CHECK (m3::saveEntries (mapDir, entries, err), "models.json: written: " + err);
        std::vector<m3::Entry> back;
        CHECK (m3::loadEntries (mapDir, back, err) && back.size() == 2, "models.json: read back: " + err);
        if (back.size() == 2)
        {
            const auto& e = back[0];
            CHECK (e.name == "part" && e.placement == entries[0].placement && e.colour == entries[0].colour && std::abs (e.opacity - 0.4f) < 1e-6f
                       && e.pairs.size() == 2 && e.pairs[0].complete() && closeTo (*e.pairs[0].map, { 4, 5, 6 }, 0) && ! e.pairs[1].map
                       && e.fitScale && ! e.upright && e.visible,
                   "models.json: a model's placement, colour, opacity and pairs come back");
            CHECK (! back[1].visible && back[1].upright && m3::fileOf (mapDir, back[1]) == obj && m3::fileOf (mapDir, e) == mapDir.getChildFile ("models/part.stl"),
                   "models.json: a model outside the map keeps its full path");
        }
        m3::modelsJsonOf (mapDir).replaceWithText ("{ \"format\": \"something else\" }");
        CHECK (! m3::loadEntries (mapDir, back, err) && back.empty() && err.contains ("models.json"), "models.json: another file is refused: " + err);
    }

    // ---- the triangles drawn: depth, picking, see-through, behind the eye
    {
        sc::mesh3d::Mesh cube;
        StepText w;
        const auto ctx = w.context ("m");
        w.product ("cube", w.rep ({ w.solid (w.box (1, 1, 1)) }, ctx));
        cube = sc::step::readText (w.text()).mesh;   // 0..1 m
        sc::raster::View view;
        view.eye = { 0.5, 0.5, 5.0 };
        view.forward = { 0, 0, -1 };
        view.right = { 1, 0, 0 };
        view.up = { 0, 1, 0 };
        view.focal = 200.0;
        view.width = view.height = 200;
        sc::raster::Item item;
        item.mesh = &cube;
        item.id = 7;
        sc::raster::Frame frame;
        sc::raster::render (view, { item }, frame);
        const int centre = frame.index (100, 100);
        CHECK (frame.triangles == 12 && std::abs (frame.depth[(size_t) centre] - 4.0f) < 1e-3f && frame.anyId[(size_t) centre] == 7
                   && frame.pixels[(size_t) centre] != 0u && frame.pixels[(size_t) frame.index (2, 2)] == 0u && frame.anyId[(size_t) frame.index (2, 2)] == -1,
               "models raster: a cube seen from above: its top 4 m away in the middle, nothing in the corner");
        CHECK (closeTo (view.unproject (100.0, 100.0, frame.depth[(size_t) centre]), { 0.5, 0.5, 1.0 }, 1e-3),
               "models raster: a pixel and its depth give the point back");
        CHECK (frame.drawnX0 >= 70 && frame.drawnX1 <= 130 && ! frame.empty(), "models raster: the part drawn is kept");
        // a see-through cube in front: the opaque one stays in the depth, the nearest in anyDepth
        sc::raster::Item glass = item;
        glass.t = { 0.0, 0.0, 2.0 };
        glass.m = scm::smap::Mat3::identity();
        glass.opacity = 0.5f;
        glass.id = 8;
        sc::raster::render (view, { item, glass }, frame);
        CHECK (std::abs (frame.depth[(size_t) centre] - 4.0f) < 1e-3f && std::abs (frame.anyDepth[(size_t) centre] - 2.0f) < 1e-3f
                   && frame.anyId[(size_t) centre] == 8,
               "models raster: a see-through model in front: picked first, the one behind still hides what is behind it");
        // the eye inside a model: the faces behind it are cut, not drawn mirrored
        view.eye = { 0.5, 0.5, 0.5 };
        sc::raster::render (view, { item }, frame);
        CHECK (std::abs (frame.depth[(size_t) centre] - 0.5f) < 1e-3f, "models raster: from inside, the floor is seen 0.5 m below");
    }

    // ---- the Sound Map panel's Models tab
    const auto mapFolder = makeMap (root.getChildFile ("phone"));
    const auto cad = root.getChildFile ("cad");
    const auto machine = cad.getChildFile ("machine.stp");
    {
        StepText w;
        const auto ctx = w.context ("mm");
        w.product ("machine", w.rep ({ w.solid (w.box (1000, 500, 800)) }, ctx));
        machine.replaceWithText (w.text());
    }
    {
        SoundMapViewer v;
        v.setSize (1240, 800);
        CHECK (v.openMap (mapFolder), "models panel: the map opens: " + v.statusText());
        auto& pane = v.modelsPane();
        auto& view = v.view();
        CHECK (! v.modelsTabShown() && pane.numModels() == 0 && ! pane.isVisible() && pane.statusText().contains ("No 3D model"),
               "models panel: the takes' list first; no model in this map yet: " + pane.statusText());
        v.showModelsTab (true);
        bool inside = true;
        for (auto* c : v.getChildren())
            inside = inside && (! c->isVisible() || v.getLocalBounds().contains (c->getBounds()));
        CHECK (v.modelsTabShown() && pane.isVisible() && pane.getWidth() > 200 && inside, "models panel: the Models tab beside the view");

        CHECK (pane.addModel (machine), "models panel: a STEP file is added: " + pane.statusText());
        CHECK (mapFolder.getChildFile ("models/machine.stp").existsAsFile() && pane.entry (0).file == "models/machine.stp",
               "models panel: copied into the map's models folder");
        CHECK (scPumpUntil ([&pane] { return ! pane.isLoading (0); }) && pane.isLoaded (0) && pane.chosen() == 0,
               "models panel: read in the background, chosen: " + pane.errorOf (0));
        CHECK (pane.summaryOf (0).contains ("STEP AP214") && pane.summaryOf (0).contains ("6 faces") && pane.summaryOf (0).contains ("in mm")
                   && same (pane.fileUnitOf (0), 0.001),
               "models panel: its summary: " + pane.summaryOf (0));
        const auto* pl = pane.placement();
        CHECK (pl != nullptr && same (pl->unitM, 0.001) && same (pl->scale, 1.0) && pl->rotationDeg.norm() < 1e-12
                   && std::abs (pane.lowestZ() - view.scene().floorZ) < 1e-9 && closeTo (pane.centre(), { 0.5, 0.5, 0.4 }, 1e-9),
               "models panel: at its file's unit, standing on the floor in the middle of the takes: " + str (pane.centre()));
        CHECK (view.models().size() == 1 && view.chosenModel() == pane.idOf (0), "models panel: given to the view, chosen there too");

        // drawn, and hiding the take inside it
        view.showPreset (SoundMap3DView::Preset::Perspective);
        auto img = v.createComponentSnapshot (v.getLocalBounds());
        const auto top = view.camera().project ({ 0.5, 0.5, 0.8 }, (float) view.getWidth(), (float) view.getHeight());
        const auto c = top ? img.getPixelAt (juce::roundToInt (top->x) + view.getX(), juce::roundToInt (top->y) + view.getY()) : juce::Colour();
        CHECK (view.modelTrianglesDrawn() == 12 && top && c.getBrightness() > 0.3f && ! soundmap3d_tests::closeColour (c, juce::Colour (24, 24, 27), 10),
               "models panel: the model is drawn (" + c.toDisplayString (false) + ")");
        CHECK (view.hiddenByModel ({ 0.5, 0.5, 0.4 }) && ! view.hiddenByModel ({ 1.0, 0.0, 1.2 }),
               "models panel: the take inside the model is hidden by it, not the one above");
        pane.setOpacity (0.5f);
        CHECK (! view.hiddenByModel ({ 0.5, 0.5, 0.4 }) && std::abs (pane.entry (0).opacity - 0.5f) < 1e-6f,
               "models panel: see-through, it hides nothing");
        pane.setOpacity (1.0f);

        // picked in the view, its corners snapped
        const auto corner = pane.placement()->apply ({ 1000, 500, 800 });
        const auto at = view.camera().project (corner, (float) view.getWidth(), (float) view.getHeight());
        const auto hit = at ? view.modelAt (*at + juce::Point<float> (3.0f, -2.0f), 10.0f) : std::nullopt;
        CHECK (hit && hit->id == pane.idOf (0) && hit->vertex && closeTo (hit->local, { 1000, 500, 800 }, 1e-9),
               "models panel: a click near a corner snaps to it: " + (hit ? str (hit->local) : juce::String ("none")));
        const auto mid = view.camera().project ({ 0.5, 0.5, 0.8 }, (float) view.getWidth(), (float) view.getHeight());
        const auto onTop = mid ? view.modelAt (*mid) : std::nullopt;
        CHECK (onTop && ! onTop->vertex && closeTo (onTop->world, { 0.5, 0.5, 0.8 }, 0.02),
               "models panel: a click on a face gives its point: " + (onTop ? str (onTop->world) : juce::String ("none")));
        pane.choose (-1);
        CHECK (pane.chosen() == -1 && view.chosenModel() == -1, "models panel: none chosen");
        if (mid) clickAt (view, *mid);
        CHECK (pane.chosen() == 0 && view.chosenModel() == pane.idOf (0), "models panel: a click on the model in the view chooses it");

        // its controls: centre, turn about its middle, scale on the floor, the unit, undo
        pane.setCentre ({ 2.0, 1.0, 0.4 });
        CHECK (closeTo (pane.centre(), { 2.0, 1.0, 0.4 }, 1e-9), "models panel: Centre moves its middle");
        pane.setRotation ({ 0, 0, 90 });
        CHECK (closeTo (pane.centre(), { 2.0, 1.0, 0.4 }, 1e-9) && std::abs (pane.placement()->rotationDeg.z - 90.0) < 1e-9,
               "models panel: Rotation turns it about its middle");
        pane.setScale (2.0);
        CHECK (std::abs (pane.lowestZ()) < 1e-9 && std::abs (pane.centre().z - 0.8) < 1e-9 && closeTo (pane.centre(), { 2.0, 1.0, 0.8 }, 1e-9),
               "models panel: Scale 2 about its middle, still on the floor");
        pane.setUnit (0.0005);   // as if its file were in half millimetres
        CHECK (std::abs (pane.lowestZ()) < 1e-9 && std::abs (pane.centre().z - 0.4) < 1e-9 && same (pane.placement()->unitM, 0.0005),
               "models panel: the unit changes its size the same way");
        CHECK (pane.undo() && same (pane.placement()->unitM, 0.001) && pane.undo() && same (pane.placement()->scale, 1.0),
               "models panel: Undo goes back change by change");
        pane.turnQuarter();
        CHECK (std::abs (std::abs (pane.placement()->rotationDeg.z) - 180.0) < 1e-6 && closeTo (pane.centre(), { 2.0, 1.0, 0.4 }, 1e-9),
               "models panel: Turn 90 about its middle: " + str (pane.placement()->rotationDeg));
        pane.setCentre ({ 2.0, 1.0, 1.5 });
        pane.putOnFloor();
        CHECK (std::abs (pane.lowestZ()) < 1e-9, "models panel: On Floor");
        pane.centreInMap();
        CHECK (closeTo (pane.centre(), { 0.5, 0.5, 0.4 }, 1e-9), "models panel: Centre puts it in the middle of the takes, on the floor");

        // Ctrl + drag: across the floor, then up
        {
            const auto from = view.camera().project ({ 0.5, 0.5, 0.8 }, (float) view.getWidth(), (float) view.getHeight());
            const auto to = view.camera().project ({ 1.5, 0.5, 0.8 }, (float) view.getWidth(), (float) view.getHeight());
            const auto before = *pane.placement();
            CHECK (from && to && view.dragModel (*from, *to, false), "models panel: Ctrl + drag grabs the model");
            const auto moved = *pane.placement();
            CHECK (closeTo (moved.position - before.position, { 1.0, 0.0, 0.0 }, 0.01),
                   "models panel: it moves across the floor with the mouse: " + str (moved.position - before.position));
            std::vector<m3::Entry> saved;
            juce::String err;
            CHECK (m3::loadEntries (mapFolder, saved, err) && saved.size() == 1 && closeTo (saved[0].placement.position, moved.position, 1e-9),
                   "models panel: models.json holds where the move ended");
            const auto from2 = view.camera().project ({ 1.5, 0.5, 0.8 }, (float) view.getWidth(), (float) view.getHeight());
            const auto up = view.camera().project ({ 1.5, 0.5, 1.3 }, (float) view.getWidth(), (float) view.getHeight());
            CHECK (from2 && up && view.dragModel (*from2, *up, true) && std::abs (pane.placement()->position.z - moved.position.z - 0.5) < 0.02,
                   "models panel: with Shift, up and down: " + juce::String (pane.placement()->position.z - moved.position.z, 3));
            CHECK (pane.undo() && pane.undo() && closeTo (pane.placement()->position, before.position, 1e-12), "models panel: and undone");
        }

        // Align by points, typed: three corners where the model must stand (turned a quarter)
        {
            pane.setUpright (true);
            const Vec3 origin { 2.0, 1.0, 0.0 };
            const int a = pane.addPair (false);
            pane.setPairModelPoint (a, Vec3 { 0, 0, 0 });
            pane.setPairMapPoint (a, origin);
            CHECK (closeTo (pane.placement()->apply ({ 0, 0, 0 }), origin, 1e-9) && pane.pairError (a) < 1e-9,
                   "models align: one complete pair moves the model onto it");
            const int b = pane.addPair (false);
            pane.setPairModelPoint (b, Vec3 { 1000, 0, 0 });
            pane.setPairMapPoint (b, origin + Vec3 { 0, 1, 0 });
            const int c3 = pane.addPair (false);
            pane.setPairModelPoint (c3, Vec3 { 0, 500, 0 });
            pane.setPairMapPoint (c3, origin + Vec3 { -0.5, 0, 0 });
            CHECK (pane.numPairs() == 3 && std::abs (pane.placement()->rotationDeg.z - 90.0) < 1e-6 && pane.pairError (b) < 1e-9
                       && pane.pairError (c3) < 1e-9 && pane.fitText().contains ("3 pairs"),
                   "models align: three pairs turn it a quarter: " + str (pane.placement()->rotationDeg) + ", " + pane.fitText());
            CHECK (pane.statusText().contains ("mm left"), "models align: the distance left is shown: " + pane.statusText());
            // its size from the pairs
            pane.setFitScale (true);
            pane.setPairMapPoint (b, origin + Vec3 { 0, 2, 0 });
            pane.setPairMapPoint (c3, origin + Vec3 { -1, 0, 0 });
            CHECK (std::abs (pane.placement()->scale - 2.0) < 1e-6 && same (pane.placement()->unitM, 0.001),
                   "models align: Scale too: twice as large");
            pane.setFitScale (false);
            pane.removePair (c3);
            pane.removePair (b);
            CHECK (pane.numPairs() == 1, "models align: pairs removed");
        }

        // Align by points picked in the view: Add Pair, a corner of the model, then a take
        {
            view.showPreset (SoundMap3DView::Preset::Perspective);
            const int n = pane.addPair (true);
            CHECK (n == 1 && view.pickMode() == SoundMap3DView::PickMode::ModelPoint && pane.isPicking(), "models align: Add Pair picks on the model first");
            const auto corner2 = pane.placement()->apply ({ 1000, 0, 800 });
            const auto at2 = view.camera().project (corner2, (float) view.getWidth(), (float) view.getHeight());
            if (at2) clickAt (view, *at2 + juce::Point<float> (2.0f, 2.0f));
            CHECK (pane.pair (n).model && closeTo (*pane.pair (n).model, { 1000, 0, 800 }, 1e-9) && view.pickMode() == SoundMap3DView::PickMode::MapPoint,
                   "models align: the corner clicked (snapped), then the map's point is asked for");
            const auto take = view.screenPositionOf (2);   // P2 at (1, 0, 1.2)
            if (take) clickAt (view, *take);
            CHECK (pane.pair (n).map && closeTo (*pane.pair (n).map, { 1.0, 0.0, 1.2 }, 1e-9) && view.pickMode() == SoundMap3DView::PickMode::None
                       && ! pane.isPicking(),
                   "models align: a take clicked gives its position");
            CHECK (view.pairMarks().size() == 2 && view.pairMarks()[1].onModel && view.pairMarks()[1].inMap,
                   "models align: the pairs are marked in the view");
            // a right click leaves a pick
            pane.pickMapPoint();
            CHECK (view.pickMode() == SoundMap3DView::PickMode::MapPoint, "models align: Pick in Map");
            clickAt (view, { 20.0f, 20.0f }, juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier | juce::ModifierKeys::popupMenuClickModifier));
            CHECK (view.pickMode() == SoundMap3DView::PickMode::None && ! pane.isPicking(), "models align: a right click cancels it");
            // a spot of the floor
            pane.pickMapPoint();
            const auto floorSpot = view.camera().project ({ -1.0, -1.5, 0.0 }, (float) view.getWidth(), (float) view.getHeight());
            if (floorSpot) clickAt (view, *floorSpot);
            CHECK (pane.pair (n).map && closeTo (*pane.pair (n).map, { -1.0, -1.5, 0.0 }, 0.02),
                   "models align: or a spot of the floor: " + (pane.pair (n).map ? str (*pane.pair (n).map) : juce::String ("none")));
        }
        pane.saveNow();

        // not a model; the snapshot
        CHECK (! pane.addModel (cad.getChildFile ("notes.txt")) && pane.numModels() == 1, "models panel: another file is refused");
        if (const auto out = juce::SystemStats::getEnvironmentVariable ("SC_SOUNDMAP_MODELS_SNAPSHOT", {}); out.isNotEmpty())
        {
            juce::File (out).createDirectory();
            const auto write = [&v, &out] (const char* name)
            {
                juce::PNGImageFormat png;
                juce::FileOutputStream os (juce::File (out).getChildFile (name));
                if (os.openedOk()) { os.setPosition (0); os.truncate(); png.writeImageToStream (v.createComponentSnapshot (v.getLocalBounds()), os); }
            };
            view.showPreset (SoundMap3DView::Preset::Perspective);
            write ("models-perspective.png");
            pane.setOpacity (0.45f);
            view.showPreset (SoundMap3DView::Preset::Top);
            write ("models-top-see-through.png");
            pane.setOpacity (1.0f);
            view.showPreset (SoundMap3DView::Preset::Perspective);
        }
    }

    // ---- the map opened again: its model, where it was, with its pairs
    {
        SoundMapViewer v;
        v.setSize (1240, 800);
        CHECK (v.openMap (mapFolder), "models panel: the map opens again");
        auto& pane = v.modelsPane();
        CHECK (pane.numModels() == 1 && scPumpUntil ([&pane] { return ! pane.anyLoading(); }) && pane.isLoaded (0),
               "models panel: its model is read again from models.json");
        CHECK (pane.entry (0).pairs.size() == 2 && v.view().models().size() == 1, "models panel: with its pairs");

        // an STL and an OBJ dropped with the map's project.json: they wait for it, then go in
        const auto stl = cad.getChildFile ("plate.stl");
        stl.replaceWithText ("solid p\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\nvertex 2000 0 0\nvertex 0 1000 0\nendloop\nendfacet\nendsolid p\n");
        const auto obj = cad.getChildFile ("tower.obj");
        obj.replaceWithText ("v 0 0 0\nv 1 0 0\nv 1 2 0\nv 0 2 0\nf 1 2 3 4\n");   // 2 m up its y axis
        SoundMapViewer v2;
        v2.setSize (1240, 800);
        CHECK (v2.isInterestedInFileDrag ({ stl.getFullPathName() }) && ! v2.isInterestedInFileDrag ({ cad.getChildFile ("notes.txt").getFullPathName() }),
               "models panel: a model file can be dropped on the panel");
        v2.filesDropped ({ stl.getFullPathName(), obj.getFullPathName(), mapFolder.getChildFile ("project.json").getFullPathName() }, 10, 10);
        auto& pane2 = v2.modelsPane();
        CHECK (v2.project() != nullptr && v2.numModelsWaiting() == 0 && pane2.numModels() == 3 && v2.modelsTabShown(),
               "models panel: dropped with the map, the models go into it (" + juce::String (pane2.numModels()) + ")");
        CHECK (scPumpUntil ([&pane2] { return ! pane2.anyLoading(); }) && pane2.isLoaded (1) && pane2.isLoaded (2),
               "models panel: the STL and the OBJ are read: " + pane2.errorOf (1) + pane2.errorOf (2));
        CHECK (same (pane2.entry (1).placement.unitM, 0.001) && same (pane2.entry (2).placement.unitM, 1.0)
                   && std::abs (pane2.entry (2).placement.rotationDeg.x - 90.0) < 1e-9,
               "models panel: their units guessed (2000 units: mm; 2 units: m), the OBJ turned from y up to z up");
        pane2.choose (2);
        CHECK (std::abs (pane2.centre().z - 1.0) < 1e-9 && std::abs (pane2.lowestZ()) < 1e-9, "models panel: the OBJ stands 2 m up on the floor");
        pane2.removeModel (2);
        pane2.removeModel (1);
        pane2.saveNow();
        std::vector<m3::Entry> saved;
        juce::String err;
        CHECK (pane2.numModels() == 1 && m3::loadEntries (mapFolder, saved, err) && saved.size() == 1
                   && mapFolder.getChildFile ("models/plate.stl").existsAsFile(),
               "models panel: removed from the map, their files stay in its models folder");
    }

    CHECK (scAssertCounter().count.load() == assertsBefore, "models: no JUCE assertion");
    root.deleteRecursively();
}
