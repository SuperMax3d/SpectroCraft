// Issue #226: Selection > Smooth Line. The Line tool joins its points with a
// smooth curve (a centripetal Catmull-Rom spline through every point, the
// bars' sizes following it) instead of straight segments; on for a new user,
// remembered afterwards. The model (SpectralShape::smooth, lineBarOnPath,
// linePathBars), its saved form, the view (curve drawn, Shift+click adds a
// point on the curve), the menu item and the AI control's "smooth".

namespace smooth226
{
    /** SC_SMOOTH226_SNAPSHOT=<folder>: the spectrogram's pictures are written there. */
    static void snapshot (SpectralView& v, const juce::String& name)
    {
        const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_SMOOTH226_SNAPSHOT", {});
        if (dir.isEmpty()) return;
        juce::Image img (juce::Image::ARGB, v.getWidth(), v.getHeight(), true);
        {
            juce::Graphics g (img);
            v.paint (g);
        }
        juce::File (dir).createDirectory();
        juce::FileOutputStream out (juce::File (dir).getChildFile (name + ".png"));
        if (out.openedOk()) { out.setPosition (0); out.truncate(); juce::PNGImageFormat().writeImageToStream (img, out); }
    }

    static bool approxEq (double a, double b, double tol = 1e-6) { return std::abs (a - b) <= tol; }

    static SpectralShape::LineBar bar (double t, double f, double half, double w = 0.0)
    {
        SpectralShape::LineBar b { t, f, f - half, f + half };
        b.w = w;
        return b;
    }

    /** The direction (degrees) from a to b, with time in seconds and
        frequency in kHz (the axes of the checks below). */
    static double angleDeg (const SpectralShape::LineBar& a, const SpectralShape::LineBar& b)
    {
        return std::atan2 ((b.f - a.f) / 1000.0, b.t - a.t) * 180.0 / juce::MathConstants<double>::pi;
    }
}

static void testSmoothLineModel226()
{
    using namespace smooth226;
    // An arch: up from 1 kHz to 2 kHz and back down, bars 100 Hz each way.
    const std::vector<SpectralShape::LineBar> arch { bar (0.0, 1000.0, 100.0), bar (1.0, 2000.0, 100.0),
                                                     bar (2.0, 1000.0, 100.0) };

    // ---- The path through the points -------------------------------------------
    {
        const auto a0 = SpectralShape::lineBarOnPath (arch, 0, 0.0, true);
        const auto a1 = SpectralShape::lineBarOnPath (arch, 0, 1.0, true);
        const auto b1 = SpectralShape::lineBarOnPath (arch, 1, 1.0, true);
        CHECK (a0 == arch[0] && a1 == arch[1] && b1 == arch[2], "#226: the curve goes through every point exactly");
        const auto straight = SpectralShape::lineBarOnPath (arch, 0, 0.5, false);
        CHECK (straight == SpectralShape::lineBarAlong (arch[0], arch[1], 0.5) && approxEq (straight.f, 1500.0),
               "#226: straight, the path is the segment (as before)");
        // Evenly spaced points: the centripetal curve is the plain Catmull-Rom
        // one, 1625 Hz halfway (the arch bulges above the 1500 Hz chord).
        const auto mid = SpectralShape::lineBarOnPath (arch, 0, 0.5, true);
        CHECK (approxEq (mid.t, 0.5, 1e-9) && approxEq (mid.f, 1625.0, 1e-6)
                   && approxEq (mid.hi - mid.f, 100.0, 1e-9) && approxEq (mid.f - mid.lo, 100.0, 1e-9),
               "#226: halfway along the first segment: 0.5 s, 1625 Hz, the bar's size kept: "
                   + juce::String (mid.t, 4) + " s, " + juce::String (mid.f, 2) + " Hz");
        const auto mid2 = SpectralShape::lineBarOnPath (arch, 1, 0.5, true);
        CHECK (approxEq (mid2.t, 1.5, 1e-9) && approxEq (mid2.f, 1625.0, 1e-6), "#226: the arch is symmetric");

        // No corner at the top: the way in and the way out of the middle
        // point agree (a straight line turns there by 90 degrees).
        const double in  = angleDeg (SpectralShape::lineBarOnPath (arch, 0, 0.99, true), arch[1]);
        const double out = angleDeg (arch[1], SpectralShape::lineBarOnPath (arch, 1, 0.01, true));
        const double inS  = angleDeg (SpectralShape::lineBarOnPath (arch, 0, 0.99, false), arch[1]);
        const double outS = angleDeg (arch[1], SpectralShape::lineBarOnPath (arch, 1, 0.01, false));
        CHECK (std::abs (in - out) < 3.0 && std::abs (inS - outS) > 80.0,
               "#226: smooth at the points (turns " + juce::String (std::abs (in - out), 2) + " degrees there, straight "
                   + juce::String (std::abs (inS - outS), 1) + ")");

        // The path's bars: the user's ones among them, 24 steps per segment.
        const auto path = SpectralShape::linePathBars (arch, true);
        CHECK (path.size() == 49 && path[0] == arch[0] && path[24] == arch[1] && path[48] == arch[2],
               "#226: 24 steps per segment, through the user's bars: " + juce::String ((int) path.size()));
        CHECK (SpectralShape::linePathBars (arch, false).size() == 3, "#226: straight, the bars themselves");
        CHECK (SpectralShape::lineSmoothSteps (3) == 24 && SpectralShape::lineSmoothSteps (20) == 12
                   && SpectralShape::lineSmoothSteps (64) == 4 && SpectralShape::lineSmoothSteps (1000) == 4,
               "#226: fewer steps on long lines");
        double maxTurn = 0.0;
        for (size_t i = 1; i + 1 < path.size(); ++i)
            maxTurn = std::max (maxTurn, std::abs (angleDeg (path[i - 1], path[i]) - angleDeg (path[i], path[i + 1])));
        CHECK (maxTurn < 12.0, "#226: the curve turns a little at each step, never a corner (at most "
                                   + juce::String (maxTurn, 2) + " degrees)");
    }

    // ---- The area ------------------------------------------------------------------
    SpectralSelection smooth, straight;
    smooth.addLine (arch, false, true, true);
    straight.addLine (arch, false, true, false);
    CHECK (smooth.count() == 1 && smooth.shapes()[0].smooth && !straight.shapes()[0].smooth,
           "#226: addLine keeps the choice");
    CHECK (smooth.contains (0.5, 1700.0) && !smooth.contains (0.5, 1500.0) && smooth.contains (1.5, 1600.0),
           "#226: the smooth line selects along its curve");
    CHECK (straight.contains (0.5, 1500.0) && !straight.contains (0.5, 1700.0), "#226: the straight one along its segments");
    for (const auto& b : arch)
        CHECK (smooth.contains (b.t, b.f) && smooth.contains (b.t, b.hi - 1.0) && smooth.contains (b.t, b.lo + 1.0),
               "#226: every point and its bar stay selected");
    {
        const auto bb = smooth.shapes()[0].boundingBox();
        CHECK (approxEq (bb.getX(), 0.0, 1e-9) && approxEq (bb.getRight(), 2.0, 1e-9)
                   && approxEq (bb.getY(), 900.0, 1e-6) && approxEq (bb.getBottom(), 2100.0, 1e-6),
               "#226: its bounds");
        // What an older version reads: the outline through the curve.
        SpectralSelection old;
        old.addPolygon (smooth.shapes()[0].pts, false);
        CHECK (old.contains (0.5, 1700.0) && !old.contains (0.5, 1500.0),
               "#226: the saved outline follows the curve (older versions select the same area)");
    }

    // Sizes between the neighbours' (no bulge), never below 0 Hz.
    {
        const std::vector<SpectralShape::LineBar> sizes { bar (0.0, 1000.0, 100.0), bar (1.0, 2000.0, 300.0),
                                                          bar (2.0, 1500.0, 100.0), bar (3.0, 1000.0, 50.0) };
        bool within = true;
        for (int seg = 0; seg < 3; ++seg)
            for (int k = 0; k <= 20; ++k)
            {
                const auto c = SpectralShape::lineBarOnPath (sizes, seg, k / 20.0, true);
                const double lo = std::min (sizes[(size_t) seg].hi - sizes[(size_t) seg].f, sizes[(size_t) seg + 1].hi - sizes[(size_t) seg + 1].f);
                const double hi = std::max (sizes[(size_t) seg].hi - sizes[(size_t) seg].f, sizes[(size_t) seg + 1].hi - sizes[(size_t) seg + 1].f);
                if (c.hi - c.f < lo - 1e-9 || c.hi - c.f > hi + 1e-9) within = false;
            }
        CHECK (within, "#226: the bars' sizes go smoothly from one point's to the next's, never beyond");

        // A plunge to 10 Hz: the curve would dip below 0 Hz; it stops there.
        const std::vector<SpectralShape::LineBar> low { bar (0.0, 3000.0, 5.0), bar (0.05, 10.0, 5.0),
                                                        bar (1.0, 12.0, 5.0), bar (1.05, 3000.0, 5.0) };
        bool positive = true;
        for (const auto& c : SpectralShape::linePathBars (low, true))
            if (!(c.f >= 0.0 && c.lo >= 0.0 && c.hi >= c.f && std::isfinite (c.t))) positive = false;
        CHECK (positive, "#226: never below 0 Hz");

        // Points on the same spot (a double click's two presses) do not break it.
        const std::vector<SpectralShape::LineBar> twice { bar (0.0, 1000.0, 50.0), bar (1.0, 2000.0, 50.0),
                                                          bar (1.0, 2000.0, 50.0), bar (2.0, 1000.0, 50.0) };
        bool finite = true;
        for (const auto& c : SpectralShape::linePathBars (twice, true))
            if (!std::isfinite (c.t) || !std::isfinite (c.f) || !std::isfinite (c.lo) || !std::isfinite (c.hi)) finite = false;
        SpectralSelection tw;
        tw.addLine (twice, false, true, true);
        CHECK (finite && tw.contains (1.0, 2000.0) && tw.contains (0.5, 1500.0), "#226: two points in one place");
    }

    // Two points: a straight line either way (the same area).
    {
        const std::vector<SpectralShape::LineBar> two { bar (0.0, 1000.0, 100.0, 0.05), bar (1.0, 2000.0, 100.0, 0.05) };
        SpectralSelection a, b;
        a.addLine (two, false, true, true);
        b.addLine (two, false, true, false);
        bool same = true;
        for (double t = -0.1; t <= 1.1; t += 0.05)
            for (double f = 800.0; f <= 2200.0; f += 25.0)
                if (a.contains (t, f) != b.contains (t, f)) same = false;
        CHECK (same && a.shapes()[0].linePieces.size() == 1, "#226: a line of two points stays straight");
    }

    // Round points (#201): the smooth stroke keeps their width.
    {
        std::vector<SpectralShape::LineBar> round = arch;
        for (auto& b : round) b.w = 0.05;
        SpectralSelection r;
        r.addLine (round, false, true, true);
        CHECK (r.contains (-0.04, 1000.0) && r.contains (2.04, 1000.0) && !r.contains (-0.06, 1000.0)
                   && r.contains (0.5, 1700.0) && !r.contains (0.5, 1450.0),
               "#226: round points: their ovals at the ends, the curve between");
    }

    // ---- Transforms keep it smooth ---------------------------------------------------
    {
        const auto scaled = smooth.scaledCopy (2.0);
        const auto& s = scaled.shapes()[0];
        const auto mid = SpectralShape::lineBarOnPath (s.bars, 0, 0.5, s.smooth);
        CHECK (s.smooth && approxEq (mid.f, 3250.0, 1e-6) && scaled.contains (0.5, 3400.0) && !scaled.contains (0.5, 3000.0),
               "#226: Scale / Clone & Multiply scale the curve with the points: " + juce::String (mid.f, 2));
        const auto moved = smooth.translatedCopy (1.0, 500.0);
        CHECK (moved.shapes()[0].smooth && moved.contains (1.5, 2200.0) && !moved.contains (1.5, 2000.0),
               "#226: a moved line keeps its curve");
        auto stretched = smooth;
        stretched.adjustForStretch (0.0, 2.0, 4.0);   // twice as long
        CHECK (stretched.shapes()[0].smooth && stretched.contains (1.0, 1700.0) && !stretched.contains (1.0, 1500.0),
               "#226: a time stretch keeps it");
        // A cut through it leaves polygons along the curve.
        auto cut = smooth;
        cut.adjustForDeletion (0.9, 1.1);
        bool allPolygons = cut.count() > 0;
        for (const auto& sh : cut.shapes()) allPolygons = allPolygons && sh.kind == SpectralShape::Kind::Polygon;
        CHECK (allPolygons && cut.contains (0.5, 1700.0) && !cut.contains (0.5, 1500.0) && cut.contains (1.3, 1700.0),
               "#226: a cut through it keeps the curve's area: " + juce::String (cut.count()) + " polygons");
    }

    // ---- Switching an existing selection's lines ----------------------------------------
    {
        auto sel = smooth;
        sel.addRect (3.0, 4.0, 100.0, 200.0, false, false);
        CHECK (sel.setLinesSmooth (false) == 1 && !sel.shapes()[0].smooth && sel.contains (0.5, 1500.0)
                   && !sel.contains (0.5, 1700.0),
               "#226: setLinesSmooth (false): straight again");
        CHECK (sel.setLinesSmooth (false) == 0 && sel.setLinesSmooth (true) == 1 && sel.contains (0.5, 1700.0),
               "#226: and smooth again (nothing changes twice)");
        // Point edits rebuild the curve.
        CHECK (sel.setLineBar (0, 1, bar (1.0, 3000.0, 100.0)) && sel.contains (0.5, 2200.0) && sel.contains (1.0, 3000.0),
               "#226: a moved point bends the curve");
        CHECK (sel.insertLineBar (0, 1, SpectralShape::lineBarOnPath (sel.shapes()[0].bars, 0, 0.5, true))
                   && sel.shapes()[0].bars.size() == 4 && sel.shapes()[0].smooth,
               "#226: a point inserted on the curve");
    }

    // ---- Saved with the named selections and the file's metadata ---------------------------
    {
        SavedSpectralSelection named;
        named.name = "Smooth";
        named.data = smooth;
        named.data.addLine (arch, true, false, false);
        const auto json = serialiseSavedSelections ({ named });
        CHECK (json.contains ("\"smooth\": 1"), "#226: saved with \"smooth\"");
        std::vector<SavedSpectralSelection> back;
        CHECK (deserialiseSavedSelections (json, back) && back.size() == 1 && back[0].data.count() == 2
                   && back[0].data.shapes()[0].smooth && !back[0].data.shapes()[1].smooth
                   && back[0].data.shapes()[0].kind == SpectralShape::Kind::Line,
               "#226: read back smooth (and the straight one straight)");
        if (back.size() == 1 && back[0].data.count() == 2)
            CHECK (back[0].data.shapes()[0].linePieces.size() == smooth.shapes()[0].linePieces.size(), "#226: the same area");

        sc::MetaBundle b;
        b.selections.push_back (named);
        const juce::String metaJson (sc::serialiseBundle (b, false));
        sc::MetaBundle bb2;
        CHECK (sc::parseBundle (metaJson, bb2) && bb2.selections.size() == 1 && bb2.selections[0].data.count() == 2
                   && bb2.selections[0].data.shapes()[0].smooth && !bb2.selections[0].data.shapes()[1].smooth,
               "#226: the .meta.json bundle keeps it");

        // Lines saved before #226 have no "smooth": straight.
        sc::MetaBundle old;
        CHECK (sc::parseBundle ("{\"selections\":[{\"name\":\"L\",\"shapes\":[{\"kind\":\"poly\",\"sub\":0,"
                                "\"pts\":[[0,1100],[1,2100],[2,1100],[2,900],[1,1900],[0,900]],"
                                "\"bars\":[[0,1000,900,1100],[1,2000,1900,2100],[2,1000,900,1100]]}]}]}", old)
                   && old.selections.size() == 1 && old.selections[0].data.count() == 1
                   && old.selections[0].data.shapes()[0].kind == SpectralShape::Kind::Line
                   && !old.selections[0].data.shapes()[0].smooth && old.selections[0].data.contains (0.5, 1500.0),
               "#226: an older line reads straight");
    }

    // ---- Cost: a long smooth line builds and draws its outline quickly -------------------
    {
        std::vector<SpectralShape::LineBar> many;
        for (int i = 0; i < 40; ++i)
            many.push_back (bar (0.1 * i, 1000.0 + 400.0 * std::sin (0.7 * i), 60.0, 0.03));
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        SpectralSelection big;
        big.addLine (many, false, true, true);
        const auto segs = big.shapes()[0].lineOutlineSegments();
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        CHECK (!segs.empty() && big.shapes()[0].linePieces.size() == 39u * 6u,
               "#226: 40 points: 6 steps per segment (" + juce::String ((int) big.shapes()[0].linePieces.size()) + " pieces)");
        CHECK (ms < 5000.0, "#226: built and outlined in " + juce::String (ms, 1) + " ms");
        if (juce::SystemStats::getEnvironmentVariable ("SC_SMOOTH226_VERBOSE", {}).isNotEmpty())
            std::printf ("#226: 40 points, %d pieces, %d outline segments: %.1f ms\n",
                         (int) big.shapes()[0].linePieces.size(), (int) segs.size(), ms);
    }
}

static void testSmoothLineInApp226()
{
    using namespace smooth226;
    const juce::File wav = makeTempFile ("smooth226.wav");
    writeWav (wav, 1, 8000.0, 32000, [] (int, int64_t f, double rate)
    {
        return 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * (double) f / rate);
    });
    {
        Application app;
        CHECK (app.smoothLine(), "#226: Smooth Line is on for a new user");
        CHECK (app.openFile (wav), "#226: wav opened");
        auto* d = app.doc();
        if (d == nullptr) { wav.deleteFile(); return; }
        const int assertsBefore = scAssertCounter().count.load();

        // ---- Selection > Smooth Line, under Size in Percentage, ticked ------------
        std::unique_ptr<MainWindow> win (new MainWindow (app, "smooth 226"));
        const int iSel = win->getMenuBarNames().indexOf ("Selection");
        CHECK (iSel >= 0, "#226: the Selection menu");
        struct Found { int index = -1; juce::String text; bool ticked = false; };
        auto find = [&] (int id)
        {
            Found f;
            int i = 0;
            const auto m = win->getMenuForIndex (iSel, "Selection");
            for (juce::PopupMenu::MenuItemIterator it (m); it.next(); ++i)
                if (it.getItem().itemID == id)
                    f = { i, it.getItem().text, it.getItem().isTicked };
            return f;
        };
        const auto pct = find (MainWindow::SelectionBrushInPercent);
        auto option = find (MainWindow::SelectionSmoothLine);
        CHECK (option.index == pct.index + 1 && option.text == "Smooth Line" && option.ticked,
               "#226: Smooth Line, just under Size in Percentage, ticked");

        // ---- A line drawn with the Line tool is smooth -------------------------------
        SpectralView view (app);
        view.setSize (600, 300);
        view.setViewRange (0.0, 4.0);
        view.setVisibleChannels ({ 0 });
        app.settings.setFreqScale (FreqScale::Linear);   // the curve and its chord far apart on screen
        view.setSettings (app.settings);
        const auto rows = view.rowRects();
        CHECK (rows.size() == 1, "#226: one channel row");
        if (rows.size() == 1)
        {
            const auto row = rows[0];
            const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
            const juce::ModifierKeys shiftLmb (juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::shiftModifier);
            auto xAt = [&] (double t) { return (int) std::lround (view.timeToX (t)); };
            auto yAt = [&] (double f) { return row.getY() + (int) std::lround (view.freqToY (f, row.getHeight())); };
            auto click = [&] (int x, int y, juce::ModifierKeys mods, int clicks = 1)
            {
                view.mouseMove (mkMouse (view, x, y, {}));
                view.mouseDown (mkMouse (view, x, y, mods, clicks));
                view.mouseUp   (mkMouse (view, x, y, mods, clicks));
            };
            app.setSelectionTool (SpectralSelMode::Line);
            app.setBrushHz (100.0);
            app.setSelection ({ 0.0, 0.0 });
            click (xAt (0.5), yAt (1000.0), lmb);
            click (xAt (1.5), yAt (3000.0), lmb);
            view.mouseMove (mkMouse (view, xAt (2.5), yAt (1000.0), {}));
            snapshot (view, "placing");
            click (xAt (2.5), yAt (1000.0), lmb);
            view.mouseDown (mkMouse (view, xAt (2.5), yAt (1000.0), lmb, 2));
            view.mouseUp   (mkMouse (view, xAt (2.5), yAt (1000.0), lmb, 2));
            view.mouseDoubleClick (mkMouse (view, xAt (2.5), yAt (1000.0), lmb, 2));
            CHECK (d->spectralSel.count() == 1 && d->spectralSel.shapes()[0].kind == SpectralShape::Kind::Line
                       && d->spectralSel.shapes()[0].bars.size() == 3 && d->spectralSel.shapes()[0].smooth,
                   "#226: the Line tool's line is smooth");
            snapshot (view, "smooth");
            if (d->spectralSel.count() == 1 && d->spectralSel.shapes()[0].bars.size() == 3)
            {
                const auto& s = d->spectralSel.shapes()[0];
                const auto mid = SpectralShape::lineBarOnPath (s.bars, 0, 0.5, true);
                const auto chord = SpectralShape::lineBarAlong (s.bars[0], s.bars[1], 0.5);
                CHECK (mid.f > chord.f + 200.0 && d->spectralSel.contains (mid.t, mid.f)
                           && !d->spectralSel.contains (chord.t, chord.f),
                       "#226: it selects along the curve, not the chord");

                // Shift+click on the curve's white line adds a point on the curve.
                const auto at = SpectralShape::lineBarOnPath (s.bars, 0, 0.4, true);
                const juce::Point<int> p (xAt (at.t), yAt (at.f));
                const auto hit = view.lineSegmentAt (p);
                CHECK (hit.shape == 0 && hit.seg == 0, "#226: the curve is where the line is picked");
                const auto chordHit = view.lineSegmentAt ({ xAt (chord.t), yAt (chord.f) });
                CHECK (chordHit.shape < 0, "#226: the old straight segment is not");
                view.mouseMove (mkMouse (view, p.x, p.y, juce::ModifierKeys (juce::ModifierKeys::shiftModifier)));
                snapshot (view, "insert-hover");
                view.mouseDown (mkMouse (view, p.x, p.y, shiftLmb));
                view.mouseUp   (mkMouse (view, p.x, p.y, shiftLmb));
                CHECK (d->spectralSel.count() == 1 && d->spectralSel.shapes()[0].bars.size() == 4,
                       "#226: Shift+click added a point");
                if (d->spectralSel.count() == 1 && d->spectralSel.shapes()[0].bars.size() == 4)
                {
                    const auto nb = d->spectralSel.shapes()[0].bars[1];
                    CHECK (std::abs (nb.t - at.t) < 0.02 && std::abs (nb.f - at.f) < 0.03 * at.f,
                           "#226: on the curve: " + juce::String (nb.t, 3) + " s, " + juce::String (nb.f, 1) + " Hz (curve "
                               + juce::String (at.f, 1) + " Hz)");
                }

                // ---- Unticked: the selection's line straightens at once --------
                win->menuItemSelected (MainWindow::SelectionSmoothLine, iSel);
                option = find (MainWindow::SelectionSmoothLine);
                CHECK (!app.smoothLine() && !option.ticked && !d->spectralSel.shapes()[0].smooth,
                       "#226: unticked: off, and the line in the selection is straight");
                snapshot (view, "straight");
                // A new line is straight.
                click (xAt (0.5), yAt (500.0), lmb);
                click (xAt (1.5), yAt (1500.0), lmb);
                click (xAt (2.5), yAt (500.0), lmb);
                view.mouseDown (mkMouse (view, xAt (2.5), yAt (500.0), lmb, 2));
                view.mouseUp   (mkMouse (view, xAt (2.5), yAt (500.0), lmb, 2));
                CHECK (d->spectralSel.count() == 1 && !d->spectralSel.shapes()[0].smooth,
                       "#226: a new line is straight while it is off");
                win->menuItemSelected (MainWindow::SelectionSmoothLine, iSel);
                CHECK (app.smoothLine() && d->spectralSel.shapes()[0].smooth && find (MainWindow::SelectionSmoothLine).ticked,
                       "#226: ticked again: smooth again");
            }
        }

        // ---- The AI control -------------------------------------------------------
        {
            auto call = [&] (const juce::String& cmd, const char* json)
            {
                sc::control::InvokeOptions io;
                io.source = "test";
                return sc::control::CommandRegistry::instance().invoke (app, cmd, juce::JSON::parse (juce::String (json)), {}, io);
            };
            auto r = call ("selection.addLine", R"({"points":[[0.5,1000,100],[1.5,2000,100],[2.5,1000,100]]})");
            CHECK (ctlOk (r) && (bool) ctlResult (r)["shapes"][0]["smooth"], "#226: selection.addLine: smooth by default (the menu's)");
            r = call ("selection.addLine", R"({"smooth":false,"points":[[0.5,1000,100],[1.5,2000,100],[2.5,1000,100]]})");
            CHECK (ctlOk (r) && !(bool) ctlResult (r)["shapes"][0]["smooth"] && d->spectralSel.contains (1.0, 1500.0),
                   "#226: ... or straight when asked");
            r = call ("settings.get", R"({"keys":["smooth_line"]})");
            CHECK (ctlOk (r) && (bool) ctlResult (r)["values"]["smooth_line"], "#226: settings.get smooth_line");
        }
        CHECK (scAssertCounter().count.load() == assertsBefore, "#226: no assertion");

        // Remembered: off when the app closes, off at the next launch.
        win->menuItemSelected (MainWindow::SelectionSmoothLine, iSel);
        CHECK (!app.smoothLine(), "#226: unticked before closing");
        win.reset();
    }
    {
        Application again;
        CHECK (!again.smoothLine(), "#226: the choice is remembered at the next launch");
        again.setSmoothLine (true);
        again.saveSettings();
    }
    {
        Application third;
        CHECK (third.smoothLine(), "#226: and on again");
    }
    wav.deleteFile();
}
