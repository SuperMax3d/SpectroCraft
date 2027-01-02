// SpectroCraft Mobile - shared spectrogram frequency-range resolution and persistence.
#pragma once
#include <JuceHeader.h>
#include "AnalysisRange.h"
#include "Settings.h"
#include <algorithm>
#include <cmath>

namespace scm::spectro_range
{
struct Range
{
    double lo = 20.0;
    double hi = 24000.0;
};

inline double minAllowedHz (FreqScale scale) noexcept
{
    return scale == FreqScale::Mel ? 0.0 : 1.0;
}

inline double defaultLowHz (FreqScale scale, double nyquistHz) noexcept
{
    return scale == FreqScale::Mel ? 0.0 : analysis::wholeRangeLowHz (nyquistHz);
}

/** Orders [lo, hi] and applies the pane's floor, minimum span and Log ratio
    constraints for a file with the given Nyquist frequency. */
inline Range clampRange (FreqScale scale, double lo, double hi, double nyquistHz) noexcept
{
    if (hi < lo) std::swap (lo, hi);
    const double floorHz = minAllowedHz (scale);
    const double span = analysis::narrowestSpanHz (nyquistHz, 10.0);   // issue #229: low sample rates too
    lo = juce::jlimit (floorHz, std::max (floorHz, nyquistHz - span), lo);
    hi = juce::jlimit (lo + span, std::max (lo + span, nyquistHz), hi);
    if (scale == FreqScale::Log && hi / std::max (1.0, lo) < 1.2)
        hi = std::min (nyquistHz, std::max (1.0, lo) * 1.2);
    return { lo, hi };
}

/** Live scale switch: maps an active [curLo, curHi] range from `prev` to `next`. */
inline Range rangeForScaleChange (FreqScale prev, FreqScale next,
                                  double curLo, double curHi, double nyquistHz) noexcept
{
    if (prev == next) return { curLo, curHi };
    const double logDefLo = analysis::wholeRangeLowHz (nyquistHz);
    if (next == FreqScale::Mel)
    {
        if (curLo <= 1.0 + 1e-6 || std::abs (curLo - logDefLo) <= 1e-6)
            return { 0.0, curHi };
        return { curLo, curHi };
    }
    if (prev == FreqScale::Mel && curLo < 1.0)
    {
        const double span = analysis::narrowestSpanHz (nyquistHz, 10.0);
        return clampRange (next, lowHzAfterMel (next, curHi, logDefLo, span), curHi, nyquistHz);
    }
    return { curLo, curHi };
}

/** Persists an explicit user-chosen frequency range (axis menu / double-tap,
    never transient pinch zoom). Low-rate files (issue #229) leave saved audio
    preferences untouched.
    Sentinels:
      spectroMinHz == -1.0 : scale default low Hz (20 Hz in Log/Linear, 0 Hz in Mel)
      spectroMinHz ==  0.0 : Mel 0 Hz floor (kept distinct from -1.0 so Mel -> Linear
                             restores 1 Hz while a fresh/ordinary Linear view keeps 20 Hz)
      spectroMaxHz ==  0.0 : file's Nyquist frequency */
inline void saveChosenRange (juce::PropertySet& props, FreqScale scale,
                             double lo, double hi, double nyquistHz)
{
    if (nyquistHz < analysis::kLowRateNyquistHz) return;
    const bool isDefaultLo = std::abs (lo - defaultLowHz (scale, nyquistHz)) < 0.5;
    const double savedLo = isDefaultLo ? (scale == FreqScale::Mel ? 0.0 : -1.0) : lo;
    props.setValue ("spectroMinHz", savedLo);
    props.setValue ("spectroMaxHz", hi >= nyquistHz - 0.5 ? 0.0 : hi);
}

/** Persists a scale choice without storing transient pinch-zoom bounds.
    When switching directly from Mel's 0 Hz floor to Linear on an audio file,
    promotes a generic default-low sentinel (-1) to 0.0 so reopening in Linear
    matches the live 1 Hz fallback; when leaving Log's normal default low for
    Linear, clears a leftover 0.0 back to -1.0 so ordinary Linear keeps 20 Hz. */
inline void saveScaleChoice (juce::PropertySet& props, FreqScale prev, FreqScale next,
                             double prevLo, double nyquistHz)
{
    props.setValue ("spectroFreqScale", freqScaleKey (next));
    if (nyquistHz < analysis::kLowRateNyquistHz) return;
    const double savedLo = props.getDoubleValue ("spectroMinHz", -1.0);
    if (prev == FreqScale::Mel && next == FreqScale::Linear && prevLo < 1.0 && savedLo < 0.0)
    {
        props.setValue ("spectroMinHz", 0.0);
    }
    else if (prev == FreqScale::Log && next == FreqScale::Linear
             && savedLo >= 0.0 && savedLo < 1.0
             && std::abs (prevLo - analysis::wholeRangeLowHz (nyquistHz)) <= 1e-6)
    {
        props.setValue ("spectroMinHz", -1.0);
    }
}

/** Resolves the persisted frequency range for a newly opened file using the
    same fallback and clamping rules as live scale switching. */
inline Range restoreRange (const juce::PropertySet& props, FreqScale scale, double nyquistHz) noexcept
{
    const double defLo = defaultLowHz (scale, nyquistHz);
    if (nyquistHz < analysis::kLowRateNyquistHz)   // an accelerometer take (issue #229): its whole range
        return clampRange (scale, defLo, nyquistHz, nyquistHz);

    const double savedLo = props.getDoubleValue ("spectroMinHz", -1.0);
    const double savedHi = props.getDoubleValue ("spectroMaxHz", 0.0);
    const double targetHi = savedHi > 0.0 ? std::min (savedHi, nyquistHz) : nyquistHz;
    const double logDefLo = analysis::wholeRangeLowHz (nyquistHz);
    const double span = analysis::narrowestSpanHz (nyquistHz, 10.0);

    double lo = defLo;
    if (savedLo < 0.0)
    {
        // Generic default-low sentinel (-1): preserve normal defaults (0 Hz Mel,
        // 20 Hz Log/Linear), falling back to 1 Hz when the saved upper bound is
        // too narrow to sit comfortably above logDefLo.
        if (scale == FreqScale::Mel)
            lo = 0.0;
        else
            lo = (targetHi >= std::max (logDefLo + span, logDefLo * 2.0)) ? logDefLo : 1.0;
    }
    else if (savedLo < 1.0)
    {
        // Saved Mel 0 Hz floor: apply the exact live Mel-exit rule.
        lo = (scale == FreqScale::Mel) ? 0.0 : lowHzAfterMel (scale, targetHi, logDefLo, span);
    }
    else
    {
        // Explicit custom minimum.
        lo = savedLo;
    }

    return clampRange (scale, lo, targetHi, nyquistHz);
}
} // namespace scm::spectro_range
