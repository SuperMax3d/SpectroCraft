#pragma once
// SpectroCraft - the Stereo Pan Control panel (issue #247; Window > Stereo Pan
// Control since issue #285; stereo files): where the selected sound is, on a
// map in front of the listener, and moving it with keyframes. Headless (no
// Application, no component): the panel is include/PanControlWindow.h.
//
// The model: the two channels are two cardioid microphones `spacing` apart
// (20 cm by default, about a head's width; Settings::micSpacingCm since PR
// #290), left at x = -spacing / 2 pointing left, right
// at +spacing / 2 pointing right, like a head's ears (issue #285: a sound on
// the left is much louder in the left channel, so the Stereo Pan colour maps
// show it on the left). A source at P = (x, y) metres reaches each microphone
// after its distance over the speed of sound, with a level in 1 / distance
// times the microphone's pickup, 0.5 (1 + cos a) for a source at the angle a
// from its axis:
//
//     itd = (dR - dL) / c                          > 0: it reaches the left channel first
//     ild = 20 log10 ((gL / dL) / (gR / dR))       > 0: it is louder in the left channel
//
// Far away the level difference follows the angle alone: the Stereo Pan pan
// (R - L) / (R + L) is sin (angle), hard left (-90 degrees) fully left. Near
// the microphones the nearer one is louder still: that extra level gives the
// distance.
//
// Locating (the map's points): per STFT frame, over the selected cells, the
// time difference comes from the phase difference of the two channels (the
// peak of their phase-only cross-correlation, GCC-PHAT, within +-spacing / c)
// and the level difference from their energies. The point of the map whose
// model itd and ild best match them is the frame's place: both set the angle,
// the level difference beyond what the angle explains the distance (far
// away, nothing does). A sound panned by level only (no time difference)
// lands between the angle its level says and the centre its phase says.
// A narrow band above c / (2 spacing) (857 Hz at 20 cm) has several time
// differences that fit its phase: the level difference picks one.
//
// The distance is not always there to read (PR #290). Straight ahead the two
// channels are the same at any distance; hard to a side the time difference
// is the largest at any distance and the level difference reaches its
// +-kMaxIldDb limit. Where every distance along a direction fits about as
// well (Frame::nearest .. farthest far apart), a frame takes the distance of
// the frames around it that tell theirs (the nearest one before and after, in
// between in proportion to the time), within the distances that fit it; a
// sound that never tells its distance (straight ahead all along) is shown at
// the map's far edge.
//
// Moving (Apply): every selected cell of a frame is rendered again at the
// keyframes' place for its time - its energy kept, its phase centred on the
// cell's own, then the model's time difference and level ratio applied - so
// that locating the result gives that place back. Cells outside the spectral
// selection (when there is one) and outside the time range are left as they
// were: the change is added to the input (out = in + istft (new - old)).
// Keyframes are at a fraction of the range (0 = start, blue; 0.5 = middle,
// green; 1 = end, red); before the first one the sound is at the first one's
// place, after the last one at the last one's, in between on a straight line.
#include <JuceHeader.h>
#include "SpectralSelection.h"
#include <functional>
#include <string>
#include <vector>

namespace sc::panctl
{

constexpr double kSpeedOfSound = 343.0;   // m/s
constexpr double kMaxIldDb = 50.0;        // level differences are clamped to +-50 dB

/** The microphones' spacing and the map's reach, in metres. */
struct Geometry
{
    double spacing = 0.2;
    double maxDistance = 2.0;   // the map shows y in [0, maxDistance], x in [-maxDistance, maxDistance]
};

/** A place on the map, metres: x < 0 left, x > 0 right, y >= 0 in front. */
struct Point
{
    double x = 0.0, y = 1.0;
};

double itdOf (Point p, const Geometry& g);   // seconds
double ildOf (Point p, const Geometry& g);   // dB, clamped to +-kMaxIldDb
/** Angle in degrees (-90 hard left, 0 straight ahead, +90 hard right) and
    distance (metres) from the middle of the microphones; and back. */
double angleOf (Point p);
double distanceOf (Point p);
Point fromPolar (double angleDeg, double distance);
/** The point kept on the map: y >= 0, within maxDistance of the middle, at
    least 2 cm from each microphone. */
Point clampToMap (Point p, const Geometry& g);

/** The map's point whose itd and ild best match (a grid search; the time
    difference counts `itdWeight` x, 0 when the phase says nothing). */
Point locate (double itd, double ildDb, double itdWeight, const Geometry& g);

/** The colour of a moment: blue at the start (0), green in the middle (0.5),
    red at the end (1). */
juce::Colour timeColour (double u);

struct Keyframe
{
    double u = 0.0;   // 0 = the range's start .. 1 = its end
    Point p;
};
/** Sorted by u, each u in [0, 1]; keyframes closer than 1e-6 keep the last one. */
std::vector<Keyframe> normalised (std::vector<Keyframe> k);
/** The place at u (see the file comment); {0, 1} without keyframes. */
Point targetAt (const std::vector<Keyframe>& keys, double u);

/** One located STFT frame. */
struct Frame
{
    double t = 0.0;       // its centre, seconds (file time)
    double u = 0.0;       // the same as a fraction of the range
    Point p;
    double itd = 0.0, ildDb = 0.0;
    double level = 0.0;   // its selected energy, dB (relative)
    /** The distances (metres) along its direction whose places fit its
        differences about as well as its best place (PR #290): far apart, the
        differences do not tell the distance, and `p` takes the distance of the
        frames around it that do. */
    double nearest = 0.0, farthest = 0.0;
    bool valid = false;   // false: silent, nothing selected
};

/** The analysed / processed part of a file. */
struct Range
{
    double start = 0.0, end = 0.0;   // seconds (file time)
};

struct AnalyseParams
{
    int fftSize = 2048;
    Geometry geo;
    int maxFrames = 1200;          // fewer frames than this over a long range (the hop grows)
    double silenceDb = 50.0;       // frames this far under the loudest one are silent
    double minFreq = 40.0;         // Hz; lower cells are left out of the location
};

/** Reads `count` samples of both channels from file sample `start` on (zeros
    where there is no sample). */
using Reader = std::function<void (int64_t start, int count, float* left, float* right)>;

/** Locates the selected sound frame by frame, reading only the frames it
    looks at (a long range is not loaded whole). `mask` = a spectral selection
    (nullptr or empty: every frequency). False with *err on a bad input. */
bool analyse (const Reader& read, double rate, Range range, const SpectralSelection* mask,
              const AnalyseParams& p, std::vector<Frame>& out, std::string* err = nullptr);
/** The same over the left and right samples `lr`, from file time `t0` on. */
bool analyse (const std::vector<std::vector<float>>& lr, double rate, double t0, Range range,
              const SpectralSelection* mask, const AnalyseParams& p, std::vector<Frame>& out,
              std::string* err = nullptr);

struct ProcessParams
{
    std::vector<Keyframe> keys;
    int fftSize = 2048;
    Geometry geo;
};

/** Moves the selected sound to the keyframes' places (see the file comment).
    `lr` as for analyse(); `out` gets the two channels, the input's length.
    False with *err on a bad input or no keyframe; `progress` (0..1) returns
    false to cancel (*err = "cancelled"). */
bool process (const std::vector<std::vector<float>>& lr, double rate, double t0, Range range,
              const SpectralSelection* mask, const ProcessParams& p, std::vector<std::vector<float>>& out,
              std::string* err = nullptr, const std::function<bool (double)>& progress = nullptr);

/** Renders a source at p into two channels (a fractional delay and a gain in
    1 / distance per microphone, the farther one delayed): test signals and the
    model's check. */
std::vector<std::vector<float>> placeSource (const std::vector<float>& mono, double rate, Point p, const Geometry& g);

/** Keyframes as JSON and back (the panel remembers them); broken text gives none. */
juce::String serialise (const std::vector<Keyframe>& keys);
std::vector<Keyframe> parse (const juce::String& json);

// ---- The map's right-click menu (issue #285) --------------------------------
// Copy Data / Copy Keyframes write tab-separated text with a header row (a
// spreadsheet such as Excel pastes it into cells); Paste Keyframes reads it
// back. Numbers use a decimal point.

/** Copy Data: the located moments, one row each: Time (s), Position (0 =
    start .. 1 = end), Angle (deg), Distance (m), X (m), Y (m), Level (dB, 0 =
    the loudest), Time difference (ms), Level difference (dB). Silent moments
    are left out. */
juce::String framesToTsv (const std::vector<Frame>& frames);
/** Copy Keyframes: Position, Time (s) (in `range`), Angle (deg), Distance (m),
    X (m), Y (m). */
juce::String keyframesToTsv (const std::vector<Keyframe>& keys, Range range);
/** Paste Keyframes: rows of tab-, semicolon- or comma-separated values (a
    decimal comma is read too when the values are separated by tabs or
    semicolons). The columns are found by their titles (Position, Time, Angle,
    Distance, X, Y; the title row is optional): a place is X and Y, else Angle
    and Distance; a moment is Position, else Time within `range`. Without
    titles, Copy Keyframes' order, or Position, Angle, Distance for three
    columns. Rows that say no moment or no place are skipped. Empty (with
    *why) when nothing could be read. */
std::vector<Keyframe> keyframesFromText (const juce::String& text, Range range, const Geometry& g,
                                         juce::String* why = nullptr);

/** A named set of keyframes (Store Preset; the Presets submenu). Their moments
    are fractions of the range, so a preset fits any range. */
struct Preset
{
    juce::String name;
    std::vector<Keyframe> keys;
};
/** Presets as JSON and back (kept in the settings, key "pan_control_presets"),
    sorted by name; broken text gives none. */
juce::String serialisePresets (const std::vector<Preset>& presets);
std::vector<Preset> parsePresets (const juce::String& json);
/** Adds a preset, or replaces the one with the same name (case ignored).
    False for an empty name or no keyframe. */
bool storePreset (std::vector<Preset>& presets, const juce::String& name, const std::vector<Keyframe>& keys);

} // namespace sc::panctl
