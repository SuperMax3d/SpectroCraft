// Issue #201: the Paintbrush is round instead of a vertical line, and each
// Line point is as wide as its bar is tall, so a vertical stroke or line is
// as thick as a horizontal one. (The Line's new key, G, is checked with the
// other #179 keys in line_179.inc.)

namespace round201
{
    /** SC_ROUND201_SNAPSHOT=<folder>: the spectrogram's pictures are written there. */
    static juce::Image render (SpectralView& v, const juce::String& name)
    {
        juce::Image img (juce::Image::ARGB, v.getWidth(), v.getHeight(), true);
        {
            juce::Graphics g (img);
            v.paint (g);
        }
        const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_ROUND201_SNAPSHOT", {});
        if (dir.isNotEmpty())
        {
            juce::File (dir).createDirectory();
            juce::FileOutputStream out (juce::File (dir).getChildFile (name + ".png"));
            if (out.openedOk()) { out.setPosition (0); out.truncate(); juce::PNGImageFormat().writeImageToStream (img, out); }
        }
        return img;
    }

    static bool approxEq (double a, double b, double tol = 1e-6) { return std::abs (a - b) <= tol; }

    static SpectralShape::LineBar bar (double t, double f, double half, double w)
    {
        SpectralShape::LineBar b { t, f, f - half, f + half };
        b.w = w;
        return b;
    }

    /** True when (t, f) is on the edge of sel: inside and outside points
        both lie within a tiny step of it. */
    static bool onEdge (const SpectralSelection& sel, double t, double f, double dt, double df)
    {
        bool in = false, out = false;
        for (int i = -1; i <= 1; ++i)
            for (int j = -1; j <= 1; ++j)
            {
                const bool c = sel.contains (t + i * dt, f + j * df);
                in = in || c;
                out = out || !c;
            }
        return in && out;
    }
}

static void testRoundSelectionModel201()
{
    using namespace round201;

    // ---- The brush: an ellipse per point, from its half-width in seconds --
    {
        // One point: 1 s, 2 kHz, 10 % (200 Hz), 50 ms wide on each side.
        SpectralSelection dot;
        dot.addStroke ({ { 1.0, 2000.0 } }, 0.10, false, true, { 0.05 });
        CHECK (dot.count() == 1 && dot.shapes()[0].strokeTimeRadii.size() == 1, "#201: the stroke keeps its half-width");
        CHECK (dot.contains (1.0, 2000.0) && dot.contains (1.04, 2000.0) && dot.contains (0.96, 2000.0)
                   && dot.contains (1.0, 2180.0) && dot.contains (1.0, 1820.0),
               "#201: a round dot: as far left and right as up and down");
        CHECK (dot.contains (1.03, 2120.0) && dot.contains (0.97, 1880.0), "#201: inside the ellipse (0.6, 0.6)");
        CHECK (!dot.contains (1.06, 2000.0) && !dot.contains (1.0, 2220.0) && !dot.contains (1.04, 2160.0),
               "#201: nothing outside it (beyond the edge, the corner at (0.8, 0.8))");
        const auto ext = dot.timeExtent();
        CHECK (ext.getStart() <= 0.951 && ext.getStart() >= 0.94 && ext.getEnd() >= 1.049 && ext.getEnd() <= 1.06,
               "#201: its time range is the dot's width: " + juce::String (ext.getStart(), 4) + " .. " + juce::String (ext.getEnd(), 4));

        // A vertical stroke is now as thick as the brush is wide.
        std::vector<std::pair<double, double>> up;
        std::vector<double> radii;
        for (int i = 0; i <= 20; ++i) { up.emplace_back (2.0, 1000.0 + 100.0 * i); radii.push_back (0.05); }
        SpectralSelection round, band;
        round.addStroke (up, 0.04, false, true, radii);
        band.addStroke (up, 0.04, false);   // an older stroke: no half-widths
        CHECK (round.contains (2.04, 2000.0) && round.contains (1.96, 2000.0) && !round.contains (2.07, 2000.0),
               "#201: the vertical stroke is 0.1 s wide");
        CHECK (band.contains (2.0, 2000.0) && !band.contains (2.01, 2000.0) && band.shapes()[0].strokeTimeRadii.empty(),
               "#201: without half-widths (older strokes) it stays a thin band");

        // Thinning keeps the half-widths with their points; the radii follow
        // a time scaling, not a frequency one.
        std::vector<std::pair<double, double>> dense;
        std::vector<double> denseR;
        for (int i = 0; i <= 400; ++i) { dense.emplace_back (1.0 + i * 1e-4, 1000.0); denseR.push_back (0.01 + i * 1e-5); }
        SpectralSelection thin;
        thin.addStroke (dense, 0.04, false, true, denseR);
        const auto& ts = thin.shapes()[0];
        CHECK (ts.pts.size() < dense.size() && ts.strokeTimeRadii.size() == ts.pts.size()
                   && approxEq (ts.strokeTimeRadii.back(), denseR.back()),
               "#201: a thinned path keeps one half-width per point it keeps");
        const auto twice = dot.scaledAboutCopy (1.0, 2000.0, 2.0, 1.0);
        CHECK (approxEq (twice.shapes()[0].strokeTimeRadii[0], 0.1) && twice.contains (1.09, 2000.0)
                   && !twice.contains (1.12, 2000.0),
               "#201: twice as long in time: twice as wide");
        const auto higher = dot.scaledCopy (2.0);
        CHECK (approxEq (higher.shapes()[0].strokeTimeRadii[0], 0.05) && higher.contains (1.0, 4300.0)
                   && higher.contains (1.04, 4000.0) && !higher.contains (1.06, 4000.0),
               "#201: an octave up: as tall in percent, as wide in seconds");
    }

    // ---- Line points with a width -------------------------------------
    {
        // A vertical line: two points at one time. Without widths it has no
        // area (as before); with them it is as wide as the points.
        SpectralSelection flat, wide;
        flat.addLine ({ bar (1.0, 1000.0, 100.0, 0.0), bar (1.0, 3000.0, 100.0, 0.0) }, false);
        wide.addLine ({ bar (1.0, 1000.0, 100.0, 0.1), bar (1.0, 3000.0, 100.0, 0.1) }, false);
        CHECK (!flat.contains (1.0, 2000.0), "#201: a vertical line of points with no width selects nothing (as in #179)");
        CHECK (wide.contains (1.0, 2000.0) && wide.contains (1.08, 2000.0) && wide.contains (0.92, 2000.0)
                   && !wide.contains (1.12, 2000.0) && !wide.contains (0.88, 2000.0),
               "#201: with widths, the vertical line is as wide as its points");
        CHECK (wide.contains (1.0, 3090.0) && wide.contains (1.0, 910.0) && !wide.contains (1.0, 3110.0)
                   && !wide.contains (1.09, 3090.0),
               "#201: it ends round at the bars' ends");

        // A horizontal line: round ends beyond its points.
        SpectralSelection h;
        h.addLine ({ bar (1.0, 1000.0, 100.0, 0.2), bar (3.0, 1000.0, 100.0, 0.2) }, false);
        CHECK (h.contains (0.85, 1000.0) && !h.contains (0.75, 1000.0) && h.contains (3.15, 1000.0),
               "#201: the line's ends are round, beyond its first and last points");
        CHECK (h.contains (2.0, 1090.0) && !h.contains (2.0, 1110.0) && !h.contains (0.85, 1080.0),
               "#201: between them, the bars' height");
        const auto ext = h.timeExtent();
        CHECK (approxEq (ext.getStart(), 0.8, 1e-9) && approxEq (ext.getEnd(), 3.2, 1e-9), "#201: its time range has the round ends");
        const auto bb = h.boundingBox();
        CHECK (approxEq (bb.getX(), 0.8, 1e-9) && approxEq (bb.getRight(), 3.2, 1e-9) && approxEq (bb.getY(), 900.0, 1e-6)
                   && approxEq (bb.getBottom(), 1100.0, 1e-6),
               "#201: and so has its box");

        // An older line (no widths) keeps the band between its bars.
        SpectralSelection old;
        old.addLine ({ SpectralShape::lineBarFor (1.0, 1000.0, 0.10), SpectralShape::lineBarFor (2.0, 2000.0, 0.10),
                       SpectralShape::lineBarFor (3.0, 1000.0, 0.10) }, false);
        CHECK (old.contains (1.5, 1450.0) && old.contains (1.5, 1600.0) && !old.contains (1.5, 1700.0)
                   && !old.contains (0.99, 1000.0) && old.shapes()[0].linePieces.size() == 2,
               "#201: a line with no widths keeps the band of #179: one piece per pair of points");

        // A bent line: its outline is the outside of its pieces only.
        SpectralSelection bent;
        bent.addLine ({ bar (1.0, 1000.0, 100.0, 0.1), bar (2.0, 2000.0, 200.0, 0.1), bar (3.0, 1000.0, 100.0, 0.1) }, false);
        const auto segs = bent.shapes()[0].lineOutlineSegments();
        bool allOnEdge = !segs.empty();
        for (const auto& [a, b] : segs)
            allOnEdge = allOnEdge && onEdge (bent, 0.5 * (a.first + b.first), 0.5 * (a.second + b.second), 2e-3, 2.0);
        CHECK (allOnEdge, "#201: every outline edge is on the area's edge (" + juce::String ((int) segs.size()) + " edges)");
        CHECK (bent.contains (2.0, 2000.0) && bent.contains (2.0, 2150.0) && bent.contains (2.08, 2000.0),
               "#201: the bend is filled");

        // Transforms: a time scaling scales the widths; Shift-scaling a bar too.
        auto scaled = h.scaledAboutCopy (1.0, 1000.0, 2.0, 1.0);
        CHECK (approxEq (scaled.shapes()[0].bars[0].w, 0.4) && approxEq (scaled.shapes()[0].bars[1].t, 5.0)
                   && scaled.contains (0.65, 1000.0),
               "#201: twice as long in time: the points twice as wide");
        const auto moved = h.translatedCopy (1.0, 100.0);
        CHECK (approxEq (moved.shapes()[0].bars[0].w, 0.2), "#201: moved: the widths stay");
        const auto k = SpectralShape::lineBarScaled (bar (1.0, 1000.0, 100.0, 0.2), 1.5);
        CHECK (approxEq (k.w, 0.3) && approxEq (k.hi, 1150.0), "#201: a bar 1.5 times as tall is 1.5 times as wide");
        const auto mid = SpectralShape::lineBarAlong (bar (1.0, 1000.0, 100.0, 0.1), bar (3.0, 1000.0, 100.0, 0.3), 0.5);
        CHECK (approxEq (mid.w, 0.2), "#201: a point inserted half way has the mean width");

        // A cut through the line: its pieces become polygons with the same area.
        SpectralSelection cut = bent;
        CHECK (cut.adjustForDeletion (1.4, 1.6), "#201: a deletion through the bent line changes it");
        bool polys = true;
        for (const auto& s : cut.shapes()) polys = polys && s.kind == SpectralShape::Kind::Polygon;
        CHECK (polys && cut.count() >= 2, "#201: cut: plain polygons (" + juce::String (cut.count()) + ")");
        // (Off the pieces' corners: on an edge itself the two tests may differ.)
        bool sameLeft = true, sameRight = true;
        for (double t = 0.8013; t < 1.39; t += 0.02)
            for (double f = 803.7; f <= 2300.0; f += 20.0)
                sameLeft = sameLeft && cut.contains (t, f) == bent.contains (t, f);
        for (double t = 1.6213; t <= 3.2; t += 0.02)
            for (double f = 803.7; f <= 2300.0; f += 20.0)
                sameRight = sameRight && cut.contains (t - 0.2, f) == bent.contains (t, f);
        CHECK (sameLeft && sameRight, "#201: the area outside the deleted time is kept");
        SpectralSelection clamp = h;
        CHECK (clamp.clampToTimeRange (0.0, 2.0) && clamp.count() == 1
                   && clamp.shapes()[0].kind == SpectralShape::Kind::Polygon
                   && clamp.contains (0.85, 1000.0) && !clamp.contains (2.1, 1000.0),
               "#201: clamped: the kept part, round end included");
    }

    // ---- Saved: the widths come back; older readers ignore them ----------
    {
        SavedSpectralSelection named;
        named.name = "Round";
        named.data.addLine ({ bar (1.0, 1000.0, 100.0, 0.15), bar (2.0, 1500.0, 150.0, 0.25) }, false);
        named.data.addStroke ({ { 3.0, 2000.0 }, { 3.5, 2100.0 } }, 0.05, true, false, { 0.03, 0.04 });
        const auto json = serialiseSavedSelections ({ named });
        CHECK (json.contains ("\"barw\"") && json.contains ("\"tr\""), "#201: the widths are written apart");
        std::vector<SavedSpectralSelection> back;
        CHECK (deserialiseSavedSelections (json, back) && back.size() == 1 && back[0].data.count() == 2,
               "#201: read back");
        if (back.size() == 1 && back[0].data.count() == 2)
        {
            const auto& l = back[0].data.shapes()[0];
            const auto& s = back[0].data.shapes()[1];
            CHECK (l.bars.size() == 2 && approxEq (l.bars[0].w, 0.15) && approxEq (l.bars[1].w, 0.25),
                   "#201: the points' widths come back");
            CHECK (s.subtract && s.strokeTimeRadii.size() == 2 && approxEq (s.strokeTimeRadii[1], 0.04),
                   "#201: the stroke's half-widths come back");
        }

        sc::MetaBundle b;
        b.selections.push_back (named);
        const juce::String metaJson (sc::serialiseBundle (b, false));
        sc::MetaBundle bb2;
        CHECK (sc::parseBundle (metaJson, bb2) && bb2.selections.size() == 1 && bb2.selections[0].data.count() == 2,
               "#201: the .meta.json bundle reads them back");
        if (bb2.selections.size() == 1 && bb2.selections[0].data.count() == 2)
        {
            const auto& l = bb2.selections[0].data.shapes()[0];
            const auto& s = bb2.selections[0].data.shapes()[1];
            CHECK (l.bars.size() == 2 && approxEq (l.bars[1].w, 0.25)
                       && s.strokeTimeRadii.size() == 2 && approxEq (s.strokeTimeRadii[0], 0.03),
                   "#201: with the widths");
        }

        // A line saved before #201 (no "barw") reads with no widths.
        sc::MetaBundle old;
        CHECK (sc::parseBundle ("{\"selections\":[{\"name\":\"L\",\"shapes\":[{\"kind\":\"poly\",\"sub\":0,"
                                "\"pts\":[[1,1100],[2,2200],[2,1800],[1,900]],"
                                "\"bars\":[[1,1000,900,1100],[2,2000,1800,2200]]}]}]}", old)
                   && old.selections.size() == 1 && old.selections[0].data.count() == 1
                   && old.selections[0].data.shapes()[0].kind == SpectralShape::Kind::Line
                   && old.selections[0].data.shapes()[0].bars[0].w == 0.0,
               "#201: an older line has points with no width");
    }
}

static void testRoundSelectionInView201()
{
    using namespace round201;
    // Silence: the spectrogram is one colour, so the selection shows.
    const juce::File wav = makeTempFile ("round201.wav");
    writeWav (wav, 1, 8000.0, 32000, [] (int, int64_t, double) { return 0.0f; });
    Application app;
    CHECK (app.openFile (wav), "#201: wav opened");
    auto* d = app.doc();
    if (d == nullptr) { wav.deleteFile(); return; }
    const int assertsBefore = scAssertCounter().count.load();

    SpectralView view (app);
    view.setSize (600, 300);
    view.setViewRange (0.0, 4.0);
    view.setVisibleChannels ({ 0 });
    view.setSettings (app.settings);
    const auto rows = view.rowRects();
    CHECK (rows.size() == 1, "#201: one channel row");
    if (rows.size() != 1) { wav.deleteFile(); return; }
    const auto row = rows[0];
    const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
    auto xAt = [&] (double t) { return (int) std::lround (view.timeToX (t)); };
    auto yAt = [&] (double f) { return row.getY() + (int) std::lround (view.freqToY (f, row.getHeight())); };
    auto tAt = [&] (int x) { return view.xToTime (x); };
    auto fAt = [&] (int y) { return view.yToFreq ((float) (y - row.getY()), row.getHeight()); };
    // The selection's extent in pixels through (x, y): across and up-down.
    auto widthPx = [&] (int x, int y)
    {
        int n = 0;
        for (int xx = x - 150; xx <= x + 150; ++xx)
            if (d->spectralSel.contains (tAt (xx), fAt (y))) ++n;
        return n;
    };
    auto heightPx = [&] (int x, int y)
    {
        int n = 0;
        for (int yy = std::max (row.getY(), y - 150); yy <= std::min (row.getBottom() - 1, y + 150); ++yy)
            if (d->spectralSel.contains (tAt (x), fAt (yy))) ++n;
        return n;
    };

    // ---- Paintbrush: a click paints a round dot ---------------------------
    app.setSelectionTool (SpectralSelMode::Paintbrush);
    app.settings.brushSizeInPercent = true;   // PR #203: these checks use the percentage sizes
    app.setBrushPct (16.0);
    d->spectralSel.clear();
    {
        const int x = xAt (1.0), y = yAt (2000.0);
        view.mouseMove (mkMouse (view, x, y, {}));
        {
            // The brush follows the mouse: a circle as wide as it is tall.
            const auto img = render (view, "brush-cursor");
            const double r = 0.16 * 2000.0;
            const int half = std::abs (yAt (2000.0 - r) - yAt (2000.0 + r)) / 2;
            auto blue = [&] (int px, int py) { return (int) img.getPixelAt (px, py).getBlue(); };
            const int bg = blue (x + 4 * half, y);   // the same row (a grid line may cross it)
            CHECK (half > 5 && blue (x, y) > bg + 30 && blue (x + half * 6 / 10, y) > bg + 30
                       && blue (x - half * 6 / 10, y) > bg + 30 && blue (x + half * 16 / 10, y) <= bg + 5,
                   "#201: the brush under the mouse is drawn round (" + juce::String (2 * half) + " px)");
        }
        // A drawing tool armed: its pointer, not the brush.
        view.startPendingDraw (DrawingItem::Kind::Arrow);
        {
            const auto img = render (view, "brush-cursor-drawing");
            const int half = std::abs (yAt (2000.0 - 0.16 * 2000.0) - yAt (2000.0 + 0.16 * 2000.0)) / 2;
            CHECK (img.getPixelAt (x + half * 6 / 10, y).getBlue() <= img.getPixelAt (x + 4 * half, y).getBlue() + 5,
                   "#201: no brush drawn while a drawing tool is armed");
        }
        view.cancelPendingDraw();
        view.mouseDown (mkMouse (view, x, y, lmb));
        view.mouseUp   (mkMouse (view, x, y, lmb));
        CHECK (d->spectralSel.count() == 1 && d->spectralSel.shapes()[0].kind == SpectralShape::Kind::Stroke
                   && d->spectralSel.shapes()[0].strokeTimeRadii.size() == 1,
               "#201: a click with the brush paints one round dot");
        const int w = widthPx (x, y), h = heightPx (x, y);
        CHECK (h > 10 && std::abs (w - h) <= 3,
               "#201: the dot is as wide as it is tall on screen: " + juce::String (w) + " x " + juce::String (h) + " px");
        render (view, "brush-dot");
    }

    // ---- Paintbrush: a vertical stroke is as thick as a horizontal one -----
    d->spectralSel.clear();
    {
        const int x = xAt (1.0), y0 = yAt (1500.0), y1 = yAt (3000.0);
        view.mouseDown (mkMouse (view, x, y0, lmb));
        for (int y = y0; y >= y1; y -= 4)
            view.mouseDrag (mkMouse (view, x, y, lmb));
        view.mouseUp (mkMouse (view, x, y1, lmb));
        const int ym = yAt (2200.0);
        // The brush at 2.2 kHz: its height on screen there.
        const double r = 0.16 * 2200.0;
        const int brushPx = std::abs (yAt (2200.0 - r) - yAt (2200.0 + r));
        const int w = widthPx (x, ym);
        CHECK (std::abs (w - brushPx) <= 4,
               "#201: a vertical stroke is as wide as the brush is tall: " + juce::String (w) + " px for " + juce::String (brushPx));
        render (view, "brush-vertical");
    }
    d->spectralSel.clear();
    {
        const int y = yAt (2200.0), x0 = xAt (1.0), x1 = xAt (2.0);
        view.mouseDown (mkMouse (view, x0, y, lmb));
        for (int x = x0; x <= x1; x += 4)
            view.mouseDrag (mkMouse (view, x, y, lmb));
        view.mouseUp (mkMouse (view, x1, y, lmb));
        const double r = 0.16 * 2200.0;
        const int brushPx = std::abs (yAt (2200.0 - r) - yAt (2200.0 + r));
        const int h = heightPx (xAt (1.5), y);
        CHECK (std::abs (h - brushPx) <= 3,
               "#201: a horizontal stroke is as tall as the brush: " + juce::String (h) + " px for " + juce::String (brushPx));
        const auto ext = app.selection;
        CHECK (ext.getStart() < 1.0 - 0.5 * view.roundHalfWidth (2200.0 - r, 2200.0 + r, 0),
               "#201: the time selection takes in the brush's round start");
        render (view, "brush-horizontal");
    }

    // ---- Line: each point is as wide as its bar is tall --------------------
    app.setSelectionTool (SpectralSelMode::Line);
    d->spectralSel.clear();
    app.refreshSpectralSelectionUI();
    view.setSelection (app.selection);
    {
        const int x = xAt (2.0), y0 = yAt (1500.0), y1 = yAt (3000.0);
        view.mouseMove (mkMouse (view, x, y0, {}));
        view.mouseDown (mkMouse (view, x, y0, lmb));
        view.mouseUp   (mkMouse (view, x, y0, lmb));
        view.mouseMove (mkMouse (view, x, y1, {}));
        render (view, "line-placing");
        view.mouseDown (mkMouse (view, x, y1, lmb));
        view.mouseUp   (mkMouse (view, x, y1, lmb));
        view.mouseDown (mkMouse (view, x, y1, lmb, 2));
        view.mouseUp   (mkMouse (view, x, y1, lmb, 2));
        CHECK (d->spectralSel.count() == 1 && d->spectralSel.shapes()[0].kind == SpectralShape::Kind::Line
                   && d->spectralSel.shapes()[0].bars.size() == 2,
               "#201: a vertical line of two points");
        if (d->spectralSel.count() == 1 && d->spectralSel.shapes()[0].bars.size() == 2)
        {
            const auto& bars = d->spectralSel.shapes()[0].bars;
            for (const auto& b : bars)
            {
                const double want = view.roundHalfWidth (b.lo, b.hi, 0);
                CHECK (b.w > 0.0 && approxEq (b.w, want, 1e-9), "#201: the point's width is its bar's height on screen");
            }
            const auto& b = bars[0];
            const int barPx = std::abs (yAt (b.hi) - yAt (b.lo));
            const int w = widthPx (x, yAt (b.f));
            CHECK (std::abs (w - barPx) <= 3,
                   "#201: the vertical line is as wide as its bar is tall: " + juce::String (w) + " px for " + juce::String (barPx));
            const int wm = widthPx (x, yAt (2100.0));
            CHECK (wm > 10, "#201: and selected all the way between its points: " + juce::String (wm) + " px");
            render (view, "line-vertical");

            // Pulling an end makes the point wider as well as taller.
            const auto before = bars[0];
            const int yTop = yAt (before.hi);
            view.mouseMove (mkMouse (view, x, yTop, {}));
            view.mouseDown (mkMouse (view, x, yTop, lmb));
            view.mouseDrag (mkMouse (view, x, yTop - 10, lmb));
            view.mouseUp   (mkMouse (view, x, yTop - 10, lmb));
            const auto after = d->spectralSel.shapes()[0].bars[0];
            CHECK (after.hi > before.hi && after.w > before.w * 1.1
                       && approxEq (after.w, view.roundHalfWidth (after.lo, after.hi, 0), 1e-9),
                   "#201: a taller bar, a wider point: " + juce::String (before.w, 4) + " -> " + juce::String (after.w, 4) + " s");
            render (view, "line-end-pulled");
        }
    }

    CHECK (scAssertCounter().count.load() == assertsBefore, "#201: no assertion");
    wav.deleteFile();
}

// PR #203 (Max's review of #201): Selection > Size in Percentage, under Brush
// Smaller / Larger, off by default and remembered. Off, the Paintbrush and the
// Line bars have a fixed half-height in Hz; on, a percentage of the frequency
// as before. And the footer says what Alt does with the tool.
static void testBrushSizeInHz203()
{
    using namespace round201;

    // ---- The model: a half-height in Hz, the same at every frequency ------
    CHECK (approxEq (SpectralShape::brushHalfHeight (0.04, 0.0, 1000.0), 40.0)
               && approxEq (SpectralShape::brushHalfHeight (0.04, 50.0, 1000.0), 50.0)
               && approxEq (SpectralShape::brushHalfHeight (0.04, 50.0, 100.0), 50.0)
               && approxEq (SpectralShape::brushHalfHeight (0.04, 0.0, 10.0), 1.0)
               && approxEq (SpectralShape::brushHalfHeight (0.04, 0.2, 1000.0), 1.0),
           "#203: the brush's half-height: a percentage, or a size in Hz (never below 1 Hz)");
    {
        const auto b = SpectralShape::lineBarFor (1.0, 1000.0, 0.04, 50.0);
        const auto low = SpectralShape::lineBarFor (1.0, 20.0, 0.04, 50.0);
        const auto pct = SpectralShape::lineBarFor (1.0, 1000.0, 0.04);
        CHECK (approxEq (b.lo, 950.0) && approxEq (b.hi, 1050.0) && approxEq (low.lo, 0.0) && approxEq (low.hi, 70.0)
                   && approxEq (pct.lo, 960.0) && approxEq (pct.hi, 1040.0),
               "#203: a Line bar 50 Hz each side (and 4 % without a size in Hz)");
    }
    {
        // Two horizontal strokes, 50 Hz each side, at 500 Hz and at 4 kHz.
        SpectralSelection sel;
        sel.addStroke ({ { 1.0, 500.0 }, { 2.0, 500.0 } }, 0.04, false, true, {}, 50.0);
        sel.addStroke ({ { 1.0, 4000.0 }, { 2.0, 4000.0 } }, 0.04, false, false, {}, 50.0);
        CHECK (sel.count() == 2 && approxEq (sel.shapes()[0].strokeRadiusHz, 50.0)
                   && approxEq (sel.shapes()[1].strokeRadiusPct, 50.0 / 4000.0, 1e-12),
               "#203: a stroke keeps its size in Hz, and the percentage that gives it for older readers");
        CHECK (sel.contains (1.5, 545.0) && !sel.contains (1.5, 556.0) && sel.contains (1.5, 455.0) && !sel.contains (1.5, 444.0),
               "#203: 50 Hz each side at 500 Hz");
        CHECK (sel.contains (1.5, 4045.0) && !sel.contains (1.5, 4056.0) && !sel.contains (1.5, 4100.0),
               "#203: and 50 Hz at 4 kHz too (4 % would reach 4160 Hz)");

        // Scale Selection and Clone & Multiply scale the size in Hz too.
        const auto twice = sel.scaledCopy (2.0);
        CHECK (twice.count() == 2 && approxEq (twice.shapes()[0].strokeRadiusHz, 100.0)
                   && twice.contains (1.5, 1095.0) && !twice.contains (1.5, 1110.0),
               "#203: a clone at x2: 100 Hz each side");
        const auto scaled = sel.scaledAboutCopy (1.0, 0.0, 1.0, 0.5);
        CHECK (scaled.count() == 2 && approxEq (scaled.shapes()[1].strokeRadiusHz, 25.0)
                   && scaled.contains (1.5, 2020.0) && !scaled.contains (1.5, 2030.0),
               "#203: scaled x0.5 in frequency: 25 Hz each side");
        const auto moved = sel.translatedCopy (0.5, 100.0);
        CHECK (moved.count() == 2 && approxEq (moved.shapes()[0].strokeRadiusHz, 50.0)
                   && moved.contains (2.0, 645.0) && !moved.contains (2.0, 656.0),
               "#203: moved: the same size");

        // Saved and read back in both formats; a stroke in percent has no "hz".
        SavedSpectralSelection named;
        named.name = "Hz";
        named.data = sel;
        named.data.addStroke ({ { 3.0, 2000.0 }, { 3.5, 2000.0 } }, 0.05, false, false);
        const auto json = serialiseSavedSelections ({ named });
        CHECK (json.contains ("\"hz\"") && json.contains ("\"pct\""),
               "#203: the size in Hz is written beside the percentage");
        int hzKeys = 0;
        for (int i = json.indexOf ("\"hz\""); i >= 0; i = json.indexOf (i + 1, "\"hz\"")) ++hzKeys;
        CHECK (hzKeys == 2, "#203: once per stroke in Hz, not for the stroke in percent (" + juce::String (hzKeys) + ")");
        std::vector<SavedSpectralSelection> back;
        CHECK (deserialiseSavedSelections (json, back) && back.size() == 1 && back[0].data.count() == 3
                   && approxEq (back[0].data.shapes()[1].strokeRadiusHz, 50.0)
                   && back[0].data.shapes()[2].strokeRadiusHz == 0.0
                   && back[0].data.contains (1.5, 4045.0) && !back[0].data.contains (1.5, 4056.0),
               "#203: read back with its size in Hz");
        sc::MetaBundle b;
        b.selections.push_back (named);
        sc::MetaBundle bb;
        CHECK (sc::parseBundle (juce::String (sc::serialiseBundle (b, false)), bb) && bb.selections.size() == 1
                   && bb.selections[0].data.count() == 3 && approxEq (bb.selections[0].data.shapes()[0].strokeRadiusHz, 50.0)
                   && bb.selections[0].data.contains (1.5, 545.0) && !bb.selections[0].data.contains (1.5, 556.0),
               "#203: the .meta.json bundle reads it back");
    }

    const juce::File wav = makeTempFile ("brush203.wav");
    writeWav (wav, 1, 8000.0, 32000, [] (int, int64_t, double) { return 0.0f; });
    {
        Application app;
        // ---- The app: off for a new user, its own ladder ------------------
        CHECK (!app.brushSizeInPercent() && app.brushHzValue() == 50 && app.brushRadiusHz() == 50.0
                   && app.brushSizeText() == "50 Hz",
               "#203: a new user's brush: 50 Hz, Size in Percentage off");
        app.stepBrushRadius (true);
        CHECK (app.brushHzValue() == 100 && app.brushPctValue() == 4, "#203: ] steps the Hz ladder only");
        for (int i = 0; i < 20; ++i) app.stepBrushRadius (true);
        CHECK (app.brushHzValue() == 5000, "#203: up to 5000 Hz");
        for (int i = 0; i < 20; ++i) app.stepBrushRadius (false);
        CHECK (app.brushHzValue() == 5, "#203: down to 5 Hz");
        app.setBrushHz (130.0);
        CHECK (app.brushHzValue() == 100, "#203: setBrushHz snaps to the nearest step");
        app.setBrushHz (200.0);

        CHECK (app.openFile (wav), "#203: wav opened");
        auto* d = app.doc();
        if (d == nullptr) { wav.deleteFile(); return; }
        const int assertsBefore = scAssertCounter().count.load();

        // ---- Selection > Size in Percentage -------------------------------
        std::unique_ptr<MainWindow> win (new MainWindow (app, "brush 203"));
        const int iSel = win->getMenuBarNames().indexOf ("Selection");
        CHECK (iSel >= 0, "#203: the Selection menu");
        struct Found { int index = -1; juce::String text; bool ticked = false; };
        auto find = [&] (int id)
        {
            Found f;
            int i = 0;
            const auto m = win->getMenuForIndex (iSel, "Selection");
            for (juce::PopupMenu::MenuItemIterator it (m); it.next(); ++i)
                if (it.getItem().itemID == id)
                    f = { i, it.getItem().text.upToFirstOccurrenceOf ("\t", false, false), it.getItem().isTicked };
            return f;
        };
        const auto larger = find (MainWindow::SelectionBrushLarger);
        auto option = find (MainWindow::SelectionBrushInPercent);
        CHECK (option.index == larger.index + 1 && option.text == "Size in Percentage" && !option.ticked,
               "#203: Size in Percentage, just under Brush Larger, not ticked");
        CHECK (find (MainWindow::SelectionToolPaintbrush).text == "Paintbrush (200 Hz)"
                   && find (MainWindow::SelectionToolLine).text == "Line (200 Hz)",
               "#203: the tools show the size in Hz: " + find (MainWindow::SelectionToolPaintbrush).text);
        app.setSelectionTool (SpectralSelMode::Paintbrush);
        CHECK (win->currentModeText() == "Paintbrush 200 Hz", "#203: and the footer: " + win->currentModeText());

        win->menuItemSelected (MainWindow::SelectionBrushInPercent, iSel);
        option = find (MainWindow::SelectionBrushInPercent);
        CHECK (app.brushSizeInPercent() && option.ticked && app.brushRadiusHz() == 0.0,
               "#203: ticked: the size in percent");
        CHECK (find (MainWindow::SelectionToolPaintbrush).text == "Paintbrush (4%)" && win->currentModeText() == "Paintbrush 4%",
               "#203: the menu and the footer show the percentage: " + find (MainWindow::SelectionToolPaintbrush).text);
        app.stepBrushRadius (true);
        CHECK (app.brushPctValue() == 8 && app.brushHzValue() == 200, "#203: ] steps the percentage ladder only");
        app.stepBrushRadius (false);

        // ---- The footer: what Alt does --------------------------------------
        CHECK (win->applyModifierHint ("Marquee", false, false, MainWindow::altModifierMeaning (SpectralSelMode::Marquee))
                   == "Marquee  ->  Ellipse",
               "#203: Alt with Marquee: an ellipse");
        CHECK (win->applyModifierHint ("Lasso", true, false, MainWindow::altModifierMeaning (SpectralSelMode::Lasso))
                   == "Lasso  ->  Polygon: click the corners  +  Add Selection",
               "#203: Alt and Shift with the Lasso: a polygon, added");
        CHECK (MainWindow::altModifierMeaning (SpectralSelMode::Paintbrush) == "Straight Line from the last point"
                   && MainWindow::altModifierMeaning (SpectralSelMode::Line).isEmpty()
                   && MainWindow::altModifierMeaning (SpectralSelMode::TimeRange).isEmpty(),
               "#203: Paintbrush: a straight line; nothing for Line and Time Range");
        // The footer shows the modifier hints only while the keyboard focus is
        // on a track view or nowhere (where the windows are shown, CI, another
        // component may hold it): no focus for these checks.
        juce::Component::unfocusAllComponents();
        if (juce::Component::getCurrentlyFocusedComponent() == nullptr)
        {
            const auto saved = juce::ModifierKeys::currentModifiers;
            juce::ModifierKeys::currentModifiers = juce::ModifierKeys (juce::ModifierKeys::altModifier);
            app.setSelectionTool (SpectralSelMode::Marquee);
            const juce::String marquee = win->currentModeText();
            app.setSelectionTool (SpectralSelMode::Lasso);
            const juce::String lasso = win->currentModeText();
            app.setSelectionTool (SpectralSelMode::Line);
            const juce::String line = win->currentModeText();
            juce::ModifierKeys::currentModifiers = juce::ModifierKeys (juce::ModifierKeys::altModifier
                                                                       | juce::ModifierKeys::ctrlModifier);
            app.setSelectionTool (SpectralSelMode::Paintbrush);
            const juce::String paint = win->currentModeText();
            juce::ModifierKeys::currentModifiers = saved;
            CHECK (marquee == "Marquee  ->  Ellipse", "#203: Alt held with Marquee, in the footer: " + marquee);
            CHECK (lasso == "Lasso  ->  Polygon: click the corners", "#203: Alt held with the Lasso: " + lasso);
            CHECK (line == "Line 4%", "#203: Alt held with Line: nothing more: " + line);
            CHECK (paint == "Paintbrush 4%  ->  Straight Line from the last point  -  Subtract Selection",
                   "#203: Alt and Ctrl held with the Paintbrush: " + paint);
        }
        else
            scSkip ("#203: the footer with Alt held: a component kept the keyboard focus");

        // ---- In the spectrogram: strokes and Line bars in Hz ---------------
        win->menuItemSelected (MainWindow::SelectionBrushInPercent, iSel);   // off again
        CHECK (!app.brushSizeInPercent() && app.brushRadiusHz() == 200.0, "#203: unticked: 200 Hz again");
        SpectralView view (app);
        view.setSize (600, 300);
        view.setViewRange (0.0, 4.0);
        view.setVisibleChannels ({ 0 });
        view.setSettings (app.settings);
        const auto rows = view.rowRects();
        CHECK (rows.size() == 1, "#203: one channel row");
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

            // Paintbrush: a dot at 500 Hz and one at 3 kHz, 200 Hz each side.
            app.setSelectionTool (SpectralSelMode::Paintbrush);
            d->spectralSel.clear();
            click (xAt (1.0), yAt (500.0), lmb);
            click (xAt (2.5), yAt (3000.0), shiftLmb);
            CHECK (d->spectralSel.count() == 2, "#203: two dots");
            if (d->spectralSel.count() == 2)
            {
                bool ok = true;
                for (const auto& s : d->spectralSel.shapes())
                {
                    const double t = s.pts[0].first, f = s.pts[0].second;
                    ok = ok && approxEq (s.strokeRadiusHz, 200.0) && d->spectralSel.contains (t, f + 190.0)
                         && d->spectralSel.contains (t, f - 190.0) && !d->spectralSel.contains (t, f + 215.0)
                         && !d->spectralSel.contains (t, f - 215.0);
                }
                CHECK (ok, "#203: each dot is 200 Hz each side, low or high");
            }
            render (view, "hz-dots");

            // Line: two points, bars 200 Hz each side.
            app.setSelectionTool (SpectralSelMode::Line);
            d->spectralSel.clear();
            app.refreshSpectralSelectionUI();
            view.setSelection (app.selection);
            click (xAt (1.0), yAt (1000.0), lmb);
            click (xAt (2.5), yAt (3000.0), lmb);
            view.mouseDown (mkMouse (view, xAt (2.5), yAt (3000.0), lmb, 2));
            view.mouseUp   (mkMouse (view, xAt (2.5), yAt (3000.0), lmb, 2));
            CHECK (d->spectralSel.count() == 1 && d->spectralSel.shapes()[0].bars.size() == 2,
                   "#203: a line of two points");
            if (d->spectralSel.count() == 1 && d->spectralSel.shapes()[0].bars.size() == 2)
            {
                const auto b0 = d->spectralSel.shapes()[0].bars[0];
                const auto b1 = d->spectralSel.shapes()[0].bars[1];
                CHECK (approxEq (b0.hi - b0.f, 200.0) && approxEq (b0.f - b0.lo, 200.0)
                           && approxEq (b1.hi - b1.f, 200.0) && approxEq (b1.f - b1.lo, 200.0),
                       "#203: both bars 200 Hz each side");
                render (view, "hz-line");

                // Dragging the point keeps its bar's height in Hz.
                view.mouseMove (mkMouse (view, xAt (b0.t), yAt (b0.f), {}));
                view.mouseDown (mkMouse (view, xAt (b0.t), yAt (b0.f), lmb));
                view.mouseDrag (mkMouse (view, xAt (b0.t), yAt (2000.0), lmb));
                view.mouseUp   (mkMouse (view, xAt (b0.t), yAt (2000.0), lmb));
                const auto a = d->spectralSel.shapes()[0].bars[0];
                CHECK (a.f > b0.f * 1.5 && approxEq (a.hi - a.f, 200.0) && approxEq (a.f - a.lo, 200.0),
                       "#203: a point dragged up keeps its bar 200 Hz each side: " + juce::String (a.lo, 1)
                           + " .. " + juce::String (a.hi, 1));
            }

            // Size in Percentage on: the next line's bars are 4 % of their point.
            app.settings.brushSizeInPercent = true;
            d->spectralSel.clear();
            app.refreshSpectralSelectionUI();
            view.setSelection (app.selection);
            click (xAt (1.0), yAt (1000.0), lmb);
            click (xAt (2.5), yAt (3000.0), lmb);
            view.mouseDown (mkMouse (view, xAt (2.5), yAt (3000.0), lmb, 2));
            view.mouseUp   (mkMouse (view, xAt (2.5), yAt (3000.0), lmb, 2));
            if (d->spectralSel.count() == 1 && d->spectralSel.shapes()[0].bars.size() == 2)
            {
                const auto b1 = d->spectralSel.shapes()[0].bars[1];
                CHECK (approxEq (b1.hi - b1.f, 0.04 * b1.f, 1e-6), "#203: in percent, a bar is 4 % of its point");
            }
            else
                CHECK (false, "#203: a line in percent");
            app.settings.brushSizeInPercent = false;
        }
        CHECK (scAssertCounter().count.load() == assertsBefore, "#203: no assertion");

        // Remembered: on when the app closes, on at the next launch.
        win->menuItemSelected (MainWindow::SelectionBrushInPercent, iSel);
        CHECK (app.brushSizeInPercent(), "#203: ticked before closing");
        win.reset();
    }
    {
        Application again;
        CHECK (again.brushSizeInPercent(), "#203: Size in Percentage is remembered at the next launch");
        again.settings.brushSizeInPercent = false;
        again.saveSettings();
    }
    {
        Application third;
        CHECK (!third.brushSizeInPercent(), "#203: and unticked too");
    }
    wav.deleteFile();
}
