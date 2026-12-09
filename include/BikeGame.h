#pragma once
// SpectroCraft - the hidden bike game (Ctrl+Shift+B in a lone single-channel
// waveform view): a motorcycle rides the top edge of the waveform. Excitebike
// rules: hold Right / D for gas, Left / A brakes and then reverses once
// stopped, W / S (or Up / Down) lean (a wheelie on the ground, a rotation in
// the air), and land with the bike roughly parallel to the ground to score for
// the length and the height of the jump; land at a bad angle and you crash.
// The hitbox is the bike's contour: the wheels, not the centre point, meet the
// waveform. A click places the bike.
// The physics is plain state + step() so the tests can drive it without a view.
// Speeds and gravity are fractions of the plot's width / height per second, so
// the feel stays the same at every zoom level.
#include <JuceHeader.h>
#include <functional>

namespace sc::bike
{
    struct Controls
    {
        bool gas = false;      // Right / D held
        bool brake = false;    // Left / A held: brake, then reverse
        bool leanUp = false;   // Up arrow held (nose up; a wheelie on the ground)
        bool leanDown = false; // Down arrow held (nose down)
    };

    struct State
    {
        double t = 0;        // position in the file, seconds
        double vx = 0;       // horizontal speed, px/s on screen
        double y = 0;        // contact point's absolute screen y, px (down +)
        double h = 0;        // clearance above the ground, px (0 = on the ground)
        double vy = 0;       // vertical speed, px/s, positive up
        bool airborne = false;
        double pitch = 0;    // rad; 0 = level, positive = nose up
        bool crashed = false;
        double crashTimer = 0;
        int score = 0;
        // the jump in progress
        double takeoffT = 0;
        double maxHeight = 0;
        // feedback timers (s)
        double lastGain = 0;      // points of the last clean landing
        double gainTimer = 0;
        double hintTimer = 6;     // the control hints fade out
        // animation: suspension compression (0 = extended, 1 = bottomed) and
        // the rider, both reacting to the forces on the bike
        double suspF = 0;         // front suspension compression
        double suspR = 0;         // rear suspension compression
        double suspVF = 0;        // front spring velocity
        double suspVR = 0;        // rear spring velocity
        double riderLean = 0;     // rad, torso lean (+ = leaning back)
        double wheelAngle = 0;    // rad, the spinning spokes
        double prevVx = 0;        // for the rider's load transfer
        // the terrain under the bike, smoothed (px, y down) and its slope
        double groundY = 0;
        double slope = 0;
        bool hasGround = false;
    };

    struct Env
    {
        /** Screen y (px, down positive) of the ground at file time t. */
        std::function<double (double)> groundYAt;
        double pxPerSec = 100;   // the view's horizontal scale
        double fileDur = 0;      // the position wraps past this (0: never)
        double plotW = 800;      // the plot's size in px: the game's reference
        double plotH = 300;
        double viewSpan = 10;    // seconds the window covers: a tight zoom
                                 // shows raw wave wiggles, so crest launches
                                 // are suppressed there and the bike rides
    };

    // Tuning (fractions of plotW / plotH per second, rad).
    inline constexpr double kGravityF = 6.0;         // plotH / s^2
    inline constexpr double kAccelF = 0.24;          // plotW / s^2 (was 0.4: -40% speed)
    inline constexpr double kFrictionF = 0.3;        // plotW / s^2
    inline constexpr double kSlopeGravF = 0.5;       // of gravity along the slope,
                                                     // only when off the gas
    inline constexpr double kMaxSpeedF = 0.228;      // plotW / s (was 0.38: -40% speed)
    inline constexpr double kDipCurv = 0.25;        // px of dip curvature before the
                                                     // grip / crest rules kick in
    inline constexpr double kDipDrag = 6.0;         // 1/s of grip while straddling a dip
    inline constexpr double kLeanRate = 3.6;         // rad / s
    inline constexpr double kGroundLeanClamp = 0.7;  // rad of wheelie on the ground
    inline constexpr double kAirAssistRate = 2.0;    // rad / s of auto-levelling
    inline constexpr double kLandTolerance = 1.0;    // rad of mismatch allowed
    inline constexpr double kLaunchCurv = 2.0;       // px of crest to launch off
    inline constexpr double kLaunchMinSpeedF = 0.15; // plotW / s
    inline constexpr double kMaxLaunchVyF = 1.6;     // plotH / s
    inline constexpr double kLaunchBoost = 1.67;     // compensates for the -40% top
                                                     // speed so jumps stay big
    inline constexpr double kSuspSpring = 900.0;     // 1 / s^2 of the suspension
    inline constexpr double kSuspDamp = 50.0;        // 1 / s, slightly underdamped

    /** Points of a clean landing: the jump's length and its height. */
    double landingPoints (double lengthPx, double heightPx);

    /** One physics step. dt is clamped internally. */
    void step (State& s, double dt, const Controls& c, const Env& env);

    /** Draws the bike with its contact point at (x, y), pitched by the state. */
    void draw (juce::Graphics& g, const State& s, float x, float y);
}