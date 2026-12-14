#pragma once
// SpectroCraft - Effects > Coherence Extractor... (issue #236): what to
// extract (coherent, incoherent or both, as separate channels), the
// adjustments that decide which cells are coherent (Sensitivity, Threshold,
// Softness, Time / Frequency Smoothing, FFT size), a curve of a cell's weight
// against its coherence in the Coherence colour map's hues, a Measure button
// (the share of the range's energy that would go to the coherent part), the
// output (a new file, by default, or extra channels in the file), then the
// extraction on a worker thread with a cancellable progress dialog
// (sc::cohx::extract, include/CoherenceExtract.h).
#include <JuceHeader.h>
#include "CoherenceExtract.h"
#include <atomic>
#include <functional>
#include <memory>

class Application;

namespace sc::cohx
{

/** The weight curve: x = coherence (0..1), the coherent part's weight in the
    coherent hue, the incoherent part's in the noise hue, the threshold. */
class WeightCurve : public juce::Component
{
public:
    explicit WeightCurve (Application& app);
    void setParams (const Params& p) { params_ = p; repaint(); }
    void paint (juce::Graphics& g) override;

private:
    Application& app;
    Params params_;
};

/** The window's content, on its own so the tests can drive it. */
class CoherenceView : public juce::Component
{
public:
    explicit CoherenceView (Application& app);

    Params params() const;
    void setParams (const Params& p);
    /** 1 = a new file (default), 3 = added as new channels
        (Application::applyStemSeparationResult's modes). */
    int outputMode() const;
    void setOutputMode (int mode);
    /** Measures the share of the range's energy the coherent part holds. */
    void measure();
    juce::String measureText() const { return measure_.getText(); }
    juce::String rangeText() const { return range_.getText(); }
    void setStatus (const juce::String& s) { status_.setText (s, juce::dontSendNotification); }
    juce::String statusText() const { return status_.getText(); }
    /** Re-reads the active document (selection, channels, rate). */
    void refresh();
    /** Saves the settings (key "coherence_extract_params"). */
    void remember() const;
    /** The range the extraction reads: the time selection, else the file. */
    juce::Range<double> range() const;

    juce::Slider& sensitivitySlider() noexcept { return sens_; }
    juce::Slider& thresholdSlider() noexcept { return thr_; }
    juce::Slider& softnessSlider() noexcept { return soft_; }
    juce::ComboBox& whatCombo() noexcept { return what_; }

    std::function<void()> onExtract, onClose;
    juce::Button& extractButton() noexcept { return extract_; }
    void resized() override;
    void paint (juce::Graphics& g) override;

private:
    Application& app;
    WeightCurve curve_;
    juce::ComboBox what_, fft_, output_;
    juce::Slider sens_, thr_, soft_, tSmooth_, fSmooth_;
    juce::Label whatLabel_, fftLabel_, outputLabel_, sensLabel_, thrLabel_, softLabel_, tSmoothLabel_, fSmoothLabel_;
    juce::Label help_, range_, status_, measure_;
    juce::TextButton measureBtn_ { "Measure" }, extract_ { "Extract" }, close_ { "Close" };
    void changed();
    void load();
};

} // namespace sc::cohx

class CoherenceWindow : public juce::DocumentWindow
{
public:
    explicit CoherenceWindow (Application& app);
    ~CoherenceWindow() override;
    void userTriedToCloseWindow() override;
    void closeButtonPressed() override;
    /** Set by MainWindow to release the window (closed by X or Close). */
    std::function<void()> onCloseRequested;
    sc::cohx::CoherenceView& view() noexcept { return *view_; }
    /** Runs the extraction as set in the view (the Extract button). */
    void start();
    bool isRunning() const noexcept { return running_; }

private:
    Application& app;
    std::unique_ptr<sc::cohx::CoherenceView> view_;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>> (true);
    bool running_ = false;
};
