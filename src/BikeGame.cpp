// SpectroCraft - the hidden bike game: the physics, the terrain and the
// drawing (see include/BikeGame.h; issue #190 for the physics).
#include "BikeGame.h"
#include <algorithm>
#include <cmath>
#include <tuple>

namespace sc::bike
{
namespace
{
    constexpr double kPi = juce::MathConstants<double>::pi;
    constexpr double kMass = 1.0;
    // A chassis about as heavy at its ends as in its middle.
    constexpr double kInertia = kMass * (kHalfBase * kHalfBase + kAxleDrop * kAxleDrop) * 0.45;
    constexpr double kAngularDamping = 0.3;   // 1 / s
    constexpr double kStopSpeed = 2.0;        // px / s: slower than this counts as stopped

    struct V2
    {
        double x = 0, y = 0;
        V2 operator+ (V2 o) const { return { x + o.x, y + o.y }; }
        V2 operator- (V2 o) const { return { x - o.x, y - o.y }; }
        V2 operator* (double k) const { return { x * k, y * k }; }
    };
    double dot (V2 a, V2 b) { return a.x * b.x + a.y * b.y; }
    double cross (V2 a, V2 b) { return a.x * b.y - a.y * b.x; }
    double sgn (double v) { return v > 0.0 ? 1.0 : (v < 0.0 ? -1.0 : 0.0); }

    /** The ground in world coordinates: x = px from the file's start, y up. */
    struct Ground
    {
        const Env& env;
        double height (double x) const { return -env.groundYAt (x / env.pxPerSec); }
        double slope (double x) const   // dy/dx, y up
        {
            return (height (x + 0.75) - height (x - 0.75)) / 1.5;
        }
        V2 normal (double x) const
        {
            const double d = slope (x);
            const double l = std::sqrt (1.0 + d * d);
            return { -d / l, 1.0 / l };
        }
        /** The angle of the chord between the wheels' places. */
        double chordAngle (double x) const
        {
            return std::atan2 (height (x + kHalfBase) - height (x - kHalfBase), 2.0 * kHalfBase);
        }
    };

    struct Contact
    {
        bool touching = false;
        double pen = 0.0;     // how far the circle reaches into the ground
        V2 n { 0.0, 1.0 };    // from the ground towards the wheel's centre
        V2 p;                 // the ground point touched
    };

    /** The wheel circle (centre w, radius r) against the ground: the closest
        ground point within reach, so a slope or the face of a steep rise
        pushes the wheel back along its own normal. */
    Contact wheelContact (const Ground& gr, V2 w, double r)
    {
        Contact c;
        const double below = gr.height (w.x);
        if (below >= w.y)
        {
            // The centre itself is in the ground (a hard landing, a steep
            // face): out along the ground's normal there.
            c.touching = true;
            c.n = gr.normal (w.x);
            c.pen = r + (below - w.y) * c.n.y;
            c.p = { w.x, below };
            return c;
        }
        // Samples every 0.5 px either side, the same both ways (a bike going
        // left must see the ground as a bike going right does).
        const int samples = (int) std::ceil ((r + 1.0) / 0.5);
        double bestX = w.x, bestD2 = 1e300;
        for (int k = -samples; k <= samples; ++k)
        {
            const double dx = 0.5 * k;
            const double x = w.x + dx, gy = gr.height (x);
            const double d2 = dx * dx + (gy - w.y) * (gy - w.y);
            if (d2 < bestD2) { bestD2 = d2; bestX = x; }
        }
        // Refine (the distance is smooth around its minimum).
        double lo = bestX - 0.5, hi = bestX + 0.5;
        for (int it = 0; it < 14; ++it)
        {
            const double a = lo + (hi - lo) / 3.0, b = hi - (hi - lo) / 3.0;
            const double ga = gr.height (a), gb = gr.height (b);
            const double da = (a - w.x) * (a - w.x) + (ga - w.y) * (ga - w.y);
            const double db = (b - w.x) * (b - w.x) + (gb - w.y) * (gb - w.y);
            if (da < db) hi = b; else lo = a;
        }
        const double xs = 0.5 * (lo + hi), gs = gr.height (xs);
        const double d2 = (xs - w.x) * (xs - w.x) + (gs - w.y) * (gs - w.y);
        if (d2 < bestD2) { bestD2 = d2; bestX = xs; }
        const double d = std::sqrt (bestD2);
        if (d >= r)
            return c;
        c.touching = true;
        c.pen = r - d;
        c.p = { bestX, gr.height (bestX) };
        c.n = d > 1e-9 ? V2 { (w.x - c.p.x) / d, (w.y - c.p.y) / d } : gr.normal (w.x);
        return c;
    }

    struct Frame
    {
        V2 C, V;
        double g = 0, vmax = 0, drive = 0;
        double vEngine = 0;   // where the drive fades out: the top speed on the flat lands on vmax
        double airLevel = 0;  // in the air, hands off: the ground's angle where the bike will land
    };

    /** Where a bike in the air will come down: its path followed (gravity
        only) until its wheels reach the ground; the ground's angle there. */
    double landingAngle (const Ground& gr, V2 C, V2 V, double g)
    {
        const double drop = kAxleDrop + kWheelR;
        double x = C.x, y = C.y, vy = V.y;
        const double dt = 1.0 / 60.0;
        for (int i = 0; i < 240; ++i)
        {
            if (y - drop <= gr.height (x))
                break;
            x += V.x * dt;
            vy -= g * dt;
            y += vy * dt;
        }
        return gr.chordAngle (x);
    }

    V2 wheelRest (const State& s, V2 C, int i)
    {
        const double cp = std::cos (s.pitch), sp = std::sin (s.pitch);
        const V2 u { cp, sp }, n { -sp, cp };
        return C + u * (i == 0 ? -kHalfBase : kHalfBase) - n * kAxleDrop;
    }

    /** One sub-step: forces, torques, semi-implicit Euler. */
    void subStep (State& s, Frame& f, double h, const Controls& c, const Ground& gr)
    {
        const double M = kMass, I = kInertia, g = f.g;
        const double cp = std::cos (s.pitch), sp = std::sin (s.pitch);
        const V2 n { -sp, cp };
        // Springs: the bike sits at kStaticSag of the travel; damping per wheel
        // on half the mass.
        const double k = M * g * 0.5 / (kStaticSag * kTravel);
        const double damp = 2.0 * kDampRatio * std::sqrt (k * M * 0.5);
        const int dir = c.right == c.left ? 0 : (c.right ? 1 : -1);
        const int rear = s.facing > 0 ? 0 : 1;

        V2 F { 0.0, -M * g };
        double tau = 0.0;
        for (int i = 0; i < 2; ++i)
        {
            const V2 w = wheelRest (s, f.C, i);
            const auto ct = wheelContact (gr, w, kWheelR);
            s.contact[i] = ct.touching;
            if (! ct.touching)
            {
                s.comp[i] = 0.0;
                continue;
            }
            s.comp[i] = std::min (ct.pen, kTravel + kWheelR);
            const V2 r = w - f.C;
            const V2 vw { f.V.x - s.omega * r.y, f.V.y + s.omega * r.x };
            const double vN = dot (vw, ct.n);
            const V2 T { ct.n.y, -ct.n.x };   // along the ground, towards +x
            const double vT = dot (vw, T);

            double Fn = k * std::min (ct.pen, kTravel) + k * kBumpStop * std::max (0.0, ct.pen - kTravel) - damp * vN;
            Fn = std::max (0.0, Fn);

            // Along the ground: brake while going the other way, else the rear
            // wheel drives (less and less up to the top speed).
            double Ft = 0.0;
            const double noReverse = std::abs (vT) * M * 0.5 / h;   // what stops this wheel's share in one step
            if (dir != 0 && dir * vT < -kStopSpeed)
                Ft = -sgn (vT) * std::min (kBrakeG * M * g * 0.5, noReverse);
            else if (dir != 0 && dir == s.facing && i == rear)
                Ft = dir * f.drive * M * std::max (0.0, 1.0 - dir * vT / f.vEngine);
            // Rolling resistance: a share proportional to the speed and one to
            // the load (that one stops the bike on the flat, never reverses it).
            Ft -= vT * kRollLinear * M * 0.5;
            Ft -= sgn (vT) * std::min (kRollCoulomb * Fn, noReverse);
            const double grip = kGrip * Fn;
            Ft = std::clamp (Ft, -grip, grip);

            const V2 fn = ct.n * Fn, ft = T * Ft;
            F = F + fn + ft;
            tau += cross (r, fn) + cross (ct.p - f.C, ft);
        }
        F = F - f.V * (kAirDrag * M);

        // The rider: W / S lean the bike. On the ground towards a wheelie (or
        // a nose dive) of a set angle to the ground, strong enough to lift a
        // wheel; in the air at a set rate; hands off in the air the bike
        // slowly levels with the ground under it, so a casual hop lands clean.
        const int lean = c.leanUp == c.leanDown ? 0 : (c.leanUp ? 1 : -1);
        const double rel = std::remainder (s.pitch - gr.chordAngle (f.C.x), 2.0 * kPi);
        if (s.contact[0] || s.contact[1])
        {
            if (lean != 0)
            {
                const double target = s.facing * (lean > 0 ? kWheelieMax : -kStoppieMax);
                const double tMax = 1.3 * M * g * kHalfBase;
                tau += std::clamp (I * (400.0 * (target - rel) - 30.0 * s.omega), -tMax, tMax);
            }
            else
            {
                // Hands off, the rider keeps the bike with the ground (as a
                // rider shifts their weight): not stronger than the weight on
                // one wheel, so a hard push still lifts a wheel.
                const double tMax = 0.9 * M * g * kHalfBase;
                tau += std::clamp (I * (-150.0 * rel - 20.0 * s.omega), -tMax, tMax);
            }
        }
        else if (lean != 0)
            tau += std::clamp (I * 12.0 * (s.facing * lean * kAirSpin - s.omega), -I * 60.0, I * 60.0);
        else
        {
            const double relLand = std::remainder (s.pitch - f.airLevel, 2.0 * kPi);
            tau += I * std::clamp (-8.0 * relLand - 4.0 * s.omega, -20.0, 20.0);
        }

        f.V = f.V + F * (h / M);
        s.omega += tau * h / I;
        s.omega *= std::exp (-kAngularDamping * h);
        f.C = f.C + f.V * h;
        s.pitch += s.omega * h;
    }

    void crash (State& s, int cause)
    {
        s.crashed = true;
        s.crashCause = cause;
        s.crashTimer = 1.4;
        s.airborne = false;
        s.airTime = 0.0;
    }
} // namespace

double landingPoints (double lengthPx, double heightPx)
{
    // A jump pays for how far it went and how high it went.
    return static_cast<double> (std::llround (lengthPx * 0.25 + heightPx));
}

void place (State& s, const Env& env)
{
    if (! env.groundYAt || env.pxPerSec <= 0) return;
    const Ground gr { env };
    const double X = s.t * env.pxPerSec;
    const double gl = gr.height (X - kHalfBase), gr2 = gr.height (X + kHalfBase), gm = gr.height (X);
    const double ang = std::atan2 (gr2 - gl, 2.0 * kHalfBase);
    // Both wheels on the chord with their sag; never inside a bump between them.
    const double wheels = 0.5 * (gl + gr2) + kWheelR - kStaticSag * kTravel;
    const double Y = std::max (wheels + kAxleDrop * std::cos (ang), gm + kWheelR + kAxleDrop * 0.5);
    s.y = -Y;
    s.pitch = ang;
    s.vx = s.vy = s.omega = 0.0;
    s.comp[0] = s.comp[1] = 0.0;
    s.contact[0] = s.contact[1] = true;
    s.airborne = false;
    s.airTime = 0.0;
    s.h = 0.0;
    s.crashed = false;
    s.crashTimer = 0.0;
    s.placed = true;
    s.groundY = env.groundYAt (s.t);
    s.slope = -(gr2 - gl) / (2.0 * kHalfBase);
}

void step (State& s, double dt, const Controls& c, const Env& env)
{
    if (! env.groundYAt || env.pxPerSec <= 0 || env.plotW <= 0 || env.plotH <= 0)
        return;
    dt = std::clamp (dt, 0.0, 0.05);
    if (dt <= 0.0) return;
    s.gainTimer = std::max (0.0, s.gainTimer - dt);
    s.hintTimer = std::max (0.0, s.hintTimer - dt);
    if (! s.placed)
        place (s, env);

    const Ground gr { env };
    const double pps = env.pxPerSec;
    Frame f;
    f.g = kGravityF * env.plotH;
    f.vmax = kMaxSpeedF * env.plotW;
    f.drive = kDriveG * f.g;
    {
        // The drive fades out linearly with the speed; it fades out a little
        // past vmax so that on the flat, where the rolling resistance and the
        // air drag take their share, the bike tops out at vmax.
        const double losses = (kRollLinear + kAirDrag) * f.vmax + kRollCoulomb * f.g;
        f.vEngine = f.vmax / std::max (0.2, 1.0 - losses / f.drive);
    }
    const int dir = c.right == c.left ? 0 : (c.right ? 1 : -1);

    auto wrap = [&s, &env, &gr, pps]
    {
        if (env.fileDur <= 0) return;
        if (s.t >= 0.0 && s.t < env.fileDur) return;
        // Past either end of the file: around to the other end, the same
        // height above the ground, same score.
        const double before = gr.height (s.t * pps);
        s.t = s.t >= env.fileDur ? s.t - env.fileDur : s.t + env.fileDur;
        s.t = std::clamp (s.t, 0.0, std::nextafter (env.fileDur, 0.0));
        s.y -= gr.height (s.t * pps) - before;
        s.airTime = 0.0;
        s.takeoffX = s.t * pps;
        s.maxHeight = 0.0;
    };

    if (s.crashed)
    {
        // Tumbling to a stop along the ground, then back on the bike.
        s.crashTimer -= dt;
        s.pitch -= s.facing * 9.0 * dt;
        s.vx -= sgn (s.vx) * std::min (std::abs (s.vx), 1.5 * f.g * dt);
        s.vy = 0.0;
        s.omega = 0.0;
        s.t += s.vx * dt / pps;
        wrap();
        s.y = env.groundYAt (s.t) - (kAxleDrop + kWheelR);
        s.groundY = env.groundYAt (s.t);
        if (s.crashTimer <= 0.0)
            place (s, env);
        return;
    }

    // Turning round: nearly stopped on the ground and asked the other way.
    if (dir != 0 && dir != s.facing && (s.contact[0] || s.contact[1]) && std::abs (s.vx) < 0.03 * f.vmax)
        s.facing = dir;

    f.C = { s.t * pps, -s.y };
    f.V = { s.vx, s.vy };
    const int steps = std::max (1, (int) std::ceil (dt / kMaxStep - 1e-9));
    const double h = dt / steps;
    for (int k = 0; k < steps; ++k)
    {
        if (k % 4 == 0)
            f.airLevel = landingAngle (gr, f.C, f.V, f.g);
        subStep (s, f, h, c, gr);
        const bool onGround = s.contact[0] || s.contact[1];

        // The rider's helmet or the chassis in the ground: a crash.
        {
            const double cp = std::cos (s.pitch), sp = std::sin (s.pitch);
            const V2 u { cp, sp }, n { -sp, cp };
            const V2 head = f.C + u * (s.facing * kHeadFwd) + n * kHeadUp;
            if (gr.height (head.x) > head.y - kHeadR || gr.height (f.C.x) > f.C.y)
            {
                crash (s, gr.height (f.C.x) > f.C.y ? 2 : 1);
                break;
            }
        }

        if (! onGround)
        {
            if (! s.airborne)
            {
                s.airborne = true;
                s.airTime = 0.0;
                s.takeoffX = f.C.x;
                s.maxHeight = 0.0;
            }
            s.airTime += h;
            double clear = 1e300;
            for (int i = 0; i < 2; ++i)
            {
                const V2 w = wheelRest (s, f.C, i);
                clear = std::min (clear, w.y - kWheelR - gr.height (w.x));
            }
            s.h = std::max (0.0, clear);
            s.maxHeight = std::max (s.maxHeight, s.h);
        }
        else if (s.airborne)
        {
            // Touchdown: a real jump scores when the bike meets the ground
            // roughly parallel to it; at a bad angle it crashes.
            s.airborne = false;
            s.h = 0.0;
            if (s.airTime >= kMinJumpTime)
            {
                const double rel = std::remainder (s.pitch - gr.chordAngle (f.C.x), 2.0 * kPi);
                if (std::abs (rel) < kLandTolerance)
                {
                    const int pts = (int) landingPoints (std::abs (f.C.x - s.takeoffX), s.maxHeight);
                    s.score += pts;
                    s.lastGain = (double) pts;
                    s.gainTimer = 1.4;
                }
                else
                {
                    crash (s, 3);
                    s.airTime = 0.0;
                    break;
                }
            }
            s.airTime = 0.0;
        }
        else
            s.h = 0.0;
    }

    s.t = f.C.x / pps;
    s.y = -f.C.y;
    s.vx = f.V.x;
    s.vy = f.V.y;
    if (! std::isfinite (s.t) || ! std::isfinite (s.y) || ! std::isfinite (s.pitch))
    {
        // Never leave the game broken: back on the ground where it was.
        s.t = std::isfinite (s.t) ? s.t : 0.0;
        place (s, env);
    }
    wrap();

    s.groundY = env.groundYAt (s.t);
    s.slope = -(gr.height (s.t * pps + kHalfBase) - gr.height (s.t * pps - kHalfBase)) / (2.0 * kHalfBase);

    // The rider leans back under acceleration, forward under braking; the
    // wheels spin with the ground (the driven one also in the air).
    const double ax = (s.vx - s.prevVx) / dt;
    s.prevVx = s.vx;
    const double leanTarget = s.airborne || s.crashed ? 0.0 : std::clamp (s.facing * ax / f.drive, -1.0, 1.0) * 0.35;
    s.riderLean += (leanTarget - s.riderLean) * std::min (1.0, 10.0 * dt);
    const int rear = s.facing > 0 ? 0 : 1;
    for (int i = 0; i < 2; ++i)
        if (s.contact[i] || (i == rear && dir == s.facing))
            s.wheelAngle[i] += (s.contact[i] ? std::abs (s.vx) : f.vmax) * dt / kWheelR;
}

// ---------------------------------------------------------------- terrain

double Terrain::topAt (double x, double pxPerSec, double pxPerUnit)
{
    if (! reader_ || pxPerSec <= 0.0 || ! (pxPerUnit > 0.0) || ! std::isfinite (x))
        return 0.0;
    const int64_t col = (int64_t) std::floor (x);
    const int64_t margin = 16;
    if (pxPerSec != pps_ || pxPerUnit != ppu_ || smooth_.empty() || col < first_ + margin
        || col >= first_ + (int64_t) smooth_.size() - margin)
        build (col, pxPerSec, pxPerUnit);
    // Column c's value sits at its centre, x = c + 0.5.
    const double fi = x - 0.5 - (double) first_;
    const int i0 = std::clamp ((int) std::floor (fi), 0, (int) smooth_.size() - 1);
    const int i1 = std::min (i0 + 1, (int) smooth_.size() - 1);
    const double fr = std::clamp (fi - (double) i0, 0.0, 1.0);
    return smooth_[(size_t) i0] * (1.0 - fr) + smooth_[(size_t) i1] * fr;
}

void Terrain::build (int64_t centre, double pxPerSec, double pxPerUnit)
{
    ++rebuilds_;
    pps_ = pxPerSec;
    ppu_ = pxPerUnit;
    // Columns read: the cached window, the slope limit's reach either side
    // (so a peak just outside the window still shapes the ground inside it),
    // and the filters' reach.
    const int radius = (int) std::ceil (3.0 * kSmooth);
    const int pad = kDilate + radius;
    const int coneReach = 400;
    const int inner = 2 * (kHalfWindow + coneReach);   // smoothed columns, before the window is cut out
    const int count = inner + 2 * pad;
    const int64_t f0 = centre - kHalfWindow - coneReach - pad;
    std::vector<float> raw;
    reader_ (f0, count, pxPerSec, raw);
    raw.resize ((size_t) count, 0.0f);

    // The max filter keeps the wheels on narrow peaks; the Gaussian rounds
    // the hills so the bike rolls over them.
    std::vector<float> wide ((size_t) count);
    for (int i = 0; i < count; ++i)
    {
        float m = raw[(size_t) i];
        for (int k = std::max (0, i - kDilate); k <= std::min (count - 1, i + kDilate); ++k)
            m = std::max (m, raw[(size_t) k]);
        wide[(size_t) i] = m;
    }
    std::vector<double> kernel ((size_t) (2 * radius + 1));
    double sum = 0.0;
    for (int k = -radius; k <= radius; ++k)
        sum += kernel[(size_t) (k + radius)] = std::exp (-0.5 * (k * k) / (kSmooth * kSmooth));
    for (auto& v : kernel) v /= sum;
    std::vector<float> smooth ((size_t) inner);
    for (int i = 0; i < inner; ++i)
    {
        double acc = 0.0;
        for (int k = -radius; k <= radius; ++k)
            acc += kernel[(size_t) (k + radius)] * wide[(size_t) (i + pad + k)];
        smooth[(size_t) i] = (float) acc;
    }

    // No slope steeper than kMaxSlope: each column at least its neighbours'
    // height minus the allowed rise (a forward then a backward pass give the
    // lowest such ground that is never below the smoothed one).
    const float rise = (float) (kMaxSlope / pxPerUnit);
    for (size_t i = 1; i < smooth.size(); ++i)
        smooth[i] = std::max (smooth[i], smooth[i - 1] - rise);
    for (size_t i = smooth.size() - 1; i-- > 0;)
        smooth[i] = std::max (smooth[i], smooth[i + 1] - rise);

    // Round the hollows: a closing by a disc of radius kRound (the highest
    // reach of the disc over the ground, then the lowest of that back down).
    // Hollows fill with arcs of that radius, crests keep their edge, and the
    // ground only rises.
    {
        const int R = kRound;
        std::vector<float> arc ((size_t) (2 * R + 1));
        for (int k = -R; k <= R; ++k)
            arc[(size_t) (k + R)] = (float) (std::sqrt ((double) (R * R - k * k)) / pxPerUnit);
        const int n = (int) smooth.size();
        std::vector<float> up ((size_t) n), closed ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            float m = -1e30f;
            for (int k = std::max (-R, -i); k <= std::min (R, n - 1 - i); ++k)
                m = std::max (m, smooth[(size_t) (i + k)] + arc[(size_t) (k + R)]);
            up[(size_t) i] = m;
        }
        for (int i = 0; i < n; ++i)
        {
            float m = 1e30f;
            for (int k = std::max (-R, -i); k <= std::min (R, n - 1 - i); ++k)
                m = std::min (m, up[(size_t) (i + k)] - arc[(size_t) (k + R)]);
            closed[(size_t) i] = std::max (m, smooth[(size_t) i]);
        }
        smooth.swap (closed);
    }

    smooth_.assign (smooth.begin() + coneReach, smooth.begin() + coneReach + 2 * kHalfWindow);
    first_ = f0 + pad + coneReach;
}

// ---------------------------------------------------------------- drawing

void draw (juce::Graphics& g, const State& s, float x, float y)
{
    g.saveState();
    // The sprite is drawn in its design units (60% on screen) with the
    // ground contact between the wheels at the origin and the nose to +x; the
    // centre of mass sits 20 units above that origin. Mirrored when facing
    // left, then turned by the pitch about the centre of mass.
    const float f = s.facing < 0 ? -1.0f : 1.0f;
    g.addTransform (juce::AffineTransform::translation (0.0f, 20.0f)
                        .followedBy (juce::AffineTransform::scale (0.6f * f, 0.6f))
                        .followedBy (juce::AffineTransform::rotation ((float) -s.pitch))
                        .followedBy (juce::AffineTransform::translation (x, y)));

    // Theme colours: the waveform green for the frame, dark grey and black
    // for everything else.
    const auto green = juce::Colour::fromRGB (0, 212, 170);
    const auto darkGrey = juce::Colour::fromRGB (70, 74, 80);
    const auto black = juce::Colour::fromRGB (18, 18, 20);
    const auto grey = juce::Colour::fromRGB (110, 115, 120);

    // The wheels sit at (-16, -8) (rear) and (16, -8) (front), pushed up by
    // their suspension's compression.
    const int front = s.facing > 0 ? 1 : 0, rear = 1 - front;
    const float wheelR = 8.0f;
    const float rearY = -8.0f - (float) (std::min (s.comp[rear], kTravel) / 0.6);
    const float frontY = -8.0f - (float) (std::min (s.comp[front], kTravel) / 0.6);
    for (const auto& [wx, wy, ang] : { std::tuple<float, float, double> { -16.0f, rearY, s.wheelAngle[rear] },
                                       std::tuple<float, float, double> { 16.0f, frontY, s.wheelAngle[front] } })
    {
        const float ca = std::cos ((float) ang), sa = std::sin ((float) ang);
        g.setColour (green);   // green contour around the black tyre
        g.drawEllipse (wx - wheelR - 2.5f, wy - wheelR - 2.5f, (wheelR + 2.5f) * 2.0f, (wheelR + 2.5f) * 2.0f, 2.0f);
        g.setColour (black);
        g.drawEllipse (wx - wheelR, wy - wheelR, wheelR * 2, wheelR * 2, 2.5f);
        g.setColour (grey);    // spinning spokes
        g.drawLine (wx + ca * 5.5f, wy + sa * 5.5f, wx - ca * 5.5f, wy - sa * 5.5f, 1.2f);
        g.drawLine (wx - sa * 5.5f, wy - ca * 5.5f, wx + sa * 5.5f, wy + ca * 5.5f, 1.2f);
        g.fillEllipse (wx - 2.5f, wy - 2.5f, 5.0f, 5.0f);
    }

    // Frame: rear wheel - seat - handlebars - front wheel. The green rides on
    // a black underlay so it reads on the teal waveform too.
    const auto frameLine = [&] (float x1, float y1, float x2, float y2, float w)
    {
        g.setColour (black);
        g.drawLine (x1, y1, x2, y2, w + 2.0f);
        g.setColour (green);
        g.drawLine (x1, y1, x2, y2, w);
    };
    frameLine (-16.0f, rearY, -4.0f, -16.0f, 2.5f);     // seat tube (the swing arm)
    frameLine (-4.0f, -16.0f, 10.0f, -14.0f, 2.5f);     // top tube
    frameLine (10.0f, -14.0f, 16.0f, frontY, 2.5f);     // fork
    frameLine (-16.0f, rearY, 6.0f, -8.0f, 2.0f);       // chain stay
    g.setColour (black);
    g.drawLine (-9.0f, -17.5f, -1.0f, -17.5f, 3.0f);    // seat

    // Rider: leans with the forces.
    const float hipY = -17.0f;
    g.saveState();
    g.addTransform (juce::AffineTransform::rotation ((float) -s.riderLean, -4.0f, hipY));
    g.setColour (darkGrey);
    g.drawLine (-4.0f, hipY, 2.0f, -9.0f, 2.5f);           // leg
    g.drawLine (-4.0f, hipY, 4.0f, -26.0f, 3.0f);          // body
    g.drawLine (4.0f, -26.0f, 11.0f, -15.0f, 2.0f);        // arm
    g.setColour (black);
    g.fillEllipse (-1.0f, -34.0f, 10.0f, 10.0f);           // helmet outline
    g.setColour (green);
    g.fillEllipse (0.0f, -33.0f, 8.0f, 8.0f);              // green helmet
    g.restoreState();

    g.restoreState();
}
} // namespace sc::bike
