// SpectroCraft Mobile - the spectrogram: the desktop's SpectralEngine picture
// (same FFT tiles, colour map and auto FFT size as SpectralView), with a
// frequency axis, a time ruler and touch zoom / pan / selection.
#pragma once
#include <JuceHeader.h>
#include "MobileDocument.h"
#include "PreciseTouch.h"
#include "SpectroRequest.h"
#include "TimeViewport.h"
#include "MarkerTake.h"
#include <atomic>
#include <set>

namespace scm
{
class SpectrogramPane : public juce::Component,
                        private juce::ChangeListener,
                        private juce::Timer
{
public:
    SpectrogramPane (MobileDocument&, TimeViewport&);
    ~SpectrogramPane() override;

    void setShowRuler (bool show);
    void setChannel (int ch);
    int channel() const noexcept { return chan; }

    /** Before the document is replaced: stop rendering and wait. */
    void pauseRendering();
    void resumeRendering();
    /** The audio changed (an edit, or new frames while recording). */
    void contentChanged();
    /** Loop recording: the write head, drawn as a marker. */
    void setWriteHead (double t, bool show);
    /** A take is being recorded: the view follows it (spectro::supersedes). */
    void setTakeRunning (bool running) noexcept { takeRunning = running; }
    /** Issue #174: the markers to draw (in their colour, yellow, as on the
        desktop), and a tap on one's title band (its id; the tap then does not
        move the playhead). */
    std::function<std::vector<Marker>()> markersToShow;
    std::function<void (int id)> onMarkerTapped;
    /** The marker whose edges a finger can drag, and the drag (as in WaveformPane). */
    std::function<int()> draggableMarker;
    std::function<markers::Edge (int id, markers::Edge, double t)> onMarkerEdgeDrag;
    std::function<void (int id)> onMarkerEdgeDragEnd;

    /** Frequency range shown (Hz); log, linear, or Mel axis. */
    void setFrequencyRange (double lo, double hi);
    /** The scale was set on purpose (its menu, or a double tap on it), not by a
        pinch: the range to keep for the next files, until it is set again. */
    std::function<void (double lo, double hi)> onFrequencyScaleChosen;
    void setLogFrequency (bool log);
    void setFreqScale (FreqScale scale);
    FreqScale getFreqScale() const noexcept { return freqScale; }
    double getFreqMin() const noexcept { return fLo; }
    double getFreqMax() const noexcept { return fHi; }
    double defaultLowHz() const;
    /** Development hook: the precision reticle at (fx, fy), fractions of the plot. */
    void showPreciseAt (float fx, float fy)
    {
        const auto p = plotArea();
        fingerNow = { p.getX() + fx * p.getWidth(), p.getY() + fy * p.getHeight() };
        enterPrecise();
    }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void visibilityChanged() override;

    static constexpr int kAxisW = 32;   // issue #86: was 44; the labels shrink to fit
    static constexpr int kRulerH = 22;

private:
    class Renderer;
    using Request = spectro::Request;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;

    // Precision touch (PreciseTouch.h): a finger held still (~0.45 s) shows a
    // magnifier above it and a readout, and moves a reticle 4x slower than
    // itself. Held at the start of a touch it places the playhead on release
    // (Point); held while dragging a selection it moves the selection's edge
    // (Edge). A finger put down again soon after a lift carries on (Edge from
    // the playhead, or the same edge).
    class Lens;
    void enterPrecise();
    void endPrecise();
    /** The magnifier's place and readout, after the finger or the picture changed. */
    void updateLens();
    void paintLens (juce::Graphics&, juce::Point<int> lensOrigin);
    void drawReticle (juce::Graphics&, juce::Rectangle<float> plot);
    juce::String readoutText() const;
    precise::Tracker fine;             // the precision touch's state
    std::unique_ptr<Lens> lens;        // on the screen, above the other views
    precise::Placement lensPlace;      // in the lens host's coordinates
    juce::String lensText;
    std::set<int> touches;             // fingers down on the plot
    juce::Point<float> fingerNow, stillAt;
    juce::uint32 stillSinceMs = 0;
    bool dragging = false;             // a one-finger selection drag is under way
    double dragFromTime = 0.0;         // its fixed end
    juce::Rectangle<float> plotArea() const;
    double nyquist() const;
    double minAllowedHz() const noexcept { return freqScale == FreqScale::Mel ? 0.0 : 1.0; }
    double yToFreq (double y) const;
    double freqToY (double f) const;
    void requestRender();
    void imageReady (juce::Image img, const Request& r);
    void drawFrequencyAxis (juce::Graphics&, juce::Rectangle<float> plot);
    void drawRuler (juce::Graphics&, juce::Rectangle<float> plot);
    void zoomFrequency (double anchorHz, double factor);
    /** Tap on the frequency scale: minimum / maximum frequency, full range. */
    void showAxisMenu();
    /** Asks for the minimum (or maximum) frequency in Hz, on the number pad. */
    void askFrequency (bool minimum);
    void chooseFrequencyRange (double lo, double hi);

    MobileDocument& document;
    TimeViewport& view;
    std::unique_ptr<Renderer> renderer;
    GestureTracker gestures;

    juce::Image image;
    Request shown;            // what `image` was rendered for
    int serial = 0;
    bool showRuler = true;
    int chan = 0;
    double fLo = 20.0, fHi = 20000.0;
    FreqScale freqScale = FreqScale::Log;
    double writeHead = -1.0;
    bool takeRunning = false;
    bool axisPress = false;   // the current touch started on the scale
    markers::EdgeDrag edgeDrag;   // a finger on the draggable marker's edge (issue #174)
    int axisTapSerial = 0;    // a second tap cancels the first one's menu

    // pinch start state
    double pinchT0 = 0, pinchT1 = 0, pinchFLo = 0, pinchFHi = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectrogramPane)
};
} // namespace scm
