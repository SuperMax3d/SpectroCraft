// Issue #171: Frequency Analysis colours. The current analysis is blue (the
// first channel the light blue the second channel used to have, the next ones
// darker shades of it); stored curves 6 and 7 lean towards green and violet so
// they stand apart from it. A stored curve that is shown marks its time segment
// in the tracks in its button's colour, fainter than the time selection.
// Included by tests/UnitTests.cpp after analysis_156_158.inc (uses CHECK,
// makeTempFile, writeWav, scRecomputeUntil).
//
// SC_AN171_SNAPSHOT=<folder> writes the waveform, the spectrogram and the
// panel as PNG pictures for a look.

static double an171Dist (juce::Colour a, juce::Colour b)
{
    const double dr = (double) a.getRed() - b.getRed(), dg = (double) a.getGreen() - b.getGreen(),
                 db = (double) a.getBlue() - b.getBlue();
    return std::sqrt (dr * dr + dg * dg + db * db);
}

static void testAnalysisPalette171()
{
    progress ("regression #171: Frequency Analysis curve colours");
    // The live curves: light blue first, then darker blues.
    CHECK (FFTAnalysisView::liveCurveColour (0) == juce::Colour::fromRGB (48, 192, 255),
           "#171: the first channel has the light blue the second one used to have");
    for (int c = 0; c < 4; ++c)
    {
        const auto col = FFTAnalysisView::liveCurveColour (c);
        CHECK (col.getBlue() > col.getGreen() && col.getBlue() > col.getRed(),
               "#171: live channel " + juce::String (c + 1) + " is blue");
        if (c > 0)
        {
            const auto prev = FFTAnalysisView::liveCurveColour (c - 1);
            CHECK (col.getPerceivedBrightness() < prev.getPerceivedBrightness() - 0.05f,
                   "#171: live channel " + juce::String (c + 1) + " is a darker blue than channel " + juce::String (c));
        }
    }
    // Every stored curve is far from every live one (the old teal and blue
    // slots were 65 and 25 apart from the live channels' blues).
    double nearest = 1e9;
    for (int i = 0; i < 8; ++i)
        for (int c = 0; c < 4; ++c)
            nearest = std::min (nearest, an171Dist (FFTAnalysisView::snapshotColour (i), FFTAnalysisView::liveCurveColour (c)));
    CHECK (nearest > 100.0, "#171: every stored curve's colour stands apart from the live blues ("
                            + juce::String (nearest, 1) + ")");
    const auto s6 = FFTAnalysisView::snapshotColour (5), s7 = FFTAnalysisView::snapshotColour (6);
    CHECK (s6.getGreen() > s6.getBlue() && s6.getGreen() > 200, "#171: stored curve 6 leans towards green");
    CHECK (s7.getRed() > 100 && s7.getBlue() > s7.getRed() && s7.getBlue() > s7.getGreen(),
           "#171: stored curve 7 is a blue with more red");
    // ...and they stay apart from their neighbours.
    for (int j : { 3, 4, 7 })
        CHECK (an171Dist (s6, FFTAnalysisView::snapshotColour (j)) > 100.0
               && an171Dist (s7, FFTAnalysisView::snapshotColour (j)) > 100.0,
               "#171: stored curves 6 and 7 differ from stored curve " + juce::String (j + 1));
    CHECK (an171Dist (s6, s7) > 100.0, "#171: stored curves 6 and 7 differ from each other");
}

static juce::File an171Wav (const char* name, double seconds)
{
    const juce::File wav = makeTempFile (name);
    // A quiet 440 Hz tone: something to analyse, a waveform that stays near
    // the row's centre line.
    writeWav (wav, 1, 8000.0, (int64_t) (seconds * 8000.0), [] (int, int64_t f, double rate)
    {
        return 0.02f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * (double) f / rate);
    });
    return wav;
}

// Stores [t0, t1] into slot `slot` of the current mode's store: Ctrl+click
// (stores an empty slot, re-stores a stored one) until the slot holds that
// range - the panel may still hold the previous region while its 60 ms
// recompute throttle runs. The curve is shown afterwards.
static bool an171Store (FFTAnalysisView& view, Application& app, int slot, double t0, double t1)
{
    app.setSelection ({ t0, t1 });
    const bool curve = view.axisMode() >= 3;
    const juce::ModifierKeys ctrl (juce::ModifierKeys::commandModifier);
    return scRecomputeUntil (view, [&]
    {
        view.handleSnapshotClick (slot, ctrl);
        const double a = curve ? view.curveSnapshotT0 (slot) : view.snapshotT0 (slot);
        const double b = curve ? view.curveSnapshotT1 (slot) : view.snapshotT1 (slot);
        return std::abs (a - t0) < 1e-9 && std::abs (b - t1) < 1e-9;
    });
}

// The panel's side: which ranges it gives for a file, and when it says they changed.
static void testStoredRangesModel171()
{
    progress ("regression #171: the stored curves' ranges");
    const juce::File wavA = an171Wav ("an171_a.wav", 4.0);
    const juce::File wavB = an171Wav ("an171_b.wav", 4.0);
    {
        Application app;
        CHECK (app.openFile (wavA), "#171: wav opened");
        FileDoc* a = app.doc();
        if (a == nullptr) { wavA.deleteFile(); wavB.deleteFile(); return; }
        FFTAnalysisView view (app);
        view.setSize (320, 200);
        view.setAxisMode (1);   // FFT Log (the panel's mode is a saved setting)
        int changes = 0;
        view.onStoredCurvesChanged = [&changes] { ++changes; };

        auto store = [&] (int slot, double t0, double t1)
        {
            CHECK (an171Store (view, app, slot, t0, t1),
                   "#171: slot " + juce::String (slot + 1) + " stores " + juce::String (t0) + "-" + juce::String (t1));
        };
        auto rangesText = [&] (const FileDoc* d)
        {
            juce::String t;
            for (const auto& r : view.shownStoredRanges (d))
                t << r.slot << ":" << juce::String (r.start, 2) << "-" << juce::String (r.end, 2) << " ";
            return t.trim();
        };

        CHECK (view.shownStoredRanges (a).empty(), "#171: nothing stored, no range");
        store (0, 0.5, 1.0);
        CHECK (view.snapshotShown (0), "#171: curve 1 stored and shown");
        CHECK (changes > 0, "#171: storing a curve says the ranges changed");
        auto r = view.shownStoredRanges (a);
        CHECK (r.size() == 1 && r[0].slot == 0 && r[0].colour == FFTAnalysisView::snapshotColour (0)
               && std::abs (r[0].start - view.snapshotT0 (0)) < 1e-9 && std::abs (r[0].end - view.snapshotT1 (0)) < 1e-9,
               "#171: one range, curve 1's segment in its button's colour, got " + rangesText (a));
        CHECK (r.size() == 1 && std::abs (r[0].start - 0.5) < 1e-9 && std::abs (r[0].end - 1.0) < 1e-9,
               "#171: the range is the analysed selection, got " + rangesText (a));
        CHECK (view.shownStoredRanges (nullptr).empty(), "#171: no file, no range");

        store (2, 2.0, 3.0);
        r = view.shownStoredRanges (a);
        CHECK (r.size() == 2 && r[0].slot == 0 && r[1].slot == 2 && r[1].colour == FFTAnalysisView::snapshotColour (2),
               "#171: two ranges in slot order, got " + rangesText (a));

        // A plain click hides curve 1: its range goes too.
        changes = 0;
        view.handleSnapshotClick (0, juce::ModifierKeys());
        r = view.shownStoredRanges (a);
        CHECK (! view.snapshotShown (0) && r.size() == 1 && r[0].slot == 2, "#171: a hidden curve has no range, got " + rangesText (a));
        CHECK (changes > 0, "#171: hiding a curve says the ranges changed");
        view.handleSnapshotClick (0, juce::ModifierKeys());
        CHECK (view.shownStoredRanges (a).size() == 2, "#171: shown again");

        // Shift+click clears curve 3.
        changes = 0;
        view.handleSnapshotClick (2, juce::ModifierKeys (juce::ModifierKeys::shiftModifier));
        r = view.shownStoredRanges (a);
        CHECK (r.size() == 1 && r[0].slot == 0 && changes > 0, "#171: a cleared curve has no range, got " + rangesText (a));

        // Another file is active: its tracks show none of file A's ranges.
        CHECK (app.openFile (wavB), "#171: second wav opened");
        FileDoc* b = app.doc();
        CHECK (b != nullptr && b != a, "#171: the second file is active");
        CHECK (view.shownStoredRanges (b).empty() && view.shownStoredRanges (a).size() == 1,
               "#171: the ranges belong to the file the curves came from");
        if (b != nullptr && b != a)
        {
            store (5, 1.0, 1.5);
            r = view.shownStoredRanges (b);
            CHECK (r.size() == 1 && r[0].slot == 5 && r[0].colour == FFTAnalysisView::snapshotColour (5),
                   "#171: file B's curve 6, got " + rangesText (b));
            CHECK (view.shownStoredRanges (a).size() == 1, "#171: file A keeps only its own");
        }

        // A curve mode addresses the other store: none of these is shown there.
        changes = 0;
        view.setAxisMode (3);   // Freq vs Time
        CHECK (view.shownStoredRanges (a).empty() && view.shownStoredRanges (b).empty(),
               "#171: Freq vs Time shows no FFT curve, so no range");
        CHECK (changes > 0, "#171: changing the mode says the ranges changed");
        store (4, 2.0, 3.0);
        r = view.shownStoredRanges (b);
        CHECK (r.size() == 1 && r[0].slot == 4 && r[0].colour == FFTAnalysisView::snapshotColour (4)
               && std::abs (r[0].start - 2.0) < 1e-9 && std::abs (r[0].end - 3.0) < 1e-9,
               "#171: a stored Freq vs Time curve has its range too, got " + rangesText (b));
        view.setAxisMode (1);   // FFT Log
        CHECK (view.shownStoredRanges (b).size() == 1 && view.shownStoredRanges (b)[0].slot == 5,
               "#171: back in FFT Log, the FFT curves' ranges again");

        view.onStoredCurvesChanged = nullptr;
    }
    wavA.deleteFile();
    wavB.deleteFile();
}

// The tracks' side: the range is painted in the button's colour, fainter than
// the time selection, only while the panel is open and the curve shown.
static void testStoredRangesInTracks171()
{
    progress ("regression #171: the stored curves' ranges in the tracks");
    const juce::File wav = an171Wav ("an171_tracks.wav", 4.0);
    const juce::File store = makeTempFile ("an171_tracks.recent");
    store.deleteFile();
    {
        Application app (store);
        CHECK (app.openFile (wav), "#171: wav opened");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "an171"));
        win->setSize (1200, 800);
        auto* wave = win->waveformViewComp();
        auto* spec = win->spectralViewComp();
        auto* fft = dynamic_cast<FFTAnalysisView*> (win->panelForId ("fft"));
        CHECK (wave != nullptr && spec != nullptr && fft != nullptr, "#171: views and panel");
        if (wave == nullptr || spec == nullptr || fft == nullptr) { win.reset(); wav.deleteFile(); return; }
        win->setPanelVisible ("fft", true);
        CHECK (win->isPanelOpen ("fft"), "#171: the panel is open");

        // Curve 1 (red) from 1.0-2.0 s, then the selection moves away.
        fft->setAxisMode (1);   // FFT Log (the panel's mode is a saved setting)
        CHECK (an171Store (*fft, app, 0, 1.0, 2.0) && fft->snapshotShown (0), "#171: curve 1 stored");
        app.setSelection ({ 0.0, 0.0 });
        win->syncSharedState();
        wave->setViewRange (0.0, 4.0);
        spec->setViewRange (0.0, 4.0);

        auto paintOf = [] (juce::Component& v)
        {
            juce::Image img (juce::Image::ARGB, std::max (1, v.getWidth()), std::max (1, v.getHeight()), true);
            juce::Graphics g (img);
            v.paintEntireComponent (g, true);
            return img;
        };
        // A point a quarter down the plot (clear of the quiet waveform at the
        // row's centre), at time t.
        auto waveAt = [&] (const juce::Image& img, double t)
        {
            const auto pr = wave->plotRect();
            return img.getPixelAt ((int) std::lround (wave->timeToX (t)), pr.getY() + pr.getHeight() / 4);
        };
        auto specAt = [&] (const juce::Image& img, double t)
        {
            const auto pr = spec->plotRect();
            return img.getPixelAt ((int) std::lround (spec->timeToX (t)), pr.getY() + pr.getHeight() / 4);
        };
        auto colText = [] (juce::Colour c)
        { return juce::String (c.getRed()) + "," + juce::String (c.getGreen()) + "," + juce::String (c.getBlue()); };
        const juce::String snapDir = juce::SystemStats::getEnvironmentVariable ("SC_AN171_SNAPSHOT", {});
        auto writePng = [&snapDir] (const juce::Image& img, const char* name)
        {
            if (snapDir.isEmpty()) return;
            const juce::File dir (snapDir);
            dir.createDirectory();
            juce::FileOutputStream out (dir.getChildFile (name));
            out.setPosition (0); out.truncate();
            juce::PNGImageFormat().writeImageToStream (img, out);
        };

        {
            const auto img = paintOf (*wave);
            const auto in = waveAt (img, 1.5), out = waveAt (img, 3.0);
            const int dr = (int) in.getRed() - (int) out.getRed();
            CHECK (dr > 15 && std::abs ((int) in.getBlue() - (int) out.getBlue()) <= 6,
                   "#171: the waveform shows curve 1's range in red (" + colText (in) + " vs " + colText (out) + ")");
            // Fainter than the time selection's 80/255 fill.
            CHECK (dr < (int) (80.0 / 255.0 * (255 - out.getRed())) - 10,
                   "#171: more transparent than the selection (red +" + juce::String (dr) + ")");
            // The red edge lines at 1.0 s and 2.0 s.
            const auto pr = wave->plotRect();
            const auto edge = img.getPixelAt ((int) std::lround (wave->timeToX (1.0)), pr.getY() + pr.getHeight() / 4);
            CHECK ((int) edge.getRed() - (int) out.getRed() > dr + 40, "#171: an edge line at the range's start (" + colText (edge) + ")");
        }
        {
            const auto img = paintOf (*spec);
            const auto in = specAt (img, 1.5), out = specAt (img, 3.0);
            CHECK ((int) in.getRed() - (int) out.getRed() > 15,
                   "#171: the spectrogram shows it too (" + colText (in) + " vs " + colText (out) + ")");
        }

        // The selection is drawn on top of the stored range where they overlap.
        app.setSelection ({ 1.25, 1.75 });
        win->syncSharedState();
        if (snapDir.isNotEmpty())
        {
            // Curve 7 (violet blue) from 2.5-3.5 s for the pictures, then the
            // live analysis on the selection.
            an171Store (*fft, app, 6, 2.5, 3.5);
            app.setSelection ({ 1.25, 1.75 });
            win->syncSharedState();
            scRecomputeUntil (*fft, [] { return true; });
            fft->setSize (500, 300);
            writePng (paintOf (*wave), "an171_waveform.png");
            writePng (paintOf (*spec), "an171_spectrogram.png");
            writePng (paintOf (*fft), "an171_panel.png");
            fft->clearSnapshotSlot (6);
        }
        {
            const auto img = paintOf (*wave);
            const auto both = waveAt (img, 1.5), stored = waveAt (img, 1.1);
            CHECK ((int) both.getBlue() > (int) stored.getBlue() + 20,
                   "#171: the time selection's blue over the stored range (" + colText (both) + " vs " + colText (stored) + ")");
        }
        app.setSelection ({ 0.0, 0.0 });
        win->syncSharedState();

        // Hidden curve: no range.
        fft->handleSnapshotClick (0, juce::ModifierKeys());
        CHECK (! fft->snapshotShown (0), "#171: curve 1 hidden");
        {
            const auto img = paintOf (*wave);
            const auto in = waveAt (img, 1.5), out = waveAt (img, 3.0);
            CHECK (std::abs ((int) in.getRed() - (int) out.getRed()) <= 4, "#171: a hidden curve's range is not drawn ("
                                                                             + colText (in) + " vs " + colText (out) + ")");
        }
        fft->handleSnapshotClick (0, juce::ModifierKeys());

        // Closed panel: no range in the tracks.
        win->setPanelVisible ("fft", false);
        CHECK (! win->isPanelOpen ("fft") && app.storedCurveRanges && app.storedCurveRanges().empty(),
               "#171: no range while the panel is closed");
        {
            const auto img = paintOf (*wave);
            const auto in = waveAt (img, 1.5), out = waveAt (img, 3.0);
            CHECK (std::abs ((int) in.getRed() - (int) out.getRed()) <= 4, "#171: nothing drawn while the panel is closed");
        }
        win->setPanelVisible ("fft", true);
        CHECK (app.storedCurveRanges().size() == 1, "#171: back when it opens again");

        win.reset();
        CHECK (! app.storedCurveRanges, "#171: the window's hook is removed with it");
    }
    wav.deleteFile();
}
