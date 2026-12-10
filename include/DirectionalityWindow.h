#pragma once
// SpectroCraft - Effects > Directionality Extractor... (issue #185; stereo
// files only): the directions to extract on the pan axis, presets, the
// output (a new file with one track per direction, or new tracks added to the
// file), then the extraction on a worker thread with a cancellable progress
// dialog (sc::dir::extract, include/Directionality.h).
//
// The pan axis looks like the Spectral Controls' legend of the Stereo Pan
// colour maps (issue #97): left to right in the map's hues, L / C / R. Under
// it, one lane per direction shows its weight as a trapezoid with four
// handles - 0% Start, 100% Start, 100% End, 0% End - dragged with the mouse
// (a point pushes its neighbours along; the body moves the whole range).
#include <JuceHeader.h>
#include "Directionality.h"
#include <atomic>
#include <functional>
#include <memory>
#include <vector>

class Application;

namespace sc::dir
{

/** The pan axis and the directions' lanes. */
class PanRangesEditor : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit PanRangesEditor (Application& app);

    void setRanges (const std::vector<Range>& r);
    const std::vector<Range>& ranges() const noexcept { return ranges_; }
    int selected() const noexcept { return selected_; }
    void setSelected (int i);
    /** Moves point `which` (0 = 0% Start, 1 = 100% Start, 2 = 100% End,
        3 = 0% End) of range `index` to `pan`; the others are pushed along to
        keep the order. */
    void setPoint (int index, int which, double pan);
    /** Called after any change of the ranges or of the selection. */
    std::function<void()> onChange;

    /** Geometry (for the tests and the mouse): the pan bar, a lane, and the
        x of a pan position / the pan position of an x. */
    juce::Rectangle<int> panBarBounds() const;
    juce::Rectangle<int> laneBounds (int index) const;
    float xOfPan (double pan) const;
    double panOfX (float x) const;
    /** The handle under p: {range, point}, point -1 = the body; {-1, -1} = none. */
    std::pair<int, int> hitTest (juce::Point<int> p) const;

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;

    static constexpr int kBarH = 22, kLabelH = 14, kLaneH = 30, kLaneGap = 4;
    /** The height that shows the bar and `lanes` lanes. */
    static int heightFor (int lanes) { return kLabelH + kBarH + 6 + std::max (1, lanes) * (kLaneH + kLaneGap); }

private:
    Application& app;
    std::vector<Range> ranges_;
    int selected_ = -1;
    int dragRange_ = -1, dragPoint_ = -2;
    double dragOffset_ = 0.0;   // body drags: pan under the mouse minus zeroStart
    juce::Colour colourOf (const Range& r) const;
    void changed();
};

/** The window's content, on its own so the tests can drive it. */
class DirectionalityView : public juce::Component
{
public:
    explicit DirectionalityView (Application& app);

    PanRangesEditor& editor() noexcept { return editor_; }
    Params params() const;
    /** 1 = a new file (one track per direction), 3 = added as new tracks
        (Application::applyStemSeparationResult's modes). */
    int outputMode() const;
    void setOutputMode (int mode);
    void applyPreset (Preset p);
    /** Adds a direction (the centre, soft edges) / removes the selected one. */
    void addDirection();
    void removeDirection();
    /** The selected direction's name and points as typed in the fields
        (percent: -100 = hard left, 0 = centre, 100 = hard right). */
    void setSelectedName (const juce::String& name);
    juce::String fieldText (int which) const;   // 0..3: the four points
    void setFieldText (int which, const juce::String& text);   // as typed, then Enter
    juce::String rangeText() const { return range_.getText(); }
    void setStatus (const juce::String& s) { status_.setText (s, juce::dontSendNotification); }
    juce::String statusText() const { return status_.getText(); }
    /** Re-reads the active document (stereo or not, selection, rate). */
    void refresh();
    /** Saves the settings (key "directionality_params"). */
    void remember() const;

    std::function<void()> onExtract, onClose;
    juce::Button& extractButton() noexcept { return extract_; }
    void resized() override;
    void paint (juce::Graphics& g) override;

private:
    Application& app;
    PanRangesEditor editor_;
    juce::ComboBox preset_, fft_, output_;
    juce::TextButton add_ { "Add Direction" }, remove_ { "Remove" };
    juce::TextEditor name_;
    juce::TextEditor points_[4];
    juce::Label pointLabels_[4];
    juce::Label nameLabel_, presetLabel_, fftLabel_, outputLabel_, help_, range_, status_;
    juce::TextButton extract_ { "Extract" }, close_ { "Close" };
    void syncFields();
    void commitField (int which);
    void load();
};

/** Pan position <-> the fields' percent text ("-100" .. "100"). */
juce::String percentText (double pan);
bool parsePercent (const juce::String& text, double& pan);

} // namespace sc::dir

class DirectionalityWindow : public juce::DocumentWindow
{
public:
    explicit DirectionalityWindow (Application& app);
    ~DirectionalityWindow() override;
    void userTriedToCloseWindow() override;
    void closeButtonPressed() override;
    /** Set by MainWindow to release the window (closed by X or Close). */
    std::function<void()> onCloseRequested;
    sc::dir::DirectionalityView& view() noexcept { return *view_; }
    /** Runs the extraction as set in the view (the Extract button). */
    void start();
    bool isRunning() const noexcept { return running_; }

private:
    Application& app;
    std::unique_ptr<sc::dir::DirectionalityView> view_;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>> (true);
    bool running_ = false;
};
