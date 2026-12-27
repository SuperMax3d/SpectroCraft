// SpectroCraft Mobile - the Stereo Pan display's controls (issue #313), in the
// Edit tab while the file is stereo: the map (or Off), and with a map its
// legend and the desktop's adjustments (Pan Sens, Time Diff., Mic Spacing).
#pragma once
#include <JuceHeader.h>
#include "StereoPan.h"
#include "TouchControls.h"

namespace scm
{
class MobileDocument;

class StereoPanControls : public juce::Component
{
public:
    /** Gives the document the display kept in `props`. */
    StereoPanControls (MobileDocument&, juce::PropertySet& props);

    /** Off (nothing) or one of StereoPan::maps(), as if picked in the box. */
    void choose (std::optional<ColourMap> map);

    /** The display changed: draw the spectrogram again. */
    std::function<void()> onChanged;
    /** A map was picked or turned off: wantedHeight() changed. */
    std::function<void()> onHeightChanged;

    /** The height for what is shown now (the box alone while Off). */
    int wantedHeight() const;

    void resized() override;

    // the controls (tests)
    juce::ComboBox mapBox;
    TouchSlider sens, spacing;
    juce::ToggleButton timeDiff { "Time Diff." };

private:
    class Legend : public juce::Component
    {
    public:
        explicit Legend (MobileDocument& d) : document (d) { setInterceptsMouseClicks (false, false); }
        void paint (juce::Graphics&) override;
    private:
        MobileDocument& document;
    };

    void apply();
    void refresh();

    MobileDocument& document;
    juce::PropertySet& props;
    Legend legend;
    juce::Label sensLabel { {}, "Pan Sens" }, spacingLabel { {}, "Mic Spacing" }, info;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StereoPanControls)
};
} // namespace scm
