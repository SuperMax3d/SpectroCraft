#pragma once
// SpectroCraft - the Stereo Pan Control panel (issue #247; a dock panel opened
// from Window > Stereo Pan Control since issue #285, stereo files). A map in
// front of the listener shows where the selected sound is, one point per
// moment coloured by time (blue at the start of the range, green in the
// middle, red at the end; sc::panctl::analyse). Under it the colour bar is the
// time axis: a click on it picks a moment, a click on the map then puts a
// keyframe there - the sound will be at that place at that moment instead of
// where it was. Before the first keyframe and after the last one the sound
// stays at their places; between two it goes in a straight line. Apply moves
// it (Application::applyStereoPanControl, one undo step); only the spectral
// selection's frequencies move when there is one. A right-click on the map
// (issue #285): Copy Data, Copy Keyframes, Paste Keyframes (tab-separated
// text, for a spreadsheet), Store Preset..., Presets, Clear Keyframes, Apply.
// The range is the time selection (a spectral selection's time span), or the
// whole file without one. How to use it is in the map's and the colour bar's
// tooltips; a file that is not stereo is said in red over the map (issue #303).
// The mouse on a keyframe shows its time and place above it, on the ring (the
// sound at the chosen moment) what the ring is (issue #308).
// The DSP: include/PanControl.h.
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

    /** The time the map's moments stand for (the keyframes' and the ring's texts). */
    void setRange (Range r) { range_ = r; repaint(); }

    void setGeometry (const Geometry& g) { geo_ = g; repaint(); }
    const Geometry& geometry() const noexcept { return geo_; }
    void setFrames (std::vector<Frame> f) { frames_ = std::move (f); repaint(); }
    const std::vector<Frame>& frames() const noexcept { return frames_; }
    void setKeyframes (const std::vector<Keyframe>& k, int selected) { keys_ = k; selected_ = selected; repaint(); }
    void setMoment (double u) { moment_ = u; repaint(); }
    /** A text in red over the map (issue #303: the file is not stereo; nothing
        to locate), empty = none. */
    void setWarning (const juce::String& text) { if (warning_ != text) { warning_ = text; repaint(); } }
    const juce::String& warning() const noexcept { return warning_; }

    /** What the plot keeps free around it: a keyframe at its edge is drawn
        whole; above it the angles, under it the distances. */
    static constexpr float kSideInset = 9.0f, kTopInset = 20.0f, kBottomInset = 15.0f;
    /** The plot's rectangle and the map <-> screen mapping. */
    juce::Rectangle<float> plotBounds() const;
    juce::Point<float> toScreen (Point p) const;
    Point toMap (juce::Point<float> s) const;
    /** The keyframe whose marker is under s, -1. */
    int keyframeAt (juce::Point<float> s) const;
    /** The located frame nearest to the moment u (-1 when none is valid). */
    int frameNear (double u) const;

    /** Issue #308. The keyframe under the mouse, or the one being dragged (-1:
        none): its time and place show in a bubble above it (under it where the
        map's top leaves no room). */
    int hoveredKeyframe() const;
    juce::String keyframeText (int index) const;
    juce::Rectangle<float> keyframeBubble (int index) const;
    /** The ring: where the sound is at the chosen moment (false: nowhere). */
    bool ringAt (juce::Point<float>& centre) const;
    /** The tooltip at a place: what the ring is when on it, nothing on a
        keyframe (its bubble shows), else how to use the map. */
    juce::String tooltipAt (juce::Point<float> s);
    juce::String getTooltip() override { return tooltipAt (getMouseXYRelative().toFloat()); }

    /** A click on the map at a place (no keyframe under it): put the
        moment's keyframe there. A drag of keyframe i to a place. A
        right-click at a place, on keyframe `key` (-1: none): the menu. */
    std::function<void (Point)> onPlace;
    std::function<void (int, Point)> onDragKeyframe;
    std::function<void (int)> onSelectKeyframe;
    std::function<void (juce::Point<float>, int key)> onContextMenu;

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;

private:
    juce::String timeText (double u) const;

    Geometry geo_;
    Range range_;
    std::vector<Frame> frames_;
    std::vector<Keyframe> keys_;
    int selected_ = -1;
    double moment_ = 0.0;
    int dragKey_ = -1;
    juce::Point<float> hover_ { -1.0f, -1.0f };
    juce::String warning_;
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

    static constexpr int kBarH = 18, kMarkH = 9, kLabelH = 14;
    /** The bar with its labels and the marks' row, nothing more. */
    static constexpr int kHeight = kLabelH + kBarH + 2 + kMarkH + 1;

private:
    Range range_;
    std::vector<Keyframe> keys_;
    int selected_ = -1;
    double moment_ = 0.0;
    int dragKey_ = -1;
};

/** The panel (dock id "stereopan"). */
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
    /** Locates the sound again now (the panel also does it by itself, while
        it is shown, when the file, the selection or the audio changes). */
    void analyseNow();
    /** How many times the sound was located so far. */
    int analysisCount() const noexcept { return analyses_; }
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
    /** Replaces every keyframe (Paste Keyframes, a preset). */
    void setKeyframes (std::vector<Keyframe> keys);
    int fftSize() const;
    void setFftSize (int n);
    /** The microphones' spacing, cm (Settings::micSpacingCm, shared with the
        Stereo Pan maps; Max on PR #290): the map and the keyframes follow it,
        the sound is located again. */
    void setMicSpacing (double cm);
    double micSpacingCm() const;
    juce::Slider& spacingSlider() noexcept { return spacing_; }

    // ---- The map's right-click menu (issue #285) ----------------------------
    enum MapMenuItem { menuRemoveKeyframe = 1, menuCopyData, menuCopyKeyframes, menuPasteKeyframes, menuStorePreset,
                       menuClearKeyframes, menuApply, menuPresetBase = 100, menuDeletePresetBase = 400 };
    /** The menu for a right-click on keyframe `key` (-1: elsewhere on the map). */
    juce::PopupMenu buildMapMenu (int key) const;
    void runMapMenuItem (int id, int key);
    /** Copy Data's and Copy Keyframes' text (tab-separated, a title row). */
    juce::String dataText() const;
    juce::String keyframesText() const;
    /** Paste Keyframes from this text: false (the status line says why) when
        it holds none. */
    bool pasteKeyframes (const juce::String& text);
    /** The stored presets (by name), Store Preset (asks for a name: the
        settings' "pan_control_presets"), a preset's keyframes, Delete. */
    const std::vector<Preset>& presets() const noexcept { return presets_; }
    bool storePreset (const juce::String& name);
    bool loadPreset (int index);
    bool deletePreset (int index);
    /** Store Preset...: asks for the name (tests answer through
        presetNameForTests: empty = Cancel). */
    void askPresetName();
    std::function<juce::String()> presetNameForTests;

    /** Apply: the keyframes and the FFT size (MainWindow runs
        Application::applyStereoPanControl as an edit). */
    std::function<void (const std::vector<Keyframe>&, int fftSize)> onApply;
    void apply();
    juce::Button& applyButton() noexcept { return apply_; }
    juce::Button& clearButton() noexcept { return clear_; }
    /** The last action's message (copied, pasted, a preset stored...): over
        the map's top left corner for a few seconds, no line of its own (issue #308). */
    juce::String statusText() const { return status_.getText(); }
    void setStatus (const juce::String& s);

    void resized() override;
    void paint (juce::Graphics& g) override;
    void visibilityChanged() override;

private:
    Application& app;
    MapView map_;
    TimeBar bar_;
    juce::Label status_, fftLabel_, spacingLabel_;
    juce::ComboBox fft_;
    juce::Slider spacing_;
    juce::TextButton clear_ { "Clear Keyframes" }, apply_ { "Apply" };
    std::vector<Keyframe> keys_;
    std::vector<Preset> presets_;
    int selected_ = -1;
    double moment_ = 0.0;
    juce::String stateKey_;   // what the last analysis was made for
    bool nothingLocated_ = false;       // that analysis found no moment
    double statusUntilMs_ = 0.0;        // when the message goes away (0: none shows)
    int analyses_ = 0;
    double nextLiveAnalysisMs_ = 0.0;   // while recording: not before this (issue #299)
    float seenSpacing_ = 0.0f;   // Settings::micSpacingCm as the panel last took it
    void timerCallback() override;
    juce::String currentStateKey() const;
    void keysChanged();
    void refreshLabels();
    void layoutStatus();
    void savePresets();
    void showMapMenu (juce::Point<float> at, int key);
};

} // namespace sc::panctl
