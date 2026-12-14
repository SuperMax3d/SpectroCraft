// Issue #245 (Max): with the Move tool (V), a drag from inside the spectral
// selection moves it (Shift: along the axis the mouse went furthest only); a
// drag from its edge stretches it along that axis - without Shift the
// opposite extremity stays, with Shift every point is scaled (frequencies by
// one factor: another harmonic). The headless part is include/SelectionEdit.h
// (sc::seledit), the view's side SpectralView::selectionEditAt /
// selectionEditMouseDown / Drag / Up, cancelSelectionEdit (Esc).
// Included by tests/UnitTests.cpp (uses CHECK, makeTempFile, writeWav, mkMouse).

static bool ms245Near (double a, double b, double tol) { return std::abs (a - b) <= tol; }

static juce::String ms245Box (const SpectralSelection& s)
{
    const auto b = s.boundingBox();
    return juce::String (b.getX(), 3) + "-" + juce::String (b.getRight(), 3) + " s, " + juce::String (b.getY(), 1) + "-"
           + juce::String (b.getBottom(), 1) + " Hz";
}

static void testSelectionEditModel245()
{
    namespace se = sc::seledit;
    progress ("regression #245: the Move tool's drags, headless");

    // hitAt on a 100 x 50 px box (x 0..99, y 0..49) and a 6 px thin band.
    auto boxAt = [] (int x0, int y0)
    {
        return [x0, y0] (int dx, int dy)
        {
            const int x = x0 + dx, y = y0 + dy;
            return x >= 0 && x < 100 && y >= 0 && y < 50;
        };
    };
    auto hitText = [] (se::Hit h)
    {
        const char* names[] = { "none", "inside", "time", "freq" };
        return juce::String (names[(int) h.part]) + juce::String (h.side > 0 ? "+" : (h.side < 0 ? "-" : ""));
    };
    struct Case { int x, y; se::Part part; int side; const char* what; };
    const Case cases[] = {
        { 50, 25, se::Part::inside, 0, "the middle moves" },
        { 98, 25, se::Part::timeEdge, 1, "just inside the end side" },
        { 103, 25, se::Part::timeEdge, 1, "just outside the end side" },
        { -4, 25, se::Part::timeEdge, -1, "just outside the start side" },
        { 1, 25, se::Part::timeEdge, -1, "just inside the start side" },
        { 50, 1, se::Part::freqEdge, 1, "just inside the top" },
        { 50, -5, se::Part::freqEdge, 1, "just outside the top" },
        { 50, 48, se::Part::freqEdge, -1, "just inside the bottom" },
        { 50, 53, se::Part::freqEdge, -1, "just outside the bottom" },
        { 50, 70, se::Part::none, 0, "far away" },
        { 120, 25, se::Part::none, 0, "far to the right" },
    };
    for (const auto& c : cases)
    {
        const auto h = se::hitAt (boxAt (c.x, c.y));
        CHECK (h.part == c.part && h.side == c.side, juce::String ("#245: hit, ") + c.what + ": " + hitText (h));
    }
    // A thin band (6 px, a Line on a harmonic): moved from inside, stretched from just outside.
    auto thinAt = [] (int x0, int y0)
    {
        return [x0, y0] (int dx, int dy)
        {
            const int x = x0 + dx, y = y0 + dy;
            return x >= 0 && x < 200 && y >= 20 && y < 26;
        };
    };
    CHECK (se::hitAt (thinAt (100, 21)).part == se::Part::inside && se::hitAt (thinAt (100, 24)).part == se::Part::inside,
           "#245: a thin band moves from anywhere inside");
    CHECK (se::hitAt (thinAt (100, 17)).part == se::Part::freqEdge && se::hitAt (thinAt (100, 17)).side == 1
               && se::hitAt (thinAt (100, 28)).side == -1,
           "#245: ... and stretches from just above / below it");

    // dragged(): a box 1-2 s, 400-600 Hz.
    SpectralSelection box;
    box.addRect (1.0, 2.0, 400.0, 600.0, false, true);
    const se::Limits lim { 4.0, 4000.0 };
    auto drag = [&] (se::Part part, int side, double grabT, double grabF, double t, double f, se::Lock lock, bool shift)
    {
        return se::dragged (se::begin (box, { part, side }, grabT, grabF), t, f, lock, shift, lim).boundingBox();
    };
    auto is = [] (juce::Rectangle<double> b, double t0, double t1, double f0, double f1)
    {
        return ms245Near (b.getX(), t0, 1e-6) && ms245Near (b.getRight(), t1, 1e-6) && ms245Near (b.getY(), f0, 1e-3)
               && ms245Near (b.getBottom(), f1, 1e-3);
    };
    auto txt = [] (juce::Rectangle<double> b)
    {
        return juce::String (b.getX(), 3) + "-" + juce::String (b.getRight(), 3) + " s, " + juce::String (b.getY(), 1) + "-"
               + juce::String (b.getBottom(), 1) + " Hz";
    };
    auto b = drag (se::Part::inside, 0, 1.5, 500.0, 2.0, 600.0, se::Lock::none, false);
    CHECK (is (b, 1.5, 2.5, 500.0, 700.0), "#245: a move follows the mouse: " + txt (b));
    b = drag (se::Part::inside, 0, 1.5, 500.0, 2.0, 600.0, se::Lock::timeOnly, true);
    CHECK (is (b, 1.5, 2.5, 400.0, 600.0), "#245: Shift, time only: " + txt (b));
    b = drag (se::Part::inside, 0, 1.5, 500.0, 2.0, 600.0, se::Lock::freqOnly, true);
    CHECK (is (b, 1.0, 2.0, 500.0, 700.0), "#245: Shift, frequency only: " + txt (b));
    b = drag (se::Part::inside, 0, 1.5, 500.0, -3.0, -900.0, se::Lock::none, false);
    CHECK (is (b, 0.0, 1.0, 0.0, 200.0), "#245: a move stops at 0 s and 0 Hz: " + txt (b));
    b = drag (se::Part::inside, 0, 1.5, 500.0, 9.0, 9000.0, se::Lock::none, false);
    CHECK (is (b, 3.0, 4.0, 3800.0, 4000.0), "#245: ... and at the file's end and Nyquist: " + txt (b));

    // Edges without Shift: the dragged side follows, the opposite one stays.
    b = drag (se::Part::timeEdge, 1, 2.0, 500.0, 2.5, 900.0, se::Lock::none, false);
    CHECK (is (b, 1.0, 2.5, 400.0, 600.0), "#245: the end side stretched to 2.5 s: " + txt (b));
    b = drag (se::Part::timeEdge, -1, 1.0, 500.0, 0.5, 500.0, se::Lock::none, false);
    CHECK (is (b, 0.5, 2.0, 400.0, 600.0), "#245: the start side stretched to 0.5 s: " + txt (b));
    b = drag (se::Part::freqEdge, 1, 1.5, 600.0, 1.5, 800.0, se::Lock::none, false);
    CHECK (is (b, 1.0, 2.0, 400.0, 800.0), "#245: the top to 800 Hz, the bottom stays: " + txt (b));
    b = drag (se::Part::freqEdge, -1, 1.5, 400.0, 1.5, 300.0, se::Lock::none, false);
    CHECK (is (b, 1.0, 2.0, 300.0, 600.0), "#245: the bottom to 300 Hz, the top stays: " + txt (b));
    b = drag (se::Part::timeEdge, 1, 2.0, 500.0, 0.2, 500.0, se::Lock::none, false);
    CHECK (b.getX() >= 1.0 - 1e-9 && b.getRight() > b.getX() && b.getWidth() < 0.05,
           "#245: never turned inside out: " + txt (b));

    // Edges with Shift: every point scaled on that axis.
    b = drag (se::Part::freqEdge, 1, 1.5, 600.0, 1.5, 900.0, se::Lock::none, true);
    CHECK (is (b, 1.0, 2.0, 600.0, 900.0), "#245: Shift on the top: x1.5, another harmonic: " + txt (b));
    b = drag (se::Part::freqEdge, -1, 1.5, 400.0, 1.5, 200.0, se::Lock::none, true);
    CHECK (is (b, 1.0, 2.0, 200.0, 300.0), "#245: Shift on the bottom: x0.5: " + txt (b));
    b = drag (se::Part::timeEdge, 1, 2.0, 500.0, 2.5, 500.0, se::Lock::none, true);
    CHECK (is (b, 0.5, 2.5, 400.0, 600.0), "#245: Shift on the end side: about the middle: " + txt (b));
    b = drag (se::Part::freqEdge, 1, 1.5, 600.0, 1.5, 9000.0, se::Lock::none, true);
    CHECK (ms245Near (b.getBottom(), 4000.0, 1e-3) && b.getY() < 4000.0, "#245: Shift stops at Nyquist: " + txt (b));

    // A Line (harmonic): Shift on its top multiplies every bar.
    {
        SpectralSelection line;
        line.addLine ({ { 1.0, 500.0, 480.0, 520.0 }, { 2.0, 600.0, 580.0, 620.0 } }, false, true, false);
        const auto lb = line.boundingBox();
        const auto d = se::begin (line, { se::Part::freqEdge, 1 }, 2.0, lb.getBottom());
        const auto out = se::dragged (d, 2.0, lb.getBottom() * 2.0, se::Lock::none, true, lim);
        const auto& bars = out.shapes()[0].bars;
        CHECK (out.count() == 1 && bars.size() == 2 && ms245Near (bars[0].f, 1000.0, 1e-6) && ms245Near (bars[0].lo, 960.0, 1e-6)
                   && ms245Near (bars[1].hi, 1240.0, 1e-6) && ms245Near (bars[1].t, 2.0, 1e-9),
               "#245: a Line's bars all doubled (the 2nd harmonic)");
    }
}

static void testSelectionEditInView245()
{
    progress ("regression #245: the Move tool's drags in the spectrogram");
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File wav = makeTempFile ("move245.wav");
    writeWav (wav, 1, 8000.0, 32000, [] (int, int64_t, double) { return 0.0f; });
    {
        Application app;
        CHECK (app.openFile (wav), "#245: wav opened");
        auto* d = app.doc();
        if (d == nullptr) { wav.deleteFile(); return; }
        SpectralView view (app);
        view.setSize (800, 400);
        view.setViewRange (0.0, 4.0);
        view.setVisibleChannels ({ 0 });
        view.setSettings (app.settings);
        const auto rows = view.rowRects();
        if (rows.size() != 1) { CHECK (false, "#245: one channel row"); wav.deleteFile(); return; }
        const auto row = rows[0];
        auto xAt = [&] (double t) { return (int) std::lround (view.timeToX (t)); };
        auto yAt = [&] (double f) { return row.getY() + (int) std::lround (view.freqToY (f, row.getHeight())); };
        auto fAt = [&] (int y) { return view.yToFreq ((float) (y - row.getY()), row.getHeight()); };
        const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
        const juce::ModifierKeys shiftLmb (juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::shiftModifier);
        auto setBox = [&]
        {
            d->spectralSel.addRect (1.0, 2.0, 1000.0, 2000.0, false, true);
            app.refreshSpectralSelectionUI();
        };
        auto dragFrom = [&] (juce::Point<int> a, juce::Point<int> b, juce::ModifierKeys mods)
        {
            view.mouseDown (mkMouse (view, a.x, a.y, mods));
            view.mouseDrag (mkMouse (view, (a.x + b.x) / 2, (a.y + b.y) / 2, mods));
            view.mouseDrag (mkMouse (view, b.x, b.y, mods));
            view.mouseUp (mkMouse (view, b.x, b.y, mods));
        };
        const double pxT = view.xToTime (xAt (1.0) + 1) - view.xToTime (xAt (1.0));   // seconds per pixel
        setBox();
        const juce::Point<int> mid (xAt (1.5), yAt (1414.0));

        // Not with a selection tool: no part, a drag draws a new rectangle as before.
        app.setSelectionTool (SpectralSelMode::Marquee);
        CHECK (view.selectionEditAt (mid).part == sc::seledit::Part::none, "#245: a selection tool does not move the selection");
        app.setMoveTool (true);
        CHECK (view.selectionEditAt (mid).part == sc::seledit::Part::inside, "#245: Move over the selection: inside");
        CHECK (view.selectionEditAt ({ xAt (2.0) + 3, mid.y }).part == sc::seledit::Part::timeEdge
                   && view.selectionEditAt ({ mid.x, yAt (2000.0) - 3 }).part == sc::seledit::Part::freqEdge
                   && view.selectionEditAt ({ xAt (3.5), yAt (300.0) }).part == sc::seledit::Part::none,
               "#245: its edges, and nothing far from it");
        view.mouseMove (mkMouse (view, xAt (2.0) + 2, mid.y, {}));
        CHECK (view.getMouseCursor() == juce::MouseCursor::LeftRightResizeCursor, "#245: a left-right pointer on a side edge");
        view.mouseMove (mkMouse (view, mid.x, yAt (1000.0) + 2, {}));
        CHECK (view.getMouseCursor() == juce::MouseCursor::UpDownResizeCursor, "#245: an up-down pointer on the bottom edge");

        // A drag from inside moves it.
        dragFrom (mid, { mid.x + 50, mid.y }, lmb);
        auto bb = d->spectralSel.boundingBox();
        CHECK (ms245Near (bb.getX(), 1.0 + 50 * pxT, 2 * pxT) && ms245Near (bb.getWidth(), 1.0, 1e-6)
                   && ms245Near (bb.getY(), 1000.0, 1.0) && ms245Near (bb.getBottom(), 2000.0, 1.0),
               "#245: moved 50 px later: " + ms245Box (d->spectralSel));
        CHECK (d->spectralSel.count() == 1 && ! view.selectionEditActive(), "#245: still one shape, the drag is over");
        CHECK (ms245Near (app.selection.getStart(), bb.getX(), 1e-6), "#245: the mirrored time range follows");

        // Shift: one axis only, the one the mouse went furthest on.
        setBox();
        dragFrom (mid, { mid.x + 6, yAt (2000.0) }, shiftLmb);
        bb = d->spectralSel.boundingBox();
        CHECK (ms245Near (bb.getX(), 1.0, 1e-9) && bb.getY() > 1300.0,
               "#245: Shift, mostly up: only the frequencies move: " + ms245Box (d->spectralSel));
        setBox();
        dragFrom (mid, { mid.x + 60, mid.y - 8 }, shiftLmb);
        bb = d->spectralSel.boundingBox();
        CHECK (ms245Near (bb.getY(), 1000.0, 1e-6) && ms245Near (bb.getBottom(), 2000.0, 1e-6) && bb.getX() > 1.0 + 50 * pxT,
               "#245: Shift, mostly right: only the times move: " + ms245Box (d->spectralSel));

        // The end side, no Shift: stretched, the start stays.
        setBox();
        {
            const juce::Point<int> a (xAt (2.0) - 1, mid.y);
            const double grabT = view.xToTime (a.x);
            dragFrom (a, { a.x + 40, a.y + 30 }, lmb);
            bb = d->spectralSel.boundingBox();
            const double want = 1.0 + (view.xToTime (a.x + 40) - 1.0) / (grabT - 1.0);   // the grabbed point on the mouse
            CHECK (ms245Near (bb.getX(), 1.0, 1e-9) && ms245Near (bb.getRight(), want, 1e-6)
                       && ms245Near (bb.getY(), 1000.0, 1e-6) && ms245Near (bb.getBottom(), 2000.0, 1e-6),
                   "#245: the end side dragged right: " + ms245Box (d->spectralSel));
        }
        // The top, no Shift: the bottom stays.
        setBox();
        {
            const juce::Point<int> a (mid.x, yAt (2000.0) + 1);
            const double grabF = fAt (a.y), toF = fAt (yAt (3000.0));
            dragFrom (a, { a.x, yAt (3000.0) }, lmb);
            bb = d->spectralSel.boundingBox();
            const double want = 1000.0 + (2000.0 - 1000.0) * (toF - 1000.0) / (grabF - 1000.0);
            CHECK (ms245Near (bb.getY(), 1000.0, 1e-6) && ms245Near (bb.getBottom(), want, 1.0) && ms245Near (bb.getX(), 1.0, 1e-9),
                   "#245: the top dragged up, the bottom stays: " + ms245Box (d->spectralSel) + ", want top "
                       + juce::String (want, 1));
        }
        // The top with Shift: every frequency multiplied (another harmonic).
        setBox();
        {
            const juce::Point<int> a (mid.x, yAt (2000.0) + 1);
            const double k = fAt (yAt (3000.0)) / fAt (a.y);
            dragFrom (a, { a.x, yAt (3000.0) }, shiftLmb);
            bb = d->spectralSel.boundingBox();
            CHECK (ms245Near (bb.getY(), 1000.0 * k, 1.0) && ms245Near (bb.getBottom(), 2000.0 * k, 1.0) && k > 1.3,
                   "#245: Shift on the top: x" + juce::String (k, 3) + ": " + ms245Box (d->spectralSel));
        }

        // Esc during the drag: back where it was.
        setBox();
        view.mouseDown (mkMouse (view, mid.x, mid.y, lmb));
        view.mouseDrag (mkMouse (view, mid.x + 80, mid.y + 20, lmb));
        CHECK (d->spectralSel.boundingBox().getX() > 1.2, "#245: moving");
        CHECK (view.cancelSelectionEdit() && ms245Near (d->spectralSel.boundingBox().getX(), 1.0, 1e-9)
                   && ! view.selectionEditActive(),
               "#245: Esc puts it back");
        view.mouseUp (mkMouse (view, mid.x + 80, mid.y + 20, lmb));
        CHECK (ms245Near (d->spectralSel.boundingBox().getX(), 1.0, 1e-9), "#245: ... and the release does nothing more");

        // A click without a drag: the playhead goes there, the selection stays.
        app.setPlayhead (3.5);
        view.mouseDown (mkMouse (view, mid.x, mid.y, lmb));
        view.mouseUp (mkMouse (view, mid.x, mid.y, lmb));
        CHECK (ms245Near (app.playhead, view.xToTime (mid.x), 0.01) && ms245Near (d->spectralSel.boundingBox().getX(), 1.0, 1e-9),
               "#245: a click moves the playhead only");

        // Without a spectral selection, Move has nothing to grab.
        d->spectralSel.clear();
        app.refreshSpectralSelectionUI();
        CHECK (view.selectionEditAt (mid).part == sc::seledit::Part::none, "#245: no selection, no part");
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#245: no JUCE assertion");
    wav.deleteFile();
}
