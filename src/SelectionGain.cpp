// SpectroCraft - the small volume slider on a selection (issue #162).
#include "SelectionGain.h"

namespace sc::selgain
{
juce::Rectangle<int> handleRect (juce::Rectangle<float> sel, juce::Rectangle<int> plot)
{
    const auto visible = sel.getIntersection (plot.toFloat());
    if (visible.getWidth() < 4.0f || visible.getHeight() < 4.0f) return {};
    const bool whole = plot.toFloat().contains (sel);
    const int y = (int) std::lround (visible.getY()) + 2;
    const int x = whole ? (int) std::lround (visible.getRight()) - kHandleW - 2
                        : (int) std::lround (visible.getX()) + 2;
    juce::Rectangle<int> r (x, y, kHandleW, kHandleH);
    // Keep it inside the plot even for a very narrow or low selection.
    return r.constrainedWithin (plot.reduced (1));
}

Drag begin (juce::Point<int> press, juce::Rectangle<int> area)
{
    Drag d;
    d.active = true;
    d.pressY = press.y;
    const int h = std::max (60, std::min (kSliderH, area.getHeight() - kTextH - 8));
    d.pxPerDb = (double) h / (kMaxDb - kMinDb);
    const int zeroFromTop = (int) std::lround (kMaxDb * d.pxPerDb);
    int top = press.y - zeroFromTop;
    top = std::clamp (top, area.getY() + 4, std::max (area.getY() + 4, area.getBottom() - h - kTextH - 4));
    int x = press.x + 14;
    if (x + kSliderW > area.getRight() - 2) x = press.x - 14 - kSliderW;
    d.track = { x, top, kSliderW, h };
    d.zeroY = top + zeroFromTop;
    return d;
}

void update (Drag& d, int y)
{
    double db = -(double) (y - d.pressY) / d.pxPerDb;
    db = std::clamp (db, kMinDb, kMaxDb);
    if (std::abs (db) < 0.5) db = 0.0;   // about a pixel and a half around the origin
    d.db = db;
}

juce::String dbText (double db)
{
    if (db == 0.0) return "0 dB";
    return (db > 0.0 ? "+" : "") + juce::String (db, 1) + " dB";
}

void drawHandle (juce::Graphics& g, juce::Rectangle<int> r, bool hover)
{
    if (r.isEmpty()) return;
    const auto b = r.toFloat();
    g.setColour (juce::Colour::fromRGBA (20, 22, 28, 210));
    g.fillRoundedRectangle (b, 3.0f);
    g.setColour (juce::Colours::white.withAlpha (hover ? 0.95f : 0.7f));
    g.drawRoundedRectangle (b.reduced (0.5f), 3.0f, 1.0f);
    // A vertical slider: its track and a knob in the middle.
    g.drawLine (b.getCentreX(), b.getY() + 4.0f, b.getCentreX(), b.getBottom() - 4.0f, 1.0f);
    g.fillRoundedRectangle (b.getX() + 2.0f, b.getCentreY() - 2.0f, b.getWidth() - 4.0f, 4.0f, 1.5f);
}

void drawSlider (juce::Graphics& g, const Drag& d)
{
    if (! d.active) return;
    const auto t = d.track.toFloat();
    const auto panel = t.withHeight (t.getHeight() + kTextH + 2.0f).expanded (3.0f);
    g.setColour (juce::Colour::fromRGBA (16, 18, 24, 225));
    g.fillRoundedRectangle (panel, 4.0f);
    g.setColour (juce::Colours::white.withAlpha (0.35f));
    g.drawRoundedRectangle (panel, 4.0f, 1.0f);

    // The track, the 0 dB origin, the value as a bar from the origin.
    const float cx = t.getCentreX();
    g.setColour (juce::Colours::white.withAlpha (0.4f));
    g.drawLine (cx, t.getY() + 2.0f, cx, t.getBottom() - 2.0f, 2.0f);
    g.setColour (juce::Colours::white);
    g.drawLine (t.getX() + 3.0f, (float) d.zeroY, t.getRight() - 3.0f, (float) d.zeroY, 1.0f);
    g.setFont (juce::FontOptions (9.0f));
    g.drawText ("0", juce::Rectangle<float> (t.getRight() - 11.0f, (float) d.zeroY - 11.0f, 10.0f, 10.0f),
                juce::Justification::centredRight, false);
    const float knobY = (float) std::clamp ((double) d.zeroY - d.db * d.pxPerDb, (double) t.getY(), (double) t.getBottom());
    const auto valueCol = d.db > 0.0 ? juce::Colour::fromRGB (255, 170, 60)
                        : d.db < 0.0 ? juce::Colour::fromRGB (90, 170, 255) : juce::Colours::white;
    g.setColour (valueCol.withAlpha (0.8f));
    g.fillRect (cx - 2.0f, std::min (knobY, (float) d.zeroY), 4.0f, std::abs (knobY - (float) d.zeroY));
    g.setColour (valueCol);
    g.fillRoundedRectangle (t.getX() + 4.0f, knobY - 3.0f, t.getWidth() - 8.0f, 6.0f, 2.0f);

    // The exact value under the slider.
    g.setColour (juce::Colours::white);
    g.setFont (juce::FontOptions (11.0f));
    g.drawText (dbText (d.db), juce::Rectangle<float> (t.getCentreX() - 30.0f, t.getBottom() + 2.0f, 60.0f, (float) kTextH),
                juce::Justification::centred, false);
}
}
