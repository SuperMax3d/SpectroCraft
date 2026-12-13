// SpectroCraft Mobile - Frequency Analysis: FFT Linear, FFT Log and 1/3 octave
// of the selection (the visible range when nothing is selected, the last
// second while recording), and Level vs Time (issue #85: the level over the
// selection or the visible range, flat or A-weighted; the last 10 s while
// recording), computed by the desktop's sc::measures functions so the numbers
// match the desktop panel, plus the stored plots.
//
// Levels are dBFS, or dB-SPL when the file is calibrated in Pascal. 1/3 octave
// uses the desktop's reference (dB-SPL) pipeline for Pascal-calibrated files
// and its IEC pipeline otherwise, as the desktop panel does.
#pragma once
#include <JuceHeader.h>
#include "MobileDocument.h"
#include "TimeViewport.h"
#include "StoredPlots.h"
#include <atomic>

namespace scm
{
class AnalysisPane : public juce::Component,
                     private juce::ChangeListener,
                     private juce::Timer
{
public:
    AnalysisPane (MobileDocument&, TimeViewport&);
    ~AnalysisPane() override;

    void pauseAnalysis();
    void resumeAnalysis();
    /** Live mode while recording: analyse the newest second, a few times a second. */
    void setLive (bool live);
    void contentChanged();
    /** 0 FFT Linear, 1 FFT Log, 2 1/3 octave, 3 Level vs Time. */
    void setMode (int mode) { modeBox.setSelectedId (juce::jlimit (0, 3, mode) + 1, juce::sendNotificationSync); }
    /** Level vs Time's weighting: false = flat (dB-SPL), true = A (dB-A). */
    void setAWeighted (bool a) { weightBox.setSelectedId (a ? 2 : 1, juce::sendNotificationSync); }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    struct Curve
    {
        AnalysisMode mode = AnalysisMode::FftLog;
        std::vector<double> f, db;
        juce::String unit = "dBFS";
        double t0 = 0, t1 = 0;
        int fftSize = 0;
        int channel = 0;
        double rmsDb = -300, peakDb = -300;   // in `unit` (peak in dBFS when uncalibrated)
        double leq = -300, maxDb = -300, minDb = -300;   // Level vs Time (issue #85)
        bool compensated = false;             // the microphone's compensation was added (issue #80)
        int serial = 0;
    };

private:
    class Worker;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void request();
    void curveReady (Curve c);
    void storeCurrent();
    void showPlotMenu (int index);
    void rebuildChips();

    juce::Rectangle<float> plotArea() const;
    double xToFreq (double x) const;
    double freqToX (double f) const;
    double dbToY (double db) const;
    void drawCurve (juce::Graphics&, const std::vector<double>& f, const std::vector<double>& db,
                    AnalysisMode mode, juce::Colour c, float thickness);

    MobileDocument& document;
    TimeViewport& view;
    std::unique_ptr<Worker> worker;

    juce::ComboBox modeBox, fftBox;
    juce::ComboBox weightBox;     // Level vs Time: dB-SPL (flat) / dB-A (issue #85)
    AnalysisMode shownMode() const { return (AnalysisMode) (modeBox.getSelectedId() - 1); }
    /** Curves that share a plot: 0 the FFTs, 1 the bands, 2 levels over time. */
    static int family (AnalysisMode m) { return m == AnalysisMode::ThirdOctave ? 1 : m == AnalysisMode::LevelTime ? 2 : 0; }
    juce::TextButton storeButton { "Store" };
    juce::Label summary;
    juce::OwnedArray<juce::TextButton> chips;

    Curve current;
    int serial = 0;
    bool live = false;
    bool dirty = true;
    double fLo = 20.0, fHi = 20000.0;      // FFT Log's frequency range (a pinch zooms it)
    double zoomNyquist = 24000.0;          // the file the ranges were set for (issue #229: low rates reset them)
    double linLo = 0.0, linHi = 20000.0;   // FFT Linear's
    double tLo = 0.0, tHi = 1.0;           // Level vs Time's time axis (s from the range's start)
    bool zoomedT = false;                  // a pinch set the time range
    /** The log axis' range: fLo..fHi, or in 1/3 octave the span of the bands
        that hold data (the lowest bands are empty for short regions). */
    std::pair<double, double> logRange() const;
    double dbTop = 0.0, dbRange = 100.0;
    bool zoomedY = false;      // a pinch set the level range: no automatic range
    /** The level range that fits the curves (the default, and a double tap). */
    void autoLevelRange();
    void resetZoom();
    double nyquistHz() const;

    // touch (issue #79): one finger places the readout, which stays until the
    // next tap; two fingers zoom and pan (frequency on the FFT plots, level
    // on all); a double tap resets the zoom.
    GestureTracker gestures;
    bool cursorOn = false;
    double cursorFreq = 1000.0;
    double pinchLo = 0, pinchHi = 0, pinchTop = 0, pinchRange = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AnalysisPane)
};
} // namespace scm
