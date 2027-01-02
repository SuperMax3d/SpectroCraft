#pragma once
// SpectroCraft - Custom scrollbars (zoom/pan sliders)
#include <JuceHeader.h>
#include "Settings.h"
#include <algorithm>
#include <cmath>
#include <functional>

/** Horizontal time scrollbar: the track spans the whole file, the thumb shows
    the current view range. Dragging the thumb centre pans both views;
    dragging a thumb edge changes the window length (zoom in/out); clicking
    outside the thumb jumps there. */
class TimeScrollBar : public juce::Component,
                       public juce::SettableTooltipClient
{
public:
    // Explicit default ctor: the deleted copy ctor below suppresses the
    // implicit one (a user-declared constructor of any kind does).
    TimeScrollBar() = default;

    std::function<void(double t0, double t1)> onChange;

    void setDuration (double d) { duration = std::max (1e-9, d); repaint(); }
    void setWindow (double t0, double t1)
    {
        if (t0 != winT0 || t1 != winT1) { winT0 = t0; winT1 = t1; repaint(); }
    }

    // State accessors (public so the logic can be tested headlessly).
    enum class Mode { None, Pan, LeftEdge, RightEdge };
    juce::Rectangle<int> thumbRect() const;
    void applyWindow (double t0, double t1);   // clamp + notify
    static Mode hitTest (const juce::Rectangle<int>& thumb, int x, int y);
    void jumpTo (double t);                    // centre the window on time t

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    double duration = 1.0, winT0 = 0.0, winT1 = 1.0;
    Mode mode = Mode::None;
    int dragStartX = 0;
    double dragWinT0 = 0.0, dragWinT1 = 0.0;

    JUCE_DECLARE_NON_COPYABLE (TimeScrollBar)
};

/** Vertical value scrollbar: the track spans [minV, maxV] with the maximum at
    the top. The thumb shows the visible subrange. Dragging the centre pans,
    dragging an edge zooms in that direction, clicking outside jumps there. */
class ValueScrollBar : public juce::Component,
                        public juce::SettableTooltipClient
{
public:
    // Explicit default ctor (see TimeScrollBar for why).
    ValueScrollBar() = default;

    std::function<void(double lo, double hi)> onChange;

    void setRange (double minV, double maxV)
    {
        rangeMin = minV;
        rangeMax = std::max (minV + 1e-9, maxV);
        repaint();
    }
    void setWindow (double lo, double hi)
    {
        if (lo != winLo || hi != winHi) { winLo = lo; winHi = hi; repaint(); }
    }
    /** Frequency-axis track mapping (linear, logarithmic, or Mel): the
        thumb, pan, jump and edge zoom work in axis space so the bar matches
        the spectrogram axis. Log mode is ignored while rangeMin <= 0. */
    enum class ScaleMode { Linear = 0, Log = 1, Mel = 2 };
    void setScaleMode (ScaleMode m)
    {
        if (m != scaleMode) { scaleMode = m; repaint(); }
    }
    ScaleMode getScaleMode() const { return scaleMode; }
    void setLogarithmic (bool shouldBeLog)
    {
        setScaleMode (shouldBeLog ? ScaleMode::Log : ScaleMode::Linear);
    }
    bool isLogarithmic() const { return scaleMode == ScaleMode::Log; }

    // State accessors (public so the logic can be tested headlessly).
    enum class Mode { None, Pan, TopEdge, BottomEdge };
    juce::Rectangle<int> thumbRect() const;
    void applyWindow (double lo, double hi);   // clamp + notify
    static Mode hitTest (const juce::Rectangle<int>& thumb, int x, int y);
    void jumpToValue (double v);               // centre the window on value v

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    /** The wheel over the bar (issue #48: the session bar zooms its rows):
        the vertical delta. Unset, the wheel goes to the parent as before. */
    std::function<void (float deltaY)> onWheel;
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (onWheel) onWheel (w.isReversed ? -w.deltaY : w.deltaY);
        else juce::Component::mouseWheelMove (e, w);
    }

private:
    double rangeMin = 0.0, rangeMax = 1.0, winLo = 0.0, winHi = 1.0;
    ScaleMode scaleMode = ScaleMode::Linear;
    Mode mode = Mode::None;
    int dragStartY = 0;
    double dragWinLo = 0.0, dragWinHi = 1.0;

    // Value <-> track-space mapping (identity unless logarithmic or Mel).
    bool useLog() const { return scaleMode == ScaleMode::Log && rangeMin > 0.0; }
    double toU (double v) const
    {
        if (scaleMode == ScaleMode::Mel) return freqToAxis (v, FreqScale::Mel);
        return useLog() ? std::log (std::max (v, rangeMin)) : v;
    }
    double fromU (double u) const
    {
        if (scaleMode == ScaleMode::Mel) return axisToFreq (u, FreqScale::Mel);
        return useLog() ? std::exp (u) : u;
    }

    JUCE_DECLARE_NON_COPYABLE (ValueScrollBar)
};
