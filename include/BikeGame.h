#pragma once
// SpectroCraft - the hidden bike game (Ctrl+Shift+B in a lone single-channel
// waveform view): a motorcycle rides the top edge of the waveform as if it
// were hills. Right / D rides to the right and Left / A to the left (each
// brakes first while the bike goes the other way), W / S (or Up / Down) lean:
// a wheelie on the ground, a rotation in the air. Land with the bike roughly
// parallel to the ground to score for the length and the height of the jump;
// land at a bad angle, or touch the ground with the rider's head, and you
// crash. A click places the bike.
//
// Issue #190, the physics: a rigid chassis (mass, moment of inertia) on two
// wheels with suspension. Each wheel is a circle that meets the ground along
// the ground's normal - on a slope, a crest or the face of a steep rise alike
// - and pushes back through a damped spring (a stiff bump stop past its
// travel), so landings compress the suspension and bounce. Gravity pulls the
// centre of mass; the rear wheel drives, both wheels brake, rolling resistance
// and air drag slow the bike, and every force along the ground is limited by
// the tyres' grip (the normal force times the friction coefficient). Jumps are
// not scripted: the bike leaves the ground when the ground curves away faster
// than gravity bends its path. Nothing depends on the direction: a bike riding
// left on a mirrored waveform does exactly what a bike riding right does.
// Steps of at most 1/480 s keep the springs stable at any frame rate.
//
// Speeds and gravity are fractions of the plot's width / height per second, so
// the feel stays the same at every zoom level and window size; the bike's own
// size is in pixels (it is drawn at a fixed size).
//
// The physics is plain state + step() so the tests can drive it without a
// view. The ground is the waveform's drawn top edge, read by the view through
// sc::bike::Terrain (a small max filter and a smoothing, cached around the
// bike) so the bike rolls over the drawn hills instead of rattling on every
// pixel step.
#include <JuceHeader.h>
#include <cstdint>
#include <functional>
#include <vector>

namespace sc::bike
{
    struct Controls
    {
        bool right = false;    // Right / D held: ride to the right (brakes first while going left)
        bool left = false;     // Left / A held: ride to the left (brakes first while going right)
        bool leanUp = false;   // Up / W held: nose up (a wheelie on the ground, a back flip in the air)
        bool leanDown = false; // Down / S held: nose down
    };

    struct State
    {
        // The chassis: its centre of mass.
        double t = 0;        // position in the file, seconds
        double y = 0;        // screen y, px (down +)
        double vx = 0;       // px/s on screen (+ = to the right)
        double vy = 0;       // px/s, positive up
        double pitch = 0;    // rad, the line through the axles, counter-clockwise on screen
                             // (the nose up when facing right, down when facing left)
        double omega = 0;    // rad/s, counter-clockwise
        int facing = 1;      // +1 = the nose to the right, -1 = to the left
        bool placed = false; // false: the next step puts the bike on the ground at t

        // The wheels: [0] at the left end of the axle line, [1] at its right end.
        double comp[2] { 0, 0 };   // suspension compression, px (0 = fully extended)
        bool contact[2] { false, false };
        double wheelAngle[2] { 0, 0 };   // rad, the spinning spokes

        bool airborne = false;     // no wheel on the ground
        double airTime = 0;        // s, of the flight in progress
        double takeoffX = 0;       // px (absolute), where it started
        double maxHeight = 0;      // px, the highest clearance of the flight
        double h = 0;              // px, clearance of the lower wheel (0 on the ground)

        bool crashed = false;
        int crashCause = 0;        // the last crash: 1 = the rider's head, 2 = the chassis in the ground, 3 = a bad landing
        double crashTimer = 0;
        int score = 0;
        double lastGain = 0;       // points of the last clean landing
        double gainTimer = 0;
        double hintTimer = 6;      // the control hints fade out

        double riderLean = 0;      // rad, torso lean (+ = leaning back)
        double prevVx = 0;         // for the rider's load transfer
        // The ground under the centre (for the view and the tests).
        double groundY = 0;        // screen y, px
        double slope = 0;          // px of y (down) per px of x
    };

    struct Env
    {
        /** Screen y (px, down positive) of the ground at file time t. */
        std::function<double (double)> groundYAt;
        double pxPerSec = 100;   // the view's horizontal scale
        double fileDur = 0;      // the position wraps past either end (0: never)
        double plotW = 800;      // the plot's size in px: the game's reference
        double plotH = 300;
    };

    // ---- the bike (px, as drawn: 60% of the sprite's design size) ----------
    inline constexpr double kHalfBase = 9.6;     // wheel centres either side of the centre of mass
    inline constexpr double kAxleDrop = 7.2;     // wheel centres below the centre of mass
    inline constexpr double kWheelR = 4.8;
    inline constexpr double kTravel = 5.0;       // suspension travel
    inline constexpr double kHeadFwd = 2.4;      // the rider's helmet, from the centre of mass
    inline constexpr double kHeadUp = 5.4;
    inline constexpr double kHeadR = 3.0;

    // ---- tuning (fractions of plotW / plotH per second, rad) ----------------
    inline constexpr double kGravityF = 1.0;         // plotH / s^2
    inline constexpr double kMaxSpeedF = 0.228;      // plotW / s: top speed on the flat under power
    inline constexpr double kDriveG = 1.2;           // the drive at a standstill, in g (the rider's
                                                     // balance keeps the front down up to ~1.5 g)
    inline constexpr double kBrakeG = 1.1;           // braking force, in g
    inline constexpr double kGrip = 1.4;             // tyre friction coefficient
    inline constexpr double kRollCoulomb = 0.04;     // rolling resistance, times the normal force
    inline constexpr double kRollLinear = 0.15;      // ... and per second of speed
    inline constexpr double kAirDrag = 0.05;         // 1 / s
    inline constexpr double kStaticSag = 0.4;        // suspension compression at rest, of the travel
    inline constexpr double kDampRatio = 0.45;
    inline constexpr double kBumpStop = 60.0;        // stiffness past the travel, times the spring's
    inline constexpr double kWheelieMax = 0.65;      // rad of wheelie (Up) on the ground
    inline constexpr double kStoppieMax = 0.35;      // rad of nose down (Down) on the ground
    inline constexpr double kAirSpin = 4.5;          // rad / s of rotation with W / S in the air
    inline constexpr double kLandTolerance = 0.9;    // rad of mismatch with the ground allowed
    inline constexpr double kMinJumpTime = 0.25;     // s in the air that count as a jump
    inline constexpr double kMaxStep = 1.0 / 480.0;  // s, the physics sub-step

    /** Points of a clean landing: the jump's length and its height. */
    double landingPoints (double lengthPx, double heightPx);

    /** One physics step (sub-stepped inside). dt is clamped to 0.05 s. */
    void step (State& s, double dt, const Controls& c, const Env& env);

    /** Puts the bike at rest on the ground at s.t (upright on the slope, no
        speed); keeps the score and the facing. */
    void place (State& s, const Env& env);

    /** Draws the bike with its centre of mass at (x, y), pitched, facing and
        with its suspension as in the state. */
    void draw (juce::Graphics& g, const State& s, float x, float y);

    /** The ground from the waveform (see the file comment): the highest value
        drawn in each pixel column (absolute columns: column c covers file time
        [c, c + 1) / pxPerSec), a max filter of kDilate columns either side, a
        Gaussian of kSmooth columns, then no slope steeper than kMaxSlope on
        screen: a rise steeper than that becomes a ramp laid against it, never
        below the waveform's top (the hills of a waveform are often sheer
        walls no bike could climb); last, the hollows (a ramp's foot, a narrow
        valley) are rounded to a radius of kRound px - a disc that size rolled
        over the ground - while the crests stay sharp for the jumps. The ground
        is never below the waveform's top. Cached around the queries, rebuilt when
        the zoom changes. Values are in the signal's units; pxPerUnit is the
        view's vertical scale (screen px per unit). */
    class Terrain
    {
    public:
        /** Fills `tops` with the highest value of columns [first, first + count)
            at pxPerSec (0 outside the file). */
        using ColumnReader = std::function<void (int64_t first, int count, double pxPerSec, std::vector<float>& tops)>;
        void setReader (ColumnReader r) { reader_ = std::move (r); invalidate(); }
        void invalidate() { smooth_.clear(); pps_ = 0; }
        /** The ground's top at x px (absolute: time * pxPerSec), interpolated. */
        double topAt (double x, double pxPerSec, double pxPerUnit);
        /** How many times the cache was rebuilt (tests). */
        int rebuilds() const noexcept { return rebuilds_; }

        static constexpr int kDilate = 3;
        static constexpr double kSmooth = 4.0;
        static constexpr double kMaxSlope = 1.0;  // px of rise per px: 45 degrees
        static constexpr int kRound = 40;          // px: the radius of the hollows (ramp feet, valleys)
        static constexpr int kHalfWindow = 600;   // columns cached either side of a rebuild's centre

    private:
        ColumnReader reader_;
        double pps_ = 0, ppu_ = 0;
        int64_t first_ = 0;           // absolute column of smooth_[0]
        std::vector<float> smooth_;
        int rebuilds_ = 0;
        void build (int64_t centre, double pxPerSec, double pxPerUnit);
    };
}
