#pragma once
// SpectroCraft - Effects > Stereo Pan Control... (issue #247; stereo files):
// the window. A map in front of the listener shows where the selected sound
// is, one point per moment coloured by time (blue at the start of the range,
// green in the middle, red at the end; sc::panctl::analyse). Under it the
// colour bar is the time axis: a click on it picks a moment, a click on the
// map then puts a keyframe there - the sound will be at that place at that
// moment instead of where it was. Before the first keyframe and after the
// last one the sound stays at their places; between two it goes in a straight
// line. Apply moves it (Application::applyStereoPanControl, one undo step);
// only the spectral selection's frequencies move when there is one.
// The range is the time selection (a spectral selection's time span), or the
// whole file without one. The DSP: include/PanControl.h.
#include <JuceHeader.h>
#include "PanControl.h"
#include <functional>
#include <memory>
#include <vector>

class Application;

namespace sc::panctl
{

/** The map: x left / right, y in front, metres; the microphones at the
    bottom centre. */
class MapView : public juce::Component, public juce::SettableTooltipClient
{
public:
    MapView();

    void setGeometry (const Geometry& g) { geo_ = g; repaint(); }
    const Geometry& geometry() const noexcept { return geo_; }
    void setFrames (std::vector<Frame> f) { frames_ = std::move (f); repaint(); }
    const std::vector<Frame>& frames() const noexcept { return frames_; }
    void setKeyframes (const std::vector<Keyframe>& k, int selected) { keys_ = k; selected_ = selected; repaint(); }
    void setMoment (double u) { moment_ = u; repaint(); }

    /** The plot's rectangle and the map <-> screen mapping. */
    juce::Rectangle<float> plotBounds() const;
    juce::Point<float> toScreen (Point p) const;
    Point toMap (juce::Point<float> s) const;
    /** The keyframe whose marker is under s, -1. */
    int keyframeAt (juce::Point<float> s) const;
    /** The located frame nearest to the moment u (-1 when none is valid). */
    int frameNear (double u) const;

    /** A click on the map at a place (no keyframe under it): put the
        moment's keyframe there. A drag of keyframe i to a place. Right-click
        on keyframe i. */
    std::function<void (Point)> onPlace;
    std::function<void (int, Point)> onDragKeyframe;
    std::function<void (int)> onSelectKeyframe;
    std::function<void (int)> onRemoveKeyframe;

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;

private:
    Geometry geo_;
    std::vector<Frame> frames_;
    std::vector<Keyframe> keys_;
    int selected_ = -1;
    double moment_ = 0.0;
    int dragKey_ = -1;
    juce::Point<float> hover_ { -1.0f, -1.0f };
};

/** The time axis as the map's colours (blue start, green middle, red end),
    the keyframes as marks on it and the chosen moment as a line. */
class TimeBar : public juce::Component, public juce::SettableTooltipClient
{
public:
    TimeBar();
    void setRange (Range r) { range_ = r; repaint(); }
    void setKeyframes (const std::vector<Keyframe>& k, int selected) { keys_ = k; selected_ = selected; repaint(); }
    void setMoment (double u) { moment_ = u; repaint(); }

    juce::Rectangle<float> barBounds() const;
    float xOf (double u) const;
    double uOf (float x) const;
    /** The keyframe whose mark is under x, -1. */
    int keyframeAt (float x) const;

    /** A click picks a moment (on a mark: that keyframe); a mark dragged
        moves its keyframe in time; right-click on a mark removes it. */
    std::function<void (double)> onMoment;
    std::function<void (int)> onSelectKeyframe;
    std::function<void (int, double)> onMoveKeyframe;
    std::function<void (int)> onRemoveKeyframe;

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;

    static constexpr int kBarH = 18, kMarkH = 12, kLabelH = 14;

private:
    Range range_;
    std::vector<Keyframe> keys_;
    int selected_ = -1;
    double moment_ = 0.0;
    int dragKey_ = -1;
};

/** The window's content, on its own so the tests can drive it. */
class PanControlView : public juce::Component, private juce::Timer
{
public:
    explicit PanControlView (Application& app);
    ~PanControlView() override;

    MapView& map() noexcept { return map_; }
    TimeBar& timeBar() noexcept { return bar_; }

    /** The range and the mask it uses now (see the file comment). */
    Range range() const;
    bool hasStereoFile() const;
    /** Locates the sound again now (the window also does it by itself when
        the file, the selection or the audio changes). */
    void analyseNow();
    const std::vector<Frame>& frames() const noexcept { return map_.frames(); }

    /** The keyframes (sorted by time) and the chosen one (-1). */
    const std::vector<Keyframe>& keyframes() const noexcept { return keys_; }
    int selectedKeyframe() const noexcept { return selected_; }
    /** The moment the next click on the map sets (0 .. 1); on a keyframe's
        time, that keyframe is chosen. */
    void setMoment (double u);
    double moment() const noexcept { return moment_; }
    /** Puts the moment's keyframe at p (a new one, or the one at that moment). */
    void placeAt (Point p);
    void moveKeyframe (int index, Point p);
    void retimeKeyframe (int index, double u);
    void removeKeyframe (int index);
    void clearKeyframes();
    void selectKeyframe (int index);
    int fftSize() const;
    void setFftSize (int n);

    /** Apply: the keyframes and the FFT size (MainWindow runs
        Application::applyStereoPanControl as an edit). */
    std::function<void (const std::vector<Keyframe>&, int fftSize)> onApply;
    std::function<void()> onClose;
    void apply();
    juce::Button& applyButton() noexcept { return apply_; }
    juce::String statusText() const { return status_.getText(); }
    juce::String rangeText() const { return range_.getText(); }
    void setStatus (const juce::String& s) { status_.setText (s, juce::dontSendNotification); }

    void resized() override;
    void paint (juce::Graphics& g) override;

private:
    Application& app;
    MapView map_;
    TimeBar bar_;
    juce::Label help_, range_, status_, fftLabel_;
    juce::ComboBox fft_;
    juce::TextButton clear_ { "Clear Keyframes" }, apply_ { "Apply" }, close_ { "Close" };
    std::vector<Keyframe> keys_;
    int selected_ = -1;
    double moment_ = 0.0;
    juce::String stateKey_;   // what the last analysis was made for
    void timerCallback() override;
    juce::String currentStateKey() const;
    void keysChanged();
    void refreshLabels();
};

} // namespace sc::panctl

class PanControlWindow : public juce::DocumentWindow
{
public:
    explicit PanControlWindow (Application& app);
    ~PanControlWindow() override;
    void closeButtonPressed() override;
    /** Set by MainWindow to release the window (closed by X or Close). */
    std::function<void()> onCloseRequested;
    sc::panctl::PanControlView& view() noexcept { return *view_; }

private:
    std::unique_ptr<sc::panctl::PanControlView> view_;
};
