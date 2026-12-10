#pragma once
// SpectroCraft - Effects > Directionality Extractor... (issue #185): the sound
// of a stereo file that comes from chosen directions, by the spectral stereo
// pan principle. Every time-frequency cell of the STFT has a pan position,
// the same one the Stereo Pan colour maps show (issue #97):
//
//     pan = (|R| - |L|) / (|L| + |R|)      -1 = hard left, 0 = centre, +1 = hard right
//
// A direction is a range of that axis with soft edges, set by four points:
// 0% start, 100% start, 100% end, 0% end. A cell's weight is 0 outside
// [0% start, 0% end], 1 inside [100% start, 100% end] and a straight ramp in
// between. Each direction gives one mono track: the cells' mono estimate
// (|L| L + |R| R) / (|L| + |R|) - the louder channel's sound for a source on
// one side, the common sound for a centred one - times their weight. Ranges
// may overlap; directions whose weights add up to 1 everywhere (the presets
// with two or three directions) add back up to that mono estimate.
//
// Headless (no Application): the window is include/DirectionalityWindow.h.
#include <JuceHeader.h>
#include <functional>
#include <string>
#include <vector>

namespace sc::dir
{

/** One direction: a name and its four points on the pan axis (-1 .. +1),
    zeroStart <= fullStart <= fullEnd <= zeroEnd. */
struct Range
{
    juce::String name;
    double zeroStart = -1.0;   // "0% Start": the weight starts rising here
    double fullStart = -1.0;   // "100% Start": full weight from here
    double fullEnd = 1.0;      // "100% End": full weight up to here
    double zeroEnd = 1.0;      // "0% End": the weight is back to 0 here

    bool operator== (const Range& o) const
    {
        return name == o.name && zeroStart == o.zeroStart && fullStart == o.fullStart
               && fullEnd == o.fullEnd && zeroEnd == o.zeroEnd;
    }
};

/** The four points in order and inside [-1, 1] (a point moved past its
    neighbour pushes it along). */
Range normalised (Range r);

/** The weight of a cell at `pan` (0 .. 1). */
double weight (const Range& r, double pan);

enum class Preset { leftOnly = 0, rightOnly, leftRight, leftCentreRight };
/** "Left only", "Right only", "Left / Right", "Left / Center / Right". */
juce::StringArray presetNames();
std::vector<Range> preset (Preset p);

/** The pan position of a cell from its channels' magnitudes (0 when both are 0). */
inline double panOf (double magL, double magR)
{
    const double s = magL + magR;
    return s > 1e-20 ? (magR - magL) / s : 0.0;
}

struct Params
{
    std::vector<Range> ranges;
    int fftSize = 4096;   // STFT window (samples, a power of two); hop = fftSize / 4
};

/** `in` = the two channels (left, right), same length; `out` gets one channel
    per range, the input's length. `progress` (0..1) returns false to cancel
    (then *err = "cancelled"). False with *err on a bad input. */
bool extract (const std::vector<std::vector<float>>& in, double rate, const Params& p,
              std::vector<std::vector<float>>& out, std::string* err = nullptr,
              const std::function<bool (double)>& progress = nullptr);

/** JSON text of a list of directions (the window remembers them) and back;
    broken text gives an empty list. */
juce::String serialise (const std::vector<Range>& ranges);
std::vector<Range> parse (const juce::String& json);

} // namespace sc::dir
