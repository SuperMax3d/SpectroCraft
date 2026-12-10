// Issue #179: the Line selection tool (Selection > Line, G since #201). Clicks place
// points, each with a vertical bar sized by the brush ([ / ]); a double-click
// ends the line. The selection is the shape through the bars' ends; the bars
// stay editable (their ends and their points are dragged), and scaling the
// selection scales the bars' heights by the same factor.

namespace line179
{
    /** SC_LINE179_SNAPSHOT=<folder>: the spectrogram's pictures are written there. */
    static void snapshot (SpectralView& v, const juce::String& name)
    {
        juce::Image img (juce::Image::ARGB, v.getWidth(), v.getHeight(), true);
        {
            juce::Graphics g (img);
            v.paint (g);
        }
        const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_LINE179_SNAPSHOT", {});
        if (dir.isEmpty()) return;
        juce::File (dir).createDirectory();
        juce::FileOutputStream out (juce::File (dir).getChildFile (name + ".png"));
        if (out.openedOk()) { out.setPosition (0); out.truncate(); juce::PNGImageFormat().writeImageToStream (img, out); }
    }

    static bool approxEq (double a, double b, double tol = 1e-6) { return std::abs (a - b) <= tol; }

    static std::vector<SpectralShape::LineBar> threeBars()
    {
        return { SpectralShape::lineBarFor (1.0, 1000.0, 0.10),    // 900 .. 1100
                 SpectralShape::lineBarFor (2.0, 2000.0, 0.10),    // 1800 .. 2200
                 SpectralShape::lineBarFor (3.0, 1000.0, 0.10) };  // 900 .. 1100
    }
}

static void testLineSelectionModel179()
{
    using namespace line179;
    using Bar = SpectralShape::LineBar;

    // A bar's half-height is the brush percentage of its point's frequency.
    const Bar b0 = SpectralShape::lineBarFor (0.5, 1000.0, 0.04);
    CHECK (approxEq (b0.t, 0.5) && approxEq (b0.f, 1000.0) && approxEq (b0.lo, 960.0) && approxEq (b0.hi, 1040.0),
           "#179: a bar is the brush's % of its point's frequency");
    const Bar low = SpectralShape::lineBarFor (0.5, 10.0, 0.04);
    CHECK (approxEq (low.lo, 9.0) && approxEq (low.hi, 11.0), "#179: at least 1 Hz each side, as the paintbrush");

    // One point is no area: nothing is added.
    SpectralSelection one;
    one.addLine ({ b0 }, false);
    CHECK (one.empty(), "#179: a line of one point selects nothing");

    SpectralSelection sel;
    sel.addLine (threeBars(), false);
    CHECK (sel.count() == 1 && sel.shapes()[0].kind == SpectralShape::Kind::Line,
           "#179: three points make one Line shape");
    if (sel.count() != 1) return;
    const auto& s = sel.shapes()[0];
    CHECK (s.bars.size() == 3 && s.pts.size() == 6 && s.isPolygonal(), "#179: its outline goes through the 6 bar ends");
    CHECK (approxEq (s.pts[0].second, 1100.0) && approxEq (s.pts[1].second, 2200.0) && approxEq (s.pts[5].second, 900.0),
           "#179: the tops in order, then the bottoms back");

    // The area joins the bars' ends with straight lines (linear frequency).
    CHECK (sel.contains (1.5, 1500.0), "#179: between two bars, on the line");
    CHECK (sel.contains (1.5, 1600.0) && !sel.contains (1.5, 1700.0),
           "#179: the top edge joins the bars' tops (1650 Hz half way)");
    CHECK (sel.contains (1.5, 1400.0) && !sel.contains (1.5, 1300.0),
           "#179: the bottom edge joins the bars' bottoms (1350 Hz half way)");
    CHECK (sel.contains (2.0, 2150.0) && !sel.contains (2.0, 2250.0), "#179: up to the middle bar's top");
    CHECK (!sel.contains (0.9, 1000.0) && !sel.contains (3.1, 1000.0), "#179: nothing before the first or after the last point");
    const auto bb = sel.boundingBox();
    CHECK (approxEq (bb.getX(), 1.0) && approxEq (bb.getRight(), 3.0) && approxEq (bb.getY(), 900.0) && approxEq (bb.getBottom(), 2200.0),
           "#179: its bounds are the bars' ends");
    CHECK (approxEq (sel.timeExtent().getStart(), 1.0) && approxEq (sel.timeExtent().getEnd(), 3.0), "#179: its time extent");

    // Scaling the selection scales the bars' heights by the same factor.
    {
        const auto x2 = sel.scaledAboutCopy (1.0, 0.0, 1.0, 2.0);   // the Scale gesture: about 0 Hz
        const auto& sb = x2.shapes()[0];
        CHECK (sb.kind == SpectralShape::Kind::Line && sb.bars.size() == 3, "#179: still a Line after Scale");
        CHECK (approxEq (sb.bars[1].f, 4000.0) && approxEq (sb.bars[1].hi - sb.bars[1].lo, 2.0 * 400.0),
               "#179: Scale x2 doubles the bars' heights");
        CHECK (x2.contains (2.0, 4350.0) && !x2.contains (2.0, 4450.0), "#179: the scaled area follows the bars");
        const auto t2 = sel.scaledAboutCopy (1.0, 0.0, 2.0, 1.0);
        CHECK (approxEq (t2.shapes()[0].bars[2].t, 5.0) && approxEq (t2.shapes()[0].bars[2].hi - t2.shapes()[0].bars[2].lo, 200.0),
               "#179: a time stretch moves the points, the heights stay");
        const auto c15 = sel.scaledCopy (1.5);   // Clone & Multiply
        CHECK (approxEq (c15.shapes()[0].bars[0].hi - c15.shapes()[0].bars[0].lo, 300.0),
               "#179: a frequency multiple scales the heights too");
        const auto mv = sel.translatedCopy (0.5, 100.0);   // Move
        CHECK (approxEq (mv.shapes()[0].bars[0].t, 1.5) && approxEq (mv.shapes()[0].bars[0].f, 1100.0)
                   && approxEq (mv.shapes()[0].bars[0].hi - mv.shapes()[0].bars[0].lo, 200.0),
               "#179: Move shifts the bars, the heights stay");
    }

    // Editing a bar: its outline follows; the bar is kept in order.
    {
        SpectralSelection ed = sel;
        Bar b = ed.shapes()[0].bars[1];
        b.hi = 2600.0;
        CHECK (ed.setLineBar (0, 1, b) && approxEq (ed.shapes()[0].pts[1].second, 2600.0)
                   && ed.contains (2.0, 2500.0),
               "#179: a bar's top raised, the area follows");
        b.hi = 1500.0;   // below its point: raised to it
        CHECK (ed.setLineBar (0, 1, b) && approxEq (ed.shapes()[0].bars[1].hi, 2000.0), "#179: a top never goes below its point");
        CHECK (!ed.setLineBar (0, 3, b) && !ed.setLineBar (1, 0, b), "#179: wrong indices are refused");
        SpectralSelection rect;
        rect.addRect (0.0, 1.0, 100.0, 200.0, false);
        CHECK (!rect.setLineBar (0, 0, b), "#179: a box has no bars");
    }

    // Resizing a bar keeps it symmetric about its point (Max, PR #180); its
    // bottom stops at 0 Hz.
    {
        const Bar b { 1.0, 1000.0, 950.0, 1100.0 };
        const auto s = SpectralShape::lineBarWithHalfHeight (b, 200.0);
        CHECK (approxEq (s.t, 1.0) && approxEq (s.f, 1000.0) && approxEq (s.lo, 800.0) && approxEq (s.hi, 1200.0),
               "#179: both ends 200 Hz from the point");
        const auto z = SpectralShape::lineBarWithHalfHeight (b, -5.0);
        CHECK (approxEq (z.lo, 1000.0) && approxEq (z.hi, 1000.0), "#179: a negative half-height shrinks the bar to its point");
        const auto f = SpectralShape::lineBarWithHalfHeight (b, 1500.0);
        CHECK (approxEq (f.lo, 0.0) && approxEq (f.hi, 2500.0), "#179: the bottom stops at 0 Hz");
    }

    // Edits of the file's time: a line wholly after a cut moves and stays a
    // Line; one cut through becomes plain polygons.
    {
        SpectralSelection del = sel;
        CHECK (del.adjustForDeletion (0.2, 0.7) && del.shapes()[0].kind == SpectralShape::Kind::Line
                   && approxEq (del.shapes()[0].bars[0].t, 0.5),
               "#179: a deletion before the line moves it, still editable");
        SpectralSelection cut = sel;
        CHECK (cut.adjustForDeletion (1.8, 2.2), "#179: a deletion through the line changes it");
        bool allPolys = cut.count() == 2;
        for (const auto& sh : cut.shapes()) allPolys = allPolys && sh.kind == SpectralShape::Kind::Polygon;
        CHECK (allPolys && cut.contains (1.2, 1200.0) && cut.contains (2.4, 1200.0)   // old 2.8 s, moved back 0.4 s
                   && !cut.contains (2.0, 2000.0),
               "#179: cut through, it becomes two polygons that keep the area");
        SpectralSelection ins = sel;
        CHECK (ins.adjustForInsertion (0.5, 1.0) && ins.shapes()[0].kind == SpectralShape::Kind::Line
                   && approxEq (ins.shapes()[0].bars[2].t, 4.0),
               "#179: an insertion before the line moves it");
        SpectralSelection st = sel;
        CHECK (st.adjustForStretch (0.0, 4.0, 8.0) && approxEq (st.shapes()[0].bars[1].t, 4.0)
                   && st.shapes()[0].kind == SpectralShape::Kind::Line,
               "#179: a time stretch moves its points");
        SpectralSelection inside = sel;
        CHECK (!inside.clampToTimeRange (0.0, 10.0) && inside.shapes()[0].kind == SpectralShape::Kind::Line,
               "#179: clamped to a range around it: unchanged");
        SpectralSelection clamp = sel;
        CHECK (clamp.clampToTimeRange (1.5, 10.0) && clamp.shapes()[0].kind == SpectralShape::Kind::Polygon
                   && !clamp.contains (1.2, 1000.0) && clamp.contains (2.5, 1500.0),
               "#179: clamped through it: a trimmed polygon");
    }

    // Saved with the file: the bars come back. Older versions read the same
    // entry as the polygon (kind "poly"), so the bars are an addition.
    {
        SavedSpectralSelection named;
        named.name = "Line";
        named.data = sel;
        named.data.addLine ({ SpectralShape::lineBarFor (5.0, 400.0, 0.2), SpectralShape::lineBarFor (6.0, 500.0, 0.2) },
                            true, false);
        const auto json = serialiseSavedSelections ({ named });
        std::vector<SavedSpectralSelection> back;
        CHECK (deserialiseSavedSelections (json, back) && back.size() == 1 && back[0].data.count() == 2,
               "#179: saved selections with lines read back");
        if (back.size() == 1 && back[0].data.count() == 2)
        {
            const auto& a = back[0].data.shapes()[0];
            const auto& c = back[0].data.shapes()[1];
            CHECK (a.kind == SpectralShape::Kind::Line && a.bars.size() == 3 && approxEq (a.bars[1].hi, 2200.0)
                       && !a.subtract && c.kind == SpectralShape::Kind::Line && c.subtract,
                   "#179: their bars and their add / subtract come back");
        }
        CHECK (json.contains ("\"kind\": \"poly\"") && json.contains ("\"bars\""),
               "#179: written as a polygon plus its bars");

        sc::MetaBundle b;
        b.selections.push_back (named);
        const juce::String metaJson (sc::serialiseBundle (b, false));
        sc::MetaBundle bb2;
        CHECK (sc::parseBundle (metaJson, bb2) && bb2.selections.size() == 1 && bb2.selections[0].data.count() == 2,
               "#179: the .meta.json bundle reads its lines back");
        if (bb2.selections.size() == 1 && bb2.selections[0].data.count() == 2)
            CHECK (bb2.selections[0].data.shapes()[0].kind == SpectralShape::Kind::Line
                       && bb2.selections[0].data.shapes()[0].bars.size() == 3
                       && approxEq (bb2.selections[0].data.shapes()[0].bars[0].lo, 900.0),
                   "#179: the bundle keeps the bars");

        // What an older version sees: the polygon (no "bars").
        sc::MetaBundle old;
        CHECK (sc::parseBundle ("{\"selections\":[{\"name\":\"L\",\"shapes\":[{\"kind\":\"poly\",\"sub\":0,"
                                "\"pts\":[[1,1100],[2,2200],[3,1100],[3,900],[2,1800],[1,900]]}]}]}", old)
                   && old.selections.size() == 1 && old.selections[0].data.count() == 1
                   && old.selections[0].data.shapes()[0].kind == SpectralShape::Kind::Polygon
                   && old.selections[0].data.contains (1.5, 1500.0),
               "#179: the outline alone reads as a polygon (the same area)");
    }
}

static void testLineSelectionInView179()
{
    using namespace line179;
    const juce::File wav = makeTempFile ("line179.wav");
    writeWav (wav, 1, 8000.0, 32000, [] (int, int64_t f, double rate)
    {
        return 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * (double) f / rate);
    });
    Application app;
    CHECK (app.openFile (wav), "#179: wav opened");
    auto* d = app.doc();
    if (d == nullptr) { wav.deleteFile(); return; }
    const int assertsBefore = scAssertCounter().count.load();

    SpectralView view (app);
    view.setSize (600, 300);
    view.setViewRange (0.0, 4.0);
    view.setVisibleChannels ({ 0 });
    view.setSettings (app.settings);
    const auto rows = view.rowRects();
    CHECK (rows.size() == 1, "#179: one channel row");
    if (rows.size() != 1) { wav.deleteFile(); return; }
    const auto row = rows[0];
    const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
    auto xAt = [&] (double t) { return (int) std::lround (view.timeToX (t)); };
    auto yAt = [&] (double f) { return row.getY() + (int) std::lround (view.freqToY (f, row.getHeight())); };
    auto click = [&] (int x, int y, juce::ModifierKeys mods, int clicks = 1)
    {
        view.mouseMove (mkMouse (view, x, y, {}));
        view.mouseDown (mkMouse (view, x, y, mods, clicks));
        view.mouseUp   (mkMouse (view, x, y, mods, clicks));
    };

    app.setSelectionTool (SpectralSelMode::Line);
    app.settings.brushSizeInPercent = true;   // PR #203: these checks use the percentage sizes
    app.setBrushPct (16.0);   // bars tall enough on screen for their three handles
    app.setSelection ({ 0.0, 0.0 });
    const double ph = app.playhead;

    // Three points; the third bar is made larger with ] before its click.
    click (xAt (0.5), yAt (1000.0), lmb);
    CHECK (view.lineDraftPoints() == 1 && d->spectralSel.empty(), "#179: the first click places a point");
    click (xAt (1.5), yAt (2000.0), lmb);
    app.stepBrushRadius (true);   // ] : 32 %
    view.mouseMove (mkMouse (view, xAt (2.5), yAt (1000.0), {}));
    snapshot (view, "placing");
    click (xAt (2.5), yAt (1000.0), lmb);
    CHECK (view.lineDraftPoints() == 3 && d->spectralSel.empty(), "#179: the line is not a selection until it ends");
    // Issue #201: the points are round, so the range takes in their widths.
    const double w0 = view.roundHalfWidth (1000.0 * 0.84, 1000.0 * 1.16, 0);
    const double w2 = view.roundHalfWidth (1000.0 * 0.68, 1000.0 * 1.32, 0);
    CHECK (w0 > 0.01 && w2 > w0, "#201: the points have widths");
    CHECK (std::abs (app.selection.getStart() - (0.5 - w0)) < 0.02 && std::abs (app.selection.getEnd() - (2.5 + w2)) < 0.02,
           "#179: the time selection follows the points placed");
    // The double-click on the last point: its second press ends the line.
    view.mouseDown (mkMouse (view, xAt (2.5), yAt (1000.0), lmb, 2));
    view.mouseUp   (mkMouse (view, xAt (2.5), yAt (1000.0), lmb, 2));
    view.mouseDoubleClick (mkMouse (view, xAt (2.5), yAt (1000.0), lmb, 2));
    CHECK (!view.isLineDrafting() && d->spectralSel.count() == 1
               && d->spectralSel.shapes()[0].kind == SpectralShape::Kind::Line,
           "#179: a double-click ends the line: one Line shape");
    if (d->spectralSel.count() != 1 || d->spectralSel.shapes()[0].bars.size() != 3)
    {
        CHECK (false, "#179: three bars expected");
        wav.deleteFile();
        return;
    }
    {
        const auto& bars = d->spectralSel.shapes()[0].bars;
        const double r0 = (bars[0].hi - bars[0].lo) / (2.0 * bars[0].f);
        const double r2 = (bars[2].hi - bars[2].lo) / (2.0 * bars[2].f);
        CHECK (std::abs (r0 - 0.16) < 1e-9 && std::abs (r2 - 0.32) < 1e-9,
               "#179: each bar takes the brush size it was placed with: " + juce::String (r0) + ", " + juce::String (r2));
        CHECK (std::abs (bars[1].f - 2000.0) < 2000.0 * 0.03, "#179: the points are where they were clicked");
    }
    CHECK (std::abs (app.selection.getStart() - (0.5 - w0)) < 0.02 && std::abs (app.selection.getEnd() - (2.5 + w2)) < 0.02
               && std::abs (app.playhead - app.selection.getStart()) < 1e-9 && app.playhead != ph,
           "#179: the time selection mirrors it and the playhead goes to its start");
    CHECK (app.selection.getLength() < 2.5, "#179: the double-click did not select the whole file");
    snapshot (view, "finished");

    // The handles: the bar's top, its bottom and its point.
    auto bar1 = [&] { return d->spectralSel.shapes()[0].bars[1]; };
    {
        const auto b = bar1();
        const auto top = view.lineHandleAt ({ xAt (b.t), yAt (b.hi) });
        const auto bot = view.lineHandleAt ({ xAt (b.t), yAt (b.lo) });
        const auto mid = view.lineHandleAt ({ xAt (b.t), yAt (b.f) });
        CHECK (top.shape == 0 && top.bar == 1 && top.part == SpectralView::LinePart::top, "#179: the top handle");
        CHECK (bot.part == SpectralView::LinePart::bottom && mid.part == SpectralView::LinePart::centre,
               "#179: the bottom handle and the point");
        CHECK (view.lineHandleAt ({ xAt (b.t) + 30, yAt (b.f) }).part == SpectralView::LinePart::none,
               "#179: no handle away from the bars");

        // A bar shrunk to its point: its dot moves the point, just above or
        // below it pulls an end open.
        auto flat = d->spectralSel.shapes()[0].bars[0];
        const auto keep = flat;
        flat.lo = flat.hi = flat.f;
        d->spectralSel.setLineBar (0, 0, flat);
        const int xf = xAt (flat.t), yf = yAt (flat.f);
        CHECK (view.lineHandleAt ({ xf, yf }).part == SpectralView::LinePart::centre
                   && view.lineHandleAt ({ xf, yf - 5 }).part == SpectralView::LinePart::top
                   && view.lineHandleAt ({ xf, yf + 5 }).part == SpectralView::LinePart::bottom,
               "#179: a flat bar: its point, then its ends just above and below");
        d->spectralSel.setLineBar (0, 0, keep);
    }
    // Drag the top up: the bottom goes down as much (a symmetric bar, Max on
    // PR #180), the point stays.
    {
        const auto b = bar1();
        const int y0 = yAt (b.hi);
        view.mouseDown (mkMouse (view, xAt (b.t), y0, lmb));
        view.mouseDrag (mkMouse (view, xAt (b.t), y0 - 25, lmb));
        snapshot (view, "dragging-top");
        view.mouseUp   (mkMouse (view, xAt (b.t), y0 - 25, lmb));
        const auto a = bar1();
        CHECK (a.hi > b.hi * 1.05 && a.f == b.f && a.t == b.t,
               "#179: dragging a bar's top raises it, the point stays");
        CHECK (a.lo < b.lo && std::abs ((a.hi - a.f) - (a.f - a.lo)) < 1e-6,
               "#179: the bottom goes down as much as the top went up");
        CHECK (d->spectralSel.contains (a.t, 0.5 * (a.hi + b.hi)), "#179: the selection follows the bar");
    }
    // Drag the bottom down: the top goes up as much.
    {
        const auto b = bar1();
        const int y0 = yAt (b.lo);
        view.mouseDown (mkMouse (view, xAt (b.t), y0, lmb));
        view.mouseDrag (mkMouse (view, xAt (b.t), y0 + 20, lmb));
        view.mouseUp   (mkMouse (view, xAt (b.t), y0 + 20, lmb));
        const auto a = bar1();
        CHECK (a.lo < b.lo * 0.97 && a.f == b.f, "#179: dragging a bar's bottom lowers it");
        CHECK (a.hi > b.hi && std::abs ((a.hi - a.f) - (a.f - a.lo)) < 1e-6,
               "#179: the top goes up as much as the bottom went down");
    }
    // Drag the bottom back up past the point: the bar shrinks to its point.
    {
        const auto b = bar1();
        view.mouseDown (mkMouse (view, xAt (b.t), yAt (b.lo), lmb));
        view.mouseDrag (mkMouse (view, xAt (b.t), yAt (b.hi) - 10, lmb));
        view.mouseUp   (mkMouse (view, xAt (b.t), yAt (b.hi) - 10, lmb));
        const auto a = bar1();
        CHECK (a.lo == a.f && a.hi == a.f, "#179: a bottom pulled past its point closes the bar");
        d->spectralSel.setLineBar (0, 1, b);
    }
    // Drag the point straight up: the bar scales as Scale Selection would by
    // the point's frequency ratio (Max on PR #180).
    {
        const auto b = bar1();
        view.mouseDown (mkMouse (view, xAt (b.t), yAt (b.f), lmb));
        view.mouseDrag (mkMouse (view, xAt (b.t), yAt (b.f) - 30, lmb));
        view.mouseUp   (mkMouse (view, xAt (b.t), yAt (b.f) - 30, lmb));
        const auto a = bar1();
        const double k = a.f / b.f;
        CHECK (k > 1.05 && std::abs (a.t - b.t) < 1e-9, "#179: the point moved up only");
        CHECK (std::abs ((a.hi - a.lo) - k * (b.hi - b.lo)) < 1e-6 && std::abs (a.lo - k * b.lo) < 1e-6,
               "#179: its bar's height scaled by the same factor, as Scale Selection");
    }
    // Drag the point right and up: the bar moves with it, in proportion.
    {
        const auto b = bar1();
        view.mouseDown (mkMouse (view, xAt (b.t), yAt (b.f), lmb));
        view.mouseDrag (mkMouse (view, xAt (b.t) + 40, yAt (b.f) - 20, lmb));
        view.mouseUp   (mkMouse (view, xAt (b.t) + 40, yAt (b.f) - 20, lmb));
        const auto a = bar1();
        CHECK (a.t > b.t + 0.1 && a.f > b.f * 1.05, "#179: dragging a point moves it right and up");
        CHECK (std::abs (a.hi / a.f - b.hi / b.f) < 1e-9 && std::abs (a.lo / a.f - b.lo / b.f) < 1e-9,
               "#179: its bar keeps its proportions");
        CHECK (d->spectralSel.shapes()[0].kind == SpectralShape::Kind::Line, "#179: still a Line");
    }

    // Scale (right-click > Scale Selection): the bars' heights scale too.
    {
        const auto b = bar1();
        app.startSelGesture (true);
        CHECK (app.selGestureClick (b.t, 1000.0, Application::AxisLock::Y), "#179: Scale's reference");
        CHECK (app.selGestureClick (b.t, 1500.0, Application::AxisLock::Y), "#179: Scale applied");
        const auto a = bar1();
        CHECK (std::abs ((a.hi - a.lo) - 1.5 * (b.hi - b.lo)) < 1e-6 && std::abs (a.f - 1.5 * b.f) < 1e-6,
               "#179: Scale x1.5 makes the bars 1.5 times as high");
    }

    // Shift at the first click adds a second line; Esc-like cancel drops a line
    // being placed; a lone point with a plain click clears the selection.
    click (xAt (3.0), yAt (500.0), juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::shiftModifier));
    click (xAt (3.5), yAt (600.0), lmb);
    CHECK (view.finishLineDraft() && d->spectralSel.count() == 2 && !d->spectralSel.shapes()[1].subtract,
           "#179: Shift at the first click adds a line (Enter ends it)");
    click (xAt (1.0), yAt (3000.0), lmb);
    click (xAt (2.0), yAt (3000.0), lmb);
    CHECK (view.cancelLineDraft() && d->spectralSel.count() == 2, "#179: a line dropped before its end changes nothing");
    click (xAt (1.0), yAt (3000.0), lmb);
    CHECK (view.finishLineDraft() && d->spectralSel.empty(), "#179: a lone point clears the selection, like a click");

    // Another tool drops a line being placed.
    click (xAt (1.0), yAt (3000.0), lmb);
    app.setSelectionTool (SpectralSelMode::Marquee);
    view.mouseDown (mkMouse (view, xAt (2.0), yAt (2000.0), juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier)));
    view.mouseUp (mkMouse (view, xAt (2.0), yAt (2000.0), juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier)));
    CHECK (!view.isLineDrafting(), "#179: another tool drops the line being placed");

    CHECK (scAssertCounter().count.load() == assertsBefore, "#179: no JUCE assertion");
    app.setSelectionTool (SpectralSelMode::TimeRange);
    wav.deleteFile();
}

static void testLineSelectionMenusAndKeys179()
{
    const juce::File wav = makeTempFile ("line179_keys.wav");
    writeWav (wav, 1, 8000.0, 16000, [] (int, int64_t, double) { return 0.0f; });
    Application app;
    CHECK (app.openFile (wav), "#179 keys: wav opened");
    std::unique_ptr<MainWindow> win (new MainWindow (app, "line179"));
    win->setSize (1600, 900);
    win->syncSharedState();

    // Issue #201: the Line's key is G (it was Shift+L).
    CHECK (win->keyPressed (juce::KeyPress ('g', juce::ModifierKeys::noModifiers, 'g'), nullptr)
               && app.selMode == SpectralSelMode::Line,
           "#201: G picks Line");
    CHECK (win->keyPressed (juce::KeyPress ('l', juce::ModifierKeys::noModifiers, 'l'), nullptr)
               && app.selMode == SpectralSelMode::Lasso,
           "#179: L still picks Lasso");
    win->keyPressed (juce::KeyPress ('g', juce::ModifierKeys::noModifiers, 'g'), nullptr);
    CHECK (win->keyPressed (juce::KeyPress ('L', juce::ModifierKeys::shiftModifier, 'L'), nullptr)
               && app.selMode == SpectralSelMode::Lasso,
           "#201: Shift+L picks Lasso, no longer Line");
    win->runToolbarCommand ("tool.line");
    CHECK (app.selMode == SpectralSelMode::Line && !app.moveTool, "#179: the toolbar's Line button");
    CHECK (sc::toolbar::Toolbar::nameOf ("tool.line") == "Line" && sc::toolbar::Toolbar::iconOf ("tool.line") == sc::toolbar::Icon::line,
           "#179: the Line button and its icon");
    CHECK (sc::toolbar::iconFromId (sc::toolbar::iconId (sc::toolbar::Icon::line)) == sc::toolbar::Icon::line,
           "#179: the icon's name");
    CHECK (win->shortcutUsedBy ("g", -1).isNotEmpty(), "#201: a custom shortcut cannot take G");
    CHECK (win->shortcutUsedBy ("shift+l", -1).isEmpty(), "#201: Shift+L is free for a custom shortcut");

    // The status bar says how to go on while a line is being placed; Esc
    // drops it, Enter ends it.
    auto* spec = win->spectralViewComp();
    CHECK (spec != nullptr, "#179: the spectrogram");
    if (spec != nullptr)
    {
        spec->setViewRange (0.0, 2.0);
        const auto rows = spec->rowRects();
        if (! rows.empty())
        {
            const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
            const int y = rows[0].getCentreY();
            auto click = [&] (double t)
            {
                const int x = (int) std::lround (spec->timeToX (t));
                spec->mouseDown (mkMouse (*spec, x, y, lmb));
                spec->mouseUp (mkMouse (*spec, x, y, lmb));
            };
            click (0.5);
            CHECK (spec->isLineDrafting(), "#179 keys: a point placed");
            CHECK (win->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey), nullptr) && !spec->isLineDrafting()
                       && ! app.hasSpectralSelection(),
                   "#179: Esc drops the line being placed");
            click (0.5);
            click (1.0);
            CHECK (win->keyPressed (juce::KeyPress (juce::KeyPress::returnKey), nullptr) && !spec->isLineDrafting()
                       && app.hasSpectralSelection(),
                   "#179: Enter ends it");
        }
    }
    app.setSelectionTool (SpectralSelMode::TimeRange);
    win.reset();
    wav.deleteFile();
}
