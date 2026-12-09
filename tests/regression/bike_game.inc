// The hidden bike game (Ctrl+Shift+B in a lone single-channel waveform view):
// the physics (gas, crest launches, landing scores and crashes) and the game
// inside a real waveform view. Included by tests/UnitTests.cpp; uses its
// helpers (CHECK, writeWav, makeTempFile...).

static void testBikeGamePhysics()
{
    // Flat ground: gas builds up to the cap, friction brings the bike to rest.
    sc::bike::Env env;
    env.groundYAt = [] (double) { return 300.0; };
    env.pxPerSec = 100.0;
    env.fileDur = 60.0;
    env.plotW = 800.0;
    env.plotH = 300.0;

    sc::bike::State s;
    sc::bike::Controls gas;
    gas.gas = true;
    for (int i = 0; i < 900; ++i) sc::bike::step (s, 1.0 / 60.0, gas, env);
    CHECK (std::abs (s.vx - sc::bike::kMaxSpeedF * 800.0) < 1.0,
           "bike game: gas reaches the top speed");
    CHECK (!s.airborne && s.h == 0.0, "bike game: flat ground never launches the bike");
    CHECK (s.wheelAngle > 1.0, "bike game: the wheels spin with the speed: "
                               + juce::String (s.wheelAngle));
    sc::bike::Controls none;
    for (int i = 0; i < 900; ++i) sc::bike::step (s, 1.0 / 60.0, none, env);
    CHECK (s.vx == 0.0, "bike game: friction stops the bike");

    // The rider reacts to the forces: back under gas, forward under brake.
    {
        sc::bike::State l;
        sc::bike::Controls lg; lg.gas = true;
        for (int i = 0; i < 60; ++i) sc::bike::step (l, 1.0 / 60.0, lg, env);
        CHECK (l.riderLean > 0.05, "bike game: the rider leans back under acceleration: "
                                   + juce::String (l.riderLean));
        sc::bike::State l2;
        l2.vx = 200.0;
        sc::bike::Controls br; br.brake = true;
        for (int i = 0; i < 24; ++i) sc::bike::step (l2, 1.0 / 60.0, br, env);
        CHECK (l2.riderLean < -0.05, "bike game: the rider pitches forward under brake: "
                                     + juce::String (l2.riderLean));
    }

    // Left brakes: harder than friction alone.
    double coast = 0.0;
    {
        sc::bike::State a; a.vx = 200.0;
        for (int i = 0; i < 30; ++i) sc::bike::step (a, 1.0 / 60.0, none, env);
        sc::bike::State b; b.vx = 200.0;
        sc::bike::Controls brk; brk.brake = true;
        for (int i = 0; i < 30; ++i) sc::bike::step (b, 1.0 / 60.0, brk, env);
        coast = a.vx - b.vx;
    }
    CHECK (coast > 50.0, "bike game: the brake bleeds speed faster: " + juce::String (coast));

    // Off the gas on a slope, gravity takes over: uphill rolls back,
    // downhill speeds up.
    {
        sc::bike::Env up = env;
        up.groundYAt = [] (double t) { return 300.0 - 30.0 * t; };
        sc::bike::State a; a.vx = 100.0;
        for (int i = 0; i < 240; ++i) sc::bike::step (a, 1.0 / 60.0, none, up);
        CHECK (a.vx < 0.0, "bike game: coasting uphill rolls the bike back: "
                           + juce::String (a.vx));
        sc::bike::Env dn = env;
        dn.groundYAt = [] (double t) { return 300.0 + 30.0 * t; };
        sc::bike::State b; b.vx = 100.0;
        for (int i = 0; i < 240; ++i) sc::bike::step (b, 1.0 / 60.0, none, dn);
        CHECK (b.vx > 100.0, "bike game: coasting downhill speeds the bike up: "
                             + juce::String (b.vx));
    }

    // Left / A past a standstill: reverse gear; gas brings it back forwards.
    {
        sc::bike::State r; r.vx = 100.0;
        sc::bike::Controls brk; brk.brake = true;
        for (int i = 0; i < 300; ++i) sc::bike::step (r, 1.0 / 60.0, brk, env);
        CHECK (r.vx < 0.0, "bike game: holding the brake past a stop reverses: "
                           + juce::String (r.vx));
        sc::bike::Controls gas; gas.gas = true;
        for (int i = 0; i < 300; ++i) sc::bike::step (r, 1.0 / 60.0, gas, env);
        CHECK (r.vx > 0.0, "bike game: gas brings a reversing bike back forwards");
    }

    // Up / Down wheelie on the ground, settling back when released.
    {
        sc::bike::State w; w.vx = 100.0;
        sc::bike::Controls up; up.leanUp = true;
        for (int i = 0; i < 18; ++i) sc::bike::step (w, 1.0 / 60.0, up, env);
        CHECK (w.pitch > 0.2, "bike game: Up wheelies on the ground: " + juce::String (w.pitch));
        for (int i = 0; i < 60; ++i) sc::bike::step (w, 1.0 / 60.0, none, env);
        CHECK (std::abs (w.pitch) < 0.05, "bike game: the wheelie settles back: " + juce::String (w.pitch));
    }

    // Hands off in the air the bike levels towards the ground under it.
    {
        sc::bike::State f;
        f.airborne = true; f.y = 250.0; f.groundY = 300.0; f.hasGround = true;
        f.vy = 200.0; f.pitch = 0.6;
        for (int i = 0; i < 18; ++i) sc::bike::step (f, 1.0 / 60.0, none, env);
        CHECK (f.pitch < 0.55, "bike game: the air assist levels the bike: " + juce::String (f.pitch));
    }

    // A crest launches the bike; landing level scores for the length and the
    // height of the jump.
    sc::bike::Env ramp;
    ramp.groundYAt = [] (double t)
    {
        if (t < 3.0) return 300.0 - 40.0 * t;            // a hill up
        if (t < 3.4) return 180.0 + 300.0 * (t - 3.0);   // the drop past the crest
        return 300.0;                                    // a flat run-out
    };
    ramp.pxPerSec = 100.0;
    ramp.fileDur = 60.0;
    ramp.plotW = 800.0;
    ramp.plotH = 300.0;

    sc::bike::State s2;
    s2.t = 0.5;
    s2.vx = sc::bike::kMaxSpeedF * 800.0;
    bool wasAirborne = false;
    double maxH = 0.0;
    double maxSusp = 0.0;
    for (int i = 0; i < 1800 && s2.score == 0 && !s2.crashed; ++i)
    {
        sc::bike::step (s2, 1.0 / 60.0, gas, ramp);
        if (s2.airborne) { wasAirborne = true; maxH = std::max (maxH, s2.h); }
        maxSusp = std::max (maxSusp, s2.suspF + s2.suspR);
    }
    CHECK (wasAirborne, "bike game: the crest launches the bike");
    CHECK (maxH > 15.0, "bike game: the launch clears real height: " + juce::String (maxH));
    CHECK (maxSusp > 0.2, "bike game: the landing compresses the suspension: "
                          + juce::String (maxSusp));
    CHECK (s2.score > 0 && !s2.crashed,
           "bike game: a level landing scores: " + juce::String (s2.score));

    // A very tight zoom: no crest launches, the bike rides the chorded wave.
    {
        sc::bike::Env zoom = ramp;
        zoom.viewSpan = 0.05;
        sc::bike::State z;
        z.t = 0.5;
        z.vx = sc::bike::kMaxSpeedF * 800.0;
        bool zAir = false;
        for (int i = 0; i < 600 && !z.crashed; ++i)
        {
            sc::bike::step (z, 1.0 / 60.0, gas, zoom);
            if (z.airborne) zAir = true;
        }
        CHECK (!zAir, "bike game: a tight zoom rides instead of launching: "
                      + juce::String ((zAir ? 1 : 0)));
    }

    // The same jump with the nose kept up crashes on the flat run-out.
    sc::bike::State s3;
    s3.t = 0.5;
    s3.vx = sc::bike::kMaxSpeedF * 800.0;
    bool crashed = false;
    for (int i = 0; i < 1800 && !crashed && s3.score == 0; ++i)
    {
        sc::bike::Controls c;
        c.gas = true;
        c.leanUp = s3.airborne;   // nose up in the air: a bad landing angle
        sc::bike::step (s3, 1.0 / 60.0, c, ramp);
        crashed = s3.crashed;
    }
    CHECK (crashed, "bike game: landing nose-high crashes");
    CHECK (s3.score == 0, "bike game: a crash scores nothing");

    // Past the end of the file the bike is back at the start.
    sc::bike::Env wrapEnv = env;
    wrapEnv.fileDur = 5.0;
    sc::bike::State s4;
    s4.t = 4.9;
    s4.vx = sc::bike::kMaxSpeedF * 800.0;
    for (int i = 0; i < 10; ++i) sc::bike::step (s4, 1.0 / 60.0, gas, wrapEnv);
    CHECK (s4.t < 1.0, "bike game: the position wraps past the end of the file");

    // A jump pays for its length and its height.
    CHECK (sc::bike::landingPoints (800.0, 100.0) > sc::bike::landingPoints (400.0, 100.0),
           "bike game: a longer jump scores more");
    CHECK (sc::bike::landingPoints (400.0, 200.0) > sc::bike::landingPoints (400.0, 50.0),
           "bike game: a higher jump scores more");

    // The bike is drawn.
    juce::Image img (juce::Image::ARGB, 120, 120, true);
    {
        juce::Graphics g (img);
        g.fillAll (juce::Colours::black);
        sc::bike::State bs;
        sc::bike::draw (g, bs, 60.0f, 90.0f);
    }
    int lit = 0;
    for (int y = 0; y < 120; ++y)
        for (int x = 0; x < 120; ++x)
            if (img.getPixelAt (x, y).getBrightness() > 0.1f) ++lit;
    int green = 0;
    for (int y = 0; y < 120; ++y)
        for (int x = 0; x < 120; ++x)
        {
            const auto c = img.getPixelAt (x, y);
            if (c.getGreen() > 150.0f && c.getRed() < 80.0f && c.getBlue() > 100.0f)
                ++green;
        }
    CHECK (green > 40, "bike game: the frame is the waveform green: " + juce::String (green));

    // The theme: on the teal waveform the bike stays readable - the green
    // frame rides on a black underlay, black wheels and helmet, dark grey rider.
    juce::Image themed (juce::Image::ARGB, 120, 120, true);
    {
        juce::Graphics g (themed);
        g.fillAll (juce::Colour::fromRGB (0, 212, 170));
        sc::bike::State bs;
        sc::bike::draw (g, bs, 60.0f, 90.0f);
    }
    int dark = 0;
    for (int y = 0; y < 120; ++y)
        for (int x = 0; x < 120; ++x)
            if (themed.getPixelAt (x, y).getBrightness() < 0.2f) ++dark;
    CHECK (dark > 40, "bike game: the bike has black / dark grey parts on the waveform: "
                        + juce::String (dark));
}

static void testBikeGameInView()
{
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

    view.startBikeGame();
    CHECK (view.bikeGameActive(), "bike game: started in the view");
    sc::bike::Controls gas;
    gas.gas = true;
    bool wasAirborne = false;
    for (int i = 0; i < 3600 && view.bikeGameState().score == 0 && !view.bikeGameState().crashed; ++i)
    {
        sc::bike::Controls c = gas;
        // Lean the nose down in the air so the landing stays level.
        if (view.bikeGameState().airborne && view.bikeGameState().pitch > 0.2)
            c.leanDown = true;
        view.bikeGameTick (1.0 / 60.0, c);
        if (view.bikeGameState().airborne) wasAirborne = true;
    }
    CHECK (wasAirborne, "bike game: the waveform's hill launches the bike");
    CHECK (view.bikeGameState().score > 0,
           "bike game: leaning to level lands and scores: "
               + juce::String (view.bikeGameState().score));

    view.stopBikeGame();
    CHECK (!view.bikeGameActive(), "bike game: stopped");

    // The gate stops the game when its display condition lapses.
    view.startBikeGame();
    view.bikeGameAllowed = [] { return false; };
    view.bikeGameTick (1.0 / 60.0);
    CHECK (!view.bikeGameActive(), "bike game: stops when its condition lapses");

    wav.deleteFile();
}

static void testBikeCameraFollows()
{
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
    for (int i = 0; i < 600; ++i) view.bikeGameTick (1.0 / 60.0);   // settle
    const double s0 = view.getViewStart(), e0 = view.getViewEnd();
    for (int i = 0; i < 30; ++i) view.bikeGameTick (1.0 / 60.0);
    CHECK (view.getViewStart() == s0 && view.getViewEnd() == e0,
           "bike camera: a parked bike inside the dead band does not move the window");

    // Riding with gas at a zoom where the camera can slide: it follows by
    // sliding only - the span never changes (no zoom back and forth).
    view.setViewRange (0.0, 5.0);
    const double span = 5.0;
    bool spanChanged = false, moved = false;
    sc::bike::Controls gas;
    gas.gas = true;
    for (int i = 0; i < 600; ++i)
    {
        view.bikeGameTick (1.0 / 60.0, gas);
        const double s = view.getViewStart(), e = view.getViewEnd();
        if (std::abs ((e - s) - span) > 1e-9) spanChanged = true;
        if (s > 0.5) moved = true;   // the bike reaches t~3+ well within 10 s
    }
    CHECK (!spanChanged, "bike camera: following never changes the view span");
    CHECK (moved, "bike camera: the window slides to follow a moving bike");

    view.stopBikeGame();
    wav.deleteFile();
}
