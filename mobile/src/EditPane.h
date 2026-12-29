// SpectroCraft Mobile - editing the selection (delete, change gain, undo) and
// the display settings (view layout, spectrogram range, channel).
#pragma once
#include <JuceHeader.h>
#include "TouchControls.h"
#include "AppContext.h"
#include "Settings.h"
#include "StereoPanControls.h"

namespace scm
{
class EditPane : public juce::Component, private juce::ChangeListener
{
public:
    explicit EditPane (AppContext&);
    ~EditPane() override;
    void paint (juce::Graphics&) override;
    void resized() override;

    std::function<void (int channel)> onChannelChanged;
    std::function<void (bool log)> onLogFrequencyChanged;
    std::function<void (FreqScale)> onFreqScaleChanged;
    std::function<void()> onDisplayChanged;   // dB range
    std::function<void()> onStereoPanChanged;   // the Stereo Pan map or its adjustments (issue #313)
    std::function<void()> onZoomToSelection;
    /** A crop was written to a new file: open it (the screen saves pending
        edits of the current file first). */
    std::function<void (const juce::File&)> onOpenFile;

    /** The spectrogram's display options (log / linear / mel, dB range). On the
        phone they are in the top bar's menu (issue #79) and Edit shows only
        the channel; the tablet keeps them here. */
    void showSpectrogramOptions (bool show);
    bool logFrequency() const { return axisBox.getSelectedId() == 1; }
    FreqScale freqScale() const
    {
        const int id = axisBox.getSelectedId();
        return id == 3 ? FreqScale::Mel : (id == 2 ? FreqScale::Linear : FreqScale::Log);
    }
    int displayRangeDb() const { return rangeBox.getSelectedId(); }
    /** As if chosen in Edit (the callbacks run). */
    void setLogFrequency (bool log) { axisBox.setSelectedId (log ? 1 : 2, juce::sendNotificationSync); }
    void setFreqScale (FreqScale sc)
    {
        const int id = sc == FreqScale::Mel ? 3 : (sc == FreqScale::Linear ? 2 : 1);
        axisBox.setSelectedId (id, juce::sendNotificationSync);
    }
    void setDisplayRangeDb (int db) { rangeBox.setSelectedId (db, juce::sendNotificationSync); }
    /** Stereo Pan (issue #313; stereo files): the map, or Off, as if chosen in Edit. */
    void setStereoPanMap (std::optional<ColourMap> map) { stereoPan.choose (map); }
    /** Scrolls to the Stereo Pan controls. */
    void showStereoPan();

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void refresh();

    AppContext& ctx;
    juce::Label selLabel;
    juce::TextButton selectAll { "Select all" }, zoomSel { "Zoom to selection" },
                     deleteButton { "Delete" }, undoButton { "Undo" }, redoButton { "Redo" },
                     cropButton { "Crop" }, cropNewButton { "Crop to new recording" },
                     gainButton { "Apply gain" };
    TouchSlider gain;
    juce::Label displayTitle { {}, "Display" };
    juce::ComboBox channelBox, axisBox, rangeBox;
    StereoPanControls stereoPan;
    juce::Viewport viewport;
    juce::Component content;
};
} // namespace scm
