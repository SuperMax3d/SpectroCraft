// SpectroCraft Mobile - the Stereo Pan display of a stereo file (issue #313):
// the desktop's two Stereo Pan colour maps and their adjustments (Spectral
// Controls: Pan Sens, Time Diff., the microphones' spacing), kept in the app's
// settings. The picture itself is SpectralEngine::renderPanToPixels.
#pragma once
#include <JuceHeader.h>
#include "Settings.h"
#include <array>
#include <cmath>
#include <optional>
#include <utility>

namespace scm
{
struct StereoPan
{
    /** The map stereo files are drawn with; nothing: one channel, as other files. */
    std::optional<ColourMap> map;
    float sens = 1.0f;         // Settings::panSens
    bool timeDiff = false;     // Settings::panTimeDiff
    float spacingCm = 20.0f;   // Settings::micSpacingCm

    // The desktop's ranges (SpectralControlsPanel).
    static constexpr double kMinSens = 0.05, kMaxSens = 4.0, kSensStep = 0.05;
    static constexpr double kMinSpacingCm = 1.0, kMaxSpacingCm = 100.0, kSpacingStepCm = 0.5;

    /** The two maps, under the desktop's names. */
    static const std::array<std::pair<ColourMap, const char*>, 2>& maps()
    {
        static const std::array<std::pair<ColourMap, const char*>, 2> list { {
            { ColourMap::PanPalette, "Stereo Pan (Classic hues)" },
            { ColourMap::PanRGB,     "Stereo Pan (Blue L, Green C, Red R)" },
        } };
        return list;
    }

    bool operator== (const StereoPan& o) const
    {
        return map == o.map && sens == o.sens && timeDiff == o.timeDiff && spacingCm == o.spacingCm;
    }

    /** Values in range, and no map but the two. */
    StereoPan checked() const
    {
        auto p = *this;
        if (p.map && ! isStereoPanMap (*p.map)) p.map.reset();
        p.sens = std::isfinite (sens) && sens > 0.0f ? juce::jlimit ((float) kMinSens, (float) kMaxSens, sens) : 1.0f;
        p.spacingCm = std::isfinite (spacingCm) && spacingCm > 0.0f
                          ? juce::jlimit ((float) kMinSpacingCm, (float) kMaxSpacingCm, spacingCm) : 20.0f;
        return p;
    }

    static StereoPan load (const juce::PropertySet& props)
    {
        StereoPan p;
        p.map = colourMapFromKey (props.getValue ("stereoPanMap"), ColourMap::Classic);   // Classic: checked() drops it
        p.sens = (float) props.getDoubleValue ("panSens", 1.0);
        p.timeDiff = props.getBoolValue ("panTimeDiff", false);
        p.spacingCm = (float) props.getDoubleValue ("micSpacingCm", 20.0);
        return p.checked();
    }

    void save (juce::PropertySet& props) const
    {
        props.setValue ("stereoPanMap", map ? colourMapKey (*map) : juce::String());
        props.setValue ("panSens", (double) sens);
        props.setValue ("panTimeDiff", timeDiff);
        props.setValue ("micSpacingCm", (double) spacingCm);
    }
};
} // namespace scm
