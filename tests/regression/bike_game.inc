// The hidden bike game (Ctrl+Shift+B in a lone single-channel waveform view):
// the physics (issue #190: a chassis on two sprung wheels, gravity, grip,
// rolling resistance, the same both ways), the terrain read from the waveform,
// and the game inside a real waveform view. Included by tests/UnitTests.cpp;
// uses its helpers (CHECK, writeWav, makeTempFile...).
#include "BikeGame.h"

namespace bike190
{
    constexpr double kDt = 1.0 / 60.0;

    static sc::bike::Env flatEnv (double groundY = 300.0)
    {
        sc::bike::Env env;
        env.groundYAt = [groundY] (double) { return groundY; };
        env.pxPerSec = 100.0;
        env.fileDur = 60.0;
        env.plotW = 800.0;
        env.plotH = 300.0;
        return env;
    }

    static sc::bike::State placedAt (double t, const sc::bike::Env& env, int facing = 1)
    {
        sc::bike::State s;
        s.t = t;
        s.facing = facing;
        sc::bike::place (s, env);
        return s;
    }

    static bool finite (const sc::bike::State& s)
    {
        return std::isfinite (s.t) && std::isfinite (s.y) && std::isfinite (s.vx) && std::isfinite (s.vy)
               && std::isfinite (s.pitch) && std::isfinite (s.omega);
    }

    /** The deepest any wheel's rest circle reached into the ground, in px
        beyond the suspension's travel (0: the suspension took it all). */
    static double sinkBeyondTravel (const sc::bike::State& s)
    {
        return std::max (0.0, std::max (s.comp[0], s.comp[1]) - sc::bike::kTravel);
    }

    static double vmax() { return sc::bike::kMaxSpeedF * 800.0; }
}

static void testBikeGamePhysics()
{
    using namespace bike190;
    const auto env = flatEnv();
    sc::bike::Controls none, right, left;
    right.right = true;
    left.left = true;

    // At rest on the flat: it settles on its suspension and stays put.
    {
        auto s = placedAt (10.0, env);
        for (int i = 0; i < 180; ++i) sc::bike::step (s, kDt, none, env);
        const double y0 = s.y;
        for (int i = 0; i < 60; ++i) sc::bike::step (s, kDt, none, env);
        CHECK (finite (s) && s.contact[0] && s.contact[1] && ! s.airborne && std::abs (s.y - y0) < 0.01
                   && std::abs (s.vx) < 0.01 && std::abs (s.pitch) < 1e-3,
               "bike #190: at rest on both wheels, still: y " + juce::String (s.y - y0, 4) + " vx " + juce::String (s.vx, 4)
                   + " pitch " + juce::String (s.pitch, 5) + " contacts " + juce::String ((int) s.contact[0]) + juce::String ((int) s.contact[1])
                   + " air " + juce::String ((int) s.airborne));
        const double sag = 0.5 * (s.comp[0] + s.comp[1]);
        CHECK (std::abs (sag - sc::bike::kStaticSag * sc::bike::kTravel) < 0.3,
               "bike #190: the suspension carries the weight at its sag: " + juce::String (sag, 3));
    }

    // Right: up to the top speed, on the ground all the way; then it rolls to a stop.
    {
        auto s = placedAt (1.0, env);
        bool air = false;
        double worstSink = 0.0;
        for (int i = 0; i < 600; ++i)
        {
            sc::bike::step (s, kDt, right, env);
            air = air || s.airborne;
            worstSink = std::max (worstSink, sinkBeyondTravel (s));
        }
        CHECK (s.vx > 0.9 * vmax() && s.vx <= vmax() * 1.01, "bike #190: Right reaches the top speed: " + juce::String (s.vx, 1));
        CHECK (! air && worstSink == 0.0, "bike #190: the flat never launches the bike");
        CHECK (s.wheelAngle[0] > 1.0 && s.wheelAngle[1] > 1.0, "bike #190: the wheels spin");
        CHECK (s.riderLean < 0.05, "bike #190: the rider sits back up at a steady speed");
        for (int i = 0; i < 900; ++i) sc::bike::step (s, kDt, none, env);
        CHECK (std::abs (s.vx) < 0.5, "bike #190: rolling resistance stops it: " + juce::String (s.vx, 3));
    }

    // The rider reacts to the forces: back under acceleration, forward under braking.
    {
        auto s = placedAt (1.0, env);
        for (int i = 0; i < 30; ++i) sc::bike::step (s, kDt, right, env);
        CHECK (s.riderLean > 0.05, "bike #190: the rider leans back under acceleration: " + juce::String (s.riderLean, 3));
        for (int i = 0; i < 120; ++i) sc::bike::step (s, kDt, right, env);
        for (int i = 0; i < 12; ++i) sc::bike::step (s, kDt, left, env);
        CHECK (s.riderLean < -0.05, "bike #190: and pitches forward under braking: " + juce::String (s.riderLean, 3));
    }

    // Left while going right brakes harder than coasting, then turns round and rides left.
    {
        auto a = placedAt (5.0, env), b = placedAt (5.0, env);
        for (int i = 0; i < 300; ++i) { sc::bike::step (a, kDt, right, env); sc::bike::step (b, kDt, right, env); }
        for (int i = 0; i < 20; ++i) { sc::bike::step (a, kDt, none, env); sc::bike::step (b, kDt, left, env); }
        CHECK (a.vx - b.vx > 40.0, "bike #190: braking bleeds speed faster: " + juce::String (a.vx - b.vx, 1));
        for (int i = 0; i < 300; ++i) sc::bike::step (b, kDt, left, env);
        CHECK (b.facing == -1 && b.vx < -0.8 * vmax(), "bike #190: holding Left turns it round and rides left: "
                                                            + juce::String (b.vx, 1));
    }

    // Off the throttle on a slope, gravity takes over: uphill rolls back, downhill speeds up.
    {
        auto up = flatEnv();
        up.groundYAt = [] (double t) { return 300.0 - 25.0 * t; };   // rising to the right (y is down)
        auto s = placedAt (2.0, up);
        s.vx = 100.0;
        for (int i = 0; i < 240; ++i) sc::bike::step (s, kDt, none, up);
        CHECK (s.vx < 0.0, "bike #190: coasting uphill rolls back: " + juce::String (s.vx, 1));
        auto dn = flatEnv();
        dn.groundYAt = [] (double t) { return 300.0 + 25.0 * t; };
        auto d = placedAt (2.0, dn);
        d.vx = 100.0;
        for (int i = 0; i < 120; ++i) sc::bike::step (d, kDt, none, dn);
        CHECK (d.vx > 100.0, "bike #190: coasting downhill speeds up: " + juce::String (d.vx, 1));
    }

    // W on the ground: a wheelie (the front wheel lifts), settling back when released.
    {
        auto s = placedAt (3.0, env);
        sc::bike::Controls wheelie = right;
        wheelie.leanUp = true;
        bool frontUp = false;
        double maxPitch = 0.0;
        for (int i = 0; i < 60; ++i)
        {
            sc::bike::step (s, kDt, wheelie, env);
            frontUp = frontUp || ! s.contact[1];
            maxPitch = std::max (maxPitch, s.pitch);
        }
        CHECK (frontUp && maxPitch > 0.3 && maxPitch < sc::bike::kWheelieMax + 0.2 && ! s.crashed,
               "bike #190: Up wheelies on the ground: " + juce::String (maxPitch, 3));
        for (int i = 0; i < 120; ++i) sc::bike::step (s, kDt, right, env);
        CHECK (s.contact[0] && s.contact[1] && std::abs (s.pitch) < 0.03 && ! s.crashed,
               "bike #190: the wheelie settles back: " + juce::String (s.pitch, 3));
    }

    // In the air: hands off it levels with the ground; W spins it nose up.
    {
        auto s = placedAt (3.0, env);
        s.y -= 120.0;   // high above the ground
        s.pitch = 0.6;
        s.airborne = true;
        for (int i = 0; i < 18; ++i) sc::bike::step (s, kDt, none, env);
        CHECK (s.airborne && s.pitch < 0.5, "bike #190: the air assist levels the bike: " + juce::String (s.pitch, 3));
        auto r = placedAt (3.0, env);
        r.y -= 120.0;
        sc::bike::Controls up;
        up.leanUp = true;
        for (int i = 0; i < 18; ++i) sc::bike::step (r, kDt, up, env);
        CHECK (r.pitch > 0.8, "bike #190: Up rotates it nose up in the air: " + juce::String (r.pitch, 3));
        auto l = placedAt (3.0, env, -1);
        l.y -= 120.0;
        for (int i = 0; i < 18; ++i) sc::bike::step (l, kDt, up, env);
        CHECK (std::abs (l.pitch + r.pitch) < 1e-6, "bike #190: facing left, Up turns the other way round (its nose)");
    }

    // A kicker: the bike flies off it, lands level and scores.
    sc::bike::Env ramp = flatEnv();
    ramp.groundYAt = [] (double t)
    {
        if (t < 4.0) return 300.0;                                // a flat run-up (y is down)
        if (t < 4.7) return 300.0 - (40.0 / 0.7) * (t - 4.0);     // 40 px up over 70 px: 30 degrees
        if (t < 4.8) return 260.0 + 400.0 * (t - 4.7);            // a steep drop past the lip
        return 300.0;                                             // a flat landing
    };
    {
        auto s = placedAt (1.0, ramp);
        bool air = false;
        double maxH = 0.0, maxComp = 0.0, worstSink = 0.0;
        for (int i = 0; i < 1800 && s.score == 0 && ! s.crashed; ++i)
        {
            sc::bike::step (s, kDt, right, ramp);
            if (s.airborne) { air = true; maxH = std::max (maxH, s.h); }
            maxComp = std::max (maxComp, std::max (s.comp[0], s.comp[1]));
            worstSink = std::max (worstSink, sinkBeyondTravel (s));
        }
        CHECK (air && maxH > 15.0, "bike #190: the crest launches the bike: " + juce::String (maxH, 1) + " px");
        CHECK (maxComp > 0.8 * sc::bike::kTravel, "bike #190: the landing compresses the suspension: " + juce::String (maxComp, 2));
        CHECK (s.score > 0 && ! s.crashed, "bike #190: a level landing scores: " + juce::String (s.score));
        CHECK (worstSink < 3.0, "bike #190: the bump stop catches the landing: " + juce::String (worstSink, 2));
    }

    // The same jump with the nose held up crashes, and scores nothing.
    {
        auto s = placedAt (1.0, ramp);
        for (int i = 0; i < 1800 && ! s.crashed && s.score == 0; ++i)
        {
            sc::bike::Controls c = right;
            c.leanUp = s.airborne;
            sc::bike::step (s, kDt, c, ramp);
        }
        CHECK (s.crashed && s.score == 0, "bike #190: landing nose high crashes");
        for (int i = 0; i < 120; ++i) sc::bike::step (s, kDt, none, ramp);
        CHECK (! s.crashed && s.contact[0] && s.contact[1], "bike #190: back on the bike after the crash");
    }

    // A steep rise is a wall: the bike stops against it, never passes through.
    {
        auto wall = flatEnv();
        wall.groundYAt = [] (double t) { return t < 5.0 ? 300.0 : (t < 5.05 ? 300.0 - 1600.0 * (t - 5.0) : 220.0); };
        auto s = placedAt (3.0, wall);
        double maxT = 0.0, worstSink = 0.0;
        for (int i = 0; i < 600; ++i)
        {
            sc::bike::step (s, kDt, right, wall);
            maxT = std::max (maxT, s.t);
            worstSink = std::max (worstSink, sinkBeyondTravel (s));
        }
        CHECK (finite (s) && maxT < 5.0 && worstSink < 3.0,
               "bike #190: a wall stops the bike (t " + juce::String (maxT, 3) + ", sink " + juce::String (worstSink, 2) + ")");
    }

    // Past either end of the file: around to the other end.
    {
        auto e = flatEnv();
        e.fileDur = 5.0;
        auto s = placedAt (4.95, e);
        s.vx = vmax();
        for (int i = 0; i < 10; ++i) sc::bike::step (s, kDt, right, e);
        CHECK (s.t < 1.0, "bike #190: past the end, back at the start: " + juce::String (s.t, 3));
        auto l = placedAt (0.05, e, -1);
        l.vx = -vmax();
        for (int i = 0; i < 10; ++i) sc::bike::step (l, kDt, left, e);
        CHECK (l.t > 4.0, "bike #190: past the start, at the end: " + juce::String (l.t, 3));
    }

    // A jump pays for its length and its height.
    CHECK (sc::bike::landingPoints (800.0, 100.0) > sc::bike::landingPoints (400.0, 100.0),
           "bike game: a longer jump scores more");
    CHECK (sc::bike::landingPoints (400.0, 200.0) > sc::bike::landingPoints (400.0, 50.0),
           "bike game: a higher jump scores more");

    // The bike is drawn: the frame in the waveform green; on the teal
    // waveform it keeps black / dark grey parts.
    juce::Image img (juce::Image::ARGB, 120, 120, true);
    {
        juce::Graphics g (img);
        g.fillAll (juce::Colours::black);
        sc::bike::State bs;
        sc::bike::draw (g, bs, 60.0f, 78.0f);
    }
    int green = 0;
    for (int y = 0; y < 120; ++y)
        for (int x = 0; x < 120; ++x)
        {
            const auto c = img.getPixelAt (x, y);
            if (c.getGreen() > 150 && c.getRed() < 80 && c.getBlue() > 100) ++green;
        }
    CHECK (green > 40, "bike game: the frame is the waveform green: " + juce::String (green));
    juce::Image themed (juce::Image::ARGB, 120, 120, true);
    {
        juce::Graphics g (themed);
        g.fillAll (juce::Colour::fromRGB (0, 212, 170));
        sc::bike::State bs;
        sc::bike::draw (g, bs, 60.0f, 78.0f);
    }
    int dark = 0;
    for (int y = 0; y < 120; ++y)
        for (int x = 0; x < 120; ++x)
            if (themed.getPixelAt (x, y).getBrightness() < 0.2f) ++dark;
    CHECK (dark > 40, "bike game: the bike has black / dark grey parts on the waveform: " + juce::String (dark));
}

// Issue #190, point 1: on a waveform-like ground (hills with a ragged edge at
// the pixel scale) the bike rolls over the hills: it never sinks into them,
// keeps both wheels down most of the time at a modest speed and does not shake.
static void testBikeRidesHillsSmoothly()
{
    using namespace bike190;
    // Raw column tops: two hills and pixel-scale jaggies, as an envelope has.
    juce::Random rnd (190);
    std::vector<float> raw (4000);
    for (size_t i = 0; i < raw.size(); ++i)
    {
        const double x = (double) i;
        const double hills = 0.35 + 0.25 * std::sin (x / 90.0) + 0.1 * std::sin (x / 23.0);
        raw[i] = (float) (hills + 0.06 * (rnd.nextDouble() - 0.5));
    }
    sc::bike::Terrain terrain;
    terrain.setReader ([&raw] (int64_t first, int count, double, std::vector<float>& tops)
    {
        tops.assign ((size_t) count, 0.0f);
        for (int k = 0; k < count; ++k)
        {
            const int64_t c = first + k;
            if (c >= 0 && c < (int64_t) raw.size()) tops[(size_t) k] = raw[(size_t) c];
        }
    });
    // The terrain: smoother than the raw tops, and not below their peaks by much.
    {
        double rawRough = 0.0, smoothRough = 0.0, below = 0.0;
        for (int i = 100; i < 3900; ++i)
        {
            rawRough += std::abs (raw[(size_t) i + 1] - 2.0 * raw[(size_t) i] + raw[(size_t) i - 1]);
            const double a = terrain.topAt (i - 0.5, 100.0, 120.0), b = terrain.topAt (i + 0.5, 100.0, 120.0), c = terrain.topAt (i + 1.5, 100.0, 120.0);
            smoothRough += std::abs (c - 2.0 * b + a);
            below = std::max (below, (double) raw[(size_t) i] - b);
        }
        CHECK (smoothRough < 0.05 * rawRough, "bike #190 terrain: the ragged edge is smoothed: "
                                                   + juce::String (smoothRough / rawRough, 4));
        CHECK (below < 0.03, "bike #190 terrain: it stays on the peaks: " + juce::String (below, 4));
        CHECK (terrain.rebuilds() <= 8, "bike #190 terrain: cached: " + juce::String (terrain.rebuilds()));
        double steepest = 0.0;
        for (int i = 100; i < 3900; ++i)
            steepest = std::max (steepest, std::abs (terrain.topAt (i + 0.5, 100.0, 120.0) - terrain.topAt (i - 0.5, 100.0, 120.0)) * 120.0);
        CHECK (steepest <= sc::bike::Terrain::kMaxSlope + 1e-3, "bike #190 terrain: never steeper than 45 degrees: " + juce::String (steepest, 3));
    }
    sc::bike::Env env = flatEnv();
    const double centre = 300.0, amp = 120.0;
    env.groundYAt = [&terrain, centre, amp] (double t) { return centre - terrain.topAt (t * 100.0, 100.0, amp) * amp; };
    env.fileDur = 40.0;

    auto s = placedAt (2.0, env);
    sc::bike::Controls cruise;
    double worstSink = 0.0, jerk = 0.0, prevVy = 0.0;
    int bothDown = 0, anyDown = 0, frames = 0;
    for (int i = 0; i < 600 && ! s.crashed; ++i)
    {
        cruise.right = s.vx < 0.5 * vmax();   // a steady, moderate speed
        sc::bike::step (s, kDt, cruise, env);
        worstSink = std::max (worstSink, sinkBeyondTravel (s));
        if (i > 60)
        {
            ++frames;
            if (s.contact[0] && s.contact[1]) ++bothDown;
            if (s.contact[0] || s.contact[1]) ++anyDown;
            jerk += std::abs (s.vy - prevVy);
        }
        prevVy = s.vy;
    }
    CHECK (finite (s) && ! s.crashed && s.t > 5.0, "bike #190: rides the hills without crashing: t " + juce::String (s.t, 2));
    // Down a hill into a valley at speed the suspension bottoms out (some 2.5 g
    // there): the bump stop then holds the wheel within a pixel or so.
    CHECK (worstSink < 1.5, "bike #190: the wheels never sink into the hills: " + juce::String (worstSink, 3));
    CHECK (anyDown > frames * 95 / 100 && bothDown > frames * 7 / 10,
           "bike #190: on the ground (both wheels most of the time; a wheel goes light over a crest): "
               + juce::String (anyDown) + " / " + juce::String (bothDown) + " / " + juce::String (frames));
    CHECK (jerk / std::max (1, frames) < 6.0, "bike #190: no shaking (mean |dvy| per frame " + juce::String (jerk / std::max (1, frames), 2) + " px/s)");
}

// Issue #190, point 4: the physics is the same both ways. The same ride to the
// left on the mirrored ground gives the mirrored trajectory, jumps and score.
static void testBikeMirrorSymmetry()
{
    using namespace bike190;
    const double L = 30.0;   // s: the mirror axis is L / 2
    auto hill = [] (double t)
    {
        // Bumps, a ramp, a drop and a run-out.
        double y = 300.0 - 12.0 * std::sin (t * 2.1) - 6.0 * std::sin (t * 5.3);
        if (t > 8.0 && t < 10.0) y -= 60.0 * (t - 8.0);
        else if (t >= 10.0 && t < 10.3) y -= 120.0 - 400.0 * (t - 10.0);
        return y;
    };
    sc::bike::Env a = flatEnv(), b = flatEnv();
    a.fileDur = b.fileDur = L;
    a.groundYAt = hill;
    b.groundYAt = [hill, L] (double t) { return hill (L - t); };

    auto ra = placedAt (5.0, a, 1), rb = placedAt (L - 5.0, b, -1);
    double worst = 0.0, worstPitch = 0.0;
    bool jumped = false;
    for (int i = 0; i < 480; ++i)
    {
        sc::bike::Controls ca, cb;
        ca.right = cb.left = true;
        // Some lean in the air, now up, now down (the same for both bikes).
        ca.leanUp = cb.leanUp = ra.airborne && (i / 10) % 2 == 0;
        ca.leanDown = cb.leanDown = ra.airborne && (i / 10) % 2 == 1;
        sc::bike::step (ra, kDt, ca, a);
        sc::bike::step (rb, kDt, cb, b);
        worst = std::max ({ worst, std::abs ((ra.t + rb.t) - L) * 100.0, std::abs (ra.y - rb.y) });
        worstPitch = std::max (worstPitch, std::abs (ra.pitch + rb.pitch));
        jumped = jumped || ra.airborne;
        if (ra.crashed != rb.crashed || ra.airborne != rb.airborne) { worst = 1e9; break; }
    }
    CHECK (jumped && ra.t > 9.0, "bike #190 mirror: the ride goes over the ramp: t " + juce::String (ra.t, 2));
    CHECK (worst < 0.01 && worstPitch < 1e-4,
           "bike #190 mirror: riding left is riding right mirrored (px " + juce::String (worst, 5) + ", rad "
               + juce::String (worstPitch, 6) + ")");
    CHECK (ra.score == rb.score && ra.facing == -rb.facing, "bike #190 mirror: the same score: " + juce::String (ra.score));
}

static void testBikeGameInView()
{
    using namespace bike190;
    // 10 s at 8 kHz: silence, a triangular amplitude "hill" of tone, silence.
    // The hill's top edge is the terrain the bike rides.
    const juce::File wav = makeTempFile ("bike_game.wav");
    writeWav (wav, 1, 8000.0, 80000, [] (int, int64_t f, double r)
    {
        const double t = (double) f / r;
        double amp = 0.0;
        if (t >= 3.0 && t < 5.0) amp = 1.0 - std::abs (t - 4.0);
        return (float) (0.9 * amp * std::sin (2.0 * juce::MathConstants<double>::pi * 400.0 * t));
    });
    Application app;
    CHECK (app.openFile (wav), "bike game: wav opened");
    WaveformView view (app);
    view.setSize (800, 300);
    view.setVisibleChannels ({ 0 });
    view.setViewRange (0.0, 10.0);

    // Point 3: nothing runs while the game is off.
    CHECK (! view.bikeGameActive() && ! view.bikeGameTimerRunning(), "bike #190: off, no game and no timer");
    CHECK (! view.keyPressed (juce::KeyPress (juce::KeyPress::leftKey)), "bike #190: off, the arrows go to the playhead");

    view.startBikeGame();
    CHECK (view.bikeGameActive() && view.bikeGameTimerRunning(), "bike game: started in the view, its timer runs");
    CHECK (view.keyPressed (juce::KeyPress (juce::KeyPress::leftKey)) && ! view.keyPressed (juce::KeyPress ('x')),
           "bike #190: on, the arrows steer the bike, other keys go on");

    // The ground is the waveform's top edge: high over the hill, the centre line in the silence.
    const double gSilence = view.bikeGroundY (1.0), gHill = view.bikeGroundY (4.0);
    CHECK (gHill < gSilence - 60.0, "bike #190: the hill is the waveform's top edge: " + juce::String (gSilence - gHill, 1) + " px");

    // SC_BIKE190_SNAPSHOT=<folder>: pictures of the view during the ride.
    const juce::String snapDir = juce::SystemStats::getEnvironmentVariable ("SC_BIKE190_SNAPSHOT", {});
    int shots = 0;
    auto snapshot = [&] (const juce::String& name)
    {
        if (snapDir.isEmpty()) return;
        juce::File (snapDir).createDirectory();
        const auto img = view.createComponentSnapshot (view.getLocalBounds());
        juce::File f (juce::File (snapDir).getChildFile ("bike190_" + name + ".png"));
        f.deleteFile();
        juce::FileOutputStream out (f);
        juce::PNGImageFormat().writeImageToStream (img, out);
    };
    bool wasAirborne = false;
    sc::bike::Controls ride;
    ride.right = true;
    for (int i = 0; i < 3600 && view.bikeGameState().score == 0 && ! view.bikeGameState().crashed; ++i)
    {
        sc::bike::Controls c = ride;
        // Keep the nose with the ground in the air so the landing stays level.
        if (view.bikeGameState().airborne && view.bikeGameState().pitch > 0.3) c.leanDown = true;
        view.bikeGameTick (kDt, c);
        if (view.bikeGameState().airborne) wasAirborne = true;
        if (i == 60) snapshot ("riding");
        if (view.bikeGameState().airborne && shots++ == 8) snapshot ("air");
    }
    snapshot ("landed");
    CHECK (wasAirborne, "bike game: the waveform's hill launches the bike");
    CHECK (view.bikeGameState().score > 0, "bike game: a level landing scores: " + juce::String (view.bikeGameState().score));

    // A click places the bike at rest there.
    {
        const int x = (int) std::lround (view.timeToX (view.getViewStart() + 0.5 * (view.getViewEnd() - view.getViewStart())));
        const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
        view.mouseDown (mkMouse (view, x, view.plotRect().getCentreY(), lmb));
        view.mouseUp (mkMouse (view, x, view.plotRect().getCentreY(), lmb));
        CHECK (std::abs (view.bikeGameState().t - view.xToTime (x)) < 1e-9 && view.bikeGameState().vx == 0.0,
               "bike #190: a click places the bike, at rest");
    }

    view.stopBikeGame();
    CHECK (! view.bikeGameActive() && ! view.bikeGameTimerRunning(), "bike game: stopped, its timer with it");

    // The gate stops the game when its display condition lapses.
    view.startBikeGame();
    view.bikeGameAllowed = [] { return false; };
    view.bikeGameTick (kDt);
    CHECK (! view.bikeGameActive() && ! view.bikeGameTimerRunning(), "bike game: stops when its condition lapses");

    wav.deleteFile();
}

static void testBikeCameraFollows()
{
    using namespace bike190;
    // Same file as the in-view test: 10 s, a hill between t=3 and t=5.
    const juce::File wav = makeTempFile ("bike_camera.wav");
    writeWav (wav, 1, 8000.0, 80000, [] (int, int64_t f, double r)
    {
        const double t = (double) f / r;
        double amp = 0.0;
        if (t >= 3.0 && t < 5.0) amp = 1.0 - std::abs (t - 4.0);
        return (float) (0.9 * amp * std::sin (2.0 * juce::MathConstants<double>::pi * 400.0 * t));
    });
    Application app;
    CHECK (app.openFile (wav), "bike camera: wav opened");
    WaveformView view (app);
    view.setSize (800, 300);
    view.setVisibleChannels ({ 0 });

    // Parked inside the dead band: once settled, the window must not move at
    // all (a manual wheel zoom then behaves exactly like normal).
    view.setViewRange (1.0, 5.0);
    view.startBikeGame();
    sc::bike::Controls none;
    for (int i = 0; i < 600; ++i) view.bikeGameTick (kDt, none);   // settle
    const double s0 = view.getViewStart(), e0 = view.getViewEnd();
    for (int i = 0; i < 30; ++i) view.bikeGameTick (kDt, none);
    CHECK (view.getViewStart() == s0 && view.getViewEnd() == e0,
           "bike camera: a parked bike inside the dead band does not move the window");

    // Riding right: the window slides right, its span never changes.
    view.setViewRange (0.0, 5.0);
    const double span = 5.0;
    bool spanChanged = false, moved = false;
    sc::bike::Controls right;
    right.right = true;
    for (int i = 0; i < 300; ++i)
    {
        view.bikeGameTick (kDt, right);
        const double s = view.getViewStart(), e = view.getViewEnd();
        if (std::abs ((e - s) - span) > 1e-9) spanChanged = true;
        if (s > 0.5) moved = true;
    }
    CHECK (! spanChanged, "bike camera: following never changes the view span");
    CHECK (moved, "bike camera: the window slides to follow a moving bike");

    // Riding left (issue #190: both ways alike): the window slides back left.
    const double before = view.getViewStart();
    sc::bike::Controls left;
    left.left = true;
    bool movedBack = false;
    for (int i = 0; i < 900; ++i)
    {
        view.bikeGameTick (kDt, left);
        if (view.getViewStart() < before - 0.5) movedBack = true;
    }
    CHECK (view.bikeGameState().facing == -1 && movedBack,
           "bike camera: riding left, the window follows to the left");

    view.stopBikeGame();
    wav.deleteFile();
}

// SC_BIKE_TRACE=1: prints the ramp jump and the hill ride frame by frame (tuning aid).
static void traceBikeRides190()
{
    using namespace bike190;
    if (juce::SystemStats::getEnvironmentVariable ("SC_BIKE_TRACE", {}).isEmpty()) return;
    sc::bike::Env ramp = flatEnv();
    ramp.groundYAt = [] (double t)
    {
        if (t < 4.0) return 300.0;
        if (t < 4.7) return 300.0 - (40.0 / 0.7) * (t - 4.0);
        if (t < 4.8) return 260.0 + 400.0 * (t - 4.7);
        return 300.0;
    };
    auto s = placedAt (1.0, ramp);
    sc::bike::Controls right;
    right.right = true;
    for (int i = 0; i < 400; ++i)
    {
        sc::bike::step (s, kDt, right, ramp);
        std::cerr << "ramp " << i << " t " << s.t << " y " << s.y << " gy " << s.groundY << " vx " << s.vx << " vy " << s.vy
                  << " p " << s.pitch << " c " << s.contact[0] << s.contact[1] << " comp " << s.comp[0] << "," << s.comp[1]
                  << " air " << s.airborne << " h " << s.h << " crash " << s.crashed << " cause " << s.crashCause
                  << " score " << s.score << "\n";
        if (s.score > 0) break;
    }
    // The hill ride of testBikeRidesHillsSmoothly.
    juce::Random rnd (190);
    std::vector<float> raw (4000);
    for (size_t i = 0; i < raw.size(); ++i)
    {
        const double x = (double) i;
        raw[i] = (float) (0.35 + 0.25 * std::sin (x / 90.0) + 0.1 * std::sin (x / 23.0) + 0.06 * (rnd.nextDouble() - 0.5));
    }
    sc::bike::Terrain terrain;
    terrain.setReader ([&raw] (int64_t first, int count, double, std::vector<float>& tops)
    {
        tops.assign ((size_t) count, 0.0f);
        for (int k = 0; k < count; ++k)
            if (first + k >= 0 && first + k < (int64_t) raw.size()) tops[(size_t) k] = raw[(size_t) (first + k)];
    });
    sc::bike::Env env = flatEnv();
    env.groundYAt = [&terrain] (double t) { return 300.0 - terrain.topAt (t * 100.0, 100.0, 120.0) * 120.0; };
    env.fileDur = 40.0;
    auto h = placedAt (2.0, env);
    sc::bike::Controls cruise;
    for (int i = 0; i < 200; ++i)
    {
        cruise.right = h.vx < 0.5 * vmax();
        sc::bike::step (h, kDt, cruise, env);
        std::cerr << "hill " << i << " t " << h.t << " y " << h.y << " gy " << h.groundY << " vx " << h.vx << " vy " << h.vy
                  << " p " << h.pitch << " slope " << h.slope << " c " << h.contact[0] << h.contact[1] << " comp " << h.comp[0] << "," << h.comp[1]
                  << " air " << h.airborne << " crash " << h.crashed << " cause " << h.crashCause << "\n";
        if (h.crashed) break;
    }
}
