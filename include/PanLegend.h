#pragma once
// SpectroCraft - the legend of the Stereo Pan colour maps (issue #97), drawn by
// Spectral Controls on the desktop and by the mobile app's Edit tab (issue #313).
#include <JuceHeader.h>
#include "Settings.h"
#include "SpectralEngine.h"
#include <algorithm>
#include <utility>

namespace sc
{
/** Two thinner bars with a small gap: the level on top (the brightness: black =
    bottom of the dB window, white = its top), the pan below (left .. right in
    the map's hues, at full level), with L / C / R on it when it is tall enough. */
inline void drawPanLegend (juce::Graphics& g, juce::Rectangle<int> area, ColourMap panMap, float fontHeight = 10.0f)
{
    const int gap = 2;
    const int topH = std::max (1, (area.getHeight() - gap) / 2);
    const auto levelBar = area.removeFromTop (topH);
    area.removeFromTop (gap);
    const auto panBar = area;
    const int w = std::max (1, levelBar.getWidth() - 1);
    for (int x = 0; x < levelBar.getWidth(); ++x)
    {
        g.setColour (juce::Colour::greyLevel ((float) x / (float) w));
        g.fillRect (levelBar.getX() + x, levelBar.getY(), 1, levelBar.getHeight());
    }
    const ColourMap map = isStereoPanMap (panMap) ? panMap : ColourMap::PanPalette;
    for (int x = 0; x < panBar.getWidth(); ++x)
    {
        const float pan = -1.0f + 2.0f * (float) x / (float) w;
        g.setColour (SpectralEngine::panColour (map, 1.0f, pan, 1.0f));
        g.fillRect (panBar.getX() + x, panBar.getY(), 1, panBar.getHeight());
    }
    if (panBar.getHeight() >= 9)
    {
        // L / C / R on the pan bar, white with a dark outline so they read on
        // every hue.
        g.setFont (juce::FontOptions (fontHeight, juce::Font::bold));
        const auto text = panBar.reduced (4, 0);
        for (const auto& [label, just] : { std::pair<const char*, juce::Justification> { "L", juce::Justification::centredLeft },
                                           { "C", juce::Justification::centred },
                                           { "R", juce::Justification::centredRight } })
        {
            g.setColour (juce::Colours::black.withAlpha (0.8f));
            g.drawText (label, text.translated (1, 1), just, false);
            g.setColour (juce::Colours::white);
            g.drawText (label, text, just, false);
        }
    }
}
} // namespace sc
