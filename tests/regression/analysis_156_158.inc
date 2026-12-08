// Frequency Analysis panel: the 1/3 octave cursor locks to the band centres
// (issue #156) and Amp vs Freq can put a table parameter on the horizontal
// axis (issue #158).

// ---------------------------------------------------------------- #156
static void testThirdOctaveCursor156()
{
    const juce::File wav = makeTempFile ("third_oct_cursor_156.wav");
    writeWav (wav, 1, 8000.0, 40000, [] (int, int64_t f, double rate)
    {
        return 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * (double) f / rate);
    });

    Application app;
    CHECK (app.openFile (wav), "#156: open wav");
    app.settings.fftSize = 2048;

    FFTAnalysisView view (app);
    view.setSize (300, 200);
    view.setAxisMode (2);   // "1/3 Octave"
    {
        juce::Image img (juce::Image::ARGB, 300, 200, true);
        juce::Graphics g (img);
        view.paint (g);
    }
    const auto& bands = view.getThirdOctMags();
    CHECK (!bands.empty(), "#156: band values computed");
    if (bands.empty()) { wav.deleteFile(); return; }

    const auto plot = view.plotBounds();
    const int yMid = plot.getCentreY();

    // Two columns inside the 400 Hz band (edges ~356..449 Hz) give the same
    // line, on the band centre.
    FFTAnalysisView::BandCursor a, b;
    CHECK (view.thirdOctaveCursor ((int) std::lround (view.freqToX (430.0)), yMid, a)
           && view.thirdOctaveCursor ((int) std::lround (view.freqToX (362.0)), yMid, b),
           "#156: the cursor resolves inside the plot");
    CHECK (std::abs (a.centreHz - 400.0) < 1e-6 && a.band == b.band,
           "#156: both columns lock to the 400 Hz band");
    CHECK (std::abs (a.x - (float) view.freqToX (400.0)) < 0.01f && a.x == b.x,
           "#156: the line sits on the band centre whatever the column");

    // One small dot per curve, on the curve.
    CHECK (a.dots.size() == 1, "#156: one dot for the one live channel");
    if (a.dots.size() == 1)
    {
        const float yWant = view.levelToY ((double) bands[0][(size_t) a.band]);
        CHECK (std::abs (a.dots[0].first.y - yWant) < 0.01f && a.dots[0].first.x == a.x,
               "#156: the dot is where the line meets the curve");
        CHECK (a.dots[0].second == juce::Colour::fromRGB (255, 48, 144),
               "#156: the dot has the curve's colour");
    }

    // A stored curve gets its own dot, in its slot colour.
    view.handleSnapshotClick (0);
    CHECK (view.snapshotShown (0), "#156: stored curve shown");
    FFTAnalysisView::BandCursor c;
    view.thirdOctaveCursor ((int) std::lround (view.freqToX (430.0)), yMid, c);
    CHECK (c.dots.size() == 2 && c.dots[0].second == juce::Colour::fromRGB (255, 0, 0),
           "#156: the stored curve has a dot of its colour too");

    // Outside the plot, or in another mode: no locked cursor.
    CHECK (! view.thirdOctaveCursor (plot.getX() - 5, yMid, c), "#156: none left of the plot");
    CHECK (! view.thirdOctaveCursor (plot.getCentreX(), plot.getBottom() + 5, c), "#156: none under the plot");

    // The painted line: drawn on the centre column, not under the mouse.
    {
        const int mouseX = (int) std::lround (view.freqToX (362.0));
        view.mouseMove (mkMouse (view, mouseX, yMid, {}));
        juce::Image img (juce::Image::ARGB, 300, 200, true);
        {
            juce::Graphics g (img);
            view.paint (g);
        }
        FFTAnalysisView::BandCursor now;
        view.thirdOctaveCursor (mouseX, yMid, now);
        const int lineX = (int) std::lround (now.x);
        // Above the curve near the top of the plot, the line is the only light pixel.
        const int yProbe = plot.getY() + 3;
        auto bright = [&img] (int x, int y) { return img.getPixelAt (x, y).getBrightness(); };
        CHECK (lineX != mouseX && bright (lineX, yProbe) > bright (mouseX, yProbe),
               "#156: the cursor line is painted on the band centre");
    }

    view.setAxisMode (1);
    CHECK (! view.thirdOctaveCursor (plot.getCentreX(), yMid, c), "#156: FFT Log has no band cursor");
    wav.deleteFile();
}

// ---------------------------------------------------------------- #158
static void testCurveOverValues158()
{
    using sc::measures::CurveData;
    // Ten frames at t = 0..9 s, levels -40..-31 dB; the "parameter" is 2t
    // with no value before t = 1.
    CurveData cd;
    for (int i = 0; i < 10; ++i)
    {
        cd.x.push_back ((double) i);
        cd.ampDb.push_back ((float) (-40 + i));
        cd.freqHz.push_back (1000.0f);
    }
    auto value = [] (double t) { return t < 1.0 ? std::numeric_limits<double>::quiet_NaN() : 2.0 * t; };

    std::vector<CurveData> out;
    sc::measures::curveOverValues ({ cd }, value, sc::measures::TrackMax, 512, out);
    CHECK (out.size() == 1, "#158: one curve per input curve");
    if (out.size() == 1)
    {
        const auto& r = out[0];
        // Nine valued frames -> 4 bins of two or three frames each.
        CHECK (r.x.size() == 4 && r.ampDb.size() == 4 && r.freqHz.size() == 4, "#158: about two frames per bin");
        bool ascending = true;
        for (size_t i = 1; i < r.x.size(); ++i) ascending = ascending && r.x[i] > r.x[i - 1];
        CHECK (ascending, "#158: x ascends");
        CHECK (r.x.size() == 4 && std::abs (r.x.front() - 3.0) < 1e-9 && std::abs (r.ampDb.front() - (-38.0f)) < 1e-4f,
               "#158: first bin = frames 1 and 2 (values 2, 4), Max level -38");
        CHECK (r.x.size() == 4 && (double) r.freqHz.back() == (double) (float) r.x.back(), "#158: freqHz mirrors x");
    }

    // Total: the mean linear amplitude.
    sc::measures::curveOverValues ({ cd }, value, sc::measures::TrackTotal, 512, out);
    if (out.size() == 1 && ! out[0].x.empty())
    {
        const double want = 20.0 * std::log10 (0.5 * (std::pow (10.0, -39.0 / 20.0) + std::pow (10.0, -38.0 / 20.0)));
        CHECK (std::abs ((double) out[0].ampDb.front() - want) < 1e-3, "#158: Total averages the linear amplitudes");
    }

    // A flat parameter: one bin; no value anywhere: an empty curve.
    sc::measures::curveOverValues ({ cd }, [] (double) { return 7.0; }, sc::measures::TrackMax, 512, out);
    CHECK (out.size() == 1 && out[0].x.size() == 1 && out[0].x[0] == 7.0
           && std::abs (out[0].ampDb[0] - (-31.0f)) < 1e-4f, "#158: a constant parameter gives one point");
    sc::measures::curveOverValues ({ cd }, [] (double) { return std::numeric_limits<double>::quiet_NaN(); },
                                   sc::measures::TrackMax, 512, out);
    CHECK (out.size() == 1 && out[0].x.empty(), "#158: no value at all gives an empty curve");
}

static void testAmpVsFreqParameter158()
{
    // 4 s at 8 kHz: a 1 kHz tone whose amplitude grows with time,
    // a(t) = 0.1 + 0.2 t, and a table whose "speed" parameter is 1000 + 500 t.
    const juce::File wav = makeTempFile ("amp_vs_param_158.wav");
    writeWav (wav, 1, 8000.0, 32000, [] (int, int64_t f, double rate)
    {
        const double t = (double) f / rate;
        return (float) ((0.1 + 0.2 * t) * std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0 * t));
    });

    Application app;
    CHECK (app.openFile (wav), "#158: open wav");
    juce::String csv = "time,speed\n";
    for (int i = 0; i <= 400; ++i)
        csv << juce::String (i * 0.01, 2) << "," << juce::String (1000.0 + 500.0 * i * 0.01, 3) << "\n";
    sc::tables::TableData t;
    CHECK (sc::tables::importTable ("run", csv, t) && t.params.size() == 1, "#158: table imported");
    app.doc()->tables.push_back (t);

    FFTAnalysisView view (app);
    view.setSize (360, 220);
    view.setAxisMode (5);   // Amp vs Freq
    app.setSelection ({ 0.5, 3.5 });
    CHECK (! view.parameterXAxis(), "#158: Hz by default");

    view.setFrequencyParameter ("run", "speed");
    CHECK (view.parameterXAxis(), "#158: the parameter is the horizontal axis");
    scPassFftThrottle();
    CHECK (scRecomputeUntil (view, [&view] { return view.curveCacheValid(); }), "#158: curve computed");

    const auto& lv = view.getLiveCurves();
    CHECK (lv.size() == 1 && lv[0].x.size() > 10, "#158: a curve over the parameter");
    if (lv.size() == 1 && lv[0].x.size() > 10)
    {
        const auto& cd = lv[0];
        CHECK (cd.x.front() > 1200.0 && cd.x.front() < 1400.0 && cd.x.back() > 2600.0 && cd.x.back() < 2800.0,
               "#158: x spans the parameter over the selection (1250..2750)");
        // The level follows the amplitude at the time of each value:
        // speed 1500 <-> t = 1 s (a = 0.3), speed 2500 <-> t = 3 s (a = 0.7).
        auto levelAt = [&cd] (double v)
        {
            size_t best = 0;
            for (size_t i = 0; i < cd.x.size(); ++i)
                if (std::abs (cd.x[i] - v) < std::abs (cd.x[best] - v)) best = i;
            return (double) cd.ampDb[best];
        };
        const double rise = levelAt (2500.0) - levelAt (1500.0);
        CHECK (std::abs (rise - 20.0 * std::log10 (0.7 / 0.3)) < 0.8,
               "#158: the level at speed 2500 is 7.4 dB above the level at 1500");
    }

    // The axis: the parameter's range, plain numbers, the readout names it.
    double lo = 0.0, hi = 0.0;
    view.horizontalLimits (lo, hi);
    CHECK (lo < 1000.0 && hi > 3000.0 && hi < 3500.0, "#158: limits are the parameter's padded range");
    CHECK (view.freqTickLabel (1500.0) == "1500", "#158: ticks read the parameter's value");
    CHECK (view.getFreqLo() >= lo && view.getFreqHi() <= hi && view.getFreqHi() > 2600.0,
           "#158: the window fitted the parameter curve");
    {
        bool snapped = false;
        float sx = 0, sy = 0;
        const auto plot = view.plotBounds();
        const auto info = view.buildCursorInfo (plot.getCentreX(), plot.getCentreY(), snapped, sx, sy);
        CHECK (info.contains ("speed ="), "#158: the readout gives the parameter's value");
    }
    // Zooming stays inside the parameter's range (the values may be far above Nyquist).
    view.zoomFreqAtX (view.plotBounds().getCentreX(), 0.25);
    CHECK (view.getFreqLo() >= lo - 1e-9 && view.getFreqHi() <= hi + 1e-9, "#158: zoom out clamps to the range");

    // A stored curve follows the parameter too.
    view.handleSnapshotClick (0);
    CHECK (view.curveSnapMode (0) == 5 && ! view.curveSnapData (0).empty()
           && ! view.curveSnapData (0)[0].x.empty() && view.curveSnapData (0)[0].x.back() > 2600.0,
           "#158: the stored curve is over the parameter");

    // Another mode, or a file without the table: Hz again.
    view.setAxisMode (4);
    CHECK (! view.parameterXAxis(), "#158: only in Amp vs Freq");
    view.setAxisMode (5);
    CHECK (view.parameterXAxis(), "#158: kept when coming back to Amp vs Freq");

    // Back to Hz.
    view.setFrequencyParameter ({}, {});
    CHECK (! view.parameterXAxis() && view.frequencyParameterName().isEmpty(), "#158: Hz again");
    scPassFftThrottle();
    CHECK (scRecomputeUntil (view, [&view] { return view.curveCacheValid(); }), "#158: spectrum recomputed");
    CHECK (! view.getLiveCurves().empty() && ! view.getLiveCurves()[0].x.empty()
           && view.getLiveCurves()[0].x.back() > 3900.0, "#158: x is the frequency again (up to Nyquist)");

    // A name the file does not have: Hz.
    view.setFrequencyParameter ("run", "missing");
    CHECK (! view.parameterXAxis(), "#158: an unknown parameter leaves Hz");
    wav.deleteFile();
}
