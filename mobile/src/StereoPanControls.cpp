#include "StereoPanControls.h"
#include "MobileDocument.h"
#include "MobileStyle.h"
#include "PanLegend.h"

namespace scm
{
namespace
{
constexpr int kBoxH = 38, kLegendH = 38, kRowGap = 2, kInfoH = 22;
}

void StereoPanControls::Legend::paint (juce::Graphics& g)
{
    if (const auto map = document.stereoPan().map)
        sc::drawPanLegend (g, getLocalBounds(), *map, 13.0f);
}

StereoPanControls::StereoPanControls (MobileDocument& d, juce::PropertySet& p) : document (d), props (p), legend (d)
{
    document.setStereoPan (StereoPan::load (props));

    mapBox.addItem ("Stereo Pan: Off", 1);
    for (size_t i = 0; i < StereoPan::maps().size(); ++i)
        mapBox.addItem (StereoPan::maps()[i].second, (int) i + 2);
    sens.setup ("Pan Sens", StereoPan::kMinSens, StereoPan::kMaxSens, StereoPan::kSensStep, " x", 2, 84);
    spacing.setup ("Mic Spacing", StereoPan::kMinSpacingCm, StereoPan::kMaxSpacingCm, StereoPan::kSpacingStepCm, " cm", 1, 84);
    mapBox.onChange = sens.onValueChange = timeDiff.onClick = spacing.onValueChange = [this] { apply(); };

    for (auto* l : { &sensLabel, &spacingLabel }) l->setFont (style::font (15.0f));
    info.setFont (style::font (13.0f));
    info.setColour (juce::Label::textColourId, style::textDim);
    for (auto* c : std::initializer_list<juce::Component*> { &mapBox, &legend, &sensLabel, &sens, &timeDiff,
                                                             &spacingLabel, &spacing, &info })
        addAndMakeVisible (c);
    refresh();
}

void StereoPanControls::choose (std::optional<ColourMap> map)
{
    int id = 1;
    for (size_t i = 0; i < StereoPan::maps().size(); ++i)
        if (map == StereoPan::maps()[i].first) id = (int) i + 2;
    mapBox.setSelectedId (id, juce::sendNotificationSync);
}

void StereoPanControls::apply()
{
    const auto before = document.stereoPan();
    StereoPan p;
    if (const int i = mapBox.getSelectedId() - 2; juce::isPositiveAndBelow (i, (int) StereoPan::maps().size()))
        p.map = StereoPan::maps()[(size_t) i].first;
    p.sens = (float) sens.getValue();
    p.timeDiff = timeDiff.getToggleState();
    p.spacingCm = (float) spacing.getValue();
    if (p == before) return;
    document.setStereoPan (p);
    document.stereoPan().save (props);
    refresh();
    if (before.map.has_value() != p.map.has_value() && onHeightChanged) onHeightChanged();
    if (onChanged) onChanged();
}

void StereoPanControls::refresh()
{
    const auto p = document.stereoPan();
    int id = 1;
    for (size_t i = 0; i < StereoPan::maps().size(); ++i)
        if (p.map == StereoPan::maps()[i].first) id = (int) i + 2;
    mapBox.setSelectedId (id, juce::dontSendNotification);
    sens.setValue ((double) p.sens, juce::dontSendNotification);
    timeDiff.setToggleState (p.timeDiff, juce::dontSendNotification);
    spacing.setValue ((double) p.spacingCm, juce::dontSendNotification);
    spacing.setEnabled (p.timeDiff);
    spacingLabel.setEnabled (p.timeDiff);
    // The phase says the time difference without doubt up to c / 2d (SpectralEngine::timePan).
    const double limitHz = SpectralEngine::kSpeedOfSoundMs / (2.0 * p.spacingCm / 100.0);
    info.setText (p.timeDiff ? "Spaced microphones: the time difference is read up to " + juce::String (juce::roundToInt (limitHz)) + " Hz"
                             : juce::String ("Time Diff.: for two spaced microphones"), juce::dontSendNotification);
    for (auto* c : std::initializer_list<juce::Component*> { &legend, &sensLabel, &sens, &timeDiff, &spacingLabel, &spacing, &info })
        c->setVisible (p.map.has_value());
    legend.repaint();
}

int StereoPanControls::wantedHeight() const
{
    return document.stereoPan().map ? kBoxH + 4 + kLegendH + 4 + 3 * (style::kTouch + kRowGap) + kInfoH : kBoxH;
}

void StereoPanControls::resized()
{
    auto r = getLocalBounds();
    mapBox.setBounds (r.removeFromTop (kBoxH));
    r.removeFromTop (4);
    legend.setBounds (r.removeFromTop (kLegendH));
    r.removeFromTop (4);
    const int labelW = std::min (110, r.getWidth() / 3);
    const auto row = [&r] { auto b = r.removeFromTop (style::kTouch); r.removeFromTop (kRowGap); return b; };
    auto a = row();
    sensLabel.setBounds (a.removeFromLeft (labelW));
    sens.setBounds (a);
    timeDiff.setBounds (row());
    auto b = row();
    spacingLabel.setBounds (b.removeFromLeft (labelW));
    spacing.setBounds (b);
    info.setBounds (r.removeFromTop (kInfoH));
}
} // namespace scm
