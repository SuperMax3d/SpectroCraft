// SpectroCraft Mobile - the Analyze tab's Level vs Time (issue #85): the level
// of the analysed range over time, flat (dB-SPL when calibrated in Pascal) or
// A-weighted (dB-A), computed by the desktop's sc::measures::timeCurve (its
// Amp vs Time "Z (flat)" / "A-weighted" levels), so both apps give the same
// numbers. Headless: tested in tests/MobileTests.cpp.
#pragma once
#include <JuceHeader.h>
#include "AudioEngine.h"
#include "Measures.h"
#include "ScaleCalibration.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace scm::analysis
{
struct LevelTimeCurve
{
    std::vector<double> t;      // seconds from the start of the range (frame centres)
    std::vector<double> db;     // level per frame, in `unit`
    juce::String unit;          // "dB-SPL" / "dB-A" / "dBFS" / "dBFS(A)" / "dBV(A)"...
    double leq = -300.0;        // the energetic mean over the range (Leq / LAeq)
    double maxDb = -300.0, minDb = -300.0;
    bool cancelled = false;
};

/** The level unit of the curve: the calibration's level unit ("dB-SPL",
    "dBV", "dB/g" or "dBFS"), A-weighted: "dB-A" for Pascal, else "(A)" added. */
inline juce::String levelTimeUnit (const ScaleCalibration* cal, int ch, bool aWeighted)
{
    const bool calibrated = cal != nullptr && cal->isCalibratedFor (ch);
    if (calibrated && cal->unit == ScaleCalibration::Unit::Pascal)
        return aWeighted ? "dB-A" : "dB-SPL";
    const juce::String base = calibrated ? cal->levelUnitLabel() : juce::String ("dBFS");
    return aWeighted ? base + "(A)" : base;
}

/** Leq of frame levels: 10 log10 of the mean power. */
inline double energeticMean (const std::vector<double>& db)
{
    if (db.empty()) return -300.0;
    double sum = 0.0;
    for (double v : db) sum += std::pow (10.0, v / 10.0);
    return 10.0 * std::log10 (std::max (1e-30, sum / (double) db.size()));
}

/** One channel's level over [t0, t1]: one point per 2048-point frame (at most
    2048 points over the range), each the frame's energetic level from every
    bin (sc::measures::LevelZ / LevelA), plus the calibration's offset. */
inline LevelTimeCurve levelOverTime (const AudioEngine& eng, int ch, double t0, double t1, bool aWeighted,
                                     const ScaleCalibration* cal,
                                     const sc::measures::ProgressFn& progress = {})
{
    LevelTimeCurve out;
    out.unit = levelTimeUnit (cal, ch, aWeighted);
    std::vector<sc::measures::CurveData> curves;
    if (! sc::measures::timeCurve (eng, { ch }, t0, t1, sc::measures::TrackMax, nullptr, curves, progress,
                                   aWeighted ? sc::measures::LevelA : sc::measures::LevelZ))
    {
        out.cancelled = true;
        return out;
    }
    if (curves.empty()) return out;
    const double offset = cal != nullptr && cal->isCalibratedFor (ch) ? cal->levelOffsetDb (ch) : 0.0;
    const auto& cd = curves.front();
    out.t.reserve (cd.x.size());
    out.db.reserve (cd.x.size());
    for (size_t i = 0; i < cd.x.size() && i < cd.ampDb.size(); ++i)
    {
        out.t.push_back (cd.x[i] - t0);
        out.db.push_back ((double) cd.ampDb[i] + offset);
    }
    if (! out.db.empty())
    {
        out.leq = energeticMean (out.db);
        const auto [mn, mx] = std::minmax_element (out.db.begin(), out.db.end());
        out.minDb = *mn;
        out.maxDb = *mx;
    }
    return out;
}
} // namespace scm::analysis
