#pragma once
// SpectroCraft - the Configuration panel (issues #234, #246; Window > Configuration,
// dock panel "config"): closed for a new user, floating the first time it is
// opened (no group of its own), then wherever the user leaves it. One row per
// option of sc::look::options() (include/Appearance.h): an opacity (a slider,
// 0 % invisible .. 100 % opaque; the sliders come first, issue #246) or a
// colour (a swatch that opens a colour picker), each with its own Reset, and
// Reset All. Every change goes through onChange at once
// (MainWindow sets it, saves it and repaints): the views only read the
// colours while they paint, so nothing is recomputed.
#include <JuceHeader.h>
#include "Appearance.h"
#include <functional>
#include <memory>
#include <vector>

class ConfigurationPanel : public juce::Component
{
public:
    ConfigurationPanel();
    ~ConfigurationPanel() override;

    /** Called with the new appearance after every change. */
    std::function<void (const sc::look::Appearance&)> onChange;

    /** Re-reads sc::look::get() into the rows. */
    void refresh();
    /** What the rows show. */
    const sc::look::Appearance& appearance() const noexcept { return look_; }

    /** As the user would (tests): a colour or an opacity (0..1) by option id. */
    bool setColour (const juce::String& id, juce::Colour c);
    bool setOpacity (const juce::String& id, float amount);
    void resetOption (const juce::String& id);
    void resetAll();
    int numRows() const noexcept { return (int) rows_.size(); }
    /** The row's component (tests: its place, its swatch / slider). */
    juce::Component* rowFor (const juce::String& id) const;

    void resized() override;
    void paint (juce::Graphics& g) override;

private:
    struct Row;
    sc::look::Appearance look_;
    juce::Viewport viewport_;
    juce::Component content_;
    juce::Label title_;
    std::vector<std::unique_ptr<Row>> rows_;
    juce::TextButton resetAll_ { "Reset All" };
    void changed();
    void layoutContent();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ConfigurationPanel)
};
