// Issue #278 (Max): panning in the Frequency Analysis panel kept going the same
// way for a while after the drag reversed, and ran faster than the spectrogram.
// The axis strips' left-drags applied the whole offset from the press again on
// every mouse move (the range ran away and only turned back once the cursor
// crossed the press point). They now pan step by step from the last cursor
// position at half speed, like the panel's middle-drag and the spectrogram's
// axis (0.5 px of content per cursor pixel).
// Included by tests/UnitTests.cpp (uses CHECK, progress, makeTempFile, writeWav,
// mkMouse, scRecomputeUntil, scAssertCounter).

namespace pan278
{
    using Range = std::pair<double, double>;

    // Presses at `from` on an axis strip (`fixed` is the other coordinate),
    // moves `steps` times by `step` px along the axis, then back to the press
    // point by the same steps. Returns the range before the press and after
    // every move.
    static std::vector<Range> dragOutAndBack (FFTAnalysisView& view, bool horizontal, int fixed,
                                              int from, int step, int steps,
                                              const std::function<Range()>& get)
    {
        const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
        auto at = [&] (int p) { return horizontal ? mkMouse (view, p, fixed, lmb)
                                                  : mkMouse (view, fixed, p, lmb); };
        std::vector<Range> out { get() };
        view.mouseDown (at (from));
        int p = from;
        for (int i = 0; i < steps; ++i) { p += step; view.mouseDrag (at (p)); out.push_back (get()); }
        for (int i = 0; i < steps; ++i) { p -= step; view.mouseDrag (at (p)); out.push_back (get()); }
        view.mouseUp (at (p));
        return out;
    }

    static bool approx (double a, double b, double tol)   // not "near": a macro on Windows
    {
        return std::abs (a - b) <= tol * std::max (1.0, std::max (std::abs (a), std::abs (b)));
    }

    // Each move out shifts the range the same way, the first move back turns
    // it around at once, and back at the press point it is where it started.
    static void checkReverses (const std::vector<Range>& r, int steps, const juce::String& what)
    {
        const double dir = r[1].first - r[0].first;
        bool out = dir != 0.0;
        for (int i = 1; i <= steps; ++i)
            out = out && (r[(size_t) i].first - r[(size_t) i - 1].first) * dir > 0.0;
        CHECK (out, "#278: " + what + ": every move out pans the same way");
        const double back = r[(size_t) steps + 1].first - r[(size_t) steps].first;
        CHECK (back * dir < 0.0,
               "#278: " + what + ": the first move back pans back at once (" + juce::String (back, 6) + ")");
        CHECK (approx (r.back().first, r.front().first, 1e-6) && approx (r.back().second, r.front().second, 1e-6),
               "#278: " + what + ": back at the press point, the range is where it started ("
                   + juce::String (r.back().first, 6) + " .. " + juce::String (r.back().second, 6) + ")");
    }
}

static void testAnalysisPan278()
{
    progress ("regression #278: the Frequency Analysis panel's axis drags");
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File wav = makeTempFile ("pan278.wav");
    CHECK (writeWav (wav, 1, 8000.0, 16000, [] (int, int64_t f, double rate)
               { return 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi
                                                 * 440.0 * (double) f / rate); }),
           "#278: wav written");
    {
        Application app;
        CHECK (app.openFile (wav), "#278: wav opened");
        app.settings.fftLocalN = 1024;
        app.setSelection ({ 0.0, 2.0 });
        const int steps = 6, step = 5;

        // --- Bottom axis, FFT Log and FFT Linear: the frequency range ---
        for (int mode : { 1, 0 })
        {
            const juce::String what = mode == 1 ? "log frequency axis" : "linear frequency axis";
            FFTAnalysisView view (app);
            view.setSize (320, 200);
            view.setAxisMode (mode);
            const auto plot = view.plotBounds();
            const int cx = plot.getCentreX();
            view.zoomFreqAtX (cx, 3.0);   // room on both sides: no clamp in the way
            const int y = plot.getBottom() + 8;
            const int from = cx - 20;

            const auto r = pan278::dragOutAndBack (view, true, y, from, step, steps,
                                                   [&] { return pan278::Range (view.getFreqLo(), view.getFreqHi()); });
            pan278::checkReverses (r, steps, what);

            // Speed: one move of 10 px drags the content by half of it.
            const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
            const double fBefore = view.xToFreq (from);
            view.mouseDown (mkMouse (view, from, y, lmb));
            view.mouseDrag (mkMouse (view, from + 10, y, lmb));
            const double xNow = view.freqToX (fBefore);
            view.mouseUp (mkMouse (view, from + 10, y, lmb));
            CHECK (std::abs (xNow - (from + 5)) < 0.75,
                   "#278: " + what + ": 10 px of cursor drag the content 5 px, like the spectrogram ("
                       + juce::String (xNow - from, 2) + " px)");
        }

        // --- Right axis, FFT Log: the level range ---
        {
            FFTAnalysisView view (app);
            view.setSize (320, 200);
            view.setAxisMode (1);
            const auto plot = view.plotBounds();
            const int x = plot.getRight() + 8;
            const int from = plot.getCentreY() + 20;
            // Upward: away from the +40 dB top limit.
            const auto r = pan278::dragOutAndBack (view, false, x, from, -step, steps,
                                                   [&] { return pan278::Range (view.getDbTop(), view.getDbBottom()); });
            pan278::checkReverses (r, steps, "level axis");

            const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
            const double dbBefore = view.yToLevel ((float) from);
            view.setZoomFitAuto (true);
            view.mouseDown (mkMouse (view, x, from, lmb));
            view.mouseDrag (mkMouse (view, x, from - 10, lmb));
            const double yNow = view.levelToY (dbBefore);
            view.mouseUp (mkMouse (view, x, from - 10, lmb));
            CHECK (std::abs (yNow - (from - 5)) < 0.75,
                   "#278: level axis: 10 px of cursor drag the content 5 px (" + juce::String (yNow - from, 2) + " px)");
            CHECK (! view.zoomFitAuto(), "#278: a level-axis drag turns the automatic zoom fit off");
        }

        // --- Bottom axis, Amp vs Time: the time window ---
        {
            FFTAnalysisView view (app);
            view.setSize (320, 200);
            view.setAxisMode (4);
            CHECK (scRecomputeUntil (view, [&] { return view.getCurveViewT1() > 1.5; }),
                   "#278: Amp vs Time analysed the selection");
            const auto plot = view.plotBounds();
            const int cx = plot.getCentreX();
            view.zoomTimeAtX (cx, 3.0);
            const int y = plot.getBottom() + 8;
            const int from = cx + 20;
            // Leftward: the content follows, the window moves later in time.
            const auto r = pan278::dragOutAndBack (view, true, y, from, -step, steps,
                                                   [&] { return pan278::Range (view.getCurveViewT0(), view.getCurveViewT1()); });
            pan278::checkReverses (r, steps, "time axis");

            const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
            const double tBefore = view.xToTime (from);
            view.mouseDown (mkMouse (view, from, y, lmb));
            view.mouseDrag (mkMouse (view, from - 10, y, lmb));
            const double xNow = view.timeToX (tBefore);
            view.mouseUp (mkMouse (view, from - 10, y, lmb));
            CHECK (std::abs (xNow - (from - 5)) < 0.75,
                   "#278: time axis: 10 px of cursor drag the content 5 px (" + juce::String (xNow - from, 2) + " px)");
        }

        // --- Right axis, Freq vs Time: the frequency range ---
        {
            FFTAnalysisView view (app);
            view.setSize (320, 200);
            view.setAxisMode (3);
            CHECK (scRecomputeUntil (view, [&] { return view.getCurveViewT1() > 1.5; }),
                   "#278: Freq vs Time analysed the selection");
            const auto plot = view.plotBounds();
            const int x = plot.getRight() + 8;
            const int cy = plot.getCentreY();
            juce::MouseWheelDetails wd;   // the wheel over the right axis zooms it
            wd.deltaY = 4.0f;
            view.mouseWheelMove (mkMouse (view, x, cy, {}), wd);
            CHECK (view.getFreqHi() - view.getFreqLo() < 2000.0, "#278: Freq vs Time: the frequency axis zoomed in");
            const int from = cy + 10;
            const auto r = pan278::dragOutAndBack (view, false, x, from, -step, steps,
                                                   [&] { return pan278::Range (view.getFreqLo(), view.getFreqHi()); });
            pan278::checkReverses (r, steps, "Freq vs Time frequency axis");
        }
    }
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#278: no JUCE assertion");
}
