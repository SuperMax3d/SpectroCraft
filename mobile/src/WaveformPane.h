// SpectroCraft Mobile - the waveform (the desktop WaveformView's colours and
// min/max drawing over the AudioEngine mipmaps), with an amplitude axis in
// dBFS or, when calibrated, in Pa, and the shared touch gestures.
#pragma once
#include <JuceHeader.h>
#include "MobileDocument.h"
#include "TimeViewport.h"
#include "MarkerTake.h"

namespace scm
{
class WaveformPane : public juce::Component,
                     private juce::ChangeListener
{
public:
    WaveformPane (MobileDocument&, TimeViewport&);
    ~WaveformPane() override;

    void setShowRuler (bool show);
    void setChannel (int ch);
    void setWriteHead (double t, bool show);
    /** Issue #174: the markers to draw (in their colour, yellow, as on the
        desktop), and a tap on one's title band (its id; the tap then does not
        move the playhead). */
    std::function<std::vector<Marker>()> markersToShow;
    std::function<void (int id)> onMarkerTapped;
    /** The marker whose edges a finger can drag (its handles show; 0: none),
        an edge dragged to time t (the edge now under the finger comes back:
        a region's edges change places when one passes the other), and the
        finger lifted after a drag. */
    std::function<int()> draggableMarker;
    std::function<markers::Edge (int id, markers::Edge, double t)> onMarkerEdgeDrag;
    std::function<void (int id)> onMarkerEdgeDragEnd;
    void contentChanged() { repaint(); }

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    static constexpr int kAxisW = 32;   // issue #86: was 44; the labels shrink to fit
    static constexpr int kRulerH = 22;

    /** Min / max per pixel column of one channel over [t0, t1). */
    static void columnRanges (const AudioEngine& eng, int ch, double t0, double t1, int width,
                              std::vector<float>& lo, std::vector<float>& hi);

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    juce::Rectangle<float> plotArea() const;
    void drawAmplitudeAxis (juce::Graphics&, juce::Rectangle<float> plot);
    /** Grid levels (linear amplitude): 0, -6, -12 ... dB, those inside the
        zoomed view and at least 18 px apart. */
    std::vector<float> tickLevels (float halfHeight) const;
    void drawRuler (juce::Graphics&, juce::Rectangle<float> plot);

    MobileDocument& document;
    TimeViewport& view;
    GestureTracker gestures;
    bool showRuler = true;
    int chan = 0;
    double writeHead = -1.0;
    float ampZoom = 1.0f;     // always Auto: set by paint() from the visible peak
    bool axisPress = false;   // the current touch started on the scale (ignored)
    markers::EdgeDrag edgeDrag;   // a finger on the draggable marker's edge
    double pinchT0 = 0, pinchT1 = 0;
    std::vector<float> lo, hi;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WaveformPane)
};
} // namespace scm
