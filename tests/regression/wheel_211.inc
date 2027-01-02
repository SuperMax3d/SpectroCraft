// Issue #211: panning the timeline with the mouse wheel and the trackpad.
//   Shift + wheel over the plot pans in time (wheel down: later), the wheel
//   alone still zooms; on a trackpad two fingers left / right pan, a pinch
//   zooms. Over the vertical axis strip the same gestures pan / zoom that axis.
// The rules are include/WheelGestures.h (sc::wheel); the views apply them
// (WaveformView, SpectralView, TablesTrackView, VideoTracksPanel).
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, makeTempFile,
// writeWav, mkMouse, scAssertCounter).

namespace wheel211
{
    static juce::MouseWheelDetails mouseNotch (float dy, float dx = 0.0f)
    {
        juce::MouseWheelDetails w;
        w.deltaX = dx; w.deltaY = dy; w.isReversed = false; w.isSmooth = false; w.isInertial = false;
        return w;
    }

    static juce::MouseWheelDetails trackpad (float dx, float dy, bool inertial = false)
    {
        auto w = mouseNotch (dy, dx);
        w.isSmooth = true;
        w.isInertial = inertial;
        return w;
    }

    static bool approx211 (double a, double b, double tol = 1e-9) { return std::abs (a - b) <= tol; }
}

static void testWheelGestureRules211()
{
    using namespace wheel211;
    namespace sw = sc::wheel;

    // Over the plot, a mouse: the wheel zooms in time (up zooms in, 1.2 a notch).
    auto a = sw::forTrackView (mouseNotch (+0.234f), false, false, 1000);
    CHECK (a.gesture == sw::Gesture::ZoomTime && approx211 (a.amount, 1.2), "#211: wheel up zooms in time (1.2)");
    a = sw::forTrackView (mouseNotch (-0.234f), false, false, 1000);
    CHECK (a.gesture == sw::Gesture::ZoomTime && approx211 (a.amount, 1.0 / 1.2), "#211: wheel down zooms out");

    // Shift + wheel pans: down = later time, up = earlier, a step of the span.
    a = sw::forTrackView (mouseNotch (-0.234f), true, false, 1000);
    CHECK (a.gesture == sw::Gesture::PanTime && a.amount > 0.05 && a.amount < 0.2,
           "#211: Shift + wheel down pans to later time (" + juce::String (a.amount, 3) + " of the span)");
    a = sw::forTrackView (mouseNotch (+0.234f), true, false, 1000);
    CHECK (a.gesture == sw::Gesture::PanTime && a.amount < -0.05, "#211: Shift + wheel up pans to earlier time");
    // A macOS mouse with Shift scrolls sideways: the same pan.
    a = sw::forTrackView (mouseNotch (0.0f, -0.04f), true, false, 1000);
    CHECK (a.gesture == sw::Gesture::PanTime && approx211 (a.amount, 0.05),
           "#211: Shift + wheel as a horizontal scroll (macOS) pans, at least 5 % a notch");
    // A big notch moves at most half the span.
    a = sw::forTrackView (mouseNotch (-5.0f), true, false, 1000);
    CHECK (approx211 (a.amount, 0.5), "#211: a pan step is at most half the span");

    // A trackpad: two fingers sideways pan, the picture following the fingers.
    a = sw::forTrackView (trackpad (-0.1f, 0.01f), false, false, 1024);
    CHECK (a.gesture == sw::Gesture::PanTime && approx211 (a.amount, 0.1 * 512.0 / 1024.0, 1e-6),
           "#211: two fingers sideways pan in time, following the fingers");
    a = sw::forTrackView (trackpad (0.02f, -0.1f), false, false, 1024);
    CHECK (a.gesture == sw::Gesture::ZoomTime && approx211 (a.amount, std::pow (2.0, -0.5), 1e-6),
           "#211: two fingers up / down zoom in time, in proportion to the distance");
    CHECK (sw::forTrackView (trackpad (0.0f, -0.1f, true), false, false, 1024).gesture == sw::Gesture::None,
           "#211: no zoom from a swipe's momentum");
    CHECK (sw::forTrackView (trackpad (-0.1f, 0.0f, true), false, false, 1024).gesture == sw::Gesture::PanTime,
           "#211: a sideways swipe's momentum keeps panning");
    CHECK (sw::forTrackView (trackpad (0.0f, 0.0f), false, false, 1024).gesture == sw::Gesture::None,
           "#211: an empty event does nothing");

    // Over the vertical axis: the wheel zooms it, Shift + wheel or a trackpad pans it.
    a = sw::forTrackView (mouseNotch (+0.234f), false, true, 300);
    CHECK (a.gesture == sw::Gesture::ZoomVertical && approx211 (a.amount, 1.2), "#211: wheel over the axis zooms it");
    a = sw::forTrackView (mouseNotch (-0.234f), true, true, 300);
    CHECK (a.gesture == sw::Gesture::PanVertical && a.amount < -0.05,
           "#211: Shift + wheel down over the axis shows lower values");
    a = sw::forTrackView (trackpad (0.0f, 0.06f), false, true, 300);
    CHECK (a.gesture == sw::Gesture::PanVertical && approx211 (a.amount, 0.06 * 512.0 / 300.0, 1e-6),
           "#211: two fingers up / down over the axis pan it, following the fingers");
    CHECK (sw::forTrackView (trackpad (-0.1f, 0.0f), false, true, 300).gesture == sw::Gesture::None,
           "#211: sideways over the axis: nothing");

    // Pinch: zoom the axis under the fingers.
    a = sw::forPinch (1.25f, false);
    CHECK (a.gesture == sw::Gesture::ZoomTime && approx211 (a.amount, 1.25), "#211: pinch over the plot zooms in time");
    a = sw::forPinch (0.8f, true);
    CHECK (a.gesture == sw::Gesture::ZoomVertical && approx211 (a.amount, 0.8, 1e-6), "#211: pinch over the axis zooms it");
    CHECK (sw::forPinch (1.0f, false).gesture == sw::Gesture::None
               && sw::forPinch (0.0f, false).gesture == sw::Gesture::None
               && sw::forPinch (std::numeric_limits<float>::quiet_NaN(), true).gesture == sw::Gesture::None,
           "#211: a pinch of 1, 0 or NaN does nothing");
}

static void testWheelPanViews211()
{
    using namespace wheel211;
    const auto assertsBefore = scAssertCounter().count.load();
    const juce::File wav = makeTempFile ("wheel_211.wav");
    writeWav (wav, 1, 48000.0, 10 * 48000, [] (int, int64_t f, double rate)
    { return 0.4f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * (double) f / rate); });
    Application app;
    if (!app.openFile (wav)) { CHECK (false, "#211: open the generated wav"); wav.deleteFile(); return; }
    const juce::ModifierKeys none, shiftKey (juce::ModifierKeys::shiftModifier);

    // ---- Spectrogram
    {
        SpectralView view (app);
        app.settings.setFreqScale (FreqScale::Log);
        view.setSettings (app.settings);
        view.setSize (900, 400);
        view.setVisibleChannels ({ 0 });
        view.setViewRange (2.0, 4.0);
        view.setFrequencyRange (100.0, 10000.0);
        const auto pr = view.plotRect();
        const int cx = pr.getCentreX(), cy = pr.getCentreY();

        view.mouseWheelMove (mkMouse (view, cx, cy, shiftKey), mouseNotch (-0.234f));
        const double s1 = view.getViewStart(), e1 = view.getViewEnd();
        CHECK (s1 > 2.1 && approx211 (e1 - s1, 2.0, 1e-9),
               "#211: spectrogram: Shift + wheel down pans to later time, same span ("
               + juce::String (s1, 3) + " s)");
        CHECK (approx211 (view.getFreqMin(), 100.0, 1e-6) && approx211 (view.getFreqMax(), 10000.0, 1e-6),
               "#211: spectrogram: Shift + wheel no longer zooms the frequencies");
        view.mouseWheelMove (mkMouse (view, cx, cy, shiftKey), mouseNotch (+0.234f));
        CHECK (approx211 (view.getViewStart(), 2.0, 1e-9), "#211: spectrogram: Shift + wheel up pans back");

        // Trackpad: sideways pan follows the fingers; pinch zooms in time.
        view.mouseWheelMove (mkMouse (view, cx, cy, none), trackpad (-0.05f, 0.0f));
        CHECK (approx211 (view.getViewStart() - 2.0, 0.05 * 512.0 / pr.getWidth() * 2.0, 1e-6),
               "#211: spectrogram: two fingers sideways move the picture with them");
        view.setViewRange (2.0, 4.0);
        view.mouseMagnify (mkMouse (view, cx, cy, none), 2.0f);
        CHECK (approx211 (view.getViewEnd() - view.getViewStart(), 1.0, 1e-6), "#211: spectrogram: a pinch zooms in time");
        view.setViewRange (2.0, 4.0);

        // The plain wheel still zooms in time.
        view.mouseWheelMove (mkMouse (view, cx, cy, none), mouseNotch (+0.234f));
        CHECK (approx211 (view.getViewEnd() - view.getViewStart(), 2.0 / 1.2, 1e-6), "#211: spectrogram: the wheel still zooms in time");
        view.setViewRange (2.0, 4.0);

        // Pans stop at the file's ends, keeping the span.
        for (int i = 0; i < 40; ++i)
            view.mouseWheelMove (mkMouse (view, cx, cy, shiftKey), mouseNotch (-0.234f));
        CHECK (approx211 (view.getViewEnd(), 10.0, 1e-6) && approx211 (view.getViewStart(), 8.0, 1e-6),
               "#211: spectrogram: panning stops at the end of the file");
        view.setViewRange (2.0, 4.0);

        // Over the frequency axis: Shift + wheel pans the frequencies (log:
        // the ratio stays), the wheel alone still zooms them, a pinch zooms.
        const int ax = pr.getX() > 4 ? pr.getX() - 4 : pr.getRight() + 4;
        const double ratio0 = view.getFreqMax() / view.getFreqMin();
        view.mouseWheelMove (mkMouse (view, ax, cy, shiftKey), mouseNotch (-0.234f));
        CHECK (view.getFreqMin() < 100.0 - 1e-6 && approx211 (view.getFreqMax() / view.getFreqMin(), ratio0, 1e-6)
                   && approx211 (view.getViewStart(), 2.0, 1e-9),
               "#211: spectrogram: Shift + wheel down over the axis shows lower frequencies, same span ("
               + juce::String (view.getFreqMin(), 1) + " Hz)");
        view.mouseWheelMove (mkMouse (view, ax, cy, shiftKey), mouseNotch (+0.234f));
        CHECK (approx211 (view.getFreqMin(), 100.0, 1e-6) && approx211 (view.getFreqMax(), 10000.0, 1e-6),
               "#211: spectrogram: Shift + wheel up over the axis pans back");
        for (int i = 0; i < 40; ++i)
            view.mouseWheelMove (mkMouse (view, ax, cy, none), trackpad (0.0f, 0.05f));
        CHECK (approx211 (view.getFreqMax(), 24000.0, 1e-6) && approx211 (view.getFreqMax() / view.getFreqMin(), ratio0, 1e-6),
               "#211: spectrogram: a trackpad over the axis pans up to Nyquist, keeping the span");
        view.setFrequencyRange (100.0, 10000.0);
        view.mouseWheelMove (mkMouse (view, ax, cy, none), mouseNotch (+0.234f));
        CHECK (view.getFreqMax() / view.getFreqMin() < ratio0 - 1e-6, "#211: spectrogram: the wheel over the axis still zooms it");
        view.setFrequencyRange (100.0, 10000.0);
        view.mouseMagnify (mkMouse (view, ax, cy, none), 2.0f);
        CHECK (view.getFreqMax() / view.getFreqMin() < ratio0 - 1e-6 && approx211 (view.getViewStart(), 2.0, 1e-9),
               "#211: spectrogram: a pinch over the axis zooms the frequencies only");
    }

    // ---- Waveform
    {
        WaveformView view (app);
        view.setSize (900, 300);
        view.setViewRange (2.0, 4.0);
        const auto pr = view.plotRect();
        const int cx = pr.getCentreX(), cy = pr.getCentreY();

        view.mouseWheelMove (mkMouse (view, cx, cy, shiftKey), mouseNotch (-0.234f));
        CHECK (view.getViewStart() > 2.1 && approx211 (view.getViewEnd() - view.getViewStart(), 2.0, 1e-9)
                   && approx211 (view.getVisibleAmpHalf(), 1.0 / 0.9, 1e-9),
               "#211: waveform: Shift + wheel down pans to later time, no vertical zoom");
        view.setViewRange (2.0, 4.0);
        view.mouseMagnify (mkMouse (view, cx, cy, none), 2.0f);
        CHECK (approx211 (view.getViewEnd() - view.getViewStart(), 1.0, 1e-6), "#211: waveform: a pinch zooms in time");
        view.setViewRange (2.0, 4.0);

        const int ax = pr.getX() > 4 ? pr.getX() - 4 : pr.getRight() + 4;
        view.mouseWheelMove (mkMouse (view, ax, cy, shiftKey), mouseNotch (-0.234f));
        CHECK (view.getVerticalOffset() < -0.05 && approx211 (view.getViewStart(), 2.0, 1e-9),
               "#211: waveform: Shift + wheel down over the axis shows lower values ("
               + juce::String (view.getVerticalOffset(), 3) + ")");
        view.mouseWheelMove (mkMouse (view, ax, cy, shiftKey), mouseNotch (+0.234f));
        CHECK (approx211 (view.getVerticalOffset(), 0.0, 1e-9), "#211: waveform: Shift + wheel up over the axis pans back");
        view.mouseMagnify (mkMouse (view, ax, cy, none), 2.0f);
        CHECK (approx211 (view.getVisibleAmpHalf(), 1.0 / 1.8, 1e-6), "#211: waveform: a pinch over the axis zooms the amplitude");
        view.mouseWheelMove (mkMouse (view, ax, cy, none), mouseNotch (-0.234f));
        CHECK (approx211 (view.getVisibleAmpHalf(), 1.2 / 1.8, 1e-6), "#211: waveform: the wheel over the axis still zooms it");
    }

    // ---- Tables track (the shared time window through onTimeWindow)
    {
        TablesTrackView track (app);
        track.setSize (900, 200);
        track.setTimeRange (2.0, 4.0);
        double gotT0 = -1.0, gotT1 = -1.0;
        track.onTimeWindow = [&] (double a, double b) { gotT0 = a; gotT1 = b; track.setTimeRange (a, b); };
        const int px = app.settings.trackAxisOnRight ? 300 : 600, py = 100;
        track.mouseWheelMove (mkMouse (track, px, py, shiftKey), mouseNotch (-0.234f));
        CHECK (gotT0 > 2.1 && approx211 (gotT1 - gotT0, 2.0, 1e-9), "#211: tables track: Shift + wheel down pans to later time");
        track.setTimeRange (2.0, 4.0);
        track.mouseWheelMove (mkMouse (track, px, py, none), mouseNotch (+0.234f));
        CHECK (approx211 (gotT1 - gotT0, 2.0 / 1.2, 1e-6), "#211: tables track: wheel up zooms in, like the other tracks");
        track.setTimeRange (2.0, 4.0);

        const int ax = app.settings.trackAxisOnRight ? 900 - 4 : 4;
        const auto v0 = track.visibleRange();
        track.mouseWheelMove (mkMouse (track, ax, py, shiftKey), mouseNotch (-0.234f));
        const auto v1 = track.visibleRange();
        CHECK (v1.first < v0.first - 1e-9 && approx211 (v1.second - v1.first, v0.second - v0.first, 1e-9),
               "#211: tables track: Shift + wheel down over the value axis shows lower values");
        track.mouseMagnify (mkMouse (track, ax, py, none), 2.0f);
        const auto v2 = track.visibleRange();
        CHECK (approx211 (v2.second - v2.first, (v1.second - v1.first) / 2.0, 1e-9),
               "#211: tables track: a pinch over the value axis zooms the values");
    }

    CHECK (scAssertCounter().count.load() == assertsBefore, "#211: no assertion");
    wav.deleteFile();
}
