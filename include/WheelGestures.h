#pragma once

/**
 * SpectroCraft - mouse wheel and trackpad gestures over the timelines (issue #211).
 *
 * The waveform, the spectrogram, the tables track and the video window's tracks
 * ask forTrackView() / forPinch() what an event does, then apply it with their
 * own zoom and pan functions. No component here: the rules are tested alone.
 *
 * Over the plot (or the time ruler):
 *   - mouse wheel: zoom in time around the cursor (wheel up zooms in);
 *   - Shift + wheel: pan in time (wheel down moves to later time);
 *   - trackpad, two fingers left / right: pan in time, the picture following
 *     the fingers; two fingers up / down: zoom in time; pinch: zoom in time.
 * Over the vertical axis strip (amplitude, frequency or value):
 *   - mouse wheel: zoom that axis around the cursor;
 *   - Shift + wheel, or two fingers up / down on a trackpad: pan that axis
 *     (wheel down shows lower values);
 *   - pinch: zoom that axis.
 * Anywhere, over the plot or the axis strip (issue #216):
 *   - Ctrl + wheel: pan the vertical axis (wheel down shows lower values);
 *   - Alt + wheel: zoom the vertical axis around the cursor (wheel up zooms in).
 * Directions follow the system's scrolling direction, like any scrolled view.
 */

#include <JuceHeader.h>
#include <algorithm>
#include <cmath>

namespace sc::wheel
{
enum class Gesture { None, ZoomTime, PanTime, ZoomVertical, PanVertical };

struct Action
{
    Gesture gesture = Gesture::None;
    /** Zoom: the factor (> 1 zooms in). Pan: the fraction of the visible span
        the window moves by (> 0: towards later time, or higher values). */
    double amount = 0.0;
};

/** A wheel step's pan as a fraction of the visible span, with the sign of
    `delta`. A trackpad (smooth deltas, in points times 0.5 / 256 on macOS)
    moves the picture with the fingers over `pixels` (the plot's width or the
    axis' height); a mouse notch moves 5 % to 50 % of the span. */
inline double panFraction (const juce::MouseWheelDetails& w, float delta, int pixels)
{
    if (delta == 0.0f || ! std::isfinite (delta))
        return 0.0;
    if (w.isSmooth)
        return std::clamp ((double) delta * 512.0 / (double) std::max (1, pixels), -1.0, 1.0);
    const double step = std::clamp (std::abs ((double) delta) * 0.5, 0.05, 0.5);
    return delta > 0.0f ? step : -step;
}

/** A wheel step's zoom factor: 1.2 per mouse notch (wheel up zooms in, as
    before #211), and in proportion to the distance on a trackpad (2x for
    about 100 points, at most 2x per event). */
inline double zoomFactor (const juce::MouseWheelDetails& w, float delta)
{
    if (delta == 0.0f || ! std::isfinite (delta))
        return 1.0;
    if (w.isSmooth)
        return std::pow (2.0, std::clamp ((double) delta * 5.0, -1.0, 1.0));
    return delta > 0.0f ? 1.2 : 1.0 / 1.2;
}

/** The modifier keys the rules read. */
struct Keys
{
    bool shift = false, ctrl = false, alt = false;
    static Keys of (const juce::ModifierKeys& m) { return { m.isShiftDown(), m.isCtrlDown(), m.isAltDown() }; }
};

/** What a wheel event does over a timeline view. `onVerticalAxis`: the mouse
    is over the amplitude / frequency / value axis strip. A trackpad pan
    follows the fingers over `timePixels` (the plot's width) in time and over
    `verticalPixels` (the row's height) on the vertical axis. A macOS mouse
    wheel with Shift arrives as a horizontal scroll: it pans like Shift +
    wheel elsewhere. Ctrl + wheel pans and Alt + wheel zooms the vertical axis
    from anywhere (issue #216; Alt first when both are held). */
inline Action forTrackView (const juce::MouseWheelDetails& w, Keys keys, bool onVerticalAxis,
                            int timePixels, int verticalPixels)
{
    const bool horizontal = std::abs (w.deltaX) > std::abs (w.deltaY);
    const float along = horizontal ? w.deltaX : w.deltaY;
    if (along == 0.0f || ! std::isfinite (along))
        return {};

    if (keys.alt || keys.ctrl)
    {
        if (horizontal && w.isSmooth)
            return {};   // a sideways trackpad swipe: nothing to move vertically
        if (keys.alt)
            return w.isInertial ? Action {} : Action { Gesture::ZoomVertical, zoomFactor (w, along) };
        return { Gesture::PanVertical, panFraction (w, along, verticalPixels) };
    }

    if (! onVerticalAxis)
    {
        if (keys.shift || horizontal)
            return { Gesture::PanTime, -panFraction (w, along, timePixels) };
        if (w.isInertial)
            return {};   // no momentum zoom after a trackpad swipe
        return { Gesture::ZoomTime, zoomFactor (w, w.deltaY) };
    }

    if (horizontal && ! keys.shift)
        return {};   // sideways over the vertical axis: nothing to move
    if (keys.shift || w.isSmooth)
        return { Gesture::PanVertical, panFraction (w, along, verticalPixels) };
    return { Gesture::ZoomVertical, zoomFactor (w, w.deltaY) };
}

/** Shift alone, with one pixel size for both axes (`pixels`: the plot's
    width over the plot, the row's height over the axis). For views with no
    vertical axis, such as the Video window's tracks, where Ctrl and Alt keep
    the plain wheel's zoom. */
inline Action forTrackView (const juce::MouseWheelDetails& w, bool shift, bool onVerticalAxis, int pixels)
{
    return forTrackView (w, Keys { shift, false, false }, onVerticalAxis, pixels, pixels);
}

/** A trackpad pinch (Component::mouseMagnify, > 1 when the fingers spread):
    zoom in time over the plot, or the vertical axis over its strip. */
inline Action forPinch (float scaleFactor, bool onVerticalAxis)
{
    if (! (scaleFactor > 0.0f) || ! std::isfinite (scaleFactor) || scaleFactor == 1.0f)
        return {};
    return { onVerticalAxis ? Gesture::ZoomVertical : Gesture::ZoomTime, (double) scaleFactor };
}
} // namespace sc::wheel
