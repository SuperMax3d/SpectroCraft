// SpectroCraft - frequency axes in 1/3 octaves and notes (see include/FrequencyMarks.h).
#include "FrequencyMarks.h"
#include "AxisScale.h"
#include "MusicSheet.h"   // midiToHz, hzToMidi, noteName

#include <algorithm>
#include <array>
#include <cmath>

namespace sc::axes
{

bool hasMarks (int freqUnits) { return freqUnits == kFreqThirdOctave || freqUnits == kFreqNotes; }

double thirdOctaveCentre (int n)
{
    static constexpr double mant[] = { 1.0, 1.25, 1.6, 2.0, 2.5, 3.15, 4.0, 5.0, 6.3, 8.0 };
    const int decade = n >= 0 ? n / 10 : -((9 - n) / 10);
    return mant[n - 10 * decade] * std::pow (10.0, decade);
}

double thirdOctaveBorder (int n) { return std::sqrt (thirdOctaveCentre (n) * thirdOctaveCentre (n + 1)); }

namespace
{
/** Lines under 5 px apart are not drawn; they are at full strength from 12 px. */
float fade (float px) { return std::clamp ((px - 5.0f) / 7.0f, 0.0f, 1.0f); }

/** The labels given a place so far: each keeps `gap` pixels to the others. */
struct Places
{
    float gap;
    std::vector<float> taken;
    bool take (float p)
    {
        for (const float t : taken)
            if (std::abs (t - p) < gap - 0.01f) return false;
        taken.push_back (p);
        return true;
    }
};

void thirdOctaves (std::vector<FreqMark>& out, double k, double lo, double hi,
                   const std::function<float (double)>& pos, float gap)
{
    const int first = (int) std::floor (10.0 * std::log10 (lo * k)) - 1, last = (int) std::ceil (10.0 * std::log10 (hi * k)) + 1;
    if (last - first > 400) return;
    auto border = [&] (int n) { return pos (thirdOctaveBorder (n) / k); };
    auto centred = [] (int n, int of) { return ((n - of) % 3 + 3) % 3 == 0; };   // 1 kHz is band 30: an octave's are the multiples of 3

    for (int n = first; n <= last; ++n)
    {
        const double f = thirdOctaveBorder (n) / k;
        if (f < lo || f > hi) continue;
        const float y = pos (f);
        float strength = fade (std::min (std::abs (border (n + 1) - y), std::abs (y - border (n - 1))));
        if (centred (n, 1))   // also the border of two octaves
            strength = std::max (strength, fade (std::min (std::abs (border (n + 3) - y), std::abs (y - border (n - 3)))));
        if (strength > 0.0f)
            out.push_back ({ f, true, false, strength, {}, 0.0, 0.0 });
    }

    Places places { gap, {} };
    for (const bool octaves : { true, false })
        for (int n = last; n >= first; --n)
        {
            const double f = thirdOctaveCentre (n) / k;
            if (centred (n, 0) != octaves || f < lo || f > hi || ! places.take (pos (f))) continue;
            FreqMark m;
            m.hz = f;
            m.line = false;
            m.minor = ! octaves;
            m.loHz = thirdOctaveBorder (n - 1) / k;
            m.hiHz = thirdOctaveBorder (n) / k;
            const double shown = thirdOctaveCentre (n);
            m.label = shown >= 1000.0 ? formatTickNumber (shown / 1000.0) + " kHz" : formatTickNumber (shown) + " Hz";
            out.push_back (std::move (m));
        }
}

void notes (std::vector<FreqMark>& out, double k, double lo, double hi,
            const std::function<float (double)>& pos, float gap)
{
    const double mLo = music::hzToMidi (lo * k), mHi = music::hzToMidi (hi * k);
    const int first = (int) std::ceil (mLo - 1e-6), last = (int) std::floor (mHi + 1e-6);
    if (last - first > 600) return;
    auto hz = [k] (double midi) { return music::midiToHz (midi) / k; };
    auto pitchClass = [] (int m) { return ((m % 12) + 12) % 12; };

    // C, then G, E, D and A, F and B, the sharps: evenly spread at every zoom.
    static const std::vector<std::vector<int>> tiers { { 0 }, { 7 }, { 4 }, { 2, 9 }, { 5, 11 }, { 1, 3, 6, 8, 10 } };
    Places places { gap, {} };
    std::vector<bool> named ((size_t) std::max (0, last - first + 1), false);
    for (const auto& tier : tiers)
        for (int m = last; m >= first; --m)
            if (std::find (tier.begin(), tier.end(), pitchClass (m)) != tier.end() && places.take (pos (hz (m))))
                named[(size_t) (m - first)] = true;

    int labels = 0;
    for (int m = first; m <= last; ++m)
    {
        const bool name = named[(size_t) (m - first)];
        const float y = pos (hz (m));
        const float room = std::min (std::abs (pos (hz (m + 1)) - y), std::abs (y - pos (hz (m - 1))));
        if (! name && fade (room) <= 0.0f) continue;
        FreqMark mark;
        mark.hz = hz (m);
        mark.minor = ! name || std::find (tiers.back().begin(), tiers.back().end(), pitchClass (m)) != tiers.back().end();   // a sharp
        mark.strength = name ? 1.0f : fade (room);
        if (name) { mark.label = music::noteName (m); ++labels; }
        out.push_back (std::move (mark));
    }
    if (labels > 2) return;

    // Two notes at most in view: the cents between them, so that the axis is never empty.
    for (const double step : { 50.0, 25.0, 10.0, 5.0, 2.0, 1.0, 0.5, 0.2, 0.1 })
    {
        if ((mHi - mLo) * 100.0 / step < 4.0) continue;
        for (double i = std::ceil (mLo * 100.0 / step - 1e-6); i * step <= mHi * 100.0 + 1e-6; ++i)
        {
            const double f = hz (i * step / 100.0);
            if (std::abs (std::remainder (i * step, 100.0)) < 1e-6 || ! places.take (pos (f))) continue;
            out.push_back ({ f, true, true, 1.0f, noteText (f * k), 0.0, 0.0 });
        }
        return;
    }
}
} // namespace

std::vector<FreqMark> frequencyMarks (int freqUnits, double scale, double loHz, double hiHz,
                                      const std::function<float (double)>& pos, float labelGap)
{
    std::vector<FreqMark> out;
    loHz = std::max (1.0, loHz);   // an axis from 0 Hz has no end of bands and octaves down there
    if (! (scale > 0.0) || ! std::isfinite (scale) || ! (hiHz > loHz)) return out;
    if (freqUnits == kFreqThirdOctave)  thirdOctaves (out, scale, loHz, hiHz, pos, labelGap);
    else if (freqUnits == kFreqNotes)   notes (out, scale, loHz, hiHz, pos, labelGap);
    return out;
}

void drawGridLine (juce::Graphics& g, float x0, float x1, float y, bool dashed, bool minor, float strength)
{
    if (! dashed)
    {
        g.setColour ((minor ? axisGridColour().darker (0.35f) : axisGridColour()).withMultipliedAlpha (strength));
        g.drawLine (x0, y, x1, y, 1.0f);
        return;
    }
    juce::RectangleList<float> dashes;
    for (float x = x0; x < x1; x += 7.0f)
        dashes.addWithoutMerging ({ x, y - 0.5f, std::min (4.0f, x1 - x), 1.0f });
    g.setColour (juce::Colours::white.withAlpha ((minor ? 0.16f : 0.275f) * strength));
    g.fillRectList (dashes);
}

} // namespace sc::axes
