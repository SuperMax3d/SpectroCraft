#pragma once
// SpectroCraft - Effects > Stereo Pan Control... (issue #247; stereo files):
// where the selected sound is, on a map in front of the listener, and moving
// it with keyframes. Headless (no Application, no component): the window is
// include/PanControlWindow.h.
//
// The model: the two channels are two microphones `spacing` apart (20 cm, about
// a head's width), left at x = -spacing / 2, right at +spacing / 2, looking
// towards +y. A source at P = (x, y) metres reaches each microphone after its
// distance over the speed of sound and with a level in 1 / distance:
//
//     itd = (dR - dL) / c         > 0: it reaches the left channel first
//     ild = 20 log10 (dR / dL)    > 0: it is louder in the left channel
//
// Locating (the map's points): per STFT frame, over the selected cells, the
// time difference comes from the phase difference of the two channels (the
// peak of their phase-only cross-correlation, GCC-PHAT, within +-spacing / c)
// and the level difference from their energies. The point of the map whose
// model itd and ild best match them is the frame's place: the phase mostly
// sets the angle, the level difference the distance (far away, the levels
// barely differ). A sound panned by level only (no time difference) lands
// near the louder side's microphone, the nearer the louder that side.
// Straight ahead the two channels are the same at any distance: such a sound
// is shown at the map's far edge.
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
constexpr double kMaxIldDb = 30.0;        // level differences are clamped to +-30 dB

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

/** Keyframes as JSON and back (the window remembers them); broken text gives none. */
juce::String serialise (const std::vector<Keyframe>& keys);
std::vector<Keyframe> parse (const juce::String& json);

} // namespace sc::panctl
