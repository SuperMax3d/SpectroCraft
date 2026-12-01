/*
 * SplitterStyle.h - one look for every draggable separator in the app.
 *
 * The bar between the waveform and the spectrogram, the one between the video
 * image and the video tracks, and the one between the table list and its
 * preview plot are all the same thing: a 6 px bar with a short grip of three
 * lines in the middle. They used to draw their own grips (one a long dotted
 * line, one five dots), which read as three different widgets. The gaps
 * between docked panel groups (DockArea) keep their own 4 px width and dark
 * fill but carry the same grip (issue #28).
 */
#pragma once

#include <JuceHeader.h>

namespace sc::ui
{
    /* Thickness of every separator bar. A drag target you can actually hit,
       small enough not to eat the tracks. */
    inline constexpr int kSplitterH = 6;

    inline juce::Colour splitterFill()   { return juce::Colour::fromRGB (40, 40, 44); }
    inline juce::Colour splitterGrip()   { return juce::Colour::fromRGB (110, 110, 120); }

    /** Draw only the grip (no fill) in the middle of `area`. `vertical` = a
        bar that splits left/right (its marks are stacked vertically); false =
        a bar that splits top/bottom (its marks sit side by side). */
    inline void drawSplitterDots (juce::Graphics& g, juce::Rectangle<float> area,
                                  bool vertical)
    {
        g.setColour (splitterGrip ());

        if (! vertical)
        {
            const float cx = area.getCentreX ();
            const float y1 = area.getY () + area.getHeight () * 0.30f;
            const float y2 = area.getY () + area.getHeight () * 0.70f;
            for (int i = -1; i <= 1; ++i)
                g.drawVerticalLine (cx + i * 3.0f, y1, y2);
        }
        else
        {
            const float cy = area.getCentreY ();
            const float x1 = area.getX () + area.getWidth () * 0.30f;
            const float x2 = area.getX () + area.getWidth () * 0.70f;
            for (int i = -1; i <= 1; ++i)
                g.drawHorizontalLine (cy + i * 3.0f, x1, x2);
        }
    }

    /** Fill a whole separator component and draw its grip in the middle of
        `area` (see drawSplitterDots for `vertical`). */
    inline void drawSplitterGrip (juce::Graphics& g, juce::Rectangle<float> area,
                                  bool vertical)
    {
        g.fillAll (splitterFill ());
        drawSplitterDots (g, area, vertical);
    }

    /** The small double-chevron button that folds part of a panel away: the
        Model panel's plot and settings (issue #51), the Markers panel's
        fields (issue #94). Points down while the part is shown (a click
        hides it), up while it is hidden. */
    class CollapseChevron : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        bool collapsed = false;
        std::function<void()> onClick;

        void setCollapsed (bool c) { if (c != collapsed) { collapsed = c; repaint(); } }

        void paint (juce::Graphics& g) override
        {
            g.setColour (juce::Colour::fromRGB (38, 42, 50));
            g.fillRoundedRectangle (getLocalBounds().toFloat(), 3.0f);
            g.setColour (juce::Colours::white.withAlpha (isMouseOver() ? 0.95f : 0.75f));
            const float cx = getWidth() * 0.5f, cy = getHeight() * 0.5f;
            g.addTransform (juce::AffineTransform::rotation (collapsed ? -1.5708f : 1.5708f, cx, cy));
            for (int k = 0; k < 2; ++k)
            {
                const float x0 = cx - 4.0f + (float) k * 4.0f;
                juce::Path p;
                p.startNewSubPath (x0, cy - 3.5f);
                p.lineTo (x0 + 3.0f, cy);
                p.lineTo (x0, cy + 3.5f);
                g.strokePath (p, juce::PathStrokeType (1.4f));
            }
        }
        void mouseEnter (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override  { repaint(); }
        void mouseDown (const juce::MouseEvent&) override  { if (onClick != nullptr) onClick(); }
    };
}
