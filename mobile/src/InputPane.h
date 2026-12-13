// SpectroCraft Mobile - choosing the input: a microphone (built-in, USB,
// Bluetooth), mono / stereo and the sample rate; or, issue #229, the phone's
// accelerometer (3 channels, X, Y, Z, at a rate the sensor can deliver: its
// fastest common rate is suggested).
#pragma once
#include <JuceHeader.h>
#include "AppContext.h"

namespace scm
{
class InputPane : public juce::Component
{
public:
    explicit InputPane (AppContext&);
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();
    std::function<void()> onInputChanged;

private:
    void choose (int index, bool byUser = true);
    void chooseAccelerometer();
    void showAccelerometerRates();

    AppContext& ctx;
    juce::Label title { {}, "Input" }, status, note;
    juce::OwnedArray<juce::TextButton> choices;
    juce::StringArray ids;
    // The MVX2U is chosen when it shows up (at launch or plugged in), once:
    // another input picked while it stays plugged in is kept.
    bool adapterSeen = false;
    bool rateRestored = false;   // the saved sample rate was applied once
    juce::ComboBox channelsBox, rateBox;
    // the accelerometer's channels (fixed) and rates (issue #229)
    juce::Label axesLabel { {}, "3 (X, Y, Z)" };
    juce::ComboBox accelRateBox;
    std::vector<double> accelRates;
    // Where the sound plays (generator, playback): iOS shows the system's
    // picker (speaker, AirPods, AirPlay); elsewhere a list of output devices.
    juce::Label outputLabel { {}, "Listen on" }, outputName;
    std::unique_ptr<juce::Component> outputPicker;
    juce::ComboBox outputBox;
    juce::Label channelsLabel { {}, "Channels" }, rateLabel { {}, "Sample rate" };
    juce::Viewport viewport;
    juce::Component content;
};
} // namespace scm
