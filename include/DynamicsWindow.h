#pragma once
// SpectroCraft - Effects > Compressor / Limiter... (issue #323): the window.
//
//   - CurveGraph: output level against input level. Threshold, ratio, knee,
//     make-up gain and the limiter's ceiling are dragged on it; with the shape
//     "Custom Points" a click adds a point, a drag moves it, a right-click
//     removes it, a double-click types its levels. Behind the curve: where the
//     samples of the range are; while playing: a dot at the level heard.
//   - LevelGraph: the range over time on the same dB scale, before (grey) and
//     after (green), the gain under it; the threshold and the ceiling are
//     dragged there too, a click moves the playhead.
//   - "Remap amplitude only": no time response at all (sc::dyn::Params::instant).
//   - Listen: loops the previewed part (30 s at most) through the effect,
//     following every change; Original: the same without it.
//
// The preview is computed on a worker thread from a copy of the audio
// (sc::dyn::process, the edit's own code). Apply runs
// Application::applyDynamics through MainWindow and closes the window.
#include <JuceHeader.h>
#include "AudioEngine.h"
#include "Dynamics.h"
#include <atomic>
#include <functional>
#include <memory>
#include <vector>

class Application;

namespace sc::dyn
{

/** The dB scale of both graphs: dBFS, shown in the file's unit when it is
    calibrated (offset added to every number shown). */
struct LevelScale
{
    double lo = -90.0, hi = 0.0;   // dBFS
    double offset = 0.0;
    juce::String unit = "dBFS";
    juce::String text (double db) const { return juce::String (db + offset, 1) + " " + unit; }
    bool operator== (const LevelScale& o) const { return lo == o.lo && hi == o.hi && offset == o.offset && unit == o.unit; }
};

class CurveGraph : public juce::Component, public juce::SettableTooltipClient
{
public:
    enum class Handle { None, Threshold, Ratio, Knee, Makeup, Ceiling, Point };

    CurveGraph();
    void setParams (const Params& p);
    void setScale (const LevelScale& s) { scale_ = s; repaint(); }
    void setHistogram (std::vector<float> h) { histogram_ = std::move (h); repaint(); }
    /** The level heard and what it becomes, in dBFS; `on` false hides the dot. */
    void setDot (bool on, double inDb = 0.0, double outDb = 0.0);

    /** Called for every change made on the graph. */
    std::function<void (const Params&)> onChange;
    /** A point was double-clicked (its index). */
    std::function<void (int)> onEditPoint;

    // Geometry (public for the tests).
    juce::Rectangle<float> plot() const;
    float xOf (double db) const;
    float yOf (double db) const;
    double dbAtX (float x) const;
    double dbAtY (float y) const;
    /** Where a handle is drawn; false when it is not shown. */
    bool handlePosition (Handle h, juce::Point<float>& at) const;
    Handle handleAt (juce::Point<float> at, int& pointIndex) const;
    /** The text at the top left: the levels under the mouse. */
    juce::String readout() const;

    void paint (juce::Graphics& g) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override;

private:
    Params params_, atPress_;
    LevelScale scale_;
    std::vector<float> histogram_;
    Handle dragged_ = Handle::None, hovered_ = Handle::None;
    int draggedPoint_ = -1, hoveredPoint_ = -1;
    juce::Point<float> press_;
    double makeupAtPress_ = 0.0;
    bool mouseIn_ = false, dot_ = false;
    float mouseX_ = 0.0f;
    double dotIn_ = 0.0, dotOut_ = 0.0;

    void changed();
    void hoverAt (juce::Point<float> at);
};

class LevelGraph : public juce::Component, public juce::SettableTooltipClient
{
public:
    enum class Line { None, Threshold, Ceiling };

    LevelGraph();
    void setParams (const Params& p) { params_ = p; repaint(); }
    void setScale (const LevelScale& s) { scale_ = s; repaint(); }
    /** The levels before / after, over [start, end) seconds of the file. */
    void setOverview (Overview o, double start, double end);
    const Overview& overview() const noexcept { return overview_; }
    void setPlayhead (double secs);
    void setMessage (const juce::String& m);

    std::function<void (const Params&)> onChange;
    std::function<void (double)> onSeek;

    juce::Rectangle<float> plot() const;       // the levels
    juce::Rectangle<float> gainPlot() const;   // the gain under them
    float yOf (double db) const;
    double dbAtY (float y) const;
    double timeAtX (float x) const;
    Line lineAt (juce::Point<float> at) const;

    void paint (juce::Graphics& g) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;

private:
    Params params_;
    LevelScale scale_;
    Overview overview_;
    double start_ = 0.0, end_ = 0.0, playhead_ = -1.0;
    juce::String message_;
    Line dragged_ = Line::None;
};

/** The window's content, on its own so the tests can drive it. */
class DynamicsView : public juce::Component, private juce::Timer
{
public:
    explicit DynamicsView (Application& app);
    ~DynamicsView() override;

    const Params& params() const noexcept { return params_; }
    /** Sets every control (a preset, a test); the preview follows. */
    void setParams (const Params& p);

    std::function<void()> onApply, onClose;
    /** The playback is the file's own again: MainWindow puts a video track's
        Solo back. */
    std::function<void()> onListenEnded;

    /** Reads the active document again when it, its selection or its channels
        changed, or always with `force`. */
    void refresh (bool force = true);
    /** Saves the settings (store key "compressor_params"). */
    void remember() const;

    // Listen
    void startListening();
    void stopListening();
    bool isListening() const noexcept { return listen_.active; }
    void setOriginal (bool original);

    // Presets: the built-in ones, then the user's (store key
    // "compressor_presets"). A name asked for is answered by the tests.
    bool storePreset (const juce::String& name);
    bool deletePreset (const juce::String& name);
    bool choosePreset (const juce::String& name);
    juce::StringArray presetNames() const;
    std::function<juce::String()> presetNameForTests;
    /** The dialog of a double-clicked point: {in, out} in the unit shown. */
    std::function<bool (double& in, double& out)> pointForTests;

    /** The previewed part, in seconds, and how it sounds. */
    juce::Range<double> previewRange() const noexcept { return preview_; }
    std::shared_ptr<const AudioEngine::SoloAudio> rendered() const noexcept { return solo_; }
    bool isRendering() const noexcept { return rendering_ || again_; }
    int renders() const noexcept { return renders_; }
    juce::String rangeText() const { return range_.getText(); }
    juce::String statsText() const { return stats_.getText(); }
    const LevelScale& scale() const noexcept { return scale_; }

    CurveGraph& curveGraph() noexcept { return curve_; }
    LevelGraph& levelGraph() noexcept { return levels_; }
    juce::ToggleButton& instantToggle() noexcept { return instant_; }
    juce::ToggleButton& limiterToggle() noexcept { return limiter_; }
    juce::ComboBox& shapeCombo() noexcept { return shape_; }
    juce::ComboBox& listenToCombo() noexcept { return listenTo_; }
    juce::Slider& thresholdSlider() noexcept { return threshold_; }
    juce::Slider& ratioSlider() noexcept { return ratio_; }
    juce::Slider& attackSlider() noexcept { return attack_; }
    juce::Slider& releaseSlider() noexcept { return release_; }
    juce::Slider& makeupSlider() noexcept { return makeup_; }
    juce::Slider& highCutSlider() noexcept { return highCut_; }
    juce::Button& applyButton() noexcept { return apply_; }
    juce::Button& listenButton() noexcept { return listenBtn_; }
    juce::Button& resetButton() noexcept { return reset_; }

    void resized() override;
    void paint (juce::Graphics& g) override;
    bool keyPressed (const juce::KeyPress& k) override;

    static constexpr double kMaxPreviewSecs = 30.0;
    static constexpr int kWidth = 1000, kHeight = 632;

private:
    struct Input;    // the audio read for the preview
    struct Result;   // ... and what the worker made of it

    Application& app;
    Params params_;
    LevelScale scale_;
    CurveGraph curve_;
    LevelGraph levels_;

    juce::ComboBox presets_, shape_, detector_, listenTo_;
    juce::TextButton savePreset_ { "Save..." }, deletePreset_ { "Delete" };
    juce::Slider threshold_, ratio_, knee_, makeup_, mix_, attack_, hold_, release_, lookAhead_, rmsWindow_, lowCut_,
        highCut_, ceiling_, limiterRelease_;
    juce::ToggleButton autoMakeup_ { "Auto make-up gain" }, instant_ { "Remap amplitude only" }, autoRelease_ { "Auto release" },
        limiter_ { "Limit the output" }, truePeak_ { "True peak" };
    struct Row { juce::Label label; juce::Component* control = nullptr; };
    std::vector<std::unique_ptr<Row>> columns_[4];
    juce::Label titles_[4];
    juce::Label range_, stats_;
    juce::TextButton listenBtn_ { "Listen" }, originalBtn_ { "Original" }, reset_ { "Reset" }, apply_ { "Apply" },
        close_ { "Close" };

    std::vector<Preset> userPresets_;
    std::shared_ptr<const Input> input_;
    std::shared_ptr<const AudioEngine::SoloAudio> solo_;
    juce::Range<double> preview_;
    juce::String stateKey_, pendingKey_;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>> (true);
    juce::ThreadPool worker_ { juce::ThreadPoolOptions{}.withNumberOfThreads (1) };
    bool rendering_ = false, again_ = false, listenWhenReady_ = false, settingControls_ = false;
    int renders_ = 0;

    struct Listening
    {
        bool active = false, wasLooping = false, original = false;
        int docId = -1;
        juce::Range<double> oldLoop;
    } listen_;

    void timerCallback() override;
    void setUp();
    void addRow (int column, const juce::String& label, juce::Component& c, const juce::String& tip);
    void setUpSlider (juce::Slider& s, double lo, double hi, double step, double middle, const juce::String& unit);
    void syncControls();
    void controlChanged();
    void graphChanged (const Params& p);
    void paramsChanged();
    void setScale (const LevelScale& s);
    juce::String currentStateKey() const;
    void render();
    void renderDone (std::shared_ptr<const Result> r);
    void updateSolo();
    void editPoint (int index);
    void askPresetName();
    void rebuildPresets (const juce::String& select = {});
    void savePresets();
};

} // namespace sc::dyn

class DynamicsWindow : public juce::DocumentWindow
{
public:
    explicit DynamicsWindow (Application& app);
    ~DynamicsWindow() override;
    void closeButtonPressed() override;
    /** Set by MainWindow to release the window (closed by X, Close or Esc). */
    std::function<void()> onCloseRequested;
    sc::dyn::DynamicsView& view() noexcept { return *view_; }

private:
    std::unique_ptr<sc::dyn::DynamicsView> view_;
};
