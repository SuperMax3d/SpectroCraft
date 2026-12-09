#pragma once
// SpectroCraft - the geometry of a STEP model's faces (include/StepReader.h): curves (lines,
// circles, ellipses, B-splines, polylines), surfaces (planes, cylinders, cones, spheres, tori,
// B-splines, surfaces of revolution and of extrusion, offsets) and the tessellation of one face:
// its boundary loops (points sampled on the edges) mapped into the surface's parameters, seams
// and poles closed, the region triangulated (include/Triangulate2D.h) with extra points where the
// surface curves, and mapped back to 3D. Nothing here reads the file. No JUCE dependency.
#include "SmMath.h"
#include "Triangulate2D.h"
#include <array>
#include <memory>
#include <mutex>
#include <vector>

namespace sc::step
{
using Vec3 = scm::smap::Vec3;
using Mat3 = scm::smap::Mat3;

/** A placement, possibly scaled: x' = m x + t. */
struct Affine
{
    Mat3 m;
    Vec3 t;

    Vec3 apply (const Vec3& p) const noexcept { return m * p + t; }
    Vec3 applyDir (const Vec3& d) const noexcept { return m * d; }
    Affine operator* (const Affine& o) const noexcept { return { m * o.m, m * o.t + t }; }
    Affine inverse() const noexcept;
    static Affine identity() noexcept { return {}; }
};

/** An AXIS2_PLACEMENT_3D: origin and unit axes x, y, z (right-handed). */
struct Frame
{
    Vec3 o, x { 1, 0, 0 }, y { 0, 1, 0 }, z { 0, 0, 1 };

    /** From a location, an axis (z) and a reference direction (x, made normal to z); missing
        ones take ISO 10303-42's defaults. */
    static Frame make (const Vec3& origin, const Vec3* axis, const Vec3* ref) noexcept;
    Affine toAffine() const noexcept { return { Mat3::fromColumns (x, y, z), o }; }
    Vec3 local (const Vec3& p) const noexcept { const Vec3 d = p - o; return { d.dot (x), d.dot (y), d.dot (z) }; }
};

/** A B-spline's degree and knots: its basis functions. */
struct BSplineBasis
{
    static constexpr int kMaxDegree = 25;
    int degree = 1;
    std::vector<double> knots;   // the full knot vector (multiplicities expanded)

    int numControl() const noexcept { return (int) knots.size() - degree - 1; }
    double lo() const noexcept { return knots[(size_t) degree]; }
    double hi() const noexcept { return knots[(size_t) numControl()]; }
    bool valid() const noexcept { return degree >= 1 && degree <= kMaxDegree && numControl() >= degree + 1 && hi() > lo(); }
    int span (double u) const noexcept;
    /** The degree + 1 basis functions at u (in span `s`) and their first derivatives (or nullptr). */
    void eval (int s, double u, double* N, double* dN) const noexcept;
    /** The distinct knot values from lo() to hi(). */
    std::vector<double> breaks() const;
};

//==============================================================================
class Curve
{
public:
    virtual ~Curve() = default;
    virtual Vec3 eval (double t) const = 0;
    /** The first derivative (numeric unless overridden). */
    virtual Vec3 deriv (double t) const;
    /** The parameter of the point nearest p (the one nearest `hint` when there are several). */
    virtual double invert (const Vec3& p, double hint, bool hasHint) const;
    /** Periodic curves: their period (0: not periodic). */
    virtual double period() const noexcept { return 0.0; }
    /** True for a straight line (its two ends are enough). */
    virtual bool straight() const noexcept { return false; }
    /** Increasing parameters from ta to tb (ta <= tb, both included) whose chords stay within
        `tol` of the curve. */
    virtual void samples (double ta, double tb, double tol, std::vector<double>& out) const;
    /** Bounded and its two ends at the same place. */
    bool closed() const;

    /** The parameter range of a bounded curve (unbounded: t0 > t1). */
    double t0 = 0.0, t1 = -1.0;
};

class LineCurve final : public Curve
{
public:
    LineCurve (Vec3 p, Vec3 d) : p_ (p), d_ (d) {}
    Vec3 eval (double t) const override { return p_ + d_ * t; }
    Vec3 deriv (double) const override { return d_; }
    double invert (const Vec3& p, double, bool) const override;
    bool straight() const noexcept override { return true; }
    void samples (double ta, double tb, double, std::vector<double>& out) const override { out = { ta, tb }; }

private:
    Vec3 p_, d_;
};

/** A circle (a == b) or an ellipse: C + a cos t x + b sin t y. */
class ConicCurve final : public Curve
{
public:
    ConicCurve (const Frame& f, double a, double b) : f_ (f), a_ (a), b_ (b) {}
    Vec3 eval (double t) const override;
    Vec3 deriv (double t) const override;
    double invert (const Vec3& p, double hint, bool hasHint) const override;
    double period() const noexcept override;
    void samples (double ta, double tb, double tol, std::vector<double>& out) const override;

private:
    Frame f_;
    double a_, b_;
};

class BSplineCurve final : public Curve
{
public:
    /** Empty weights: not rational. */
    BSplineCurve (BSplineBasis basis, std::vector<Vec3> ctrl, std::vector<double> weights);
    bool valid() const noexcept { return ok_; }
    Vec3 eval (double t) const override;
    Vec3 deriv (double t) const override;
    double invert (const Vec3& p, double hint, bool hasHint) const override;
    void samples (double ta, double tb, double tol, std::vector<double>& out) const override;

private:
    void evalBoth (double t, Vec3& c, Vec3* d) const;
    BSplineBasis b_;
    std::vector<Vec3> ctrl_;
    std::vector<double> w_;
    bool ok_ = false;
};

/** Straight segments through points, point i at parameter i. */
class PolylineCurve final : public Curve
{
public:
    explicit PolylineCurve (std::vector<Vec3> pts);
    Vec3 eval (double t) const override;
    double invert (const Vec3& p, double, bool) const override;
    void samples (double ta, double tb, double, std::vector<double>& out) const override;

private:
    std::vector<Vec3> pts_;
};

/** Points along a curve from p0 to p1 (both included as given), following its parameter forward
    (sameSense) or backward, chords within `tol`. closedEdge: the edge starts and ends at the same
    vertex (once round a closed curve). No curve, or a straight one: {p0, p1}. */
std::vector<Vec3> sampleEdge (const Curve* c, const Vec3& p0, const Vec3& p1, bool sameSense, bool closedEdge, double tol);

//==============================================================================
class Surface
{
public:
    virtual ~Surface() = default;
    virtual Vec3 eval (double u, double v) const = 0;
    /** First partial derivatives (numeric unless overridden). */
    virtual void derivs (double u, double v, Vec3& su, Vec3& sv) const;
    /** The parameters of the point nearest p (near `hint` when given). */
    virtual tri::P2 invert (const Vec3& p, const tri::P2* hint) const = 0;
    /** Periods (0: not periodic). */
    virtual double periodU() const noexcept { return 0.0; }
    virtual double periodV() const noexcept { return 0.0; }
    virtual bool isPlane() const noexcept { return false; }
    /** False when no u or v line can shrink to a point (no pole to look for). */
    virtual bool mayHavePoles() const noexcept { return true; }
    /** The u values (strictly between ua and ub) of lines u = const close enough that the surface
        between two of them, over v in [va, vb], stays within `tol` of straight: empty when it is
        straight along u. The same for v. */
    virtual void linesU (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const;
    virtual void linesV (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const;
    /** The v of the pole (a line v = const shrunk to a point) toward increasing v (up > 0) or
        decreasing v; NaN when there is none. The same for u. */
    virtual double poleV (int up) const noexcept;
    virtual double poleU (int up) const noexcept;
    /** True when every u (v) gives the same point at (u, v), within 1e-6 * scale. */
    bool degenerateU (double u, double v, double scale) const;
    bool degenerateV (double u, double v, double scale) const;
    /** Unit normal along Su x Sv (a zero vector where it is undefined). */
    Vec3 normal (double u, double v) const;

    /** The parameters' bounds (lo > hi: unbounded). */
    double u0 = 0.0, u1 = -1.0, v0 = 0.0, v1 = -1.0;
};

class PlaneSurface final : public Surface
{
public:
    explicit PlaneSurface (const Frame& f) : f_ (f) {}
    Vec3 eval (double u, double v) const override { return f_.o + f_.x * u + f_.y * v; }
    void derivs (double, double, Vec3& su, Vec3& sv) const override { su = f_.x; sv = f_.y; }
    tri::P2 invert (const Vec3& p, const tri::P2*) const override;
    bool isPlane() const noexcept override { return true; }
    bool mayHavePoles() const noexcept override { return false; }
    void linesU (double, double, double, double, double, std::vector<double>& out) const override { out.clear(); }
    void linesV (double, double, double, double, double, std::vector<double>& out) const override { out.clear(); }

private:
    Frame f_;
};

/** Cylinder (semi-angle 0) or cone: C + (r + v tan a)(cos u x + sin u y) + v z. */
class ConeSurface final : public Surface
{
public:
    ConeSurface (const Frame& f, double r, double semiAngle);
    Vec3 eval (double u, double v) const override;
    void derivs (double u, double v, Vec3& su, Vec3& sv) const override;
    tri::P2 invert (const Vec3& p, const tri::P2* hint) const override;
    double periodU() const noexcept override;
    bool mayHavePoles() const noexcept override { return tan_ != 0.0 || r_ <= 0.0; }
    void linesU (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const override;
    void linesV (double, double, double, double, double, std::vector<double>& out) const override { out.clear(); }
    double poleV (int up) const noexcept override;

private:
    Frame f_;
    double r_, tan_;
};

/** Sphere: C + r cos v (cos u x + sin u y) + r sin v z. */
class SphereSurface final : public Surface
{
public:
    SphereSurface (const Frame& f, double r);
    Vec3 eval (double u, double v) const override;
    void derivs (double u, double v, Vec3& su, Vec3& sv) const override;
    tri::P2 invert (const Vec3& p, const tri::P2* hint) const override;
    double periodU() const noexcept override;
    void linesU (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const override;
    void linesV (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const override;
    double poleV (int up) const noexcept override { return up > 0 ? v1 : v0; }

private:
    Frame f_;
    double r_;
};

/** Torus: C + (R + r cos v)(cos u x + sin u y) + r sin v z. */
class TorusSurface final : public Surface
{
public:
    TorusSurface (const Frame& f, double major, double minor) : f_ (f), R_ (major), r_ (minor) {}
    Vec3 eval (double u, double v) const override;
    void derivs (double u, double v, Vec3& su, Vec3& sv) const override;
    tri::P2 invert (const Vec3& p, const tri::P2* hint) const override;
    double periodU() const noexcept override;
    double periodV() const noexcept override;
    bool mayHavePoles() const noexcept override { return R_ <= r_; }
    void linesU (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const override;
    void linesV (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const override;

private:
    Frame f_;
    double R_, r_;
};

class BSplineSurface final : public Surface
{
public:
    /** ctrl[i * (v count) + j], i along u. Empty weights: not rational. Closed in u (v) when the
        surface's two u (v) boundaries meet, whatever the file's flags say. */
    BSplineSurface (BSplineBasis bu, BSplineBasis bv, std::vector<Vec3> ctrl, std::vector<double> weights);
    bool valid() const noexcept { return ok_; }
    Vec3 eval (double u, double v) const override;
    void derivs (double u, double v, Vec3& su, Vec3& sv) const override;
    tri::P2 invert (const Vec3& p, const tri::P2* hint) const override;
    double periodU() const noexcept override { return closedU_ ? u1 - u0 : 0.0; }
    double periodV() const noexcept override { return closedV_ ? v1 - v0 : 0.0; }
    void linesU (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const override;
    void linesV (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const override;
    double poleV (int up) const noexcept override { return up > 0 ? v1 : v0; }
    double poleU (int up) const noexcept override { return up > 0 ? u1 : u0; }

private:
    void evalAll (double u, double v, Vec3& s, Vec3* su, Vec3* sv) const;
    tri::P2 newton (const Vec3& p, tri::P2 start) const;
    void buildGrid() const;
    double wrapU (double u) const noexcept;
    double wrapV (double v) const noexcept;
    BSplineBasis bu_, bv_;
    std::vector<Vec3> ctrl_;
    std::vector<double> w_;
    int nu_ = 0, nv_ = 0;
    bool closedU_ = false, closedV_ = false, ok_ = false;
    double size_ = 1.0;
    mutable std::once_flag gridOnce_;
    mutable std::vector<Vec3> grid_;
    mutable std::vector<tri::P2> gridUv_;
};

/** A curve turned round an axis: S(u, v) = the curve's point at v, turned by u about the axis. */
class RevolutionSurface final : public Surface
{
public:
    RevolutionSurface (std::shared_ptr<const Curve> profile, Vec3 origin, Vec3 axis);
    Vec3 eval (double u, double v) const override;
    void derivs (double u, double v, Vec3& su, Vec3& sv) const override;
    tri::P2 invert (const Vec3& p, const tri::P2* hint) const override;
    double periodU() const noexcept override;
    double periodV() const noexcept override { return c_->period(); }
    void linesU (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const override;
    void linesV (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const override;
    double poleV (int up) const noexcept override;

private:
    Vec3 turn (const Vec3& q, double u) const noexcept;
    std::shared_ptr<const Curve> c_;
    Vec3 o_, a_;
};

/** A curve swept along a vector: S(u, v) = C(u) + v d. */
class ExtrusionSurface final : public Surface
{
public:
    ExtrusionSurface (std::shared_ptr<const Curve> curve, Vec3 dir);
    Vec3 eval (double u, double v) const override { return c_->eval (u) + d_ * v; }
    void derivs (double u, double, Vec3& su, Vec3& sv) const override { su = c_->deriv (u); sv = d_; }
    tri::P2 invert (const Vec3& p, const tri::P2* hint) const override;
    double periodU() const noexcept override { return c_->period(); }
    bool mayHavePoles() const noexcept override { return false; }
    void linesU (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const override;
    void linesV (double, double, double, double, double, std::vector<double>& out) const override { out.clear(); }

private:
    std::shared_ptr<const Curve> c_;
    Vec3 d_;
};

/** A surface moved along its normal by a distance. */
class OffsetSurface final : public Surface
{
public:
    OffsetSurface (std::shared_ptr<const Surface> base, double distance);
    Vec3 eval (double u, double v) const override;
    tri::P2 invert (const Vec3& p, const tri::P2* hint) const override { return b_->invert (p, hint); }
    double periodU() const noexcept override { return b_->periodU(); }
    double periodV() const noexcept override { return b_->periodV(); }
    bool mayHavePoles() const noexcept override { return b_->mayHavePoles(); }
    void linesU (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const override { b_->linesU (ua, ub, va, vb, tol, out); }
    void linesV (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const override { b_->linesV (ua, ub, va, vb, tol, out); }
    double poleV (int up) const noexcept override { return b_->poleV (up); }
    double poleU (int up) const noexcept override { return b_->poleU (up); }

private:
    std::shared_ptr<const Surface> b_;
    double d_;
};

//==============================================================================
/** One boundary loop of a face: points in order (the last joins the first) with, for each side
    (points[i] to points[i + 1]), the edge it lies on (an id within the face, -1: unknown) and
    which traversal of an edge it is (one id per oriented edge of the face). The same edge
    traversed twice in a face is a seam. A single point: a vertex loop (a cone's apex). */
struct BoundaryLoop
{
    std::vector<Vec3> points;
    std::vector<int> edges, uses;
};

/** A tessellated face: positions, unit normals (on the face's outer side), triangles
    (counter-clockwise seen from that side). */
struct FaceMesh
{
    std::vector<Vec3> positions, normals;
    std::vector<std::array<int, 3>> triangles;
};

/** Triangles for a face on `surface` (nullptr: a flat polygon, its normal from the loops' turn)
    bounded by `loops`, its outer side along Su x Sv when sameSense (else opposite), chords
    within `tol`. False when nothing could be made. */
bool tessellateFace (const Surface* surface, const std::vector<BoundaryLoop>& loops, bool sameSense, double tol, FaceMesh& out);
} // namespace sc::step
