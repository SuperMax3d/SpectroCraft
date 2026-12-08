// SpectroCraft - STEP geometry: curves, surfaces and the tessellation of one face
// (include/StepGeometry.h).
#include "StepGeometry.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <tuple>

namespace sc::step
{
using scm::smap::kPi;
using tri::P2;

namespace
{
constexpr double kTwoPi = 2.0 * kPi;
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kHuge = std::numeric_limits<double>::max();

double wrapNear (double x, double ref, double period) noexcept
{
    return period > 0.0 ? x + period * std::round ((ref - x) / period) : x;
}

/** The angle step whose chord stays within tol of a circle of radius r (8 per turn at least). */
double arcStep (double r, double tol) noexcept
{
    if (! (r > 0.0) || ! (tol > 0.0))
        return kPi / 4.0;
    const double c = 1.0 - std::min (tol / r, 1.0);
    return std::clamp (2.0 * std::acos (c), kTwoPi / 720.0, kPi / 4.0);
}

double distToSegment (const Vec3& p, const Vec3& a, const Vec3& b) noexcept
{
    const Vec3 ab = b - a;
    const double l2 = ab.dot (ab);
    const double t = l2 > 0.0 ? std::clamp ((p - a).dot (ab) / l2, 0.0, 1.0) : 0.0;
    return (p - (a + ab * t)).norm();
}

double maxAbs (const Vec3& p) noexcept
{
    return std::max ({ std::abs (p.x), std::abs (p.y), std::abs (p.z) });
}

/** Interior values cutting [a, b] into equal pieces no longer than step. */
void uniformLines (double a, double b, double step, std::vector<double>& out)
{
    out.clear();
    if (! (b > a) || ! (step > 0.0))
        return;
    const int n = (int) std::min (2000.0, std::ceil ((b - a) / step - 1e-9));
    for (int k = 1; k < n; ++k)
        out.push_back (a + (b - a) * k / n);
}

/** Interior cuts of [a, b] so each piece of every curve t -> f (t, s), s over a few values in
    [sa, sb], stays within tol of its chord, starting from the cuts `initial`. */
void isoBreaks (const std::function<Vec3 (double, double)>& f, double a, double b, double sa, double sb,
                double tol, const std::vector<double>& initial, std::vector<double>& out)
{
    out.clear();
    if (! (b > a) || ! (tol > 0.0))
        return;
    const int ns = sb > sa ? 5 : 1;
    std::array<double, 5> ss {};
    for (int k = 0; k < ns; ++k)
        ss[(size_t) k] = ns == 1 ? sa : sa + (sb - sa) * k / (ns - 1);
    std::vector<double> cuts { a };
    for (double t : initial)
        if (t > a && t < b)
            cuts.push_back (t);
    cuts.push_back (b);
    std::sort (cuts.begin(), cuts.end());
    cuts.erase (std::unique (cuts.begin(), cuts.end()), cuts.end());
    constexpr size_t kMax = 400;
    std::vector<double> result { a };
    std::function<void (double, double, int)> rec = [&] (double t0, double t1, int depth)
    {
        bool split = false;
        if (depth < 10 && result.size() < kMax)
            for (int k = 0; k < ns && ! split; ++k)
            {
                const double s = ss[(size_t) k];
                const Vec3 p0 = f (t0, s), p1 = f (t1, s);
                for (double q : { 0.25, 0.5, 0.75 })
                    if (distToSegment (f (t0 + (t1 - t0) * q, s), p0, p1) > tol)
                    {
                        split = true;
                        break;
                    }
            }
        if (! split)
        {
            result.push_back (t1);
            return;
        }
        const double m = 0.5 * (t0 + t1);
        rec (t0, m, depth + 1);
        rec (m, t1, depth + 1);
    };
    for (size_t i = 0; i + 1 < cuts.size(); ++i)
        rec (cuts[i], cuts[i + 1], 0);
    if (result.size() > 2)
        out.assign (result.begin() + 1, result.end() - 1);
}

/** Increasing parameters from ta to tb whose chords stay within tol of the curve, starting from
    the cuts `breaks`, each piece first split in `pieces`. */
void adaptiveSamples (const Curve& c, double ta, double tb, double tol, const std::vector<double>& breaks, int pieces, std::vector<double>& out)
{
    out.clear();
    out.push_back (ta);
    if (! (tb > ta))
    {
        out.push_back (tb);
        return;
    }
    std::vector<double> cuts { ta };
    for (double t : breaks)
        if (t > ta && t < tb)
            cuts.push_back (t);
    cuts.push_back (tb);
    std::sort (cuts.begin(), cuts.end());
    cuts.erase (std::unique (cuts.begin(), cuts.end()), cuts.end());
    constexpr size_t kMax = 20000;
    std::function<void (double, double, const Vec3&, const Vec3&, int)> rec =
        [&] (double a, double b, const Vec3& pa, const Vec3& pb, int depth)
    {
        if (depth < 14 && out.size() < kMax && tol > 0.0)
        {
            const double m = 0.5 * (a + b);
            const Vec3 pm = c.eval (m);
            double dev = distToSegment (pm, pa, pb);
            if (dev <= tol)
                dev = std::max (distToSegment (c.eval (0.75 * a + 0.25 * b), pa, pb),
                                distToSegment (c.eval (0.25 * a + 0.75 * b), pa, pb));
            if (dev > tol)
            {
                rec (a, m, pa, pm, depth + 1);
                rec (m, b, pm, pb, depth + 1);
                return;
            }
        }
        out.push_back (b);
    };
    pieces = std::max (1, pieces);
    for (size_t i = 0; i + 1 < cuts.size(); ++i)
    {
        double a = cuts[i];
        Vec3 pa = c.eval (a);
        for (int k = 1; k <= pieces; ++k)
        {
            const double b = k == pieces ? cuts[i + 1] : cuts[i] + (cuts[i + 1] - cuts[i]) * k / pieces;
            const Vec3 pb = c.eval (b);
            rec (a, b, pa, pb, 0);
            a = b;
            pa = pb;
        }
    }
}

double newtonCurve (const Curve& c, const Vec3& p, double t, double a, double b)
{
    for (int it = 0; it < 30; ++it)
    {
        const Vec3 d = c.deriv (t);
        const double dd = d.dot (d);
        if (! (dd > 0.0))
            break;
        double nt = t + (p - c.eval (t)).dot (d) / dd;
        if (b > a)
            nt = std::clamp (nt, a, b);
        const bool done = std::abs (nt - t) <= 1e-13 * (1.0 + std::abs (t));
        t = nt;
        if (done)
            break;
    }
    return t;
}

/** The parameter in [a, b] of the point nearest p: the local minima of n + 1 samples refined by
    Newton, the one nearest `hint` among equally near ones. */
double searchCurve (const Curve& c, const Vec3& p, double a, double b, int n, double hint, bool hasHint)
{
    std::vector<double> d ((size_t) n + 1);
    for (int i = 0; i <= n; ++i)
        d[(size_t) i] = (c.eval (a + (b - a) * i / n) - p).norm();
    std::vector<std::pair<double, int>> minima;
    for (int i = 0; i <= n; ++i)
        if ((i == 0 || d[(size_t) i] <= d[(size_t) i - 1]) && (i == n || d[(size_t) i] <= d[(size_t) i + 1]))
            minima.push_back ({ d[(size_t) i], i });
    std::sort (minima.begin(), minima.end());
    if (minima.size() > 6)
        minima.resize (6);
    const double same = 1e-7 * (1.0 + maxAbs (p));
    double bestT = a, bestD = kHuge;
    for (const auto& m : minima)
    {
        const double t = newtonCurve (c, p, a + (b - a) * m.second / n, a, b);
        const double dt = (c.eval (t) - p).norm();
        if (dt < bestD - same || (hasHint && dt <= bestD + same && std::abs (t - hint) < std::abs (bestT - hint)))
        {
            bestT = t;
            bestD = std::min (dt, bestD);
        }
    }
    return bestT;
}

Vec3 unitPerpendicular (const Vec3& n) noexcept
{
    const Vec3 a = std::abs (n.x) < 0.9 ? Vec3 { 1, 0, 0 } : Vec3 { 0, 1, 0 };
    return (a - n * a.dot (n)).normalised();
}
} // namespace

//==============================================================================
Affine Affine::inverse() const noexcept
{
    const auto& a = m.m;
    const double det = m.determinant();
    if (! (std::abs (det) > 1e-300))
        return identity();
    const double id = 1.0 / det;
    Affine r;
    r.m.m = { (a[4] * a[8] - a[5] * a[7]) * id, (a[2] * a[7] - a[1] * a[8]) * id, (a[1] * a[5] - a[2] * a[4]) * id,
              (a[5] * a[6] - a[3] * a[8]) * id, (a[0] * a[8] - a[2] * a[6]) * id, (a[2] * a[3] - a[0] * a[5]) * id,
              (a[3] * a[7] - a[4] * a[6]) * id, (a[1] * a[6] - a[0] * a[7]) * id, (a[0] * a[4] - a[1] * a[3]) * id };
    r.t = -(r.m * t);
    return r;
}

Frame Frame::make (const Vec3& origin, const Vec3* axis, const Vec3* ref) noexcept
{
    Frame f;
    f.o = origin;
    Vec3 z = axis != nullptr ? axis->normalised() : Vec3 { 0, 0, 1 };
    if (z.norm() < 0.5)
        z = { 0, 0, 1 };
    Vec3 x;
    if (ref != nullptr)
        x = *ref - z * ref->dot (z);
    if (x.norm() < 1e-12)
    {
        // ISO 10303-42 first_proj_axis: (1, 0, 0) unless the axis is (1, 0, 0), then (0, 0, 1)
        const Vec3 v = (z - Vec3 { 1, 0, 0 }).norm() < 1e-12 ? Vec3 { 0, 0, 1 } : Vec3 { 1, 0, 0 };
        x = v - z * v.dot (z);
        if (x.norm() < 1e-12)
            x = unitPerpendicular (z);
    }
    f.z = z;
    f.x = x.normalised();
    f.y = f.z.cross (f.x);
    return f;
}

//==============================================================================
int BSplineBasis::span (double u) const noexcept
{
    const int n = numControl();
    if (u >= knots[(size_t) n])
    {
        int s = n - 1;
        while (s > degree && knots[(size_t) s] >= knots[(size_t) s + 1])
            --s;
        return s;
    }
    if (u <= knots[(size_t) degree])
    {
        int s = degree;
        while (s < n - 1 && knots[(size_t) s + 1] <= knots[(size_t) s])
            ++s;
        return s;
    }
    int lo = degree, hi = n;
    while (hi - lo > 1)
    {
        const int mid = (lo + hi) / 2;
        if (u >= knots[(size_t) mid])
            lo = mid;
        else
            hi = mid;
    }
    return lo;
}

void BSplineBasis::eval (int s, double u, double* N, double* dN) const noexcept
{
    const int p = degree;
    double left[kMaxDegree + 1], right[kMaxDegree + 1];
    double ndu[kMaxDegree + 1][kMaxDegree + 1];
    ndu[0][0] = 1.0;
    for (int j = 1; j <= p; ++j)
    {
        left[j] = u - knots[(size_t) (s + 1 - j)];
        right[j] = knots[(size_t) (s + j)] - u;
        double saved = 0.0;
        for (int r = 0; r < j; ++r)
        {
            ndu[j][r] = right[r + 1] + left[j - r];
            const double temp = ndu[j][r] != 0.0 ? ndu[r][j - 1] / ndu[j][r] : 0.0;
            ndu[r][j] = saved + right[r + 1] * temp;
            saved = left[j - r] * temp;
        }
        ndu[j][j] = saved;
    }
    for (int r = 0; r <= p; ++r)
        N[r] = ndu[r][p];
    if (dN != nullptr)
        for (int r = 0; r <= p; ++r)
        {
            double d = 0.0;
            if (r >= 1 && ndu[p][r - 1] != 0.0)
                d += ndu[r - 1][p - 1] / ndu[p][r - 1];
            if (r <= p - 1 && ndu[p][r] != 0.0)
                d -= ndu[r][p - 1] / ndu[p][r];
            dN[r] = d * p;
        }
}

std::vector<double> BSplineBasis::breaks() const
{
    std::vector<double> b;
    for (int i = degree; i <= numControl(); ++i)
    {
        const double k = knots[(size_t) i];
        if (b.empty() || k > b.back())
            b.push_back (k);
    }
    return b;
}

//==============================================================================
Vec3 Curve::deriv (double t) const
{
    const double h = 1e-6 * (t1 > t0 ? std::max (1e-3, t1 - t0) : 1.0);
    return (eval (t + h) - eval (t - h)) / (2.0 * h);
}

double Curve::invert (const Vec3& p, double hint, bool hasHint) const
{
    if (t1 > t0)
        return searchCurve (*this, p, t0, t1, 64, hint, hasHint);
    return newtonCurve (*this, p, hasHint ? hint : 0.0, 0.0, -1.0);
}

void Curve::samples (double ta, double tb, double tol, std::vector<double>& out) const
{
    adaptiveSamples (*this, ta, tb, tol, {}, 4, out);
}

bool Curve::closed() const
{
    if (! (t1 > t0))
        return false;
    const Vec3 a = eval (t0), b = eval (t1), m = eval (0.5 * (t0 + t1));
    return (a - b).norm() <= 1e-7 * (1.0 + maxAbs (a)) + 1e-6 * (a - m).norm();
}

double LineCurve::invert (const Vec3& p, double, bool) const
{
    const double dd = d_.dot (d_);
    return dd > 0.0 ? (p - p_).dot (d_) / dd : 0.0;
}

Vec3 ConicCurve::eval (double t) const
{
    return f_.o + f_.x * (a_ * std::cos (t)) + f_.y * (b_ * std::sin (t));
}

Vec3 ConicCurve::deriv (double t) const
{
    return f_.x * (-a_ * std::sin (t)) + f_.y * (b_ * std::cos (t));
}

double ConicCurve::invert (const Vec3& p, double hint, bool hasHint) const
{
    const Vec3 l = f_.local (p);
    double t = std::atan2 (a_ * l.y, b_ * l.x);
    if (std::abs (a_ - b_) > 1e-12 * std::max (a_, b_))
        t = newtonCurve (*this, p, t, 0.0, -1.0);
    if (hasHint)
        t = wrapNear (t, hint, kTwoPi);
    return t;
}

double ConicCurve::period() const noexcept
{
    return kTwoPi;
}

void ConicCurve::samples (double ta, double tb, double tol, std::vector<double>& out) const
{
    out.clear();
    const double step = arcStep (std::max (std::abs (a_), std::abs (b_)), tol);
    const int n = std::max (1, (int) std::ceil ((tb - ta) / step - 1e-9));
    for (int i = 0; i <= n; ++i)
        out.push_back (i == n ? tb : ta + (tb - ta) * i / n);
}

BSplineCurve::BSplineCurve (BSplineBasis basis, std::vector<Vec3> ctrl, std::vector<double> weights)
    : b_ (std::move (basis)), ctrl_ (std::move (ctrl)), w_ (std::move (weights))
{
    if (! b_.valid() || (int) ctrl_.size() != b_.numControl())
        return;
    if (! w_.empty())
    {
        if (w_.size() != ctrl_.size())
            return;
        bool allOne = true;
        for (double w : w_)
        {
            if (! (w > 0.0))
                return;
            allOne = allOne && std::abs (w - 1.0) < 1e-12;
        }
        if (allOne)
            w_.clear();
    }
    ok_ = true;
    t0 = b_.lo();
    t1 = b_.hi();
}

void BSplineCurve::evalBoth (double t, Vec3& c, Vec3* d) const
{
    if (! ok_)
    {
        c = {};
        if (d != nullptr) *d = {};
        return;
    }
    t = std::clamp (t, t0, t1);
    const int s = b_.span (t);
    double N[BSplineBasis::kMaxDegree + 1], dN[BSplineBasis::kMaxDegree + 1];
    b_.eval (s, t, N, d != nullptr ? dN : nullptr);
    const int p = b_.degree;
    Vec3 cw, dcw;
    double w = 0.0, dw = 0.0;
    for (int r = 0; r <= p; ++r)
    {
        const size_t i = (size_t) (s - p + r);
        const double wi = w_.empty() ? 1.0 : w_[i];
        cw += ctrl_[i] * (N[r] * wi);
        w += N[r] * wi;
        if (d != nullptr)
        {
            dcw += ctrl_[i] * (dN[r] * wi);
            dw += dN[r] * wi;
        }
    }
    if (! (w != 0.0))
        w = 1.0;
    c = cw / w;
    if (d != nullptr)
        *d = (dcw - c * dw) / w;
}

Vec3 BSplineCurve::eval (double t) const
{
    Vec3 c;
    evalBoth (t, c, nullptr);
    return c;
}

Vec3 BSplineCurve::deriv (double t) const
{
    Vec3 c, d;
    evalBoth (t, c, &d);
    return d;
}

double BSplineCurve::invert (const Vec3& p, double hint, bool hasHint) const
{
    if (! ok_)
        return 0.0;
    if (hasHint)
    {
        const double t = newtonCurve (*this, p, std::clamp (hint, t0, t1), t0, t1);
        if ((eval (t) - p).norm() <= 1e-9 * (1.0 + maxAbs (p)))
            return t;
    }
    const int n = std::clamp ((int) ctrl_.size() * 4, 16, 1000);
    return searchCurve (*this, p, t0, t1, n, hint, hasHint);
}

void BSplineCurve::samples (double ta, double tb, double tol, std::vector<double>& out) const
{
    adaptiveSamples (*this, ta, tb, tol, b_.breaks(), std::max (1, b_.degree - 1), out);
}

PolylineCurve::PolylineCurve (std::vector<Vec3> pts) : pts_ (std::move (pts))
{
    t0 = 0.0;
    t1 = pts_.size() > 1 ? (double) pts_.size() - 1.0 : 0.0;
}

Vec3 PolylineCurve::eval (double t) const
{
    if (pts_.empty())
        return {};
    if (pts_.size() == 1)
        return pts_[0];
    t = std::clamp (t, t0, t1);
    const size_t i = std::min ((size_t) std::floor (t), pts_.size() - 2);
    const double f = t - (double) i;
    return pts_[i] * (1.0 - f) + pts_[i + 1] * f;
}

double PolylineCurve::invert (const Vec3& p, double, bool) const
{
    double best = 0.0, bestD = kHuge;
    for (size_t i = 0; i + 1 < pts_.size(); ++i)
    {
        const Vec3 ab = pts_[i + 1] - pts_[i];
        const double l2 = ab.dot (ab);
        const double f = l2 > 0.0 ? std::clamp ((p - pts_[i]).dot (ab) / l2, 0.0, 1.0) : 0.0;
        const double d = (p - (pts_[i] + ab * f)).norm();
        if (d < bestD)
        {
            bestD = d;
            best = (double) i + f;
        }
    }
    return best;
}

void PolylineCurve::samples (double ta, double tb, double, std::vector<double>& out) const
{
    out = { ta };
    for (double k = std::floor (ta) + 1.0; k < tb; k += 1.0)
        out.push_back (k);
    out.push_back (tb);
}

std::vector<Vec3> sampleEdge (const Curve* c, const Vec3& p0, const Vec3& p1, bool sameSense, bool closedEdge, double tol)
{
    if (c == nullptr || c->straight())
        return { p0, p1 };
    std::vector<std::pair<double, double>> pieces;   // parameter ranges in travel order
    const double P = c->period();
    const double ta = c->invert (p0, 0.0, false);
    if (P > 0.0)
    {
        double tb;
        if (closedEdge)
            tb = ta + (sameSense ? P : -P);
        else
        {
            tb = c->invert (p1, ta, true);
            double d = sameSense ? tb - ta : ta - tb;
            d -= P * std::floor (d / P);
            if (d > P - 1e-9)
                d = 0.0;
            tb = sameSense ? ta + d : ta - d;
        }
        pieces.push_back ({ ta, tb });
    }
    else if (closedEdge && c->closed())
        pieces.push_back (sameSense ? std::make_pair (c->t0, c->t1) : std::make_pair (c->t1, c->t0));
    else
    {
        const double tb = c->invert (p1, ta, true);
        if (c->closed() && sameSense && tb < ta)
            pieces = { { ta, c->t1 }, { c->t0, tb } };
        else if (c->closed() && ! sameSense && tb > ta)
            pieces = { { ta, c->t0 }, { c->t1, tb } };
        else
            pieces.push_back ({ ta, tb });
    }
    std::vector<Vec3> pts;
    std::vector<double> ts;
    for (const auto& [a, b] : pieces)
    {
        c->samples (std::min (a, b), std::max (a, b), tol, ts);
        if (a > b)
            std::reverse (ts.begin(), ts.end());
        for (size_t i = 0; i < ts.size(); ++i)
        {
            const Vec3 q = c->eval (ts[i]);
            if (! pts.empty() && i == 0 && (q - pts.back()).norm() <= 1e-12 * (1.0 + maxAbs (q)))
                continue;
            pts.push_back (q);
        }
    }
    if (pts.size() < 2)
        return { p0, p1 };
    pts.front() = p0;
    pts.back() = p1;
    return pts;
}

//==============================================================================
void Surface::derivs (double u, double v, Vec3& su, Vec3& sv) const
{
    const double hu = 1e-6 * (u1 > u0 ? std::max (1e-3, u1 - u0) : 1.0);
    const double hv = 1e-6 * (v1 > v0 ? std::max (1e-3, v1 - v0) : 1.0);
    su = (eval (u + hu, v) - eval (u - hu, v)) / (2.0 * hu);
    sv = (eval (u, v + hv) - eval (u, v - hv)) / (2.0 * hv);
}

void Surface::linesU (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const
{
    isoBreaks ([this] (double t, double s) { return eval (t, s); }, ua, ub, va, vb, tol,
               { ua + 0.25 * (ub - ua), ua + 0.5 * (ub - ua), ua + 0.75 * (ub - ua) }, out);
}

void Surface::linesV (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const
{
    isoBreaks ([this] (double t, double s) { return eval (s, t); }, va, vb, ua, ub, tol,
               { va + 0.25 * (vb - va), va + 0.5 * (vb - va), va + 0.75 * (vb - va) }, out);
}

double Surface::poleV (int) const noexcept { return kNaN; }
double Surface::poleU (int) const noexcept { return kNaN; }

bool Surface::degenerateU (double u, double v, double scale) const
{
    const double P = periodU();
    const Vec3 p = eval (u, v);
    for (int k = 1; k <= 2; ++k)
    {
        const double uk = P > 0.0 ? u + P * k / 3.0 : (u1 > u0 ? u0 + (u1 - u0) * k / 3.0 : u + k);
        if ((eval (uk, v) - p).norm() > 1e-6 * scale)
            return false;
    }
    return true;
}

bool Surface::degenerateV (double u, double v, double scale) const
{
    const double P = periodV();
    const Vec3 p = eval (u, v);
    for (int k = 1; k <= 2; ++k)
    {
        const double vk = P > 0.0 ? v + P * k / 3.0 : (v1 > v0 ? v0 + (v1 - v0) * k / 3.0 : v + k);
        if ((eval (u, vk) - p).norm() > 1e-6 * scale)
            return false;
    }
    return true;
}

Vec3 Surface::normal (double u, double v) const
{
    Vec3 su, sv;
    derivs (u, v, su, sv);
    const Vec3 n = su.cross (sv);
    const double len = n.norm();
    if (! (len > 1e-14 * (su.dot (su) + sv.dot (sv))) || ! std::isfinite (len))
        return {};
    return n / len;
}

P2 PlaneSurface::invert (const Vec3& p, const P2*) const
{
    const Vec3 l = f_.local (p);
    return { l.x, l.y };
}

ConeSurface::ConeSurface (const Frame& f, double r, double semiAngle) : f_ (f), r_ (r), tan_ (std::tan (semiAngle)) {}

Vec3 ConeSurface::eval (double u, double v) const
{
    return f_.o + (f_.x * std::cos (u) + f_.y * std::sin (u)) * (r_ + v * tan_) + f_.z * v;
}

void ConeSurface::derivs (double u, double v, Vec3& su, Vec3& sv) const
{
    const double c = std::cos (u), s = std::sin (u);
    su = (f_.y * c - f_.x * s) * (r_ + v * tan_);
    sv = (f_.x * c + f_.y * s) * tan_ + f_.z;
}

P2 ConeSurface::invert (const Vec3& p, const P2* hint) const
{
    const Vec3 l = f_.local (p);
    const double rho = std::hypot (l.x, l.y);
    double u = rho > 1e-12 * (1.0 + std::abs (r_) + std::abs (l.z)) ? std::atan2 (l.y, l.x) : (hint != nullptr ? hint->x : 0.0);
    if (hint != nullptr)
        u = wrapNear (u, hint->x, kTwoPi);
    const double v = (l.z + tan_ * (rho - r_)) / (1.0 + tan_ * tan_);
    return { u, v };
}

double ConeSurface::periodU() const noexcept { return kTwoPi; }

void ConeSurface::linesU (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const
{
    const double rmax = std::max (std::abs (r_ + va * tan_), std::abs (r_ + vb * tan_));
    uniformLines (ua, ub, arcStep (rmax, tol), out);
}

double ConeSurface::poleV (int up) const noexcept
{
    if (tan_ == 0.0)
        return kNaN;
    const double apex = -r_ / tan_;
    // the cone's points (r + v tan > 0) lie above the apex when tan > 0
    if (tan_ > 0.0)
        return up < 0 ? apex : kNaN;
    return up > 0 ? apex : kNaN;
}

SphereSurface::SphereSurface (const Frame& f, double r) : f_ (f), r_ (r)
{
    v0 = -0.5 * kPi;
    v1 = 0.5 * kPi;
}

Vec3 SphereSurface::eval (double u, double v) const
{
    return f_.o + (f_.x * std::cos (u) + f_.y * std::sin (u)) * (r_ * std::cos (v)) + f_.z * (r_ * std::sin (v));
}

void SphereSurface::derivs (double u, double v, Vec3& su, Vec3& sv) const
{
    const double cu = std::cos (u), su_ = std::sin (u), cv = std::cos (v), sv_ = std::sin (v);
    su = (f_.y * cu - f_.x * su_) * (r_ * cv);
    sv = (f_.x * cu + f_.y * su_) * (-r_ * sv_) + f_.z * (r_ * cv);
}

P2 SphereSurface::invert (const Vec3& p, const P2* hint) const
{
    const Vec3 l = f_.local (p);
    const double rho = std::hypot (l.x, l.y);
    double u = rho > 1e-12 * std::abs (r_) ? std::atan2 (l.y, l.x) : (hint != nullptr ? hint->x : 0.0);
    if (hint != nullptr)
        u = wrapNear (u, hint->x, kTwoPi);
    return { u, std::atan2 (l.z, rho) };
}

double SphereSurface::periodU() const noexcept { return kTwoPi; }

void SphereSurface::linesU (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const
{
    const double cmax = va <= 0.0 && vb >= 0.0 ? 1.0 : std::max (std::cos (va), std::cos (vb));
    uniformLines (ua, ub, arcStep (std::abs (r_) * std::max (cmax, 0.0), tol), out);
}

void SphereSurface::linesV (double, double, double va, double vb, double tol, std::vector<double>& out) const
{
    uniformLines (va, vb, arcStep (std::abs (r_), tol), out);
}

Vec3 TorusSurface::eval (double u, double v) const
{
    return f_.o + (f_.x * std::cos (u) + f_.y * std::sin (u)) * (R_ + r_ * std::cos (v)) + f_.z * (r_ * std::sin (v));
}

void TorusSurface::derivs (double u, double v, Vec3& su, Vec3& sv) const
{
    const double cu = std::cos (u), su_ = std::sin (u), cv = std::cos (v), sv_ = std::sin (v);
    su = (f_.y * cu - f_.x * su_) * (R_ + r_ * cv);
    sv = (f_.x * cu + f_.y * su_) * (-r_ * sv_) + f_.z * (r_ * cv);
}

P2 TorusSurface::invert (const Vec3& p, const P2* hint) const
{
    const Vec3 l = f_.local (p);
    const double rho = std::hypot (l.x, l.y);
    double u = rho > 1e-12 * (std::abs (R_) + std::abs (r_)) ? std::atan2 (l.y, l.x) : (hint != nullptr ? hint->x : 0.0);
    double v = std::atan2 (l.z, rho - R_);
    if (hint != nullptr)
    {
        u = wrapNear (u, hint->x, kTwoPi);
        v = wrapNear (v, hint->y, kTwoPi);
    }
    return { u, v };
}

double TorusSurface::periodU() const noexcept { return kTwoPi; }
double TorusSurface::periodV() const noexcept { return kTwoPi; }

void TorusSurface::linesU (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const
{
    // the largest parallel over [va, vb]: cos v = 1 when a multiple of 2 pi is inside
    const double k = std::ceil (va / kTwoPi) * kTwoPi;
    const double cmax = k <= vb ? 1.0 : std::max (std::cos (va), std::cos (vb));
    uniformLines (ua, ub, arcStep (std::abs (R_ + r_ * cmax), tol), out);
}

void TorusSurface::linesV (double, double, double va, double vb, double tol, std::vector<double>& out) const
{
    uniformLines (va, vb, arcStep (std::abs (r_), tol), out);
}

//==============================================================================
BSplineSurface::BSplineSurface (BSplineBasis bu, BSplineBasis bv, std::vector<Vec3> ctrl, std::vector<double> weights)
    : bu_ (std::move (bu)), bv_ (std::move (bv)), ctrl_ (std::move (ctrl)), w_ (std::move (weights))
{
    if (! bu_.valid() || ! bv_.valid())
        return;
    nu_ = bu_.numControl();
    nv_ = bv_.numControl();
    if ((int) ctrl_.size() != nu_ * nv_)
        return;
    if (! w_.empty())
    {
        if (w_.size() != ctrl_.size())
            return;
        bool allOne = true;
        for (double w : w_)
        {
            if (! (w > 0.0))
                return;
            allOne = allOne && std::abs (w - 1.0) < 1e-12;
        }
        if (allOne)
            w_.clear();
    }
    ok_ = true;
    u0 = bu_.lo();
    u1 = bu_.hi();
    v0 = bv_.lo();
    v1 = bv_.hi();
    Vec3 lo = ctrl_[0], hi = ctrl_[0];
    for (const Vec3& p : ctrl_)
    {
        lo = { std::min (lo.x, p.x), std::min (lo.y, p.y), std::min (lo.z, p.z) };
        hi = { std::max (hi.x, p.x), std::max (hi.y, p.y), std::max (hi.z, p.z) };
    }
    size_ = std::max ((hi - lo).norm(), 1e-12);
    // closed where the two boundaries meet (evaluated before any wrapping)
    bool cu = true, cv = true;
    for (int k = 0; k <= 6; ++k)
    {
        const double v = v0 + (v1 - v0) * k / 6.0, u = u0 + (u1 - u0) * k / 6.0;
        if ((eval (u0, v) - eval (u1, v)).norm() > 1e-6 * size_) cu = false;
        if ((eval (u, v0) - eval (u, v1)).norm() > 1e-6 * size_) cv = false;
    }
    // a boundary that shrinks to one point is a pole, not a seam
    if (cu && (eval (u0, v0) - eval (u0, v1)).norm() <= 1e-6 * size_ && (eval (u0, 0.5 * (v0 + v1)) - eval (u0, v0)).norm() <= 1e-6 * size_)
        cu = false;
    if (cv && (eval (u0, v0) - eval (u1, v0)).norm() <= 1e-6 * size_ && (eval (0.5 * (u0 + u1), v0) - eval (u0, v0)).norm() <= 1e-6 * size_)
        cv = false;
    closedU_ = cu;
    closedV_ = cv;
}

double BSplineSurface::wrapU (double u) const noexcept
{
    if (closedU_)
    {
        const double P = u1 - u0;
        return u0 + (u - u0) - P * std::floor ((u - u0) / P);
    }
    return std::clamp (u, u0, u1);
}

double BSplineSurface::wrapV (double v) const noexcept
{
    if (closedV_)
    {
        const double P = v1 - v0;
        return v0 + (v - v0) - P * std::floor ((v - v0) / P);
    }
    return std::clamp (v, v0, v1);
}

void BSplineSurface::evalAll (double u, double v, Vec3& s, Vec3* su, Vec3* sv) const
{
    if (! ok_)
    {
        s = {};
        if (su != nullptr) *su = {};
        if (sv != nullptr) *sv = {};
        return;
    }
    u = wrapU (u);
    v = wrapV (v);
    const bool d = su != nullptr && sv != nullptr;
    const int spu = bu_.span (u), spv = bv_.span (v);
    double Nu[BSplineBasis::kMaxDegree + 1], dNu[BSplineBasis::kMaxDegree + 1];
    double Nv[BSplineBasis::kMaxDegree + 1], dNv[BSplineBasis::kMaxDegree + 1];
    bu_.eval (spu, u, Nu, d ? dNu : nullptr);
    bv_.eval (spv, v, Nv, d ? dNv : nullptr);
    const int pu = bu_.degree, pv = bv_.degree;
    Vec3 S, Su, Sv;
    double W = 0.0, Wu = 0.0, Wv = 0.0;
    for (int r = 0; r <= pu; ++r)
    {
        const int i = spu - pu + r;
        for (int k = 0; k <= pv; ++k)
        {
            const size_t idx = (size_t) (i * nv_ + spv - pv + k);
            const double w = w_.empty() ? 1.0 : w_[idx];
            const Vec3& P = ctrl_[idx];
            const double a = Nu[r] * Nv[k] * w;
            S += P * a;
            W += a;
            if (d)
            {
                const double au = dNu[r] * Nv[k] * w, av = Nu[r] * dNv[k] * w;
                Su += P * au;
                Wu += au;
                Sv += P * av;
                Wv += av;
            }
        }
    }
    if (! (W != 0.0))
        W = 1.0;
    s = S / W;
    if (d)
    {
        *su = (Su - s * Wu) / W;
        *sv = (Sv - s * Wv) / W;
    }
}

Vec3 BSplineSurface::eval (double u, double v) const
{
    Vec3 s;
    evalAll (u, v, s, nullptr, nullptr);
    return s;
}

void BSplineSurface::derivs (double u, double v, Vec3& su, Vec3& sv) const
{
    Vec3 s;
    evalAll (u, v, s, &su, &sv);
}

void BSplineSurface::buildGrid() const
{
    const int nu = std::clamp (nu_ * 2, 8, 48), nv = std::clamp (nv_ * 2, 8, 48);
    grid_.reserve ((size_t) ((nu + 1) * (nv + 1)));
    for (int i = 0; i <= nu; ++i)
        for (int j = 0; j <= nv; ++j)
        {
            const P2 uv { u0 + (u1 - u0) * i / nu, v0 + (v1 - v0) * j / nv };
            gridUv_.push_back (uv);
            grid_.push_back (eval (uv.x, uv.y));
        }
}

P2 BSplineSurface::newton (const Vec3& p, P2 start) const
{
    P2 uv { wrapU (start.x), wrapV (start.y) };
    Vec3 s, su, sv;
    evalAll (uv.x, uv.y, s, &su, &sv);
    double dist = (p - s).norm();
    const double ru = u1 - u0, rv = v1 - v0;
    for (int it = 0; it < 30; ++it)
    {
        const Vec3 r = p - s;
        const double a = su.dot (su), b = su.dot (sv), c = sv.dot (sv);
        const double gu = su.dot (r), gv = sv.dot (r);
        const double det = a * c - b * b;
        double du = 0.0, dv = 0.0;
        if (det > 1e-12 * (a * c) && det > 0.0)
        {
            du = (c * gu - b * gv) / det;
            dv = (a * gv - b * gu) / det;
        }
        else
        {
            if (a > 1e-20 * (a + c)) du = gu / a;
            if (c > 1e-20 * (a + c)) dv = gv / c;
        }
        du = std::clamp (du, -0.25 * ru, 0.25 * ru);
        dv = std::clamp (dv, -0.25 * rv, 0.25 * rv);
        double lam = 1.0, nd = kHuge;
        P2 next;
        Vec3 ns, nsu, nsv;
        for (int h = 0; h < 10; ++h)
        {
            next = { wrapU (uv.x + lam * du), wrapV (uv.y + lam * dv) };
            evalAll (next.x, next.y, ns, &nsu, &nsv);
            nd = (p - ns).norm();
            if (nd <= dist)
                break;
            lam *= 0.5;
        }
        if (! (nd <= dist))
            break;
        const double step = std::abs (lam * du) / ru + std::abs (lam * dv) / rv;
        uv = next;
        s = ns;
        su = nsu;
        sv = nsv;
        dist = nd;
        if (step < 1e-13 || dist <= 1e-12 * size_)
            break;
    }
    return uv;
}

P2 BSplineSurface::invert (const Vec3& p, const P2* hint) const
{
    if (! ok_)
        return { u0, v0 };
    P2 best { u0, v0 };
    double bestD = kHuge;
    if (hint != nullptr)
    {
        best = newton (p, *hint);
        bestD = (eval (best.x, best.y) - p).norm();
        if (bestD <= 1e-6 * size_)
            return best;
    }
    std::call_once (gridOnce_, [this] { buildGrid(); });
    std::array<std::pair<double, size_t>, 3> near;
    near.fill ({ kHuge, 0 });
    for (size_t i = 0; i < grid_.size(); ++i)
    {
        const Vec3 d = grid_[i] - p;
        const double dd = d.dot (d);
        if (dd < near[2].first)
        {
            near[2] = { dd, i };
            std::sort (near.begin(), near.end());
        }
    }
    for (const auto& [dd, i] : near)
    {
        if (dd == kHuge)
            continue;
        const P2 uv = newton (p, gridUv_[i]);
        const double d = (eval (uv.x, uv.y) - p).norm();
        if (d < bestD)
        {
            bestD = d;
            best = uv;
        }
    }
    return best;
}

void BSplineSurface::linesU (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const
{
    std::vector<double> initial;
    const double P = periodU();
    for (double k : bu_.breaks())
    {
        if (P > 0.0)
            for (double kk = k + P * std::floor ((ua - k) / P); kk <= ub; kk += P)
                initial.push_back (kk);
        else
            initial.push_back (k);
    }
    isoBreaks ([this] (double t, double s) { return eval (t, s); }, ua, ub, va, vb, tol, initial, out);
}

void BSplineSurface::linesV (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const
{
    std::vector<double> initial;
    const double P = periodV();
    for (double k : bv_.breaks())
    {
        if (P > 0.0)
            for (double kk = k + P * std::floor ((va - k) / P); kk <= vb; kk += P)
                initial.push_back (kk);
        else
            initial.push_back (k);
    }
    isoBreaks ([this] (double t, double s) { return eval (s, t); }, va, vb, ua, ub, tol, initial, out);
}

//==============================================================================
RevolutionSurface::RevolutionSurface (std::shared_ptr<const Curve> profile, Vec3 origin, Vec3 axis)
    : c_ (std::move (profile)), o_ (origin), a_ (axis.normalised())
{
    if (a_.norm() < 0.5)
        a_ = { 0, 0, 1 };
    if (c_->t1 > c_->t0)
    {
        v0 = c_->t0;
        v1 = c_->t1;
    }
}

Vec3 RevolutionSurface::turn (const Vec3& q, double u) const noexcept
{
    const double c = std::cos (u), s = std::sin (u);
    return q * c + a_.cross (q) * s + a_ * (a_.dot (q) * (1.0 - c));
}

Vec3 RevolutionSurface::eval (double u, double v) const
{
    return o_ + turn (c_->eval (v) - o_, u);
}

void RevolutionSurface::derivs (double u, double v, Vec3& su, Vec3& sv) const
{
    su = a_.cross (turn (c_->eval (v) - o_, u));
    sv = turn (c_->deriv (v), u);
}

P2 RevolutionSurface::invert (const Vec3& p, const P2* hint) const
{
    const Vec3 pp = p - o_;
    const Vec3 rp = pp - a_ * a_.dot (pp);
    const double small = 1e-12 * (1.0 + pp.norm());
    auto angleTo = [&] (double vv) -> double
    {
        const Vec3 q = c_->eval (vv) - o_;
        const Vec3 rq = q - a_ * a_.dot (q);
        if (rq.norm() < small || rp.norm() < small)
            return 0.0;
        return std::atan2 (a_.dot (rq.cross (rp)), rq.dot (rp));
    };
    double v;
    if (hint != nullptr)
        v = hint->y;
    else
    {
        const double vm = c_->t1 > c_->t0 ? 0.5 * (c_->t0 + c_->t1) : 0.0;
        v = c_->invert (o_ + turn (pp, -angleTo (vm)), vm, false);
    }
    for (int it = 0; it < 3; ++it)
        v = c_->invert (o_ + turn (pp, -angleTo (v)), v, true);
    double u = angleTo (v);
    if (hint != nullptr)
    {
        u = wrapNear (u, hint->x, kTwoPi);
        if (c_->period() > 0.0)
            v = wrapNear (v, hint->y, c_->period());
    }
    return { u, v };
}

double RevolutionSurface::periodU() const noexcept { return kTwoPi; }

void RevolutionSurface::linesU (double ua, double ub, double va, double vb, double tol, std::vector<double>& out) const
{
    double rmax = 0.0;
    for (int k = 0; k <= 8; ++k)
    {
        const Vec3 q = c_->eval (va + (vb - va) * k / 8.0) - o_;
        rmax = std::max (rmax, (q - a_ * a_.dot (q)).norm());
    }
    uniformLines (ua, ub, arcStep (rmax, tol), out);
}

void RevolutionSurface::linesV (double, double, double va, double vb, double tol, std::vector<double>& out) const
{
    out.clear();
    if (c_->straight() || ! (vb > va))
        return;
    std::vector<double> s;
    c_->samples (va, vb, tol, s);
    if (s.size() > 2)
        out.assign (s.begin() + 1, s.end() - 1);
}

double RevolutionSurface::poleV (int up) const noexcept
{
    if (! (v1 > v0) || c_->period() > 0.0)
        return kNaN;
    return up > 0 ? v1 : v0;
}

ExtrusionSurface::ExtrusionSurface (std::shared_ptr<const Curve> curve, Vec3 dir) : c_ (std::move (curve)), d_ (dir)
{
    if (c_->t1 > c_->t0)
    {
        u0 = c_->t0;
        u1 = c_->t1;
    }
}

P2 ExtrusionSurface::invert (const Vec3& p, const P2* hint) const
{
    const double dd = d_.dot (d_);
    auto vOf = [&] (double u) { return dd > 0.0 ? (p - c_->eval (u)).dot (d_) / dd : 0.0; };
    double u;
    if (hint != nullptr)
        u = c_->invert (p - d_ * hint->y, hint->x, true);
    else
    {
        const double tm = c_->t1 > c_->t0 ? 0.5 * (c_->t0 + c_->t1) : 0.0;
        u = c_->invert (p - d_ * vOf (tm), tm, false);
    }
    for (int it = 0; it < 4; ++it)
        u = c_->invert (p - d_ * vOf (u), u, true);
    if (hint != nullptr && c_->period() > 0.0)
        u = wrapNear (u, hint->x, c_->period());
    return { u, vOf (u) };
}

void ExtrusionSurface::linesU (double ua, double ub, double, double, double tol, std::vector<double>& out) const
{
    out.clear();
    if (c_->straight() || ! (ub > ua))
        return;
    std::vector<double> s;
    c_->samples (ua, ub, tol, s);
    if (s.size() > 2)
        out.assign (s.begin() + 1, s.end() - 1);
}

OffsetSurface::OffsetSurface (std::shared_ptr<const Surface> base, double distance) : b_ (std::move (base)), d_ (distance)
{
    u0 = b_->u0;
    u1 = b_->u1;
    v0 = b_->v0;
    v1 = b_->v1;
}

Vec3 OffsetSurface::eval (double u, double v) const
{
    return b_->eval (u, v) + b_->normal (u, v) * d_;
}

//==============================================================================
// Face tessellation
namespace
{
/** A loop in the surface's parameters, with each point's 3D position and, for each side, how
    to subdivide it: 0 not, 1 along u (v fixed), 2 along v (u fixed). */
struct WLoop
{
    std::vector<P2> uv;
    std::vector<Vec3> xyz;
    std::vector<uint8_t> iso;
    int windU = 0, windV = 0;

    void push (P2 p, const Vec3& x, uint8_t side)
    {
        uv.push_back (p);
        xyz.push_back (x);
        iso.push_back (side);
    }
};

double signedArea (const std::vector<P2>& pts) noexcept
{
    double a = 0.0;
    for (size_t i = 0, n = pts.size(); i < n; ++i)
    {
        const P2& p = pts[i];
        const P2& q = pts[(i + 1) % n];
        a += p.x * q.y - q.x * p.y;
    }
    return 0.5 * a;
}

/** Drops degenerate triangles and unused points. */
void finish (FaceMesh& m)
{
    FaceMesh r;
    std::vector<int> remap (m.positions.size(), -1);
    for (const auto& t : m.triangles)
    {
        const Vec3 e1 = m.positions[(size_t) t[1]] - m.positions[(size_t) t[0]];
        const Vec3 e2 = m.positions[(size_t) t[2]] - m.positions[(size_t) t[0]];
        if (! (e1.cross (e2).norm() > 1e-12 * (e1.dot (e1) + e2.dot (e2))))
            continue;
        std::array<int, 3> nt {};
        for (int k = 0; k < 3; ++k)
        {
            int& id = remap[(size_t) t[(size_t) k]];
            if (id < 0)
            {
                id = (int) r.positions.size();
                r.positions.push_back (m.positions[(size_t) t[(size_t) k]]);
                r.normals.push_back (m.normals[(size_t) t[(size_t) k]]);
            }
            nt[(size_t) k] = id;
        }
        r.triangles.push_back (nt);
    }
    m = std::move (r);
}

/** Normals left undefined (zero, at a pole) take the mean of their triangles' normals. */
void fillNormals (FaceMesh& m)
{
    std::vector<Vec3> acc (m.positions.size());
    bool any = false;
    for (const Vec3& n : m.normals)
        any = any || n.norm() < 0.5;
    if (! any)
        return;
    for (const auto& t : m.triangles)
    {
        const Vec3 n = (m.positions[(size_t) t[1]] - m.positions[(size_t) t[0]]).cross (m.positions[(size_t) t[2]] - m.positions[(size_t) t[0]]);
        for (int k : t)
            acc[(size_t) k] += n;
    }
    for (size_t i = 0; i < m.normals.size(); ++i)
        if (m.normals[i].norm() < 0.5)
            m.normals[i] = acc[i].normalised();
}

bool flatFace (const Surface* plane, const std::vector<BoundaryLoop>& loops, bool sameSense, FaceMesh& out)
{
    out = {};
    const BoundaryLoop* first = nullptr;
    for (const auto& L : loops)
        if (L.points.size() >= 3)
        {
            first = &L;
            break;
        }
    if (first == nullptr)
        return false;
    const Vec3 o = first->points[0];
    Vec3 ex, ey, n;
    if (plane != nullptr)
    {
        Vec3 su, sv;
        plane->derivs (0.0, 0.0, su, sv);
        ex = su.normalised();
        ey = (sv - ex * sv.dot (ex)).normalised();
        n = ex.cross (ey);
        if (! sameSense)
            n = -n;
    }
    else
    {
        Vec3 sum;
        for (const auto& L : loops)
            for (size_t i = 0, m = L.points.size(); i < m && m >= 3; ++i)
                sum += (L.points[i] - o).cross (L.points[(i + 1) % m] - o);
        n = sum.normalised();
        if (n.norm() < 0.5)
            return false;
        ex = unitPerpendicular (n);
        ey = n.cross (ex);
    }
    std::vector<std::vector<P2>> loops2;
    for (const auto& L : loops)
    {
        if (L.points.size() < 3)
            continue;
        std::vector<P2> l;
        l.reserve (L.points.size());
        for (const Vec3& p : L.points)
        {
            const Vec3 d = p - o;
            l.push_back ({ d.dot (ex), d.dot (ey) });
            out.positions.push_back (p);
        }
        loops2.push_back (std::move (l));
    }
    const auto r = tri::triangulate (loops2, {});
    const bool flip = n.dot (ex.cross (ey)) < 0.0;
    for (auto t : r.triangles)
    {
        if (flip)
            std::swap (t[1], t[2]);
        out.triangles.push_back (t);
    }
    out.normals.assign (out.positions.size(), n);
    finish (out);
    return ! out.triangles.empty();
}

/** A boundary loop mapped into the surface's parameters: seams (an edge traversed twice) put a
    period apart, poles (a point where u or v is arbitrary) spread along their line, the way
    round chosen so the loop closes, the face on its left. */
bool unwrapLoop (const Surface& s, const BoundaryLoop& L, double scale, bool sameSense, WLoop& out)
{
    const int n = (int) L.points.size();
    const double P[2] = { s.periodU(), s.periodV() };
    std::vector<P2> raw ((size_t) n);
    std::vector<uint8_t> deg ((size_t) n, 0);   // bit 0: u arbitrary there, bit 1: v
    const bool poles = s.mayHavePoles();
    for (int i = 0; i < n; ++i)
    {
        raw[(size_t) i] = s.invert (L.points[(size_t) i], i > 0 ? &raw[(size_t) i - 1] : nullptr);
        if (poles)
            deg[(size_t) i] = (uint8_t) ((s.degenerateU (raw[(size_t) i].x, raw[(size_t) i].y, scale) ? 1 : 0)
                                         | (s.degenerateV (raw[(size_t) i].x, raw[(size_t) i].y, scale) ? 2 : 0));
    }
    auto useOf = [&] (int i) { return i < (int) L.uses.size() ? L.uses[(size_t) i] : -1; };
    auto edgeOf = [&] (int i) { return i < (int) L.edges.size() ? L.edges[(size_t) i] : -1; };
    int start = -1;
    for (int i = 0; i < n && start < 0; ++i)
        if (deg[(size_t) i] == 0 && useOf ((i + n - 1) % n) != useOf (i))
            start = i;
    for (int i = 0; i < n && start < 0; ++i)
        if (deg[(size_t) i] == 0)
            start = i;
    if (start < 0)
        return false;
    std::vector<int> idx ((size_t) n), sideUse ((size_t) n), sideEdge ((size_t) n);
    for (int k = 0; k < n; ++k)
    {
        idx[(size_t) k] = (start + k) % n;
        sideUse[(size_t) k] = useOf (idx[(size_t) k]);
        sideEdge[(size_t) k] = edgeOf (idx[(size_t) k]);
    }
    auto degAt = [&] (int k, int axis) { return (deg[(size_t) idx[(size_t) k]] & (1 << axis)) != 0; };
    auto rawAt = [&] (int k, int axis) { const P2& p = raw[(size_t) idx[(size_t) k]]; return axis == 0 ? p.x : p.y; };

    // seams: an edge traversed by two uses with all its points on one u (or v) line
    struct Seam { int edge, firstUse, secondUse, axis; };
    std::vector<Seam> seams;
    {
        std::vector<std::pair<int, std::vector<int>>> byEdge;
        for (int k = 0; k < n; ++k)
        {
            const int e = sideEdge[(size_t) k], u = sideUse[(size_t) k];
            if (e < 0 || u < 0)
                continue;
            auto it = std::find_if (byEdge.begin(), byEdge.end(), [e] (const auto& x) { return x.first == e; });
            if (it == byEdge.end())
                byEdge.push_back ({ e, { u } });
            else if (std::find (it->second.begin(), it->second.end(), u) == it->second.end())
                it->second.push_back (u);
        }
        for (const auto& [e, us] : byEdge)
        {
            if (us.size() != 2)
                continue;
            for (int axis = 0; axis < 2; ++axis)
            {
                if (! (P[axis] > 0.0))
                    continue;
                bool same = true, any = false;
                double ref = 0.0;
                for (int k = 0; k < n && same; ++k)
                {
                    if (sideEdge[(size_t) k] != e)
                        continue;
                    for (int pt : { k, (k + 1) % n })
                    {
                        if (degAt (pt, axis))
                            continue;
                        const double val = rawAt (pt, axis);
                        if (! any)
                        {
                            ref = val;
                            any = true;
                        }
                        else if (std::abs (wrapNear (val, ref, P[axis]) - ref) > 1e-6 * P[axis])
                            same = false;
                    }
                }
                if (same && any)
                {
                    seams.push_back ({ e, us[0], us[1], axis });
                    break;
                }
            }
        }
    }
    // pole crossings per axis: runs of points where that coordinate is arbitrary
    int crossings[2] = { 0, 0 };
    for (int axis = 0; axis < 2; ++axis)
        for (int k = 0; k < n; ++k)
            if (degAt (k, axis) && ! degAt ((k + n - 1) % n, axis))
                ++crossings[axis];

    // one axis unwrapped for a choice of seam shifts (-1, +1, 0) and pole crossings (0: the near
    // way, 1: the other way round)
    auto runAxis = [&] (int axis, const std::vector<int>& seamOpt, const std::vector<int>& crossOpt,
                        std::vector<double>& vals, int& wind) -> bool
    {
        const double Pa = P[axis];
        vals.assign ((size_t) n, kNaN);
        vals[0] = rawAt (0, axis);
        wind = 0;
        if (! (Pa > 0.0))
        {
            for (int k = 1; k < n; ++k)
                if (! degAt (k, axis))
                    vals[(size_t) k] = rawAt (k, axis);
            return true;
        }
        std::vector<double> firstVal (seams.size(), kNaN);
        double last = vals[0];
        bool crossed = false;
        int crossing = 0;
        for (int k = 0; k < n; ++k)
        {
            const int to = (k + 1) % n;
            int seam = -1;
            bool second = false;
            for (size_t j = 0; j < seams.size(); ++j)
                if (seams[j].axis == axis && seams[j].edge == sideEdge[(size_t) k])
                {
                    seam = (int) j;
                    second = sideUse[(size_t) k] == seams[j].secondUse;
                    break;
                }
            if (seam >= 0 && ! second && std::isnan (firstVal[(size_t) seam]) && ! degAt (k, axis) && ! std::isnan (vals[(size_t) k]))
                firstVal[(size_t) seam] = vals[(size_t) k];
            if (seam >= 0 && second && seamOpt[(size_t) seam] != 0 && ! std::isnan (firstVal[(size_t) seam]))
            {
                const double val = firstVal[(size_t) seam] + seamOpt[(size_t) seam] * Pa;
                if (! degAt (k, axis))
                {
                    if (! std::isnan (vals[(size_t) k]) && std::abs (vals[(size_t) k] - val) > 1e-6 * Pa)
                        return false;
                    vals[(size_t) k] = val;
                }
                last = val;
                if (degAt (to, axis))
                {
                    crossed = true;
                    continue;
                }
                if (to == 0)
                {
                    if (std::abs (vals[0] - val) > 1e-6 * Pa)
                        return false;
                }
                else
                    vals[(size_t) to] = val;
                crossed = false;
                continue;
            }
            if (degAt (to, axis))
            {
                crossed = true;
                continue;
            }
            double v = wrapNear (rawAt (to, axis), last, Pa);
            if (crossed)
            {
                if (crossing < (int) crossOpt.size() && crossOpt[(size_t) crossing] != 0)
                    v += v >= last ? -Pa : Pa;
                ++crossing;
                crossed = false;
            }
            if (to == 0)
                wind = (int) std::lround ((v - vals[0]) / Pa);
            else
                vals[(size_t) to] = v;
            last = v;
            if (seam >= 0 && ! second && std::isnan (firstVal[(size_t) seam]))
                firstVal[(size_t) seam] = v;
        }
        return true;
    };

    // the loop for given values: poles spread between their neighbours' values
    auto build = [&] (const std::vector<double>& U, const std::vector<double>& V, int wU, int wV, WLoop& w)
    {
        w = {};
        w.windU = wU;
        w.windV = wV;
        const int wind[2] = { wU, wV };
        for (int k = 0; k < n; ++k)
        {
            const int i = idx[(size_t) k];
            const uint8_t d = deg[(size_t) i];
            if (d == 0)
            {
                w.push ({ U[(size_t) k], V[(size_t) k] }, L.points[(size_t) i], 0);
                continue;
            }
            if (d == 3)
                continue;
            const int axis = d == 1 ? 0 : 1;
            const std::vector<double>& A = axis == 0 ? U : V;
            const double fixed = axis == 0 ? V[(size_t) k] : U[(size_t) k];
            if (std::isnan (fixed))
                continue;
            double prev = kNaN, next = kNaN;
            for (int j = 1; j < n; ++j)
            {
                const int kk = (k - j + n) % n;
                if (! degAt (kk, axis) && ! std::isnan (A[(size_t) kk]))
                {
                    prev = A[(size_t) kk] - (kk > k ? wind[axis] * P[axis] : 0.0);
                    break;
                }
            }
            for (int j = 1; j < n; ++j)
            {
                const int kk = (k + j) % n;
                if (! degAt (kk, axis) && ! std::isnan (A[(size_t) kk]))
                {
                    next = A[(size_t) kk] + (kk < k ? wind[axis] * P[axis] : 0.0);
                    break;
                }
            }
            if (std::isnan (prev) || std::isnan (next))
                continue;
            auto at = [&] (double a) { return axis == 0 ? P2 { a, fixed } : P2 { fixed, a }; };
            const uint8_t along = axis == 0 ? 1 : 2;
            if (std::abs (next - prev) <= 1e-12 * (1.0 + std::abs (prev)))
                w.push (at (prev), L.points[(size_t) i], 0);
            else
            {
                w.push (at (prev), L.points[(size_t) i], along);
                w.push (at (next), L.points[(size_t) i], 0);
            }
        }
    };

    // every choice tried: closed loops first, then the face on the left, then the largest
    std::vector<int> radix;
    for (size_t j = 0; j < seams.size(); ++j)
        radix.push_back (3);
    const int nSeams = (int) radix.size();
    for (int axis = 0; axis < 2; ++axis)
        for (int c = 0; c < crossings[axis]; ++c)
            radix.push_back (2);
    long total = 1;
    for (int& r : radix)
    {
        if (total * r > 729)
            r = 1;
        total *= r;
    }
    std::vector<int> digit (radix.size(), 0);
    bool found = false;
    std::tuple<int, int, double> bestKey { -1, -1, 0.0 };
    std::vector<double> U, V;
    for (long c = 0; c < total; ++c)
    {
        std::vector<int> seamOpt ((size_t) nSeams), crossU, crossV;
        static constexpr int kSeamOpts[3] = { 1, -1, 0 };
        for (int j = 0; j < nSeams; ++j)
            seamOpt[(size_t) j] = kSeamOpts[digit[(size_t) j]];
        size_t pos = (size_t) nSeams;
        for (int j = 0; j < crossings[0]; ++j)
            crossU.push_back (digit[pos++]);
        for (int j = 0; j < crossings[1]; ++j)
            crossV.push_back (digit[pos++]);
        // next combination
        for (size_t j = 0; j < digit.size(); ++j)
        {
            if (++digit[j] < radix[j])
                break;
            digit[j] = 0;
        }
        int wU = 0, wV = 0;
        if (! runAxis (0, seamOpt, crossU, U, wU) || ! runAxis (1, seamOpt, crossV, V, wV))
            continue;
        WLoop w;
        build (U, V, wU, wV, w);
        if (w.uv.size() < 2)
            continue;
        const bool closedLoop = wU == 0 && wV == 0;
        const double area = closedLoop ? signedArea (w.uv) : 0.0;
        const std::tuple<int, int, double> key { closedLoop ? 1 : 0, closedLoop && area != 0.0 && (area > 0.0) == sameSense ? 1 : 0, std::abs (area) };
        if (! found || key > bestKey)
        {
            bestKey = key;
            out = std::move (w);
            found = true;
        }
    }
    return found;
}

/** Points inserted on the sides marked as lines of the surface, at the grid's lines. */
void subdivideIso (const Surface& s, WLoop& w, const std::vector<double>& lu, const std::vector<double>& lv)
{
    WLoop r;
    r.windU = w.windU;
    r.windV = w.windV;
    const size_t n = w.uv.size();
    for (size_t i = 0; i < n; ++i)
    {
        r.push (w.uv[i], w.xyz[i], 0);
        if (w.iso[i] == 0)
            continue;
        const P2 a = w.uv[i], b = w.uv[(i + 1) % n];
        const bool alongU = w.iso[i] == 1;
        const std::vector<double>& lines = alongU ? lu : lv;
        const double x0 = alongU ? a.x : a.y, x1 = alongU ? b.x : b.y;
        const double lo = std::min (x0, x1), hi = std::max (x0, x1), eps = 1e-9 * (hi - lo);
        std::vector<double> cuts;
        for (double x : lines)
            if (x > lo + eps && x < hi - eps)
                cuts.push_back (x);
        if (x0 > x1)
            std::reverse (cuts.begin(), cuts.end());
        for (double x : cuts)
        {
            const double f = (x - x0) / (x1 - x0);
            const P2 p = alongU ? P2 { x, a.y + f * (b.y - a.y) } : P2 { a.x + f * (b.x - a.x), x };
            r.push (p, s.eval (p.x, p.y), 0);
        }
    }
    w = std::move (r);
}

/** Loops going once round a periodic direction (`axis`) cut open where no hole lies and closed:
    two of them into a band, a single one toward a pole (or the surface's bound). */
bool closeWrapping (const Surface& s, int axis, std::vector<WLoop>& wraps, std::vector<WLoop>& holes,
                    const std::vector<P2>& vertexPoles, bool sameSense, std::vector<WLoop>& polys)
{
    const double P = axis == 0 ? s.periodU() : s.periodV();
    auto A = [axis] (const P2& p) { return axis == 0 ? p.x : p.y; };
    auto B = [axis] (const P2& p) { return axis == 0 ? p.y : p.x; };
    auto mk = [axis] (double a, double b) { return axis == 0 ? P2 { a, b } : P2 { b, a }; };
    const uint8_t alongA = axis == 0 ? 1 : 2, alongB = axis == 0 ? 2 : 1;
    auto evalAB = [&] (double a, double b) { const P2 p = mk (a, b); return s.eval (p.x, p.y); };

    std::vector<std::pair<double, double>> spans;
    for (const auto& h : holes)
    {
        double lo = kHuge, hi = -kHuge;
        for (const P2& p : h.uv)
        {
            lo = std::min (lo, A (p));
            hi = std::max (hi, A (p));
        }
        spans.push_back ({ lo, hi });
    }
    auto covered = [&] (double c)
    {
        for (const auto& [lo, hi] : spans)
        {
            const double cc = wrapNear (c, 0.5 * (lo + hi), P);
            if (cc >= lo - 1e-9 * P && cc <= hi + 1e-9 * P)
                return true;
        }
        return false;
    };
    const double c0 = A (wraps[0].uv[0]);
    double cut = c0;
    for (int k = 0; k < 64; ++k)
        if (! covered (c0 + P * k / 64.0))
        {
            cut = c0 + P * k / 64.0;
            break;
        }

    struct Open
    {
        WLoop line;
        int w = 1;
        double meanB = 0.0;
    };
    std::vector<Open> opens;
    for (const WLoop& L : wraps)
    {
        const int w = axis == 0 ? L.windU : L.windV;
        const int n = (int) L.uv.size();
        if (n < 2 || w == 0)
            continue;
        auto at = [&] (int k) { P2 p = L.uv[(size_t) (k % n)]; if (k >= n) p = mk (A (p) + w * P, B (p)); return p; };
        const double a0 = A (L.uv[0]);
        const double shift = w > 0 ? P * std::floor ((cut - a0) / P) : P * std::ceil ((cut - a0) / P);
        Open o;
        o.w = w > 0 ? 1 : -1;
        for (int k = 0; k < n; ++k)
        {
            const double x0 = A (at (k)) + shift, x1 = A (at (k + 1)) + shift;
            if (! (w > 0 ? (x0 <= cut && cut < x1) : (x0 >= cut && cut > x1)))
                continue;
            const double t = x1 != x0 ? (cut - x0) / (x1 - x0) : 0.0;
            const double bc = B (at (k)) + t * (B (at (k + 1)) - B (at (k)));
            const Vec3 xc = t <= 0.0 ? L.xyz[(size_t) k] : evalAB (cut, bc);
            o.line.push (mk (cut, bc), xc, L.iso[(size_t) k]);
            for (int j = k + 1; j <= k + n; ++j)
            {
                const P2 p = at (j);
                o.line.push (mk (A (p) + shift, B (p)), L.xyz[(size_t) (j % n)], L.iso[(size_t) (j % n)]);
            }
            o.line.push (mk (cut + o.w * P, bc), xc, 0);
            break;
        }
        if (o.line.uv.empty())
            continue;
        double sum = 0.0;
        for (const P2& p : o.line.uv)
            sum += B (p);
        o.meanB = sum / (double) o.line.uv.size();
        opens.push_back (std::move (o));
    }
    if (opens.empty())
        return false;
    std::sort (opens.begin(), opens.end(), [] (const Open& a, const Open& b) { return a.meanB < b.meanB; });

    auto reversed = [&] (const WLoop& l)
    {
        WLoop r;
        const size_t n = l.uv.size();
        for (size_t i = 0; i < n; ++i)
        {
            const size_t j = n - 1 - i;
            r.push (l.uv[j], l.xyz[j], i + 1 < n ? l.iso[j - 1] : 0);
        }
        return r;
    };
    auto shifted = [&] (WLoop l, double d)
    {
        for (P2& p : l.uv)
            p = mk (A (p) + d, B (p));
        return l;
    };
    auto append = [] (WLoop& to, const WLoop& from, uint8_t lastSide)
    {
        for (size_t i = 0; i < from.uv.size(); ++i)
            to.push (from.uv[i], from.xyz[i], i + 1 < from.uv.size() ? from.iso[i] : lastSide);
    };

    size_t i = 0;
    for (; i + 1 < opens.size(); i += 2)
    {
        // the first from cut to cut + P, the second back from cut + P to cut
        const WLoop first = opens[i].w > 0 ? opens[i].line : shifted (reversed (opens[i].line), P);
        const WLoop second = opens[i + 1].w < 0 ? shifted (opens[i + 1].line, P) : reversed (opens[i + 1].line);
        WLoop poly;
        append (poly, first, alongB);
        append (poly, second, alongB);
        polys.push_back (std::move (poly));
    }
    if (i < opens.size())
    {
        const Open& o = opens[i];
        double target = kNaN;
        if (! vertexPoles.empty())
            target = B (vertexPoles[0]);
        else
        {
            // the face lies on the loop's left (sameSense) in (u, v)
            const int dir = (axis == 0 ? 1 : -1) * o.w * (sameSense ? 1 : -1);
            auto pole = [&] (int d) { return axis == 0 ? s.poleV (d) : s.poleU (d); };
            auto bound = [&] (int d)
            {
                const double lo = axis == 0 ? s.v0 : s.u0, hi = axis == 0 ? s.v1 : s.u1;
                return hi > lo ? (d > 0 ? hi : lo) : kNaN;
            };
            target = pole (dir);
            if (std::isnan (target))
                target = pole (-dir);
            if (std::isnan (target))
                target = bound (dir);
        }
        if (std::isnan (target))
            return false;
        const WLoop& l = o.line;
        const double aEnd = A (l.uv.back()), aStart = A (l.uv.front());
        WLoop poly;
        append (poly, l, alongB);
        poly.push (mk (aEnd, target), evalAB (aEnd, target), alongA);
        poly.push (mk (aStart, target), evalAB (aStart, target), alongB);
        polys.push_back (std::move (poly));
    }
    for (auto& h : holes)
    {
        double lo = kHuge;
        for (const P2& p : h.uv)
            lo = std::min (lo, A (p));
        const double sh = P * std::ceil ((cut - lo) / P - 1e-12);
        if (sh != 0.0)
            h = shifted (std::move (h), sh);
        polys.push_back (std::move (h));
    }
    return true;
}

/** Loops that close on their own: those after the largest moved by whole periods next to it. */
void fitRegular (const Surface& s, std::vector<WLoop>& loops)
{
    size_t outer = 0;
    double best = -1.0;
    for (size_t i = 0; i < loops.size(); ++i)
    {
        const double a = std::abs (signedArea (loops[i].uv));
        if (a > best)
        {
            best = a;
            outer = i;
        }
    }
    const double P[2] = { s.periodU(), s.periodV() };
    auto centre = [] (const WLoop& l, int axis)
    {
        double lo = kHuge, hi = -kHuge;
        for (const P2& p : l.uv)
        {
            lo = std::min (lo, axis == 0 ? p.x : p.y);
            hi = std::max (hi, axis == 0 ? p.x : p.y);
        }
        return 0.5 * (lo + hi);
    };
    for (int axis = 0; axis < 2; ++axis)
    {
        if (! (P[axis] > 0.0))
            continue;
        const double c = centre (loops[outer], axis);
        for (size_t i = 0; i < loops.size(); ++i)
        {
            if (i == outer)
                continue;
            const double ci = centre (loops[i], axis);
            const double d = wrapNear (ci, c, P[axis]) - ci;
            if (d != 0.0)
                for (P2& p : loops[i].uv)
                    (axis == 0 ? p.x : p.y) += d;
        }
    }
}

/** A face with no edge loop: the whole of a closed surface. */
bool fullDomain (const Surface& s, std::vector<WLoop>& polys)
{
    const double Pu = s.periodU(), Pv = s.periodV();
    double ua, ub, va, vb;
    if (Pu > 0.0) { ua = s.u1 > s.u0 ? s.u0 : 0.0; ub = ua + Pu; }
    else if (s.u1 > s.u0) { ua = s.u0; ub = s.u1; }
    else return false;
    if (Pv > 0.0) { va = s.v1 > s.v0 ? s.v0 : 0.0; vb = va + Pv; }
    else if (s.v1 > s.v0) { va = s.v0; vb = s.v1; }
    else return false;
    if (! (Pu > 0.0) && ! (Pv > 0.0))
        return false;
    WLoop w;
    w.push ({ ua, va }, s.eval (ua, va), 1);
    w.push ({ ub, va }, s.eval (ub, va), 2);
    w.push ({ ub, vb }, s.eval (ub, vb), 1);
    w.push ({ ua, vb }, s.eval (ua, vb), 2);
    polys.push_back (std::move (w));
    return true;
}

bool curvedFace (const Surface& s, const std::vector<BoundaryLoop>& loops, bool sameSense, double tol, FaceMesh& out)
{
    out = {};
    Vec3 lo { kHuge, kHuge, kHuge }, hi { -kHuge, -kHuge, -kHuge };
    bool anyPoint = false;
    for (const auto& L : loops)
        for (const Vec3& p : L.points)
        {
            lo = { std::min (lo.x, p.x), std::min (lo.y, p.y), std::min (lo.z, p.z) };
            hi = { std::max (hi.x, p.x), std::max (hi.y, p.y), std::max (hi.z, p.z) };
            anyPoint = true;
        }
    const double scale = std::max (anyPoint ? (hi - lo).norm() : 0.0, 10.0 * tol);

    std::vector<WLoop> regular, wrapU, wrapV;
    std::vector<P2> vertexPoles;
    for (const auto& L : loops)
    {
        if (L.points.size() == 1)
        {
            vertexPoles.push_back (s.invert (L.points[0], nullptr));
            continue;
        }
        if (L.points.size() < 3)
            continue;
        WLoop w;
        if (! unwrapLoop (s, L, scale, sameSense, w))
            continue;
        if (w.windU != 0 && w.windV == 0)
            wrapU.push_back (std::move (w));
        else if (w.windV != 0 && w.windU == 0)
            wrapV.push_back (std::move (w));
        else if (w.windU == 0 && w.windV == 0)
            regular.push_back (std::move (w));
    }
    std::vector<WLoop> polys;
    if (! wrapU.empty())
    {
        if (! closeWrapping (s, 0, wrapU, regular, vertexPoles, sameSense, polys))
            return false;
    }
    else if (! wrapV.empty())
    {
        if (! closeWrapping (s, 1, wrapV, regular, vertexPoles, sameSense, polys))
            return false;
    }
    else if (! regular.empty())
    {
        fitRegular (s, regular);
        polys = std::move (regular);
    }
    else if (! fullDomain (s, polys))
        return false;

    double ua = kHuge, ub = -kHuge, va = kHuge, vb = -kHuge;
    for (const auto& w : polys)
        for (const P2& p : w.uv)
        {
            ua = std::min (ua, p.x);
            ub = std::max (ub, p.x);
            va = std::min (va, p.y);
            vb = std::max (vb, p.y);
        }
    if (! (ub > ua) || ! (vb > va))
        return false;
    std::vector<double> lu, lv;
    s.linesU (ua, ub, va, vb, tol, lu);
    s.linesV (ua, ub, va, vb, tol, lv);
    for (auto& w : polys)
        subdivideIso (s, w, lu, lv);

    // parameters scaled to lengths, so Delaunay's triangles are well shaped on the surface
    double su = 0.0, sv = 0.0;
    int nsu = 0, nsv = 0;
    for (int i = 0; i <= 4; ++i)
        for (int j = 0; j <= 4; ++j)
        {
            Vec3 du, dv;
            s.derivs (ua + (ub - ua) * i / 4.0, va + (vb - va) * j / 4.0, du, dv);
            const double a = du.norm(), b = dv.norm();
            if (std::isfinite (a) && a > 0.0) { su += a; ++nsu; }
            if (std::isfinite (b) && b > 0.0) { sv += b; ++nsv; }
        }
    su = nsu > 0 ? su / nsu : 1.0;
    sv = nsv > 0 ? sv / nsv : 1.0;

    std::vector<std::vector<P2>> scaled;
    std::vector<Vec3> xyz;
    std::vector<P2> params;
    for (const auto& w : polys)
    {
        std::vector<P2> l;
        for (size_t i = 0; i < w.uv.size(); ++i)
        {
            l.push_back ({ w.uv[i].x * su, w.uv[i].y * sv });
            xyz.push_back (w.xyz[i]);
            params.push_back (w.uv[i]);
        }
        scaled.push_back (std::move (l));
    }

    // extra points on a grid of the surface's lines, a straight direction given a few
    std::vector<double> gu = lu, gv = lv;
    const double lenU = (ub - ua) * su, lenV = (vb - va) * sv;
    if (gu.empty() && ! gv.empty())
    {
        const double step = 4.0 * lenV / (double) (gv.size() + 1);
        uniformLines (ua, ub, (ub - ua) / std::clamp (std::ceil (lenU / step), 1.0, 24.0), gu);
    }
    if (gv.empty() && ! gu.empty())
    {
        const double step = 4.0 * lenU / (double) (gu.size() + 1);
        uniformLines (va, vb, (vb - va) / std::clamp (std::ceil (lenV / step), 1.0, 24.0), gv);
    }
    auto thin = [] (std::vector<double>& g)
    {
        std::vector<double> r;
        for (size_t i = 0; i < g.size(); i += 2)
            r.push_back (g[i]);
        g = std::move (r);
    };
    while (gu.size() * gv.size() > 40000)
        thin (gu.size() > gv.size() ? gu : gv);
    std::vector<P2> extra;
    if (! gu.empty() && ! gv.empty())
    {
        const tri::BoundaryIndex index (scaled);
        const double nearDist = 0.3 * std::min (lenU / (double) (gu.size() + 1), lenV / (double) (gv.size() + 1));
        for (double u : gu)
            for (double v : gv)
            {
                const P2 p { u * su, v * sv };
                if (index.inside (p) && ! index.nearSide (p, nearDist))
                {
                    extra.push_back (p);
                    params.push_back ({ u, v });
                    xyz.push_back (s.eval (u, v));
                }
            }
    }
    const auto r = tri::triangulate (scaled, extra);
    out.positions = std::move (xyz);
    out.normals.resize (out.positions.size());
    for (size_t i = 0; i < params.size(); ++i)
    {
        const Vec3 nrm = s.normal (params[i].x, params[i].y);
        out.normals[i] = sameSense ? nrm : -nrm;
    }
    for (auto t : r.triangles)
    {
        if (! sameSense)
            std::swap (t[1], t[2]);
        out.triangles.push_back (t);
    }
    finish (out);
    fillNormals (out);
    return ! out.triangles.empty();
}
} // namespace

bool tessellateFace (const Surface* surface, const std::vector<BoundaryLoop>& loops, bool sameSense, double tol, FaceMesh& out)
{
    if (surface == nullptr || surface->isPlane())
        return flatFace (surface, loops, sameSense, out);
    if (curvedFace (*surface, loops, sameSense, tol, out))
        return true;
    return flatFace (nullptr, loops, true, out);
}
} // namespace sc::step
