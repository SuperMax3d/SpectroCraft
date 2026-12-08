// SpectroCraft - constrained Delaunay triangulation of a 2D region; see include/Triangulate2D.h
#include "Triangulate2D.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <utility>

namespace sc::tri
{
namespace
{
struct Tri
{
    int v[3] { -1, -1, -1 };
    int n[3] { -1, -1, -1 };   // n[i]: the neighbour across edge i (opposite v[i])
    bool c[3] { false, false, false };   // c[i]: edge i is a polygon side
    bool alive = true;
};

inline int nx (int i) noexcept { return i == 2 ? 0 : i + 1; }
inline int pv (int i) noexcept { return i == 0 ? 2 : i - 1; }

inline double orient (const P2& a, const P2& b, const P2& c) noexcept
{
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

/** The sign of orient, 0 when it is within rounding of zero. */
inline int orientSign (const P2& a, const P2& b, const P2& c) noexcept
{
    const double l = (b.x - a.x) * (c.y - a.y), r = (b.y - a.y) * (c.x - a.x);
    const double d = l - r, err = 1.0e-12 * (std::abs (l) + std::abs (r));
    return d > err ? 1 : (d < -err ? -1 : 0);
}

/** > 0 when d is clearly inside the circle through the counter-clockwise a, b, c. */
inline bool inCircle (const P2& a, const P2& b, const P2& c, const P2& d) noexcept
{
    const double adx = a.x - d.x, ady = a.y - d.y, bdx = b.x - d.x, bdy = b.y - d.y, cdx = c.x - d.x, cdy = c.y - d.y;
    const double al = adx * adx + ady * ady, bl = bdx * bdx + bdy * bdy, cl = cdx * cdx + cdy * cdy;
    const double t1 = bdx * cdy, t2 = cdx * bdy, t3 = cdx * ady, t4 = adx * cdy, t5 = adx * bdy, t6 = bdx * ady;
    const double det = al * (t1 - t2) + bl * (t3 - t4) + cl * (t5 - t6);
    const double perm = al * (std::abs (t1) + std::abs (t2)) + bl * (std::abs (t3) + std::abs (t4)) + cl * (std::abs (t5) + std::abs (t6));
    return det > 1.0e-11 * perm;
}

/** Distance from p to the segment ab. */
double segmentDistance (const P2& p, const P2& a, const P2& b) noexcept
{
    const double dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
    double u = len2 > 0.0 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / len2 : 0.0;
    u = std::clamp (u, 0.0, 1.0);
    const double ex = a.x + u * dx - p.x, ey = a.y + u * dy - p.y;
    return std::sqrt (ex * ex + ey * ey);
}

class Cdt
{
public:
    std::vector<P2> p;          // the input points, then the 4 corners of a box around them
    std::vector<Tri> t;
    std::vector<int> vt;        // a live triangle holding each vertex (-1: not inserted)
    std::vector<int> canon;     // each input point's vertex (itself, or an earlier equal point)
    int nInput = 0, last = 0;
    double epsDist = 0.0;

    explicit Cdt (std::vector<P2> pts) : p (std::move (pts))
    {
        nInput = (int) p.size();
        double x0 = std::numeric_limits<double>::max(), y0 = x0, x1 = -x0, y1 = -x0;
        for (const auto& q : p)
        {
            x0 = std::min (x0, q.x); y0 = std::min (y0, q.y);
            x1 = std::max (x1, q.x); y1 = std::max (y1, q.y);
        }
        if (p.empty()) { x0 = y0 = 0.0; x1 = y1 = 1.0; }
        const double size = std::max ({ x1 - x0, y1 - y0, 1.0e-12 });
        epsDist = size * 1.0e-10;
        const double m = 4.0 * size;
        p.push_back ({ x0 - m, y0 - m });
        p.push_back ({ x1 + m, y0 - m });
        p.push_back ({ x1 + m, y1 + m });
        p.push_back ({ x0 - m, y1 + m });
        const int c0 = nInput, c1 = nInput + 1, c2 = nInput + 2, c3 = nInput + 3;
        t.resize (2);
        t[0].v[0] = c0; t[0].v[1] = c1; t[0].v[2] = c2;
        t[1].v[0] = c0; t[1].v[1] = c2; t[1].v[2] = c3;
        t[0].n[1] = 1;   // across (c2, c0)
        t[1].n[2] = 0;   // across (c0, c2)
        vt.assign (p.size(), -1);
        vt[(size_t) c0] = 0; vt[(size_t) c1] = 0; vt[(size_t) c2] = 0; vt[(size_t) c3] = 1;
        canon.assign ((size_t) nInput, -1);
    }

    bool isCorner (int v) const noexcept { return v >= nInput; }

    void replaceNeighbour (int tri, int from, int to) noexcept
    {
        if (tri < 0) return;
        for (int& k : t[(size_t) tri].n)
            if (k == from) { k = to; return; }
    }

    int indexIn (int tri, int v) const noexcept
    {
        for (int i = 0; i < 3; ++i)
            if (t[(size_t) tri].v[i] == v) return i;
        return -1;
    }

    /** Flips edge k of triangle ti (opposite t[ti].v[k]): afterwards ti = (P, A, Q) and its
        neighbour = (P, Q, B), P (the old t[ti].v[k]) first in both. */
    void flip (int ti, int k)
    {
        Tri& T = t[(size_t) ti];
        const int ui = T.n[k];
        Tri& U = t[(size_t) ui];
        int j = 0;
        while (j < 3 && U.n[j] != ti) ++j;
        const int P = T.v[k], A = T.v[nx (k)], B = T.v[pv (k)], Q = U.v[j];
        const int tb = T.n[nx (k)], ta = T.n[pv (k)], ua = U.n[nx (j)], ub = U.n[pv (j)];
        const bool cb = T.c[nx (k)], ca = T.c[pv (k)], cua = U.c[nx (j)], cub = U.c[pv (j)];
        T.v[0] = P; T.v[1] = A; T.v[2] = Q;
        T.n[0] = ua; T.n[1] = ui; T.n[2] = ta;
        T.c[0] = cua; T.c[1] = false; T.c[2] = ca;
        U.v[0] = P; U.v[1] = Q; U.v[2] = B;
        U.n[0] = ub; U.n[1] = tb; U.n[2] = ti;
        U.c[0] = cub; U.c[1] = cb; U.c[2] = false;
        replaceNeighbour (ua, ui, ti);
        replaceNeighbour (tb, ti, ui);
        vt[(size_t) P] = ti; vt[(size_t) A] = ti; vt[(size_t) Q] = ti; vt[(size_t) B] = ui;
    }

    /** Restores the Delaunay property around a new point: (triangle, the point's index in it). */
    void legalize (std::vector<std::pair<int, int>>& stack)
    {
        int guard = 0;
        while (! stack.empty() && guard++ < 4000000)
        {
            const auto [ti, k] = stack.back();
            stack.pop_back();
            const Tri& T = t[(size_t) ti];
            const int ui = T.n[k];
            if (ui < 0 || T.c[k]) continue;
            const Tri& U = t[(size_t) ui];
            int j = 0;
            while (j < 3 && U.n[j] != ti) ++j;
            if (j == 3) continue;
            const int Q = U.v[j];
            const P2 &a = p[(size_t) T.v[0]], &b = p[(size_t) T.v[1]], &c = p[(size_t) T.v[2]];
            if (! inCircle (a, b, c, p[(size_t) Q])) continue;
            // a convex quad only (rounding near degenerate quads)
            const int P = T.v[k], A = T.v[nx (k)], B = T.v[pv (k)];
            if (orient (p[(size_t) P], p[(size_t) A], p[(size_t) Q]) <= 0.0 || orient (p[(size_t) P], p[(size_t) Q], p[(size_t) B]) <= 0.0)
                continue;
            flip (ti, k);
            stack.push_back ({ ti, 0 });
            stack.push_back ({ ui, 0 });
        }
    }

    /** The triangle holding q (walking from the last one), or -1. */
    int locate (const P2& q)
    {
        int cur = last;
        if (cur < 0 || cur >= (int) t.size() || ! t[(size_t) cur].alive) cur = 0;
        int rot = 0;
        const int maxSteps = (int) t.size() + 16;
        for (int step = 0; step < maxSteps; ++step)
        {
            const Tri& T = t[(size_t) cur];
            int next = -1;
            for (int k = 0; k < 3; ++k)
            {
                const int i = (k + rot) % 3;
                if (orient (p[(size_t) T.v[nx (i)]], p[(size_t) T.v[pv (i)]], q) < 0.0) { next = i; break; }
            }
            rot = rot == 2 ? 0 : rot + 1;
            if (next < 0) return cur;
            if (T.n[next] < 0) return -1;
            cur = T.n[next];
        }
        return -1;
    }

    /** The triangle holding q by looking at all of them (the walk got lost). */
    int scan (const P2& q) const
    {
        int best = -1;
        double bestScore = -std::numeric_limits<double>::max();
        for (size_t i = 0; i < t.size(); ++i)
        {
            const Tri& T = t[i];
            if (! T.alive) continue;
            double worst = std::numeric_limits<double>::max();
            for (int k = 0; k < 3; ++k)
            {
                const P2 &a = p[(size_t) T.v[nx (k)]], &b = p[(size_t) T.v[pv (k)]];
                const double len = std::hypot (b.x - a.x, b.y - a.y);
                worst = std::min (worst, len > 0.0 ? orient (a, b, q) / len : 0.0);
            }
            if (worst > bestScore) { bestScore = worst; best = (int) i; }
        }
        return best;
    }

    /** Inserts input point vi. */
    void insert (int vi)
    {
        const P2 q = p[(size_t) vi];
        int ti = locate (q);
        if (ti < 0) ti = scan (q);
        if (ti < 0) return;
        Tri& T = t[(size_t) ti];
        // the same as a vertex: merged into it
        for (int k = 0; k < 3; ++k)
        {
            const P2& w = p[(size_t) T.v[k]];
            if (std::abs (w.x - q.x) <= epsDist && std::abs (w.y - q.y) <= epsDist)
            {
                if (! isCorner (T.v[k])) canon[(size_t) vi] = canon[(size_t) T.v[k]];
                return;
            }
        }
        canon[(size_t) vi] = vi;
        // on an edge?
        int onEdge = -1;
        double nearest = std::numeric_limits<double>::max();
        for (int k = 0; k < 3; ++k)
        {
            const P2 &a = p[(size_t) T.v[nx (k)]], &b = p[(size_t) T.v[pv (k)]];
            const double len = std::hypot (b.x - a.x, b.y - a.y);
            const double d = len > 0.0 ? std::abs (orient (a, b, q)) / len : 0.0;
            if (d < nearest) { nearest = d; onEdge = k; }
        }
        std::vector<std::pair<int, int>> stack;
        if (nearest <= epsDist * 10.0 && T.n[onEdge] >= 0)
            splitEdge (ti, onEdge, vi, stack);
        else
            splitTriangle (ti, vi, stack);
        last = ti;
        legalize (stack);
    }

    void splitTriangle (int ti, int m, std::vector<std::pair<int, int>>& stack)
    {
        const Tri old = t[(size_t) ti];
        const int a = old.v[0], b = old.v[1], c = old.v[2];
        const int t1 = (int) t.size(), t2 = t1 + 1;
        t.emplace_back();
        t.emplace_back();
        Tri& T0 = t[(size_t) ti];
        Tri& T1 = t[(size_t) t1];
        Tri& T2 = t[(size_t) t2];
        T0.v[0] = m; T0.v[1] = b; T0.v[2] = c;
        T0.n[0] = old.n[0]; T0.n[1] = t1; T0.n[2] = t2;
        T0.c[0] = old.c[0]; T0.c[1] = T0.c[2] = false;
        T1.v[0] = m; T1.v[1] = c; T1.v[2] = a;
        T1.n[0] = old.n[1]; T1.n[1] = t2; T1.n[2] = ti;
        T1.c[0] = old.c[1];
        T2.v[0] = m; T2.v[1] = a; T2.v[2] = b;
        T2.n[0] = old.n[2]; T2.n[1] = ti; T2.n[2] = t1;
        T2.c[0] = old.c[2];
        replaceNeighbour (old.n[1], ti, t1);
        replaceNeighbour (old.n[2], ti, t2);
        vt[(size_t) m] = ti; vt[(size_t) b] = ti; vt[(size_t) c] = t1; vt[(size_t) a] = t2;
        stack.push_back ({ ti, 0 });
        stack.push_back ({ t1, 0 });
        stack.push_back ({ t2, 0 });
    }

    void splitEdge (int ti, int i, int m, std::vector<std::pair<int, int>>& stack)
    {
        const int ui = t[(size_t) ti].n[i];
        const Tri oldT = t[(size_t) ti], oldU = t[(size_t) ui];
        int j = 0;
        while (j < 3 && oldU.n[j] != ti) ++j;
        const int x = oldT.v[i], a = oldT.v[nx (i)], b = oldT.v[pv (i)], q = oldU.v[j];
        const int tnBX = oldT.n[nx (i)], tnXA = oldT.n[pv (i)], unAQ = oldU.n[nx (j)], unQB = oldU.n[pv (j)];
        const bool cBX = oldT.c[nx (i)], cXA = oldT.c[pv (i)], cAQ = oldU.c[nx (j)], cQB = oldU.c[pv (j)], side = oldT.c[i];
        const int t2 = (int) t.size(), u2 = t2 + 1;
        t.emplace_back();
        t.emplace_back();
        Tri& T1 = t[(size_t) ti];
        Tri& T2 = t[(size_t) t2];
        Tri& U1 = t[(size_t) ui];
        Tri& U2 = t[(size_t) u2];
        T1 = Tri(); T1.v[0] = x; T1.v[1] = a; T1.v[2] = m;
        T1.n[0] = u2; T1.n[1] = t2; T1.n[2] = tnXA; T1.c[0] = side; T1.c[2] = cXA;
        T2.v[0] = x; T2.v[1] = m; T2.v[2] = b;
        T2.n[0] = ui; T2.n[1] = tnBX; T2.n[2] = ti; T2.c[0] = side; T2.c[1] = cBX;
        U1 = Tri(); U1.v[0] = q; U1.v[1] = b; U1.v[2] = m;
        U1.n[0] = t2; U1.n[1] = u2; U1.n[2] = unQB; U1.c[0] = side; U1.c[2] = cQB;
        U2.v[0] = q; U2.v[1] = m; U2.v[2] = a;
        U2.n[0] = ti; U2.n[1] = unAQ; U2.n[2] = ui; U2.c[0] = side; U2.c[1] = cAQ;
        replaceNeighbour (tnBX, ti, t2);
        replaceNeighbour (unAQ, ui, u2);
        vt[(size_t) x] = ti; vt[(size_t) a] = ti; vt[(size_t) m] = ti; vt[(size_t) b] = t2; vt[(size_t) q] = ui;
        stack.push_back ({ ti, 2 });
        stack.push_back ({ t2, 1 });
        stack.push_back ({ ui, 2 });
        stack.push_back ({ u2, 1 });
    }

    /** The triangles around vertex a, in turn. */
    template <typename Fn>
    bool forAround (int a, Fn&& fn) const
    {
        const int start = vt[(size_t) a];
        if (start < 0) return false;
        int cur = start;
        bool open = false;
        for (int guard = 0; guard < 1000000; ++guard)
        {
            const int k = indexIn (cur, a);
            if (k < 0) return false;
            if (fn (cur, k)) return true;
            const int next = t[(size_t) cur].n[nx (k)];   // across (v[k+2], a)
            if (next < 0) { open = true; break; }
            if (next == start) return false;
            cur = next;
        }
        if (! open) return false;
        // an open fan (a corner of the box): the other way round from the start
        cur = start;
        for (int guard = 0; guard < 1000000; ++guard)
        {
            const int k = indexIn (cur, a);
            if (k < 0) return false;
            const int prev = t[(size_t) cur].n[pv (k)];   // across (a, v[k+1])
            if (prev < 0 || prev == start) return false;
            cur = prev;
            if (fn (cur, indexIn (cur, a))) return true;
        }
        return false;
    }

    /** The edge (a, b): a triangle holding it and the edge's index there. */
    bool findEdge (int a, int b, int& tri, int& edge) const
    {
        return forAround (a, [&] (int ti, int k)
        {
            const Tri& T = t[(size_t) ti];
            if (T.v[nx (k)] == b) { tri = ti; edge = pv (k); return true; }
            if (T.v[pv (k)] == b) { tri = ti; edge = nx (k); return true; }
            return false;
        });
    }

    void markSide (int tri, int edge)
    {
        Tri& T = t[(size_t) tri];
        T.c[edge] = true;
        if (const int u = T.n[edge]; u >= 0)
        {
            Tri& U = t[(size_t) u];
            for (int j = 0; j < 3; ++j)
                if (U.n[j] == tri) U.c[j] = true;
        }
    }

    /** Forces the side (a, b) into the triangulation. False when it cannot (it crosses another side). */
    bool insertSide (int a, int b, int depth = 0)
    {
        if (a == b || a < 0 || b < 0 || depth > 64) return false;
        int tri = -1, edge = -1;
        if (findEdge (a, b, tri, edge)) { markSide (tri, edge); return true; }
        const P2 pa = p[(size_t) a], pb = p[(size_t) b];

        // the first triangle around a that the side enters, or a vertex lying on the side
        int first = -1, onSide = -1;
        forAround (a, [&] (int ti, int k)
        {
            const Tri& T = t[(size_t) ti];
            const int v1 = T.v[nx (k)], v2 = T.v[pv (k)];
            const P2 &p1 = p[(size_t) v1], &p2 = p[(size_t) v2];
            const int s1 = orientSign (pa, pb, p1), s2 = orientSign (pa, pb, p2);
            const auto ahead = [&] (const P2& w) { return (w.x - pa.x) * (pb.x - pa.x) + (w.y - pa.y) * (pb.y - pa.y) > 0.0; };
            if (s1 == 0 && ahead (p1) && ! isCorner (v1)) { onSide = v1; return true; }
            if (s2 == 0 && ahead (p2) && ! isCorner (v2)) { onSide = v2; return true; }
            if (s1 < 0 && s2 > 0) { first = ti; return true; }   // v1 right of a->b, v2 left
            return false;
        });
        if (onSide >= 0)
            return insertSide (a, onSide, depth + 1) && insertSide (onSide, b, depth + 1);
        if (first < 0) return false;

        // the edges the side crosses, walking from a to b
        std::deque<std::pair<int, int>> crossing;
        {
            const Tri& T = t[(size_t) first];
            const int k = indexIn (first, a);
            int right = T.v[nx (k)], left = T.v[pv (k)];
            int cur = first, curEdge = k;
            for (int guard = 0; guard < 1000000; ++guard)
            {
                const Tri& C = t[(size_t) cur];
                if (C.c[curEdge]) return false;   // another side is in the way
                crossing.push_back ({ right, left });
                const int nb = C.n[curEdge];
                if (nb < 0) return false;
                const Tri& N = t[(size_t) nb];
                int j = 0;
                while (j < 3 && N.n[j] != cur) ++j;
                if (j == 3) return false;
                const int w = N.v[j];
                if (w == b) break;
                const int s = orientSign (pa, pb, p[(size_t) w]);
                if (s == 0)
                {
                    if (isCorner (w)) return false;
                    return insertSide (a, w, depth + 1) && insertSide (w, b, depth + 1);
                }
                // the side leaves N between `right` and w (w on its left) or between w and `left`:
                // through the edge opposite the vertex that is left behind
                const int oldLeft = left, oldRight = right;
                cur = nb;
                if (s > 0) { left = w; curEdge = indexIn (nb, oldLeft); }
                else { right = w; curEdge = indexIn (nb, oldRight); }
                if (curEdge < 0) return false;
            }
        }

        // Sloan: flip the crossing edges away
        std::vector<std::pair<int, int>> made;
        const size_t limit = crossing.size() * 64 + 1024;
        for (size_t it = 0; ! crossing.empty(); ++it)
        {
            if (it > limit) return false;
            const auto [x, y] = crossing.front();
            crossing.pop_front();
            int ti = -1, e = -1;
            if (! findEdge (x, y, ti, e)) continue;   // gone already
            const Tri& T = t[(size_t) ti];
            const int ui = T.n[e];
            if (ui < 0) return false;
            const Tri& U = t[(size_t) ui];
            int j = 0;
            while (j < 3 && U.n[j] != ti) ++j;
            const int P = T.v[e], Q = U.v[j];
            const P2 &pp = p[(size_t) P], &pq = p[(size_t) Q], &px = p[(size_t) x], &py = p[(size_t) y];
            const bool convex = orientSign (pp, pq, px) * orientSign (pp, pq, py) < 0;
            if (! convex) { crossing.push_back ({ x, y }); continue; }
            flip (ti, e);
            // the new edge (P, Q): still across the side?
            const int sp = orientSign (pa, pb, pp), sq = orientSign (pa, pb, pq);
            const bool across = P != a && P != b && Q != a && Q != b && sp * sq < 0
                                && orientSign (pp, pq, pa) * orientSign (pp, pq, pb) < 0;
            if (across) crossing.push_back ({ P, Q });
            else made.push_back ({ P, Q });
        }
        if (! findEdge (a, b, tri, edge)) return false;
        markSide (tri, edge);

        // the new edges: Delaunay again where the side allows
        for (int pass = 0; pass < 64; ++pass)
        {
            bool changed = false;
            for (auto& [x, y] : made)
            {
                int ti = -1, e = -1;
                if (! findEdge (x, y, ti, e)) continue;
                const Tri& T = t[(size_t) ti];
                if (T.c[e] || T.n[e] < 0) continue;
                const Tri& U = t[(size_t) T.n[e]];
                int j = 0;
                while (j < 3 && U.n[j] != ti) ++j;
                const int Q = U.v[j], P = T.v[e], A = T.v[nx (e)], B = T.v[pv (e)];
                if (! inCircle (p[(size_t) T.v[0]], p[(size_t) T.v[1]], p[(size_t) T.v[2]], p[(size_t) Q])) continue;
                if (orient (p[(size_t) P], p[(size_t) A], p[(size_t) Q]) <= 0.0 || orient (p[(size_t) P], p[(size_t) Q], p[(size_t) B]) <= 0.0)
                    continue;
                flip (ti, e);
                x = P;
                y = Q;
                changed = true;
            }
            if (! changed) break;
        }
        return true;
    }
};
} // namespace

double signedArea2 (const std::vector<P2>& loop) noexcept
{
    double a = 0.0;
    for (size_t i = 0, n = loop.size(); i < n; ++i)
    {
        const P2 &p = loop[i], &q = loop[(i + 1) % n];
        a += p.x * q.y - q.x * p.y;
    }
    return a;
}

Result triangulate (const std::vector<std::vector<P2>>& loops, const std::vector<P2>& extra)
{
    Result r;
    std::vector<P2> pts;
    std::vector<std::pair<int, int>> sides;
    for (const auto& loop : loops)
    {
        const int base = (int) pts.size();
        pts.insert (pts.end(), loop.begin(), loop.end());
        const int n = (int) loop.size();
        if (n >= 2)
            for (int i = 0; i < n; ++i) sides.push_back ({ base + i, base + (i + 1) % n });
    }
    const int nLoopPts = (int) pts.size();
    pts.insert (pts.end(), extra.begin(), extra.end());
    if (nLoopPts < 3) return r;

    Cdt cdt (pts);
    for (int i = 0; i < cdt.nInput; ++i) cdt.insert (i);
    for (const auto& [a, b] : sides)
    {
        const int ca = cdt.canon[(size_t) a], cb = cdt.canon[(size_t) b];
        if (ca < 0 || cb < 0 || ca == cb) continue;
        if (! cdt.insertSide (ca, cb)) ++r.missedSides;
    }

    const BoundaryIndex inside (loops);
    for (const auto& T : cdt.t)
    {
        if (! T.alive || cdt.isCorner (T.v[0]) || cdt.isCorner (T.v[1]) || cdt.isCorner (T.v[2])) continue;
        const P2 &a = cdt.p[(size_t) T.v[0]], &b = cdt.p[(size_t) T.v[1]], &c = cdt.p[(size_t) T.v[2]];
        if (orient (a, b, c) <= 0.0) continue;
        const P2 centre { (a.x + b.x + c.x) / 3.0, (a.y + b.y + c.y) / 3.0 };
        if (inside.inside (centre)) r.triangles.push_back ({ T.v[0], T.v[1], T.v[2] });
    }
    return r;
}

//==============================================================================
BoundaryIndex::BoundaryIndex (const std::vector<std::vector<P2>>& loops)
{
    x0_ = y0_ = std::numeric_limits<double>::max();
    x1_ = y1_ = -std::numeric_limits<double>::max();
    for (const auto& loop : loops)
        for (size_t i = 0, n = loop.size(); i < n && n >= 2; ++i)
        {
            const Seg s { loop[i], loop[(i + 1) % n] };
            segs_.push_back (s);
            x0_ = std::min ({ x0_, s.a.x, s.b.x }); x1_ = std::max ({ x1_, s.a.x, s.b.x });
            y0_ = std::min ({ y0_, s.a.y, s.b.y }); y1_ = std::max ({ y1_, s.a.y, s.b.y });
        }
    if (segs_.empty()) { x0_ = y0_ = 0.0; x1_ = y1_ = 1.0; }
    const int side = std::clamp ((int) std::sqrt ((double) segs_.size()), 1, 256);
    nx_ = ny_ = side;
    cellW_ = std::max (1.0e-300, (x1_ - x0_) / nx_);
    cellH_ = std::max (1.0e-300, (y1_ - y0_) / ny_);
    rows_.assign ((size_t) ny_, {});
    cells_.assign ((size_t) (nx_ * ny_), {});
    const auto col = [this] (double x) { return std::clamp ((int) std::floor ((x - x0_) / cellW_), 0, nx_ - 1); };
    const auto row = [this] (double y) { return std::clamp ((int) std::floor ((y - y0_) / cellH_), 0, ny_ - 1); };
    for (int i = 0; i < (int) segs_.size(); ++i)
    {
        const auto& s = segs_[(size_t) i];
        const int r0 = row (std::min (s.a.y, s.b.y)), r1 = row (std::max (s.a.y, s.b.y));
        const int c0 = col (std::min (s.a.x, s.b.x)), c1 = col (std::max (s.a.x, s.b.x));
        for (int r = r0; r <= r1; ++r)
        {
            rows_[(size_t) r].push_back (i);
            for (int c = c0; c <= c1; ++c) cells_[(size_t) (r * nx_ + c)].push_back (i);
        }
    }
}

bool BoundaryIndex::inside (P2 p) const
{
    if (p.x < x0_ || p.x > x1_ || p.y < y0_ || p.y > y1_) return false;
    const int r = std::clamp ((int) std::floor ((p.y - y0_) / cellH_), 0, ny_ - 1);
    bool in = false;
    for (const int i : rows_[(size_t) r])
    {
        const auto& s = segs_[(size_t) i];
        if ((s.a.y > p.y) != (s.b.y > p.y))
        {
            const double x = s.a.x + (p.y - s.a.y) * (s.b.x - s.a.x) / (s.b.y - s.a.y);
            if (p.x < x) in = ! in;
        }
    }
    return in;
}

bool BoundaryIndex::nearSide (P2 p, double d) const
{
    const int c0 = std::clamp ((int) std::floor ((p.x - d - x0_) / cellW_), 0, nx_ - 1);
    const int c1 = std::clamp ((int) std::floor ((p.x + d - x0_) / cellW_), 0, nx_ - 1);
    const int r0 = std::clamp ((int) std::floor ((p.y - d - y0_) / cellH_), 0, ny_ - 1);
    const int r1 = std::clamp ((int) std::floor ((p.y + d - y0_) / cellH_), 0, ny_ - 1);
    if (p.x + d < x0_ || p.x - d > x1_ || p.y + d < y0_ || p.y - d > y1_) return false;
    for (int r = r0; r <= r1; ++r)
        for (int c = c0; c <= c1; ++c)
            for (const int i : cells_[(size_t) (r * nx_ + c)])
                if (segmentDistance (p, segs_[(size_t) i].a, segs_[(size_t) i].b) <= d) return true;
    return false;
}
} // namespace sc::tri
