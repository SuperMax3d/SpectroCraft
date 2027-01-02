// Issue #216: more wheel shortcuts, and a pan that no longer zooms.
//   Ctrl + wheel pans the vertical axis and Alt + wheel zooms it, from
//   anywhere over the plot (or the axis strip) of the waveform, the
//   spectrogram and the tables track (include/WheelGestures.h).
//   A middle-drag (or an axis drag) past 0 Hz or Nyquist stops there and
//   keeps the zoom, instead of squeezing the range (SpectralView, and the
//   Frequency Analysis graph's log axis).
// Included by tests/UnitTests.cpp after wheel_211.inc; uses its helpers
// (wheel211::) and UnitTests.cpp's (CHECK, makeTempFile, writeWav, mkMouse).

static void testWheelModifierRules216()
{
    using namespace wheel211;
    namespace sw = sc::wheel;
    const sw::Keys ctrl { false, true, false }, alt { false, false, true }, both { false, true, true },
                   shift { true, false, false }, none;

    // Ctrl + wheel: vertical pan, over the plot as over the axis.
    auto a = sw::forTrackView (mouseNotch (-0.234f), ctrl, false, 1000, 300);
    CHECK (a.gesture == sw::Gesture::PanVertical && a.amount < -0.05 && a.amount > -0.2,
           "#216: Ctrl + wheel down over the plot pans the vertical axis down (" + juce::String (a.amount, 3) + ")");
    a = sw::forTrackView (mouseNotch (+0.234f), ctrl, true, 1000, 300);
    CHECK (a.gesture == sw::Gesture::PanVertical && a.amount > 0.05, "#216: Ctrl + wheel up over the axis pans it up");
    // Alt + wheel: vertical zoom (wheel up zooms in), anywhere.
    a = sw::forTrackView (mouseNotch (+0.234f), alt, false, 1000, 300);
    CHECK (a.gesture == sw::Gesture::ZoomVertical && approx211 (a.amount, 1.2), "#216: Alt + wheel up over the plot zooms the vertical axis in");
    a = sw::forTrackView (mouseNotch (-0.234f), alt, true, 1000, 300);
    CHECK (a.gesture == sw::Gesture::ZoomVertical && approx211 (a.amount, 1.0 / 1.2), "#216: Alt + wheel down over the axis zooms out");
    CHECK (sw::forTrackView (mouseNotch (+0.234f), both, false, 1000, 300).gesture == sw::Gesture::ZoomVertical,
           "#216: Ctrl and Alt together: Alt's zoom");

    // A trackpad with Ctrl: the picture follows the fingers over the row's
    // height, not the plot's width; Alt: in proportion; a sideways swipe or
    // a swipe's momentum zooms nothing.
    a = sw::forTrackView (trackpad (0.0f, 0.06f), ctrl, false, 1000, 300);
    CHECK (a.gesture == sw::Gesture::PanVertical && approx211 (a.amount, 0.06 * 512.0 / 300.0, 1e-6),
           "#216: Ctrl + two fingers over the plot pan the vertical axis with the fingers");
    a = sw::forTrackView (trackpad (0.0f, 0.1f), alt, false, 1000, 300);
    CHECK (a.gesture == sw::Gesture::ZoomVertical && approx211 (a.amount, std::pow (2.0, 0.5), 1e-6),
           "#216: Alt + two fingers zoom the vertical axis in proportion");
    CHECK (sw::forTrackView (trackpad (-0.1f, 0.0f), ctrl, false, 1000, 300).gesture == sw::Gesture::None
               && sw::forTrackView (trackpad (0.0f, 0.1f, true), alt, false, 1000, 300).gesture == sw::Gesture::None,
           "#216: Ctrl / Alt with a sideways swipe or a swipe's momentum: nothing");

    // The #211 gestures are unchanged.
    a = sw::forTrackView (mouseNotch (-0.234f), shift, false, 1000, 300);
    CHECK (a.gesture == sw::Gesture::PanTime && a.amount > 0.05, "#216: Shift + wheel still pans in time");
    a = sw::forTrackView (mouseNotch (+0.234f), none, false, 1000, 300);
    CHECK (a.gesture == sw::Gesture::ZoomTime && approx211 (a.amount, 1.2), "#216: the wheel alone still zooms in time");
    a = sw::forTrackView (trackpad (-0.1f, 0.0f), none, false, 1024, 300);
    CHECK (a.gesture == sw::Gesture::PanTime && approx211 (a.amount, 0.1 * 512.0 / 1024.0, 1e-6),
           "#216: a sideways swipe still pans in time over the plot's width");
    a = sw::forTrackView (trackpad (0.0f, 0.06f), none, true, 1000, 300);
    CHECK (a.gesture == sw::Gesture::PanVertical && approx211 (a.amount, 0.06 * 512.0 / 300.0, 1e-6),
           "#216: two fingers over the axis still pan it over the row's height");
}

static void testWheelModifierViews216()
{
    using namespace wheel211;
    const auto assertsBefore = scAssertCounter().count.load();
    const juce::File wav = makeTempFile ("wheel_216.wav");
    writeWav (wav, 2, 48000.0, 10 * 48000, [] (int, int64_t f, double rate)
    { return 0.4f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * (double) f / rate); });
    Application app;
    if (!app.openFile (wav)) { CHECK (false, "#216: open the generated wav"); wav.deleteFile(); return; }
    const juce::ModifierKeys none, ctrlKey (juce::ModifierKeys::ctrlModifier), altKey (juce::ModifierKeys::altModifier);

    // ---- Spectrogram (one row, log axis)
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

        view.mouseWheelMove (mkMouse (view, cx, cy, ctrlKey), mouseNotch (-0.234f));
        CHECK (view.getFreqMin() < 100.0 - 1e-6 && approx211 (view.getFreqMax() / view.getFreqMin(), 100.0, 1e-6)
                   && approx211 (view.getViewStart(), 2.0, 1e-9) && approx211 (view.getViewEnd(), 4.0, 1e-9),
               "#216: spectrogram: Ctrl + wheel down over the plot shows lower frequencies, time unchanged ("
                   + juce::String (view.getFreqMin(), 1) + " Hz)");
        view.mouseWheelMove (mkMouse (view, cx, cy, ctrlKey), mouseNotch (+0.234f));
        CHECK (approx211 (view.getFreqMin(), 100.0, 1e-6) && approx211 (view.getFreqMax(), 10000.0, 1e-6),
               "#216: spectrogram: Ctrl + wheel up pans back");

        view.mouseWheelMove (mkMouse (view, cx, cy, altKey), mouseNotch (+0.234f));
        CHECK (approx211 (view.getFreqMax() / view.getFreqMin(), std::pow (100.0, 1.0 / 1.2), 1e-3)
                   && approx211 (std::sqrt (view.getFreqMin() * view.getFreqMax()), 1000.0, 15.0)
                   && approx211 (view.getViewEnd() - view.getViewStart(), 2.0, 1e-9),
               "#216: spectrogram: Alt + wheel up over the plot zooms the frequencies around the cursor, not the time");
    }

    // Mel wheel zoom keeps the frequency under the cursor. Panning keeps
    // the new span in Mel space, even at the 0 Hz limit.
    {
        SpectralView view (app);
        auto settings = app.settings;
        settings.setFreqScale (FreqScale::Mel);
        view.setSettings (settings);
        view.setSize (900, 400);
        view.setVisibleChannels ({ 0 });
        view.setViewRange (2.0, 4.0);
        view.setFrequencyRange (0.0, 10000.0);
        const auto row = view.rowRects().front();
        const int x = row.getCentreX(), y = row.getCentreY();
        const auto cursorHz = [&] { return view.yToFreq ((float) (y - row.getY()), row.getHeight()); };
        const auto span = [&] { return std::log ((700.0 + view.getFreqMax()) / (700.0 + view.getFreqMin())); };
        const double anchor = cursorHz(), zoomed = span() / 1.2;
        view.mouseWheelMove (mkMouse (view, x, y, altKey), mouseNotch (+0.234f));
        CHECK (approx211 (cursorHz(), anchor, 1e-5) && approx211 (span(), zoomed, 1e-6),
               "Mel zoom keeps the cursor frequency and scales the Mel span");
        view.mouseWheelMove (mkMouse (view, x, y, ctrlKey), mouseNotch (-0.234f));
        CHECK (approx211 (view.getFreqMin(), 0.0, 1e-6) && approx211 (span(), zoomed, 1e-6),
               "Mel pan stops at 0 Hz without squeezing the zoom");

        // Narrow Mel window (0..2 Hz) pans cleanly by wheel well past the old
        // 1% Hz guard (> 1 kHz) and reverses back to 0 Hz, keeping the Mel span.
        const double nyq = app.audioEngine().sampleRate() * 0.5;
        view.setFrequencyRange (0.0, 2.0);
        const double narrowSpan = span();
        for (int i = 0; i < 800; ++i)
            view.mouseWheelMove (mkMouse (view, x, y, ctrlKey), mouseNotch (+1.0f));
        CHECK (view.getFreqMin() > 1000.0 && approx211 (span(), narrowSpan, 1e-5),
               "narrow Mel wheel pan moves past 1 kHz keeping the Mel span ("
                   + juce::String (view.getFreqMin(), 2) + "-" + juce::String (view.getFreqMax(), 2) + " Hz)");
        for (int i = 0; i < 900 && view.getFreqMin() > 1e-5; ++i)
            view.mouseWheelMove (mkMouse (view, x, y, ctrlKey), mouseNotch (-1.0f));
        CHECK (approx211 (view.getFreqMin(), 0.0, 1e-5) && approx211 (span(), narrowSpan, 1e-5),
               "narrow Mel wheel pan reverses back to 0 Hz keeping the Mel span");
        // And near Nyquist, wheel panning stops cleanly at Nyquist keeping a narrow Mel span.
        const double aNyq = freqToAxis (nyq, FreqScale::Mel);
        const double aNarrow = freqToAxis (2.0, FreqScale::Mel) - freqToAxis (0.0, FreqScale::Mel);
        view.setFrequencyRange (axisToFreq (aNyq - 1.5 * aNarrow, FreqScale::Mel),
                                axisToFreq (aNyq - 0.5 * aNarrow, FreqScale::Mel));
        for (int i = 0; i < 30; ++i)
            view.mouseWheelMove (mkMouse (view, x, y, ctrlKey), mouseNotch (+1.0f));
        CHECK (approx211 (view.getFreqMax(), nyq, 1e-3) && approx211 (span(), narrowSpan, 1e-5),
               "narrow Mel wheel pan stops at Nyquist without squeezing the zoom ("
                   + juce::String (view.getFreqMin(), 2) + "-" + juce::String (view.getFreqMax(), 2) + " Hz)");
    }

    // ---- Spectrogram, two rows: Alt + wheel zooms around the cursor's
    // frequency in the row under it (each row has its own axis).
    {
        SpectralView view (app);
        app.settings.setFreqScale (FreqScale::Log);
        view.setSettings (app.settings);
        view.setSize (900, 600);
        view.setVisibleChannels ({ 0, 1 });
        view.setViewRange (2.0, 4.0);
        view.setFrequencyRange (100.0, 10000.0);
        const auto rows = view.rowRects();
        CHECK (rows.size() == 2, "#216: two channel rows");
        if (rows.size() == 2)
        {
            const auto& r = rows[1];
            // Exactly half way down the second row: 1000 Hz on this log axis.
            const int y = r.getY() + r.getHeight() / 2;
            const double fAt = std::exp (std::log (100.0) + (1.0 - (double) (r.getHeight() / 2) / r.getHeight())
                                                          * (std::log (10000.0) - std::log (100.0)));
            view.mouseWheelMove (mkMouse (view, view.plotRect().getCentreX(), y, altKey), mouseNotch (+0.234f));
            const double lo = view.getFreqMin(), hi = view.getFreqMax();
            const double fAfter = std::exp (std::log (lo) + (1.0 - (double) (r.getHeight() / 2) / r.getHeight())
                                                            * (std::log (hi) - std::log (lo)));
            CHECK (hi / lo < 100.0 - 1e-6 && std::abs (fAfter - fAt) < 1e-6 * fAt,
                   "#216: spectrogram: in the second row, the frequency under the cursor stays put ("
                       + juce::String (fAt, 1) + " -> " + juce::String (fAfter, 1) + " Hz)");
        }
    }

    // ---- Waveform
    {
        WaveformView view (app);
        view.setSize (900, 300);
        view.setVisibleChannels ({ 0 });
        view.setViewRange (2.0, 4.0);
        const auto pr = view.plotRect();
        const int cx = pr.getCentreX(), cy = pr.getCentreY();
        view.mouseWheelMove (mkMouse (view, cx, cy, ctrlKey), mouseNotch (-0.234f));
        CHECK (view.getVerticalOffset() < -0.05 && approx211 (view.getViewStart(), 2.0, 1e-9)
                   && approx211 (view.getVisibleAmpHalf(), 1.0 / 0.9, 1e-9),
               "#216: waveform: Ctrl + wheel down over the plot shows lower values ("
                   + juce::String (view.getVerticalOffset(), 3) + "), no zoom");
        view.mouseWheelMove (mkMouse (view, cx, cy, altKey), mouseNotch (+0.234f));
        CHECK (approx211 (view.getVisibleAmpHalf(), 1.0 / (0.9 * 1.2), 1e-9)
                   && approx211 (view.getViewEnd() - view.getViewStart(), 2.0, 1e-9),
               "#216: waveform: Alt + wheel up over the plot zooms the amplitude, not the time");
    }

    // ---- Tables track
    {
        TablesTrackView track (app);
        track.setSize (900, 200);
        track.setTimeRange (2.0, 4.0);
        int timeCalls = 0;
        track.onTimeWindow = [&] (double a, double b) { ++timeCalls; track.setTimeRange (a, b); };
        const int px = app.settings.trackAxisOnRight ? 300 : 600, py = 100;
        const auto v0 = track.visibleRange();
        track.mouseWheelMove (mkMouse (track, px, py, ctrlKey), mouseNotch (-0.234f));
        const auto v1 = track.visibleRange();
        CHECK (v1.first < v0.first - 1e-9 && approx211 (v1.second - v1.first, v0.second - v0.first, 1e-9) && timeCalls == 0,
               "#216: tables track: Ctrl + wheel down over the data shows lower values, time unchanged");
        track.mouseWheelMove (mkMouse (track, px, py, altKey), mouseNotch (+0.234f));
        const auto v2 = track.visibleRange();
        CHECK (approx211 (v2.second - v2.first, (v1.second - v1.first) / 1.2, 1e-9) && timeCalls == 0,
               "#216: tables track: Alt + wheel up over the data zooms the values, not the time");
    }

    CHECK (scAssertCounter().count.load() == assertsBefore, "#216: no assertion");
    wav.deleteFile();
}

// A middle-drag (or a frequency axis drag) past 0 Hz or Nyquist stops there
// and keeps the zoom; it used to pin that edge and squeeze the range.
static void testPanStopsAtFrequencyEdges216()
{
    using namespace wheel211;
    const auto assertsBefore = scAssertCounter().count.load();
    const juce::File wav = makeTempFile ("pan_edge_216.wav");
    writeWav (wav, 1, 48000.0, 4 * 48000, [] (int, int64_t f, double rate)
    { return 0.4f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * (double) f / rate); });
    Application app;
    if (!app.openFile (wav)) { CHECK (false, "#216: open the generated wav"); wav.deleteFile(); return; }
    const double nyq = app.audioEngine().sampleRate() * 0.5;
    const juce::ModifierKeys mmb (juce::ModifierKeys::middleButtonModifier), lmb (juce::ModifierKeys::leftButtonModifier);

    // ---- Spectrogram, linear axis: middle-drag up (lower frequencies) far past 0 Hz.
    {
        SpectralView view (app);
        app.settings.setFreqScale (FreqScale::Linear);
        view.setSettings (app.settings);
        view.setSize (900, 400);
        view.setVisibleChannels ({ 0 });
        view.setViewRange (1.0, 3.0);
        view.setFrequencyRange (500.0, 2500.0);
        const auto pr = view.plotRect();
        const int cx = pr.getCentreX(), cy = pr.getCentreY();
        view.mouseDown (mkMouse (view, cx, cy, mmb));
        for (int y = cy - 50; y >= cy - 1500; y -= 50)
            view.mouseDrag (mkMouse (view, cx, y, mmb));
        CHECK (approx211 (view.getFreqMin(), 1.0, 1e-6) && approx211 (view.getFreqMax() - view.getFreqMin(), 2000.0, 1e-6),
               "#216: spectrogram (linear): a middle-drag past 0 Hz stops there and keeps the zoom ("
                   + juce::String (view.getFreqMin(), 1) + " - " + juce::String (view.getFreqMax(), 1) + " Hz)");
        for (int y = cy - 1500; y <= cy + 30000; y += 500)
            view.mouseDrag (mkMouse (view, cx, y, mmb));
        CHECK (approx211 (view.getFreqMax(), nyq, 1e-6) && approx211 (view.getFreqMax() - view.getFreqMin(), 2000.0, 1e-6),
               "#216: spectrogram (linear): past Nyquist too ("
                   + juce::String (view.getFreqMin(), 1) + " - " + juce::String (view.getFreqMax(), 1) + " Hz)");
        view.mouseUp (mkMouse (view, cx, cy + 30000, mmb));

        // The frequency axis strip's left-drag goes the same way.
        view.setFrequencyRange (500.0, 2500.0);
        const int ax = pr.getX() > 4 ? pr.getX() - 4 : pr.getRight() + 4;
        view.mouseDown (mkMouse (view, ax, cy, lmb));
        for (int y = cy - 50; y >= cy - 1500; y -= 50)
            view.mouseDrag (mkMouse (view, ax, y, lmb));
        CHECK (approx211 (view.getFreqMin(), 1.0, 1e-6) && approx211 (view.getFreqMax() - view.getFreqMin(), 2000.0, 1e-6),
               "#216: spectrogram (linear): an axis drag past 0 Hz keeps the zoom too");
        view.mouseUp (mkMouse (view, ax, cy - 1500, lmb));
        CHECK (approx211 (view.getViewStart(), 1.0, 1e-9), "#216: the axis drag leaves the time alone");
    }

    // ---- Spectrogram, log axis: the ratio is kept at the edges.
    {
        SpectralView view (app);
        app.settings.setFreqScale (FreqScale::Log);
        view.setSettings (app.settings);
        view.setSize (900, 400);
        view.setVisibleChannels ({ 0 });
        view.setViewRange (1.0, 3.0);
        view.setFrequencyRange (100.0, 10000.0);
        const auto row = view.rowRects().front();
        const int cx = view.plotRect().getCentreX();
        for (int i = 0; i < 4; ++i)   // bottom to top of the row, four times
        {
            view.mouseDown (mkMouse (view, cx, row.getBottom() - 2, mmb));
            view.mouseDrag (mkMouse (view, cx, row.getY() + 2, mmb));
            view.mouseUp (mkMouse (view, cx, row.getY() + 2, mmb));
        }
        CHECK (approx211 (view.getFreqMin(), 1.0, 1e-6) && approx211 (view.getFreqMax() / view.getFreqMin(), 100.0, 1e-6),
               "#216: spectrogram (log): a middle-drag past the bottom keeps the zoom ("
                   + juce::String (view.getFreqMin(), 2) + " - " + juce::String (view.getFreqMax(), 1) + " Hz)");
        for (int i = 0; i < 8; ++i)   // top to bottom
        {
            view.mouseDown (mkMouse (view, cx, row.getY() + 2, mmb));
            view.mouseDrag (mkMouse (view, cx, row.getBottom() - 2, mmb));
            view.mouseUp (mkMouse (view, cx, row.getBottom() - 2, mmb));
        }
        CHECK (approx211 (view.getFreqMax(), nyq, 1e-6) && approx211 (view.getFreqMax() / view.getFreqMin(), 100.0, 1e-6),
               "#216: spectrogram (log): and past Nyquist");
    }

    // ---- Frequency Analysis graph, log frequency axis: the same at 1 Hz and Nyquist.
    {
        FFTAnalysisView view (app);
        view.setSize (600, 300);
        view.setAxisMode (1);   // "FFT Log"
        const double ratio0 = view.getFreqHi() / view.getFreqLo();
        CHECK (view.getFreqLo() > 0.0 && ratio0 > 2.0, "#216: analysis graph: a log frequency window ("
                   + juce::String (view.getFreqLo(), 1) + " - " + juce::String (view.getFreqHi(), 1) + " Hz)");
        for (int i = 0; i < 30; ++i)   // the content follows the cursor: right = lower frequencies
        {
            view.mouseDown (mkMouse (view, 60, 150, mmb));
            view.mouseDrag (mkMouse (view, 540, 150, mmb));
            view.mouseUp (mkMouse (view, 540, 150, mmb));
        }
        CHECK (approx211 (view.getFreqLo(), 1.0, 1e-6) && approx211 (view.getFreqHi() / view.getFreqLo(), ratio0, 1e-6 * ratio0),
               "#216: analysis graph (log): a middle-drag past 1 Hz keeps the zoom ("
                   + juce::String (view.getFreqLo(), 2) + " - " + juce::String (view.getFreqHi(), 1) + " Hz)");
        for (int i = 0; i < 60; ++i)
        {
            view.mouseDown (mkMouse (view, 540, 150, mmb));
            view.mouseDrag (mkMouse (view, 60, 150, mmb));
            view.mouseUp (mkMouse (view, 60, 150, mmb));
        }
        CHECK (approx211 (view.getFreqHi(), nyq, 1e-6) && approx211 (view.getFreqHi() / view.getFreqLo(), ratio0, 1e-6 * ratio0),
               "#216: analysis graph (log): and past Nyquist ("
                   + juce::String (view.getFreqLo(), 1) + " - " + juce::String (view.getFreqHi(), 1) + " Hz)");
    }

    CHECK (scAssertCounter().count.load() == assertsBefore, "#216: no assertion");
    wav.deleteFile();
}
