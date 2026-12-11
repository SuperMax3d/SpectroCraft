// Issue #199: improvements to the spectral selection tools.
//  - Line: Shift+click near a line adds a point, Ctrl+click on a point removes
//    it, Shift while dragging a bar's end scales every bar by the same factor,
//    and a line that crosses itself stays selected where it overlaps.
//  - Every tool: the time range band of a spectral selection is half as
//    opaque; a new selection that replaces the old one hides it at once;
//    Shift / Ctrl put a "+" / "-" on the cursor.
//  - Lasso: not filled while drawn; Alt+click places a polygon.
//  - Rectangle: Alt draws an ellipse.

namespace sel199
{
    /** SC_SEL199_SNAPSHOT=<folder>: the spectrogram's pictures are written there. */
    static juce::Image render (SpectralView& v, const juce::String& name)
    {
        juce::Image img (juce::Image::ARGB, v.getWidth(), v.getHeight(), true);
        {
            juce::Graphics g (img);
            v.paint (g);
        }
        const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_SEL199_SNAPSHOT", {});
        if (dir.isNotEmpty())
        {
            juce::File (dir).createDirectory();
            juce::FileOutputStream out (juce::File (dir).getChildFile (name + ".png"));
            if (out.openedOk()) { out.setPosition (0); out.truncate(); juce::PNGImageFormat().writeImageToStream (img, out); }
        }
        return img;
    }

    static bool approxEq (double a, double b, double tol = 1e-6) { return std::abs (a - b) <= tol; }

    static std::vector<SpectralShape::LineBar> threeBars()
    {
        return { SpectralShape::lineBarFor (1.0, 1000.0, 0.10),    // 900 .. 1100
                 SpectralShape::lineBarFor (2.0, 2000.0, 0.10),    // 1800 .. 2200
                 SpectralShape::lineBarFor (3.0, 1000.0, 0.10) };  // 900 .. 1100
    }

    /** The same with bars tall enough on a logarithmic axis for their three handles. */
    static std::vector<SpectralShape::LineBar> tallBars()
    {
        return { SpectralShape::lineBarFor (1.0, 1000.0, 0.30), SpectralShape::lineBarFor (2.0, 2000.0, 0.30),
                 SpectralShape::lineBarFor (3.0, 1000.0, 0.30) };
    }

    /** A line that crosses itself: up from (1 s, 1 kHz) to (3 s, 3 kHz), then
        back from (3 s, 1 kHz) to (1 s, 3 kHz). Both edges pass (2 s, 2 kHz). */
    static std::vector<SpectralShape::LineBar> crossingBars()
    {
        return { SpectralShape::lineBarFor (1.0, 1000.0, 0.10), SpectralShape::lineBarFor (3.0, 3000.0, 0.10),
                 SpectralShape::lineBarFor (3.0, 1000.0, 0.10), SpectralShape::lineBarFor (1.0, 3000.0, 0.10) };
    }
}

static void testSpectralSelectionModel199()
{
    using namespace sel199;
    using Bar = SpectralShape::LineBar;

    // A line crossing itself: the even-odd test of its outline (what it used
    // to be) cuts a hole where it overlaps; the line keeps it selected.
    {
        SpectralSelection sel;
        sel.addLine (crossingBars(), false);
        CHECK (sel.count() == 1, "#199: the crossing line is one shape");
        if (sel.count() == 1)
        {
            SpectralShape outline;
            outline.kind = SpectralShape::Kind::Polygon;
            outline.pts = sel.shapes()[0].pts;
            CHECK (!outline.contains (2.0, 2000.0), "#199: its outline alone (even-odd) loses the crossing");
            CHECK (sel.contains (2.0, 2000.0), "#199: the line keeps the crossing selected");
            CHECK (sel.contains (1.5, 1500.0) && sel.contains (1.5, 2500.0) && sel.contains (2.5, 1500.0),
                   "#199: both edges are selected along their length");
            CHECK (!sel.contains (2.0, 1500.0) && !sel.contains (2.0, 2500.0) && !sel.contains (0.9, 1000.0),
                   "#199: nothing beside them");
        }
    }

    // A point inserted on a line leaves its area as it was.
    {
        const auto bars = threeBars();
        const Bar mid = SpectralShape::lineBarAlong (bars[0], bars[1], 0.25);
        CHECK (approxEq (mid.t, 1.25) && approxEq (mid.f, 1250.0) && approxEq (mid.lo, 1125.0) && approxEq (mid.hi, 1375.0),
               "#199: the bar a quarter of the way: its point on the line, its ends on the outline");
        SpectralSelection sel;
        sel.addLine (bars, false);
        SpectralSelection ins = sel;
        CHECK (ins.insertLineBar (0, 1, mid) && ins.shapes()[0].bars.size() == 4
                   && approxEq (ins.shapes()[0].bars[1].t, 1.25) && ins.shapes()[0].pts.size() == 8,
               "#199: inserted as the second bar, the outline rebuilt");
        bool same = true;
        for (double t = 0.8; t <= 3.2; t += 0.05)
            for (double f = 700.0; f <= 2500.0; f += 25.0)
                same = same && sel.contains (t, f) == ins.contains (t, f);
        CHECK (same, "#199: the selected area is unchanged");
        CHECK (!ins.insertLineBar (0, 6, mid) && !ins.insertLineBar (1, 0, mid), "#199: wrong indices are refused");

        // Removing points: a line of two points loses its shape with the next.
        CHECK (ins.removeLineBar (0, 1) && ins.shapes()[0].bars.size() == 3 && ins.contains (1.5, 1500.0),
               "#199: a point removed");
        CHECK (ins.removeLineBar (0, 2) && ins.count() == 1 && ins.shapes()[0].bars.size() == 2
                   && !ins.contains (2.5, 1500.0),
               "#199: the last point removed, the line ends at the one before");
        CHECK (ins.removeLineBar (0, 0) && ins.empty(), "#199: a line left with one point goes");
        CHECK (!ins.removeLineBar (0, 0), "#199: nothing left to remove");
    }

    // Scaling a bar about its point, and setting all the bars at once.
    {
        const Bar b { 1.0, 1000.0, 900.0, 1200.0 };
        const auto s = SpectralShape::lineBarScaled (b, 1.25);
        CHECK (approxEq (s.f, 1000.0) && approxEq (s.lo, 875.0) && approxEq (s.hi, 1250.0)
                   && approxEq (s.hi - s.lo, 1.25 * (b.hi - b.lo)),
               "#199: 1.25 times as tall, each end 1.25 times as far from the point");
        const auto z = SpectralShape::lineBarScaled (b, 20.0);
        CHECK (approxEq (z.lo, 0.0) && approxEq (z.hi, 5000.0), "#199: the bottom stops at 0 Hz");
        CHECK (SpectralShape::lineBarScaled (b, -1.0) == b, "#199: a negative factor changes nothing");

        SpectralSelection sel;
        sel.addLine (threeBars(), false);
        auto bars = sel.shapes()[0].bars;
        for (auto& o : bars) o = SpectralShape::lineBarScaled (o, 2.0);
        CHECK (sel.setLineBars (0, bars) && approxEq (sel.shapes()[0].bars[1].hi, 2400.0) && sel.contains (2.0, 2350.0),
               "#199: every bar set at once, the area follows");
        bars.pop_back();
        CHECK (!sel.setLineBars (0, bars), "#199: a different count is refused");
    }

    // The ellipse inscribed in a box, in linear frequency.
    {
        const auto pts = ellipsePoints (1.0, 3.0, 1000.0, 3000.0, 64);
        double loT = 1e9, hiT = -1e9, loF = 1e9, hiF = -1e9;
        for (const auto& p : pts)
        {
            loT = std::min (loT, p.first);  hiT = std::max (hiT, p.first);
            loF = std::min (loF, p.second); hiF = std::max (hiF, p.second);
        }
        CHECK (pts.size() == 64 && approxEq (loT, 1.0) && approxEq (hiT, 3.0) && approxEq (loF, 1000.0) && approxEq (hiF, 3000.0),
               "#199: the ellipse touches the box's four sides");
        SpectralSelection sel;
        sel.addEllipse (1.0, 3.0, 1000.0, 3000.0, false);
        CHECK (sel.count() == 1 && sel.shapes()[0].kind == SpectralShape::Kind::Polygon,
               "#199: an ellipse is a polygon (saved, moved and scaled like a lasso)");
        CHECK (sel.contains (2.0, 2000.0) && sel.contains (1.05, 2000.0) && sel.contains (2.0, 2950.0),
               "#199: its centre and the middle of its sides are in");
        CHECK (!sel.contains (1.1, 1100.0) && !sel.contains (2.9, 2900.0), "#199: the box's corners are not");
        CHECK (sel.contains (1.5, 2000.0 + 0.8 * 1000.0 * std::sqrt (0.75)) && !sel.contains (1.5, 2000.0 + 1.05 * 1000.0 * std::sqrt (0.75)),
               "#199: round in linear frequency");
        SpectralSelection flat;
        flat.addEllipse (1.0, 1.0, 1000.0, 2000.0, false);
        CHECK (flat.empty(), "#199: a box with no width adds nothing");
    }
}

static void testSpectralSelectionInView199()
{
    using namespace sel199;
    // Silence: the spectrogram is one colour, so the selection's blue shows.
    const juce::File wav = makeTempFile ("sel199.wav");
    writeWav (wav, 1, 8000.0, 32000, [] (int, int64_t, double) { return 0.0f; });
    Application app;
    CHECK (app.openFile (wav), "#199: wav opened");
    auto* d = app.doc();
    if (d == nullptr) { wav.deleteFile(); return; }
    const int assertsBefore = scAssertCounter().count.load();

    SpectralView view (app);
    view.setSize (600, 300);
    view.setViewRange (0.0, 4.0);
    view.setVisibleChannels ({ 0 });
    view.setSettings (app.settings);
    const auto rows = view.rowRects();
    CHECK (rows.size() == 1, "#199: one channel row");
    if (rows.size() != 1) { wav.deleteFile(); return; }
    const auto row = rows[0];
    const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
    const juce::ModifierKeys shiftL (juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::shiftModifier);
    const juce::ModifierKeys ctrlL (juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::ctrlModifier);
    const juce::ModifierKeys altL (juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier);
    auto xAt = [&] (double t) { return (int) std::lround (view.timeToX (t)); };
    auto yAt = [&] (double f) { return row.getY() + (int) std::lround (view.freqToY (f, row.getHeight())); };
    auto click = [&] (int x, int y, juce::ModifierKeys mods, int clicks = 1)
    {
        view.mouseMove (mkMouse (view, x, y, {}));
        view.mouseDown (mkMouse (view, x, y, mods, clicks));
        view.mouseUp   (mkMouse (view, x, y, mods, clicks));
    };
    auto blueAt = [] (const juce::Image& img, int x, int y) { return (int) img.getPixelAt (x, y).getBlue(); };
    auto useLine = [&] (std::vector<SpectralShape::LineBar> bars)
    {
        d->spectralSel.clear();
        d->spectralSel.addLine (std::move (bars), false);
        app.refreshSpectralSelectionUI();
        view.setSelection (app.selection);
    };

    // ---- Line: Shift+click near a line adds a point on it -----------------
    app.setSelectionTool (SpectralSelMode::Line);
    app.settings.brushSizeInPercent = true;   // PR #203: these checks use the percentage sizes
    app.setBrushPct (16.0);
    useLine (threeBars());
    {
        const auto& bars = d->spectralSel.shapes()[0].bars;
        const int x = xAt (1.5), y = yAt (1500.0);   // on the line, half way between its first two points
        CHECK (view.lineSegmentAt ({ x, y + 4 }).shape == 0 && view.lineSegmentAt ({ x, y + 4 }).seg == 0,
               "#199: 4 px from the line, the first segment is near");
        CHECK (view.lineSegmentAt ({ x, y + 40 }).shape < 0, "#199: 40 px away, no line is near");
        const auto before = bars;
        click (x, y + 4, shiftL);
        const auto& after = d->spectralSel.shapes()[0].bars;
        CHECK (after.size() == 4 && std::abs (after[1].t - 1.5) < 0.05, "#199: Shift+click near the line adds a point there");
        if (after.size() == 4)
        {
            const auto onLine = SpectralShape::lineBarAlong (before[0], before[1], (after[1].t - 1.0) / 1.0);
            CHECK (approxEq (after[1].f, onLine.f, 1e-6) && approxEq (after[1].lo, onLine.lo, 1e-6) && approxEq (after[1].hi, onLine.hi, 1e-6),
                   "#199: the new point sits on the line, its bar on the outline: the area stays");
        }
        CHECK (!view.isLineDrafting(), "#199: no new line was started");
        render (view, "line-point-added");
    }
    // Shift+press near the line, then drag: the new point follows.
    useLine (threeBars());
    {
        const int x = xAt (2.5), y = yAt (1500.0);
        view.mouseMove (mkMouse (view, x, y, juce::ModifierKeys::shiftModifier));
        render (view, "line-insert-hover");
        view.mouseDown (mkMouse (view, x, y, shiftL));
        view.mouseDrag (mkMouse (view, x, y - 30, shiftL));
        view.mouseUp   (mkMouse (view, x, y - 30, shiftL));
        const auto& bars = d->spectralSel.shapes()[0].bars;
        CHECK (bars.size() == 4 && bars[2].f > 1500.0 * 1.1 && std::abs (bars[2].t - 2.5) < 0.05,
               "#199: pressed near the line and dragged up: the new point moved up");
    }

    // ---- Line: Ctrl+click on a point removes it -------------------------------
    useLine (threeBars());
    {
        const auto& bars = d->spectralSel.shapes()[0].bars;
        click (xAt (bars[1].t), yAt (bars[1].f), ctrlL);
        CHECK (d->spectralSel.count() == 1 && d->spectralSel.shapes()[0].bars.size() == 2
                   && approxEq (d->spectralSel.shapes()[0].bars[1].t, 3.0),
               "#199: Ctrl+click on the middle point removes it");
        CHECK (!view.isLineDrafting(), "#199: and starts no line");
        const auto& two = d->spectralSel.shapes()[0].bars;
        click (xAt (two[0].t), yAt (two[0].f), ctrlL);
        CHECK (d->spectralSel.empty() && app.selection.isEmpty(), "#199: a line left with one point goes, with its time range");
    }

    // ---- Line: Shift while dragging an end scales every bar -------------------
    useLine (tallBars());
    {
        const auto start = d->spectralSel.shapes()[0].bars;
        const auto b = start[1];
        const int y0 = yAt (b.hi);
        view.mouseDown (mkMouse (view, xAt (b.t), y0, shiftL));
        view.mouseDrag (mkMouse (view, xAt (b.t), y0 - 20, shiftL));
        const auto mid = d->spectralSel.shapes()[0].bars;
        const double k = (mid[1].hi - mid[1].lo) / (b.hi - b.lo);
        CHECK (k > 1.1, "#199: the dragged bar grew: x" + juce::String (k, 3));
        CHECK (std::abs ((mid[0].hi - mid[0].lo) - k * (start[0].hi - start[0].lo)) < 1e-6
                   && std::abs ((mid[2].hi - mid[2].lo) - k * (start[2].hi - start[2].lo)) < 1e-6,
               "#199: Shift: every other bar grew by the same factor");
        CHECK (approxEq (mid[0].f, start[0].f) && approxEq (mid[0].t, start[0].t)
                   && approxEq (mid[0].hi - mid[0].f, k * (start[0].hi - start[0].f)),
               "#199: about their own points, which stay");
        render (view, "line-shift-scale");
        // Shift released during the drag: the others go back.
        view.mouseDrag (mkMouse (view, xAt (b.t), y0 - 20, lmb));
        const auto plain = d->spectralSel.shapes()[0].bars;
        CHECK (plain[0] == start[0] && plain[2] == start[2] && plain[1].hi > b.hi,
               "#199: without Shift only the dragged bar changes");
        view.mouseDrag (mkMouse (view, xAt (b.t), y0 - 20, shiftL));
        view.mouseUp   (mkMouse (view, xAt (b.t), y0 - 20, shiftL));
        const auto done = d->spectralSel.shapes()[0].bars;
        CHECK (std::abs ((done[2].hi - done[2].lo) - k * (start[2].hi - start[2].lo)) < 1e-6,
               "#199: released with Shift: all scaled");
    }

    // ---- The cursor: "+" with Shift, "-" with Ctrl --------------------------
    useLine (tallBars());
    {
        const int x = xAt (0.5), y = yAt (3000.0);   // away from the line
        const juce::Point<int> at (x, y);
        view.mouseMove (mkMouse (view, x, y, {}));
        CHECK (view.getMouseCursor() == view.toolCursorAt (at, 0), "#199: no modifier: the tool's own pointer (#205)");
        view.mouseMove (mkMouse (view, x, y, juce::ModifierKeys::shiftModifier));
        CHECK (view.getMouseCursor() == view.toolCursorAt (at, 1), "#199: Shift: the cursor with \"+\"");
        view.mouseMove (mkMouse (view, x, y, juce::ModifierKeys::ctrlModifier));
        CHECK (view.getMouseCursor() == view.toolCursorAt (at, -1), "#199: Ctrl: the cursor with \"-\"");
        CHECK (!(view.toolCursorAt (at, 1) == view.toolCursorAt (at, -1)) && !(view.toolCursorAt (at, 1) == view.toolCursorAt (at, 0)),
               "#199: three different cursors");
        const auto& bars = d->spectralSel.shapes()[0].bars;
        const juce::Point<int> onPoint (xAt (bars[1].t), yAt (bars[1].f));
        view.mouseMove (mkMouse (view, onPoint.x, onPoint.y, juce::ModifierKeys::ctrlModifier));
        CHECK (view.getMouseCursor() == view.toolCursorAt (onPoint, -1), "#199: Ctrl over a point: \"-\" (a click removes it)");
        view.mouseMove (mkMouse (view, xAt (bars[1].t), yAt (bars[1].hi), juce::ModifierKeys::shiftModifier));
        CHECK (view.getMouseCursor() == juce::MouseCursor::UpDownResizeCursor, "#199: Shift over a bar's end: it can be pulled");
        for (auto mode : { SpectralSelMode::Marquee, SpectralSelMode::Lasso, SpectralSelMode::Paintbrush })
        {
            app.setSelectionTool (mode);
            view.mouseMove (mkMouse (view, x, y, juce::ModifierKeys::shiftModifier));
            const bool plus = view.getMouseCursor() == view.toolCursorAt (at, 1);
            view.mouseMove (mkMouse (view, x, y, juce::ModifierKeys::ctrlModifier));
            const bool minus = view.getMouseCursor() == view.toolCursorAt (at, -1);
            CHECK (plus && minus && !(view.toolCursorAt (at, 1) == view.toolCursorAt (at, 0)),
                   juce::String ("#199: \"+\" / \"-\" with ") + spectralSelModeName (mode));
        }
        app.setSelectionTool (SpectralSelMode::TimeRange);
        view.mouseMove (mkMouse (view, x, y, juce::ModifierKeys::shiftModifier));
        CHECK (view.getMouseCursor() == view.toolCursorAt (at, 0) && view.toolCursorAt (at, 0) == view.toolCursorAt (at, 1),
               "#199: no badge with the Time Range tool");
        view.mouseMove (mkMouse (view, x, y, {}));
    }

    // ---- A crossing line: its overlap is drawn selected -----------------------
    app.setSelectionTool (SpectralSelMode::Marquee);
    useLine (crossingBars());
    {
        const auto img = render (view, "line-crossing");
        const int bCross = blueAt (img, xAt (2.0), yAt (2000.0));
        const int bBand  = blueAt (img, xAt (2.0), yAt (2800.0));   // in the time range, outside the line
        CHECK (bCross > bBand + 25, "#199: the crossing is filled (" + juce::String (bCross) + " vs " + juce::String (bBand) + ")");
    }

    // ---- The time range band is half as opaque for a spectral selection ----------
    {
        d->spectralSel.clear();
        d->spectralSel.addRect (1.0, 3.0, 1000.0, 1500.0, false);
        app.refreshSpectralSelectionUI();
        view.setSelection (app.selection);
        const int bSpectral = blueAt (render (view, "band-spectral"), xAt (2.0), yAt (3000.0));
        d->spectralSel.clear();
        app.refreshSpectralSelectionUI();
        app.setSelection ({ 1.0, 3.0 });
        view.setSelection (app.selection);
        const int bTime = blueAt (render (view, "band-time"), xAt (2.0), yAt (3000.0));
        const int bNone = blueAt (render (view, "band-none"), xAt (0.5), yAt (3000.0));
        CHECK (bTime > bNone + 40 && bSpectral > bNone + 10 && bSpectral < bNone + (bTime - bNone) * 0.65,
               "#199: a spectral selection's time band is about half as opaque: "
                   + juce::String (bNone) + " / " + juce::String (bSpectral) + " / " + juce::String (bTime));
        app.setSelection ({ 0.0, 0.0 });
        view.setSelection (app.selection);
    }

    // ---- A new selection that replaces the old one hides it at once -----------
    {
        d->spectralSel.clear();
        d->spectralSel.addRect (1.0, 2.0, 1000.0, 2000.0, false);
        app.refreshSpectralSelectionUI();
        view.setSelection (app.selection);
        const int x = xAt (1.5), y = yAt (1400.0);
        const int bOld = blueAt (render (view, "replace-before"), x, y);
        const int bBg  = blueAt (render (view, "replace-before"), xAt (3.5), y);
        CHECK (bOld > bBg + 25, "#199: the rectangle is drawn");
        for (auto mode : { SpectralSelMode::Marquee, SpectralSelMode::Lasso, SpectralSelMode::Paintbrush })
        {
            app.setSelectionTool (mode);
            view.mouseDown (mkMouse (view, xAt (3.0), yAt (3000.0), lmb));
            const int bPressed = blueAt (render (view, "replace-pressed"), x, y);
            CHECK (bPressed < bBg + 6 && app.selection.isEmpty() && d->spectralSel.count() == 1,
                   juce::String ("#199: pressed to draw a new one (") + spectralSelModeName (mode)
                       + "): the old one is hidden, not yet removed");
            view.mouseDrag (mkMouse (view, xAt (3.3), yAt (2500.0), lmb));
            CHECK (blueAt (render (view, "replace-dragging"), x, y) < bBg + 6, "#199: and stays hidden while drawing");
            view.mouseUp (mkMouse (view, xAt (3.3), yAt (2500.0), lmb));
            d->spectralSel.clear();
            d->spectralSel.addRect (1.0, 2.0, 1000.0, 2000.0, false);
            app.refreshSpectralSelectionUI();
            view.setSelection (app.selection);
        }
        // Shift (add): the old one stays.
        app.setSelectionTool (SpectralSelMode::Marquee);
        view.mouseDown (mkMouse (view, xAt (3.0), yAt (3000.0), shiftL));
        view.mouseDrag (mkMouse (view, xAt (3.3), yAt (2500.0), shiftL));
        CHECK (blueAt (render (view, "add-dragging"), x, y) > bBg + 25, "#199: Shift: the old one stays while drawing");
        view.mouseUp (mkMouse (view, xAt (3.3), yAt (2500.0), shiftL));
        CHECK (d->spectralSel.count() == 2, "#199: and both are kept");
        // A new line (replace) hides the old selection from its first point.
        app.setSelectionTool (SpectralSelMode::Line);
        click (xAt (3.0), yAt (3000.0), lmb);
        CHECK (view.isLineDrafting() && blueAt (render (view, "replace-line"), x, y) < bBg + 6,
               "#199: the first point of a new line hides the old selection");
        CHECK (view.cancelLineDraft() && blueAt (render (view, "replace-line-cancelled"), x, y) > bBg + 25,
               "#199: dropped, the old selection is back");
    }

    // ---- The lasso is not filled while drawn ---------------------------------
    app.setSelectionTool (SpectralSelMode::Lasso);
    {
        const int xc = xAt (2.0), yc = yAt (2000.0);
        view.mouseDown (mkMouse (view, xAt (1.0), yAt (1000.0), lmb));
        view.mouseDrag (mkMouse (view, xAt (3.0), yAt (1000.0), lmb));
        view.mouseDrag (mkMouse (view, xAt (3.0), yAt (3000.0), lmb));
        view.mouseDrag (mkMouse (view, xAt (1.0), yAt (3000.0), lmb));
        const int bDrawing = blueAt (render (view, "lasso-drawing"), xc, yc);
        view.mouseUp (mkMouse (view, xAt (1.0), yAt (3000.0), lmb));
        const int bDone = blueAt (render (view, "lasso-done"), xc, yc);
        CHECK (d->spectralSel.count() == 1 && d->spectralSel.contains (2.0, 2000.0), "#199: the lasso selects its area");
        CHECK (bDone > bDrawing + 25, "#199: filled only once released (" + juce::String (bDrawing) + " -> " + juce::String (bDone) + ")");
    }

    // ---- Lasso + Alt: a polygon, one corner per click ----------------------------
    {
        d->spectralSel.clear();
        app.refreshSpectralSelectionUI();
        click (xAt (1.0), yAt (1000.0), altL);
        CHECK (view.isPolygonDrafting() && view.polygonDraftPoints() == 1 && d->spectralSel.empty(),
               "#199: Alt+click starts a polygon");
        click (xAt (3.0), yAt (1000.0), lmb);   // Alt no longer needed
        view.mouseMove (mkMouse (view, xAt (2.0), yAt (3000.0), {}));
        render (view, "polygon-placing");
        click (xAt (2.0), yAt (3000.0), lmb);
        CHECK (view.polygonDraftPoints() == 3 && d->spectralSel.empty(), "#199: three corners, not yet a selection");
        CHECK (std::abs (app.selection.getStart() - 1.0) < 0.02 && std::abs (app.selection.getEnd() - 3.0) < 0.02,
               "#199: the time range follows the corners");
        // The double-click's second press ends it, without selecting the whole file.
        view.mouseDown (mkMouse (view, xAt (2.0), yAt (3000.0), lmb, 2));
        view.mouseUp   (mkMouse (view, xAt (2.0), yAt (3000.0), lmb, 2));
        view.mouseDoubleClick (mkMouse (view, xAt (2.0), yAt (3000.0), lmb, 2));
        CHECK (!view.isPolygonDrafting() && d->spectralSel.count() == 1
                   && d->spectralSel.shapes()[0].kind == SpectralShape::Kind::Polygon
                   && d->spectralSel.shapes()[0].pts.size() == 3,
               "#199: a double-click ends it: a three-corner polygon");
        CHECK (app.selection.getLength() < 2.5, "#199: the double-click did not select the whole file");
        // Edges straight in linear frequency: the middle of the right edge
        // (2.5 s, 2000 Hz) is on it; just left of it is in, just right is out.
        CHECK (d->spectralSel.contains (2.0, 1500.0) && d->spectralSel.contains (2.45, 2000.0)
                   && !d->spectralSel.contains (2.55, 2000.0),
               "#199: the corners are joined by straight lines in linear frequency");
        render (view, "polygon-done");

        // A click on the first corner closes it; Shift at the first click adds.
        click (xAt (3.2), yAt (500.0), juce::ModifierKeys (shiftL.getRawFlags() | juce::ModifierKeys::altModifier));
        click (xAt (3.8), yAt (500.0), lmb);
        click (xAt (3.5), yAt (900.0), lmb);
        click (xAt (3.2), yAt (500.0), lmb);
        CHECK (!view.isPolygonDrafting() && d->spectralSel.count() == 2 && !d->spectralSel.shapes()[1].subtract,
               "#199: a click on the first corner ends it; Shift at the first click added it");
        // Two corners and Esc-like cancel: nothing changes.
        click (xAt (0.5), yAt (3000.0), altL);
        click (xAt (0.8), yAt (3000.0), lmb);
        CHECK (view.cancelPolygonDraft() && d->spectralSel.count() == 2, "#199: a polygon dropped changes nothing");
        // Another tool drops a polygon being placed.
        click (xAt (0.5), yAt (3000.0), altL);
        app.setSelectionTool (SpectralSelMode::Marquee);
        view.mouseDown (mkMouse (view, xAt (2.0), yAt (2000.0), juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier)));
        view.mouseUp (mkMouse (view, xAt (2.0), yAt (2000.0), juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier)));
        CHECK (!view.isPolygonDrafting(), "#199: another tool drops the polygon being placed");
    }

    // ---- Rectangle + Alt: an ellipse ------------------------------------------
    {
        app.setSelectionTool (SpectralSelMode::Marquee);
        view.mouseDown (mkMouse (view, xAt (1.0), yAt (3000.0), altL));
        view.mouseDrag (mkMouse (view, xAt (3.0), yAt (1000.0), altL));
        render (view, "ellipse-drawing");
        view.mouseUp (mkMouse (view, xAt (3.0), yAt (1000.0), altL));
        CHECK (d->spectralSel.count() == 1 && d->spectralSel.shapes()[0].kind == SpectralShape::Kind::Polygon,
               "#199: Alt with the Rectangle tool: an ellipse");
        const auto bb = d->spectralSel.boundingBox();
        const double fc = bb.getCentreY(), tc = bb.getCentreX();
        CHECK (d->spectralSel.contains (tc, fc) && !d->spectralSel.contains (bb.getX() + 0.05 * bb.getWidth(), bb.getY() + 0.05 * bb.getHeight()),
               "#199: its centre is in, the box's corner is not");
        CHECK (std::abs (bb.getX() - 1.0) < 0.02 && std::abs (bb.getRight() - 3.0) < 0.02,
               "#199: it spans the dragged box");
        render (view, "ellipse-done");
        // Without Alt: a rectangle, as before.
        view.mouseDown (mkMouse (view, xAt (1.0), yAt (3000.0), lmb));
        view.mouseDrag (mkMouse (view, xAt (3.0), yAt (1000.0), lmb));
        view.mouseUp (mkMouse (view, xAt (3.0), yAt (1000.0), lmb));
        CHECK (d->spectralSel.count() == 1 && d->spectralSel.shapes()[0].kind == SpectralShape::Kind::Rect,
               "#199: without Alt: a rectangle");
    }

    CHECK (scAssertCounter().count.load() == assertsBefore, "#199: no JUCE assertion");
    app.setSelectionTool (SpectralSelMode::TimeRange);
    wav.deleteFile();
}

static void testSpectralSelectionKeys199()
{
    const juce::File wav = makeTempFile ("sel199_keys.wav");
    writeWav (wav, 1, 8000.0, 16000, [] (int, int64_t, double) { return 0.0f; });
    Application app;
    CHECK (app.openFile (wav), "#199 keys: wav opened");
    std::unique_ptr<MainWindow> win (new MainWindow (app, "sel199"));
    win->setSize (1600, 900);
    win->syncSharedState();
    app.setSelectionTool (SpectralSelMode::Lasso);

    // The status bar says how to go on while a polygon is being placed; Esc
    // drops it, Enter ends it.
    auto* spec = win->spectralViewComp();
    CHECK (spec != nullptr, "#199 keys: the spectrogram");
    if (spec != nullptr)
    {
        spec->setViewRange (0.0, 2.0);
        const auto rows = spec->rowRects();
        if (! rows.empty())
        {
            const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
            const juce::ModifierKeys alt (juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier);
            auto click = [&] (double t, int dy, juce::ModifierKeys m)
            {
                const int x = (int) std::lround (spec->timeToX (t));
                const int y = rows[0].getCentreY() + dy;
                spec->mouseDown (mkMouse (*spec, x, y, m));
                spec->mouseUp (mkMouse (*spec, x, y, m));
            };
            click (0.5, 0, alt);
            click (1.0, 0, lmb);
            CHECK (spec->isPolygonDrafting() && win->currentModeText().contains ("2 corner(s)"),
                   "#199: the status bar counts the corners: " + win->currentModeText());
            CHECK (win->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey), nullptr) && !spec->isPolygonDrafting()
                       && ! app.hasSpectralSelection(),
                   "#199: Esc drops the polygon being placed");
            click (0.5, 0, alt);
            click (1.0, 0, lmb);
            click (0.8, -40, lmb);
            CHECK (win->keyPressed (juce::KeyPress (juce::KeyPress::returnKey), nullptr) && !spec->isPolygonDrafting()
                       && app.hasSpectralSelection(),
                   "#199: Enter ends it");
        }
    }
    app.setSelectionTool (SpectralSelMode::TimeRange);
    win.reset();
    wav.deleteFile();
}
