#include "BikeGame.h"
#include <algorithm>
#include <cmath>

namespace sc::bike
{
    double landingPoints (double lengthPx, double heightPx)
    {
        // A jump pays for how far it went and how high it went.
        return static_cast<double> (std::llround (lengthPx * 0.25 + heightPx));
    }

    void step (State& s, double dt, const Controls& c, const Env& env)
    {
        if (!env.groundYAt || env.pxPerSec <= 0 || env.plotW <= 0 || env.plotH <= 0)
            return;

        dt = std::clamp (dt, 0.0, 0.05);
        s.gainTimer = std::max (0.0, s.gainTimer - dt);
        s.hintTimer = std::max (0.0, s.hintTimer - dt);

        // The tuning is in fractions of the plot, so the feel is the same at
        // every zoom and window size.
        const double grav = kGravityF * env.plotH;
        const double accel = kAccelF * env.plotW;
        const double frict = kFrictionF * env.plotW;
        const double vmax = kMaxSpeedF * env.plotW;

        // ---- crashed: tumble to a stop, then get back on the bike ----------
        if (s.crashed)
        {
            s.crashTimer -= dt;
            s.pitch += 9.0 * dt;
            s.vx = std::max (0.0, s.vx - 2.0 * frict * dt);
            s.t += s.vx * dt / env.pxPerSec;
            if (env.fileDur > 0 && s.t >= env.fileDur)
                s.t = 0.0;
            s.y = env.groundYAt (s.t);
            s.groundY = s.y;
            s.hasGround = true;
            s.h = 0;
            if (s.crashTimer <= 0)
            {
                s.crashed = false;
                s.pitch = 0;
                s.vx = 0;
                s.vy = 0;
                s.airborne = false;
            }
            return;
        }

        // ---- gas, brake, reverse and friction ------------------------------
        if (c.gas)
            s.vx += accel * dt;
        else if (s.vx > 0.0)
            s.vx -= frict * dt;
        else if (s.vx < 0.0)
            s.vx += frict * dt;
        if (c.brake)
        {
            // Brake down to a standstill, then keep pushing: reverse gear.
            if (s.vx > 0.0)
                s.vx -= 1.5 * frict * dt;
            else
                s.vx -= accel * dt;
        }
        s.vx = std::clamp (s.vx, -vmax, vmax);

        s.t += s.vx * dt / env.pxPerSec;
        if (env.fileDur > 0)
        {
            // Past either end of the file: around to the other end, same score.
            if (s.t >= env.fileDur || s.t < 0.0)
            {
                s.t = (s.t >= env.fileDur) ? 0.0 : env.fileDur;
                s.airborne = false;
                s.pitch = 0;
                s.maxHeight = 0;
            }
        }
        else
            s.t = std::max (0.0, s.t);

        // The terrain under the (new) position: the raw ground y, a light
        // low-pass of it (so the jagged envelope does not rattle the bike)
        // and the smoothed slope around the bike (px of y per px of x).
        // The hitbox is the bike's contour, not its centre: the ground under
        // the bike is the highest support under the two wheels and the middle
        // (screen y is down, so the smallest y wins), and the slope is the
        // chord between the wheels.
        const double hs = 9.6 / env.pxPerSec;    // half the wheelbase, in seconds
        const double gyRear = env.groundYAt (s.t - hs);
        const double gyMid = env.groundYAt (s.t);
        const double gyFront = env.groundYAt (s.t + hs);
        // The wheelbase is a rigid bar (screen y is down): over a crest it
        // balances on the middle point, otherwise it rests on the rear-front
        // chord with both wheels down. That way it never sinks into the
        // surface and does not float above a straight slope.
        const double d2 = gyRear + gyFront - 2.0 * gyMid;
        const double gyNow = (d2 > kDipCurv) ? gyMid : 0.5 * (gyRear + gyFront);
        double terrainComp = 0.0;
        const double rawSlope = (gyFront - gyRear) / (2.0 * hs * env.pxPerSec);
        if (!s.hasGround)
        {
            s.slope = rawSlope;
            s.hasGround = true;
        }
        else
        {
            // The terrain moving under the bike loads the suspension: a bump
            // (ground rising) compresses it, a drop lets it extend.
            terrainComp = std::clamp (-((gyNow - s.groundY) / dt) / (0.25 * grav),
                                      -0.35, 0.25);
            const double a = 1.0 - std::exp (-dt * 14.0);
            s.slope += a * (rawSlope - s.slope);
        }
        // Track the curve exactly: any lag here made the bike hover above it,
        // badly at deep zoom where the terrain moves fast in screen space.
        s.groundY = gyNow;

        if (!s.airborne)
        {
            // ---- on the ground: follow it, look for a crest to launch off --
            s.y = s.groundY;
            s.h = 0;
            s.vy = 0;
            // Off the gas, gravity works along the slope: coasting uphill
            // slows down and rolls back, coasting downhill picks up speed.
            if (!c.gas)
            {
                // The filtered slope: the raw chord flips sign at every pixel
                // step of the terrain and rattled the bike left/right.
                const double sinSlope = s.slope / std::sqrt (1.0 + s.slope * s.slope);
                s.vx += kSlopeGravF * kGravityF * env.plotH * sinSlope * dt;
                if (!c.brake)
                {
                    // Straddling a dip with both wheels down grips hard: this
                    // friction is what stops the back-and-forth oscillation
                    // between two peaks.
                    if (d2 < -kDipCurv)
                        s.vx *= std::exp (-dt * kDipDrag);
                    // A parked bike settles: extra damping near a standstill so
                    // it does not slosh back and forth in a wave trough forever,
                    // then a true stop once it is barely moving.
                    if (std::abs (s.vx) < 0.1 * vmax)
                        s.vx *= std::exp (-dt * 4.0);
                    if (std::abs (s.vx) < frict * dt * 0.5)
                        s.vx = 0.0;
                }
                s.vx = std::clamp (s.vx, -vmax, vmax);
            }
            const double targetPitch = std::atan (-s.slope);
            // Up / Down wheelie on the ground; without input the bike settles
            // back onto the slope.
            if (c.leanUp || c.leanDown)
            {
                s.pitch += (c.leanUp ? kLeanRate : -kLeanRate) * dt;
                s.pitch = std::clamp (s.pitch,
                                      targetPitch - kGroundLeanClamp,
                                      targetPitch + kGroundLeanClamp);
            }
            else
                s.pitch += (targetPitch - s.pitch) * std::min (1.0, 12.0 * dt);

            // Only launch off crests the window is wide enough to show: at a
            // tight zoom every wave wiggle is a "crest" and the bike would
            // launch off each one.
            if (d2 > kLaunchCurv && s.vx > kLaunchMinSpeedF * env.plotW
                && env.viewSpan >= 0.25)
            {
                const double slopeBehind = (gyMid - gyRear) / (hs * env.pxPerSec);
                s.airborne = true;
                s.takeoffT = s.t;
                s.maxHeight = 0;
                // The ramp behind the bike throws it up; a flat crest still
                // gives a small pop so the game never feels dead.
                const double ramp = (0.5 + std::min (2.0, std::abs (slopeBehind))) * kLaunchBoost;
                s.vy = std::min (kMaxLaunchVyF * env.plotH, s.vx * ramp);
            }
        }
        else
        {
            // ---- in the air ------------------------------------------------
            s.vy -= grav * dt;
            s.y -= s.vy * dt;
            if (c.leanUp)
                s.pitch += kLeanRate * dt;
            if (c.leanDown)
                s.pitch -= kLeanRate * dt;
            else
            {
                // Hands off: the bike slowly levels towards the ground under
                // it, so a casual hop still lands clean.
                const double want = std::atan (-s.slope);
                const double diff = std::remainder (want - s.pitch,
                                                    2.0 * juce::MathConstants<double>::pi);
                const double maxStep = kAirAssistRate * dt;
                s.pitch += std::clamp (diff, -maxStep, maxStep);
            }

            const double clearance = s.groundY - s.y;
            s.h = std::max (0.0, clearance);
            s.maxHeight = std::max (s.maxHeight, s.h);

            if (clearance <= 0.0)
            {
                // Touchdown: score it when the bike matches the ground, else crash.
                const double vyTouch = s.vy;
                s.y = s.groundY;
                s.h = 0;
                s.airborne = false;
                s.vy = 0;
                // The landing slams the suspension down; the springs bounce it.
                const double impact = std::clamp (std::abs (vyTouch) / (0.35 * grav),
                                                  0.0, 1.0);
                s.suspF += 0.50 * impact;
                s.suspR += 0.65 * impact;
                const double targetPitch = std::atan (-s.slope);
                const double diff = std::remainder (s.pitch - targetPitch,
                                                    2.0 * juce::MathConstants<double>::pi);
                if (std::abs (diff) < kLandTolerance)
                {
                    const double lengthPx = (s.t - s.takeoffT) * env.pxPerSec;
                    const int pts = static_cast<int> (landingPoints (lengthPx, s.maxHeight));
                    s.score += pts;
                    s.lastGain = static_cast<double> (pts);
                    s.gainTimer = 1.4;
                    s.pitch = targetPitch;
                }
                else
                {
                    s.crashed = true;
                    s.crashTimer = 1.4;
                    s.pitch = targetPitch + (diff > 0 ? 0.6 : -0.6);
                }
            }
        }

        // ---- suspension springs, rider lean and spinning wheels -----------
        const double targetF = s.airborne
            ? 0.0
            : std::clamp (terrainComp + (c.gas ? -0.08 : 0.0) + (c.brake ? 0.28 : 0.0),
                          -0.35, 0.5);
        const double targetR = s.airborne
            ? 0.0
            : std::clamp (terrainComp * 0.7 + (c.gas ? 0.22 : 0.0)
                          + (c.brake ? -0.12 : 0.0), -0.35, 0.5);
        const auto spring = [] (double& pos, double& vel, double target, double stepDt)
        {
            vel += (kSuspSpring * (target - pos) - kSuspDamp * vel) * stepDt;
            pos = std::clamp (pos + vel * stepDt, -0.15, 1.0);
        };
        spring (s.suspF, s.suspVF, targetF, dt);
        spring (s.suspR, s.suspVR, targetR, dt);

        // The rider leans back under acceleration, forward under braking.
        const double ax = (s.vx - s.prevVx) / dt;
        s.prevVx = s.vx;
        const double leanTarget = s.airborne ? 0.0
            : std::clamp (ax / accel, -1.0, 1.0) * 0.35;
        s.riderLean += (leanTarget - s.riderLean) * std::min (1.0, 10.0 * dt);
        s.wheelAngle += s.vx * dt / 8.0;
    }

    void draw (juce::Graphics& g, const State& s, float x, float y)
    {
        g.saveState();
        // Pivot: in the air the bike turns about its middle; on the ground it
        // turns about the wheel that stays planted (rear for a wheelie, front
        // for a stoppie), so the tyres neither float nor sink into the slope.
        float px = 0.0f, py = -14.0f;   // air: the middle of the bike
        if (!s.airborne)
        {
            const double targetPitch = std::atan (-s.slope);
            py = 0.0f;                  // the wheels' contact height
            if (s.pitch > targetPitch + 0.03)
                px = -16.0f;            // wheelie: the rear wheel stays down
            else if (s.pitch < targetPitch - 0.03)
                px = 16.0f;             // stoppie: the front wheel stays down
        }
        // (JUCE's rotated() left-multiplies and translated() right-multiplies,
        // so the pivot chain is built innermost-out with followedBy.) The bike
        // is drawn at 60% of its design size and mirrored while reversing.
        const float fx = s.vx < -1.0f ? -0.6f : 0.6f;
        auto chain = juce::AffineTransform::translation (-px, -py)
                         .rotated ((float) -s.pitch)
                         .followedBy (juce::AffineTransform::scale (fx, 0.6f));
        g.addTransform (chain.followedBy (juce::AffineTransform::translation (px, py))
                            .followedBy (juce::AffineTransform::translation (x, y)));

        // Two wheels: contact point at the origin, centres 8 px above it.
        // Theme colours: the waveform green for the frame, dark grey and
        // black for everything else.
        const auto green = juce::Colour::fromRGB (0, 212, 170);
        const auto darkGrey = juce::Colour::fromRGB (70, 74, 80);
        const auto black = juce::Colour::fromRGB (18, 18, 20);
        const auto grey = juce::Colour::fromRGB (110, 115, 120);

        const float wheelR = 8.0f;
        const float sr = (float) (s.suspR * 2.2f);   // rear sag, px
        const float sf = (float) (s.suspF * 2.6f);   // front sag, px
        const float ca = std::cos ((float) s.wheelAngle);
        const float sa = std::sin ((float) s.wheelAngle);
        for (float wx : { -16.0f, 16.0f })
        {
            g.setColour (green);   // green contour around the black tyre
            g.drawEllipse (wx - wheelR - 2.5f, -8.0f - wheelR - 2.5f,
                           (wheelR + 2.5f) * 2.0f, (wheelR + 2.5f) * 2.0f, 2.0f);
            g.setColour (black);
            g.drawEllipse (wx - wheelR, -8.0f - wheelR, wheelR * 2, wheelR * 2, 2.5f);
            g.setColour (grey);    // spinning spokes
            g.drawLine (wx + ca * 5.5f, -8.0f + sa * 5.5f,
                        wx - ca * 5.5f, -8.0f - sa * 5.5f, 1.2f);
            g.drawLine (wx - sa * 5.5f, -8.0f - ca * 5.5f,
                        wx + sa * 5.5f, -8.0f + ca * 5.5f, 1.2f);
            g.fillEllipse (wx - 2.5f, -10.5f, 5.0f, 5.0f);
        }

        // Frame: rear wheel - seat - handlebars - front wheel. The green
        // rides on a black underlay so it reads on the teal waveform too;
        // the chassis sags with the suspension.
        const auto frameLine = [&] (float x1, float y1, float x2, float y2, float w)
        {
            g.setColour (black);
            g.drawLine (x1, y1, x2, y2, w + 2.0f);
            g.setColour (green);
            g.drawLine (x1, y1, x2, y2, w);
        };
        frameLine (-16.0f, -8.0f, -4.0f, -16.0f + sr, 2.5f);      // seat tube
        frameLine (-4.0f, -16.0f + sr, 10.0f, -14.0f + sf, 2.5f); // top tube
        frameLine (10.0f, -14.0f + sf, 16.0f, -8.0f, 2.5f);       // fork
        frameLine (-16.0f, -8.0f, 6.0f, -8.0f + sr * 0.7f, 2.0f); // chain stay
        g.setColour (black);
        g.drawLine (-9.0f, -17.5f + sr, -1.0f, -17.5f + sr, 3.0f); // seat

        // Rider: bobs with the suspension and leans with the forces.
        const float hipY = -17.0f + sr;
        g.saveState();
        g.addTransform (juce::AffineTransform::rotation ((float) -s.riderLean,
                                                         -4.0f, hipY));
        g.setColour (darkGrey);
        g.drawLine (-4.0f, hipY, 2.0f, -9.0f, 2.5f);            // leg
        g.drawLine (-4.0f, hipY, 4.0f, -26.0f + sr * 0.8f, 3.0f); // body
        g.drawLine (4.0f, -26.0f + sr * 0.8f, 11.0f, -15.0f, 2.0f); // arm
        g.setColour (black);
        g.fillEllipse (-1.0f, -34.0f + sr * 0.8f, 10.0f, 10.0f); // helmet outline
        g.setColour (green);
        g.fillEllipse (0.0f, -33.0f + sr * 0.8f, 8.0f, 8.0f);     // green helmet
        g.restoreState();

        g.restoreState();
    }
}