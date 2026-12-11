// Issue #205: each spectrogram tool has its own mouse pointer.
//   Time Range: a vertical bar with a short bar at each end ("I");
//   Rectangle (and Ellipse), Lasso (and Polygon): a cross "+";
//   Paintbrush and Line: a hollow outline the size of the brush;
//   Move: four arrows, as the toolbar's icon; the Text drawing tool: the
//   system's text cursor.
// The pictures are include/ToolCursors.h (sc::cursors), the choice
// SpectralView::toolCursorAt / toolOutlineAt.
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, makeTempFile,
// writeWav, mkMouse, scAssertCounter).

namespace cursors205
{
    // How opaque the picture is at a logical point (scale 1 pictures).
    static int alphaAt (const juce::Image& img, float x, float y)
    {
        return img.getPixelAt ((int) x, (int) y).getAlpha();
    }

    /** SC_CURSORS205_SNAPSHOT=<folder>: the pointers' pictures are written there. */
    static void save (const juce::Image& img, const juce::String& name)
    {
        const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_CURSORS205_SNAPSHOT", {});
        if (dir.isEmpty()) return;
        juce::File (dir).createDirectory();
        juce::FileOutputStream out (juce::File (dir).getChildFile (name + ".png"));
        if (out.openedOk()) { out.setPosition (0); out.truncate(); juce::PNGImageFormat().writeImageToStream (img, out); }
    }
}

static void testToolCursorPictures205()
{
    using namespace cursors205;
    namespace cur = sc::cursors;
    const float c = (float) cur::kGlyphHot + 0.5f;

    // The cross: two lines through the hot spot, nothing in the corners.
    {
        const auto img = cur::glyphImage (cur::Glyph::cross, 0, 1.0f);
        save (cur::glyphImage (cur::Glyph::cross, 1, 4.0f), "cross-plus");
        CHECK (img.getWidth() == cur::kGlyphSize && alphaAt (img, c, c) > 200 && alphaAt (img, c, c - 7) > 200
                   && alphaAt (img, c + 7, c) > 200 && alphaAt (img, c - 6, c - 6) == 0 && alphaAt (img, c + 6, c - 6) == 0,
               "#205: the cross is a \"+\"");
        CHECK (img.getPixelAt ((int) c, (int) c - 5).getBrightness() > 0.8f, "#205: white, with a dark edge");
    }
    // The time bar: a vertical bar and a short bar at each end.
    {
        const auto img = cur::glyphImage (cur::Glyph::timeBar, 0, 1.0f);
        save (cur::glyphImage (cur::Glyph::timeBar, 0, 4.0f), "time-bar");
        CHECK (alphaAt (img, c, c) > 200 && alphaAt (img, c, c - 6) > 200 && alphaAt (img, c, c + 6) > 200
                   && alphaAt (img, c - 3, c - 9) > 200 && alphaAt (img, c + 3, c + 9) > 200
                   && alphaAt (img, c + 4, c) == 0 && alphaAt (img, c - 4, c) == 0,
               "#205: the time bar is a roman \"I\"");
    }
    // Move: the toolbar's four arrows.
    {
        const auto img = cur::glyphImage (cur::Glyph::move, 0, 1.0f);
        save (cur::glyphImage (cur::Glyph::move, 0, 4.0f), "move");
        juce::Image icon (juce::Image::ARGB, 20, 20, true);
        {
            juce::Graphics g (icon);
            sc::toolbar::drawIcon (g, sc::toolbar::Icon::move, { 0.5f, 0.5f, 20.0f, 20.0f }, juce::Colours::white);
        }
        int same = 0, inked = 0;
        for (int y = 0; y < 20; ++y)
            for (int x = 0; x < 20; ++x)
                if (icon.getPixelAt (x, y).getAlpha() > 250)
                {
                    ++inked;
                    if (img.getPixelAt (x + (int) (c - 10.0f), y + (int) (c - 10.0f)).getBrightness() > 0.7f) ++same;
                }
        CHECK (inked > 20 && same * 10 >= inked * 8, "#205: Move's pointer is the toolbar's icon (white)");
        CHECK (alphaAt (img, c, c - 9) > 0 && alphaAt (img, c, c + 9) > 0 && alphaAt (img, c - 9, c) > 0
                   && alphaAt (img, c + 9, c) > 0 && alphaAt (img, c - 7, c - 7) == 0,
               "#205: four arrows, nothing between them");
    }
    // A badge "+" / "-" (issue #199) changes the picture, below right.
    {
        const auto none = cur::glyphImage (cur::Glyph::cross, 0, 1.0f);
        const auto plus = cur::glyphImage (cur::Glyph::cross, 1, 1.0f);
        const auto minus = cur::glyphImage (cur::Glyph::cross, -1, 1.0f);
        CHECK (alphaAt (none, c + 9.0f, c + 9.0f) == 0 && alphaAt (plus, c + 9.0f, c + 9.0f) > 200,
               "#205: the badge sits below right of the hot spot");
        CHECK (plus.getPixelAt ((int) (c + 9.0f), (int) (c + 6.5f)).getBrightness() < 0.3f
                   && minus.getPixelAt ((int) (c + 9.0f), (int) (c + 6.5f)).getBrightness() > 0.7f,
               "#205: \"+\" and \"-\" differ");
        CHECK (!(cur::glyph (cur::Glyph::cross, 1) == cur::glyph (cur::Glyph::cross, 0))
                   && cur::glyph (cur::Glyph::cross, 1) == cur::glyph (cur::Glyph::cross, 1),
               "#205: one pointer per glyph and badge, made once");
    }
    // An outline: hollow, the hot spot at its centre.
    {
        juce::Path circle;
        circle.addEllipse (-20.0f, -20.0f, 40.0f, 40.0f);
        juce::Point<int> hot;
        const auto img = cur::outlineImage (circle, 0, hot, 1.0f);
        save (cur::outlineImage (circle, 1, hot, 4.0f), "outline-plus");
        CHECK (std::abs (img.getWidth() - 46) <= 2 && std::abs (img.getHeight() - 46) <= 2
                   && std::abs (hot.x - img.getWidth() / 2) <= 1 && std::abs (hot.y - img.getHeight() / 2) <= 1,
               "#205: the outline's picture is its size, the hot spot in the middle");
        CHECK (alphaAt (img, (float) hot.x, (float) hot.y) == 0 && alphaAt (img, (float) hot.x + 10.0f, (float) hot.y) == 0
                   && alphaAt (img, (float) hot.x + 20.0f, (float) hot.y) > 150
                   && alphaAt (img, (float) hot.x, (float) hot.y - 20.0f) > 150,
               "#205: hollow: the line only");
        CHECK (cur::outlineFits (circle), "#205: a 40 px brush fits in a pointer");
        juce::Path huge;
        huge.addEllipse (-300.0f, -300.0f, 600.0f, 600.0f);
        CHECK (!cur::outlineFits (huge) && !cur::outlineFits ({}), "#205: a huge one does not");
        const auto a = cur::outline (circle, 0);
        CHECK (a == cur::outline (circle, 0) && !(a == cur::outline (circle, 1)), "#205: outline pointers are cached");
        for (int i = 0; i < 40; ++i)
        {
            juce::Path p;
            p.addEllipse (-(float) i, -(float) i, 2.0f * (float) i + 1.0f, 2.0f * (float) i + 1.0f);
            cur::outline (p, 0);
        }
        CHECK (cur::cachedOutlines() <= 24, "#205: the outline cache stays small");
    }
}

static void testToolCursorsInView205()
{
    namespace cur = sc::cursors;
    const juce::File wav = makeTempFile ("cursors205.wav");
    writeWav (wav, 1, 8000.0, 32000, [] (int, int64_t, double) { return 0.0f; });
    Application app;
    CHECK (app.openFile (wav), "#205: wav opened");
    auto* d = app.doc();
    if (d == nullptr) { wav.deleteFile(); return; }
    const int assertsBefore = scAssertCounter().count.load();

    SpectralView view (app);
    view.setSize (600, 300);
    view.setViewRange (0.0, 4.0);
    view.setVisibleChannels ({ 0 });
    view.setSettings (app.settings);
    const auto rows = view.rowRects();
    if (rows.size() != 1) { CHECK (false, "#205: one channel row"); wav.deleteFile(); return; }
    const auto row = rows[0];
    auto xAt = [&] (double t) { return (int) std::lround (view.timeToX (t)); };
    auto yAt = [&] (double f) { return row.getY() + (int) std::lround (view.freqToY (f, row.getHeight())); };
    const juce::Point<int> p (xAt (1.0), yAt (2000.0));
    auto pointerAt = [&] (juce::Point<int> at, juce::ModifierKeys mods = {})
    {
        view.mouseMove (mkMouse (view, at.x, at.y, mods));
        return view.getMouseCursor();
    };

    app.setSelectionTool (SpectralSelMode::TimeRange);
    CHECK (pointerAt (p) == cur::glyph (cur::Glyph::timeBar, 0), "#205: Time Range: the \"I\" bar");
    app.setSelectionTool (SpectralSelMode::Marquee);
    CHECK (pointerAt (p) == cur::glyph (cur::Glyph::cross, 0), "#205: Rectangle: the cross");
    CHECK (pointerAt (p, juce::ModifierKeys::altModifier) == cur::glyph (cur::Glyph::cross, 0), "#205: Ellipse (Alt): the cross");
    CHECK (pointerAt (p, juce::ModifierKeys::shiftModifier) == cur::glyph (cur::Glyph::cross, 1), "#205: ... with \"+\" under Shift");
    app.setSelectionTool (SpectralSelMode::Lasso);
    CHECK (pointerAt (p) == cur::glyph (cur::Glyph::cross, 0), "#205: Lasso: the cross");
    CHECK (pointerAt (p, juce::ModifierKeys::ctrlModifier) == cur::glyph (cur::Glyph::cross, -1), "#205: ... with \"-\" under Ctrl");

    // Paintbrush and Line: the hollow outline of the brush's size.
    app.settings.brushSizeInPercent = true;
    app.setBrushPct (10.0);
    app.setSelectionTool (SpectralSelMode::Paintbrush);
    {
        const auto o = view.toolOutlineAt (p);
        const double r = app.brushRadiusPct() * 2000.0;   // the ladder's step nearest 10%
        const float tall = (float) std::abs (yAt (2000.0 - r) - yAt (2000.0 + r));
        CHECK (!o.isEmpty() && std::abs (o.getBounds().getHeight() - tall) <= 2.0f
                   && std::abs (o.getBounds().getWidth() - tall) <= 2.0f && o.getBounds().contains (0.0f, 0.0f),
               "#205: Paintbrush: an outline the brush's size around the mouse ("
                   + juce::String (o.getBounds().getWidth()) + " x " + juce::String (o.getBounds().getHeight())
                   + ", want " + juce::String (tall) + ")");
        CHECK (pointerAt (p) == cur::outline (o, 0), "#205: Paintbrush: the outline is the pointer");
        CHECK (pointerAt (p, juce::ModifierKeys::shiftModifier) == cur::outline (o, 1), "#205: ... with \"+\" under Shift");
        const double before = app.brushRadiusPct();
        app.setBrushPct (25.0);
        const auto bigger = view.toolOutlineAt (p);
        const float ratio = (float) (app.brushRadiusPct() / before);
        CHECK (ratio > 1.5f && std::abs (bigger.getBounds().getHeight() / o.getBounds().getHeight() - ratio) < 0.25f
                   && pointerAt (p) == cur::outline (bigger, 0),
               "#205: a larger brush, a larger outline");
        app.setBrushPct (10.0);
    }
    app.setSelectionTool (SpectralSelMode::Line);
    {
        const auto brush = [&]
        {
            app.setSelectionTool (SpectralSelMode::Paintbrush);
            auto o = view.toolOutlineAt (p);
            app.setSelectionTool (SpectralSelMode::Line);
            return o;
        }();
        const auto o = view.toolOutlineAt (p);
        CHECK (!o.isEmpty() && std::abs (o.getBounds().getHeight() - brush.getBounds().getHeight()) <= 2.0f
                   && std::abs (o.getBounds().getWidth() - brush.getBounds().getWidth()) <= 2.0f,
               "#205: Line: the next point's outline, the brush's size");
        CHECK (pointerAt (p) == cur::outline (o, 0), "#205: Line: the outline is the pointer");
    }

    // A brush too large for a pointer: a cross, and the view draws it.
    app.setSelectionTool (SpectralSelMode::Paintbrush);
    app.setBrushPct (95.0);
    {
        const juce::Point<int> low (xAt (1.0), yAt (3000.0));
        const auto o = view.toolOutlineAt (low);
        if (!cur::outlineFits (o))
        {
            CHECK (pointerAt (low) == cur::glyph (cur::Glyph::cross, 0), "#205: a huge brush: the cross");
            juce::Image img (juce::Image::ARGB, view.getWidth(), view.getHeight(), true);
            {
                juce::Graphics g (img);
                view.paint (g);
            }
            const auto edge = o.getBounds().translated ((float) low.x, (float) low.y);
            const int ex = (int) std::lround (edge.getRight() - 0.5f);
            bool drawn = false;
            for (int dx = -2; dx <= 2 && ex + dx < img.getWidth(); ++dx)
                if (img.getPixelAt (ex + dx, low.y).getBrightness() > 0.8f) drawn = true;
            CHECK (drawn || edge.getRight() >= (float) view.getWidth(), "#205: ... and its outline drawn by the view");
        }
        else
            CHECK (pointerAt (low) == cur::outline (o, 0), "#205: a large brush still fits");
    }
    app.setBrushPct (10.0);

    // Move: four arrows, over a drawing too.
    {
        DrawingItem rect;
        rect.kind = DrawingItem::Kind::Rectangle;
        rect.t0 = 2.0; rect.f0 = 1000.0; rect.t1 = 3.0; rect.f1 = 2000.0;
        app.addDrawing (rect);
        app.setMoveTool (true);
        CHECK (pointerAt (p) == cur::glyph (cur::Glyph::move, 0), "#205: Move: the four arrows");
        const juce::Point<int> onEdge (xAt (2.0), yAt (1500.0));
        CHECK (pointerAt (onEdge) == cur::glyph (cur::Glyph::move, 0), "#205: Move over a drawing: the four arrows");
        CHECK (pointerAt (p, juce::ModifierKeys::shiftModifier) == cur::glyph (cur::Glyph::move, 0), "#205: Move has no badge");
        app.setMoveTool (false);
    }

    // The drawing tools: the Text tool's text cursor, a cross for the others.
    app.setSelectionTool (SpectralSelMode::Marquee);
    view.startPendingDraw (DrawingItem::Kind::Text);
    CHECK (pointerAt (p) == juce::MouseCursor::IBeamCursor, "#205: Text: the text cursor");
    view.cancelPendingDraw();
    view.startPendingDraw (DrawingItem::Kind::Arrow);
    CHECK (pointerAt (p) == cur::glyph (cur::Glyph::cross, 0), "#205: Arrow: the cross");
    view.cancelPendingDraw();

    // Outside the plot (the axes): the normal pointer.
    {
        const auto pr = view.plotRect();
        if (pr.getX() > 2)
            CHECK (pointerAt ({ pr.getX() - 2, pr.getCentreY() }) == juce::MouseCursor::NormalCursor,
                   "#205: the normal pointer over the frequency axis");
    }

    CHECK (scAssertCounter().count.load() == assertsBefore, "#205: no assertion");
    wav.deleteFile();
}
