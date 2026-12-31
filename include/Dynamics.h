#pragma once
// SpectroCraft - Effects > Compressor / Limiter... (issue #323): the DSP.
//
// The static curve says what comes out for a level that comes in, in dB: a
// threshold, a ratio and a knee, or points placed by hand (any remapping:
// gates, expanders, upward compression). Then the make-up gain, the mix with
// the untouched signal and the limiter's ceiling: transferDb() is the whole of
// it, what the window's graph draws.
//
//   - Instant: no time response at all. Every sample is remapped by itself,
//     out = sign (in) x transfer (|in|): no attack, release, hold, look-ahead,
//     detector or link between channels; the limiter clips at its ceiling.
//   - Otherwise a detector follows the level: peak or RMS, of each channel by
//     itself, of the loudest one (linked, the stereo image stays) or of a key
//     channel, optionally filtered; the highest value from `hold` before to
//     `look-ahead` after each sample, smoothed by the attack (rising) and the
//     release (falling), both time constants (63 % of a step). The curve is read
//     at that level. The limiter is a second pass: the gain needed over the next
//     5 ms, released exponentially and averaged over 5 ms, so that no sample can
//     pass the ceiling and the gain never steps.
//
// Headless (no Application): the window is include/DynamicsWindow.h, the edit
// Application::applyDynamics. No delay is added: the look-ahead reads the file.
#include <JuceHeader.h>
#include <functional>
#include <vector>

namespace sc::dyn
{

/** A point of the hand-made curve, in dB relative to full scale. */
struct CurvePoint
{
    double in = 0.0, out = 0.0;
    bool operator== (const CurvePoint& o) const { return in == o.in && out == o.out; }
};

/** Levels are in dB relative to full scale (dBFS), times in ms. */
struct Params
{
    enum class Curve { Ratio, Points };
    enum class Detector { Peak, Rms };

    // The static curve
    Curve curve = Curve::Ratio;
    double threshold = -20.0;
    double ratio = 4.0;            // kInfiniteRatio and above: infinite (a limiter)
    double knee = 6.0;             // dB, centred on the threshold
    std::vector<CurvePoint> points;   // Curve::Points, by rising `in`
    double makeup = 0.0;           // dB
    bool autoMakeup = false;       // a full-scale input comes out at full scale
    double mix = 100.0;            // % of the processed signal

    // The time response
    bool instant = false;          // none: remap every sample's amplitude
    double attack = 10.0, hold = 0.0, release = 100.0, lookAhead = 0.0;
    bool autoRelease = false;      // short peaks recover fast, long loud passages slowly

    // The detector
    Detector detector = Detector::Peak;
    double rmsWindow = 20.0;       // ms
    bool linked = true;            // one gain for every channel, from the loudest
    int keyChannel = -1;           // the channel listened to (0-based), -1 = the changed ones
    double lowCut = 0.0, highCut = 0.0;   // Hz, 12 dB / octave, 0 = off

    // The limiter, last
    bool limiter = false;
    double ceiling = -1.0;
    double limiterRelease = 50.0;
    bool truePeak = false;         // the peaks between the samples too (4 x oversampled)

    bool operator== (const Params& o) const;
    bool operator!= (const Params& o) const { return ! (*this == o); }
};

// The range of every value (Params::clamped, the sliders, the AI commands).
constexpr double kMinLevelDb = -120.0, kMaxLevelDb = 60.0;   // threshold, points, ceiling
constexpr double kInfiniteRatio = 100.0;
constexpr double kMaxKneeDb = 40.0, kMaxMakeupDb = 60.0;
constexpr double kMaxAttackMs = 1000.0, kMaxReleaseMs = 10000.0, kMaxHoldMs = 1000.0, kMaxLookAheadMs = 100.0;
constexpr double kMinRmsMs = 0.1, kMaxRmsMs = 1000.0, kMaxCutHz = 200000.0;

/** The same settings with every value in its range, the points sorted (one per
    input level). */
Params clamped (Params p);

// ---------------------------------------------------------------- static curve

/** The curve alone (no make-up, mix or limiter): the output level for `inDb`.
    Points: straight lines between them; before the first one the gain stays,
    after the last one the last line goes on, at 0:1 to 1:1. */
double curveDb (const Params& p, double inDb);
/** The make-up gain in use: the typed one, or the automatic one. */
double makeupDb (const Params& p);
/** The processed signal, before the mix and the limiter: curve + make-up. */
double wetDb (const Params& p, double inDb);
/** Everything: curve, make-up, mix, ceiling. What Instant applies to every
    sample, what the time response settles to on a steady level. */
double transferDb (const Params& p, double inDb);
/** Nothing would change (1:1 curve, no make-up, limiter off, or no mix). */
bool isIdentity (const Params& p);
/** The ratio curve as points (the Points curve starts from the same shape). */
std::vector<CurvePoint> curveAsPoints (const Params& p, double loDb, double hiDb);

// ---------------------------------------------------------------- processing

/** Frames before the range the detector listens to first, so that the range
    starts with the gain the sound before it calls for. */
int64_t preRollFrames (const Params& p, double rate);
/** Frames after the range that can matter (the look-ahead). */
int64_t postRollFrames (const Params& p, double rate);

/** Applies the effect in place to frames [begin, end) of the `affected`
    channels. `channels` are all of them, `total` frames each: the detector may
    listen to a channel that is not changed, and to the frames around the range
    (pre-roll, look-ahead). */
void process (const std::vector<float*>& channels, int64_t total, int64_t begin, int64_t end, double rate,
              const std::vector<int>& affected, const Params& p);

/** What the window's level graph draws: per column of the range, the loudest
    input and output samples of the changed channels, and the gain at the
    loudest input sample; plus the share of the samples per input level. */
struct Overview
{
    struct Column { float inDb = -200.0f, outDb = -200.0f, gainDb = 0.0f; bool sound = false; };
    std::vector<Column> columns;
    std::vector<float> histogram;     // 1 dB per bin from kHistogramLoDb, the fullest bin = 1
    double peakInDb = -200.0, peakOutDb = -200.0, rmsInDb = -200.0, rmsOutDb = -200.0;
    double minGainDb = 0.0, maxGainDb = 0.0;   // over the columns with sound
    static constexpr double kHistogramLoDb = -120.0;
};
Overview overview (const std::vector<std::vector<float>>& in, const std::vector<std::vector<float>>& out,
                   const std::vector<int>& affected, int columns);

/** The highest level between the samples too (4 x oversampled), in dBFS. */
double truePeakDb (const float* x, int64_t n);

// ---------------------------------------------------------------- settings

/** The settings as the action step's / AI command's object, and back. A missing
    key keeps its default; false with a reason for a value of the wrong kind.
    Only the curve in use is written, unless `bothCurves` (the window's own
    settings and presets: switching the shape finds the other one again). */
juce::var toVar (const Params& p, bool bothCurves = false);
bool fromVar (const juce::var& v, Params& out, juce::String* err = nullptr);

struct Preset
{
    juce::String name;
    Params params;
};
/** The built-in presets: compressors, limiters, instant curves, a gate. */
const std::vector<Preset>& builtInPresets();
/** The user's presets as JSON text, and back (broken entries are skipped). */
juce::String serialisePresets (const std::vector<Preset>& presets);
std::vector<Preset> parsePresets (const juce::String& text);

} // namespace sc::dyn
