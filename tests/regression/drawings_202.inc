// Issue #202: improvements to the drawings.
//  - With the Move tool, Del deletes the selected drawings (one undo step).
//  - An arrow points where the mouse is released.
//  - A drawing tool stays in use after a drawing, until another tool is
//    chosen; meanwhile the toolbar lights it, not the selection tool.

namespace draw202
{
    /** SC_DRAW202_SNAPSHOT=<folder>: the spectrogram's pictures are written there. */
    static juce::Image render (SpectralView& v, const juce::String& name)
    {
        juce::Image img (juce::Image::ARGB, v.getWidth(), v.getHeight(), true);
        {
            juce::Graphics g (img);
            v.paint (g);
        }
        const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_DRAW202_SNAPSHOT", {});
        if (dir.isNotEmpty())
        {
            juce::File (dir).createDirectory();
            juce::FileOutputStream out (juce::File (dir).getChildFile (name + ".png"));
            if (out.openedOk()) { out.setPosition (0); out.truncate(); juce::PNGImageFormat().writeImageToStream (img, out); }
        }
        return img;
    }

    /** Pixels within r of (cx, cy) brighter than the silent spectrogram. */
    static int inkAround (const juce::Image& img, int cx, int cy, int r)
    {
        int n = 0;
        for (int y = cy - r; y <= cy + r; ++y)
            for (int x = cx - r; x <= cx + r; ++x)
                if (x >= 0 && y >= 0 && x < img.getWidth() && y < img.getHeight()
                    && (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r
                    && img.getPixelAt (x, y).getBrightness() > 0.5f)
                    ++n;
        return n;
    }
}

static void testDrawingTools202()
{
    using namespace draw202;
    // Silence: the spectrogram is dark, so the drawings' ink shows.
    const juce::File wav = makeTempFile ("draw202.wav");
    writeWav (wav, 1, 8000.0, 16000, [] (int, int64_t, double) { return 0.0f; });
    Application app;
    CHECK (app.openFile (wav), "#202: wav opened");
    auto* d = app.doc();
    if (d == nullptr) { wav.deleteFile(); return; }
    const int assertsBefore = scAssertCounter().count.load();

    SpectralView view (app);
    view.setSize (500, 260);
    view.setViewRange (0.0, 2.0);
    view.setVisibleChannels ({ 0 });
    view.setSettings (app.settings);
    view.onDrawingCreated = [&app] (DrawingItem it) { app.addDrawing (it); };
    int texts = 0;
    view.onNewTextPlaced = [&texts] (double, double, int, int) { ++texts; };
    const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
    const auto pr = view.plotRect();
    auto drag = [&] (int x0, int y0, int x1, int y1)
    {
        view.mouseDown (mkMouse (view, x0, y0, lmb));
        view.mouseDrag (mkMouse (view, (x0 + x1) / 2, (y0 + y1) / 2, lmb));
        view.mouseDrag (mkMouse (view, x1, y1, lmb));
        view.mouseUp   (mkMouse (view, x1, y1, lmb));
    };

    // ---- A drawing tool stays in use ---------------------------------------
    app.setSelectionTool (SpectralSelMode::Marquee);
    view.startPendingDraw (DrawingItem::Kind::Rectangle);
    drag (pr.getX() + 20, pr.getY() + 20, pr.getX() + 80, pr.getY() + 60);
    CHECK (d->drawings.size() == 1 && view.isPendingDraw() && !view.isDrawingNew(),
           "#202: after a rectangle, the Rectangle tool is still in use");
    drag (pr.getX() + 120, pr.getY() + 20, pr.getX() + 180, pr.getY() + 60);
    CHECK (d->drawings.size() == 2 && d->drawings[1].kind == DrawingItem::Kind::Rectangle && view.isPendingDraw(),
           "#202: a second drag draws a second rectangle, without choosing the tool again");
    CHECK (d->spectralSel.empty(), "#202: and makes no selection meanwhile");
    view.startPendingDraw (DrawingItem::Kind::Text);
    view.mouseDown (mkMouse (view, pr.getX() + 40, pr.getY() + 100, lmb));
    view.mouseUp   (mkMouse (view, pr.getX() + 40, pr.getY() + 100, lmb));
    view.mouseDown (mkMouse (view, pr.getX() + 90, pr.getY() + 100, lmb));
    view.mouseUp   (mkMouse (view, pr.getX() + 90, pr.getY() + 100, lmb));
    CHECK (texts == 2 && view.isPendingDraw(), "#202: the Text tool places one text per click and stays");

    // Another tool puts it down: a selection tool, or Move.
    app.setSelectionTool (SpectralSelMode::Lasso);
    CHECK (!view.isPendingDraw(), "#202: choosing a selection tool puts the drawing tool down");
    view.startPendingDraw (DrawingItem::Kind::Arrow);
    app.setMoveTool (true);
    CHECK (!view.isPendingDraw() && app.moveTool, "#202: choosing Move puts it down");
    view.startPendingDraw (DrawingItem::Kind::Arrow);
    CHECK (view.isPendingDraw(), "#202: a drawing tool armed over Move");
    app.setSelectionTool (SpectralSelMode::Lasso);
    view.startPendingDraw (DrawingItem::Kind::Arrow);
    view.cancelPendingDraw();
    CHECK (!view.isPendingDraw(), "#202: Esc puts it down");
    // A selection tool chosen while it was armed: the next press selects.
    view.startPendingDraw (DrawingItem::Kind::Rectangle);
    app.setSelectionTool (SpectralSelMode::Marquee);
    const size_t before = d->drawings.size();
    drag (pr.getX() + 20, pr.getY() + 120, pr.getX() + 80, pr.getY() + 160);
    CHECK (d->drawings.size() == before && !d->spectralSel.empty(), "#202: the Marquee selects again, no drawing");
    app.clearSpectralSelection();

    // ---- An arrow points where the mouse is released -----------------------
    d->drawings.clear();
    view.startPendingDraw (DrawingItem::Kind::Arrow);
    const int ax0 = pr.getX() + 60, ay0 = pr.getY() + 160, ax1 = pr.getX() + 260, ay1 = pr.getY() + 60;
    view.mouseDown (mkMouse (view, ax0, ay0, lmb));
    view.mouseDrag (mkMouse (view, ax1, ay1, lmb));
    {
        const auto img = render (view, "arrow-dragging");
        CHECK (inkAround (img, ax1, ay1, 10) > inkAround (img, ax0, ay0, 10) + 5,
               "#202: while dragging, the arrowhead is at the mouse");
    }
    view.mouseUp (mkMouse (view, ax1, ay1, lmb));
    CHECK (d->drawings.size() == 1 && d->drawings[0].kind == DrawingItem::Kind::Arrow
               && d->drawings[0].points.size() == 2,
           "#202: one arrow");
    if (d->drawings.size() == 1 && d->drawings[0].points.size() == 2)
    {
        const auto& p = d->drawings[0].points;
        CHECK (std::abs (p[0].first - view.xToTime (ax1)) < 1e-9 && std::abs (p[0].second - view.freqAtY (ay1)) < 1e-6
                   && std::abs (p[1].first - view.xToTime (ax0)) < 1e-9 && std::abs (p[1].second - view.freqAtY (ay0)) < 1e-6,
               "#202: its tip (first point) is where the mouse was released, its tail where the drag began");
        const auto img = render (view, "arrow");
        const int tip = inkAround (img, ax1, ay1, 10), tail = inkAround (img, ax0, ay0, 10);
        CHECK (tip > tail + 5, "#202: the arrowhead is drawn at the release point: "
                                   + juce::String (tip) + " ink pixels there, " + juce::String (tail) + " at the start");
    }
    // An arrow saved before #202 (tip = its first point = where its drag
    // began) still points the same way.
    {
        DrawingItem old;
        old.kind = DrawingItem::Kind::Arrow;
        old.points = { { view.xToTime (ax0), view.freqAtY (ay0) }, { view.xToTime (ax1), view.freqAtY (ay1) } };
        old.colourARGB = app.settings.drawColourARGB;
        old.widthPx = app.settings.drawWidth;
        d->drawings = { old };
        const auto img = render (view, "arrow-old");
        CHECK (inkAround (img, ax0, ay0, 10) > inkAround (img, ax1, ay1, 10) + 5,
               "#202: an older arrow keeps its head on its first point");
    }
    view.cancelPendingDraw();

    CHECK (scAssertCounter().count.load() == assertsBefore, "#202: no assertion in the view");
    wav.deleteFile();
}

static void testDrawingToolsInWindow202()
{
    const juce::File wav = makeTempFile ("draw202_win.wav");
    writeWav (wav, 1, 8000.0, 16000, [] (int, int64_t f, double rate)
        { return 0.25f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 300.0 * (double) f / rate); });
    Application app;
    CHECK (app.openFile (wav), "#202 window: wav opened");
    std::unique_ptr<MainWindow> win (new MainWindow (app, "draw202"));
    win->setSize (1600, 900);
    win->syncSharedState();
    auto* d = app.doc();
    auto* tb = win->toolbarComp();
    auto* spec = win->spectralViewComp();
    CHECK (d != nullptr && tb != nullptr && spec != nullptr, "#202 window: document, toolbar, spectrogram");
    if (d == nullptr || tb == nullptr || spec == nullptr) { win.reset(); wav.deleteFile(); return; }
    auto key = [&] (int k, juce::ModifierKeys m = {}) { return win->keyPressed (juce::KeyPress (k, m, 0), nullptr); };

    // ---- The toolbar lights the drawing tool in use ---------------------------
    win->runToolbarCommand ("tool.paintbrush");
    CHECK (tb->isOn ("tool.paintbrush") && !tb->isOn ("draw.arrow"), "#202: the Paintbrush is lit");
    win->runToolbarCommand ("draw.arrow");
    CHECK (spec->isPendingDraw() && tb->isOn ("draw.arrow") && !tb->isOn ("tool.paintbrush") && !tb->isOn ("tool.move"),
           "#202: the Arrow tool in use: it is lit, the Paintbrush no longer");
    CHECK (win->currentModeText().contains ("Drawing tool"), "#202: the status bar says a drawing tool is in use");
    key ('p');
    CHECK (!spec->isPendingDraw() && tb->isOn ("tool.paintbrush") && !tb->isOn ("draw.arrow"),
           "#202: P takes the Paintbrush back");
    // V while a drawing tool is in use: Move, even when Move was on under it.
    key ('v');
    CHECK (app.moveTool && tb->isOn ("tool.move"), "#202: V: Move");
    key ('r');
    CHECK (spec->isPendingDraw() && tb->isOn ("draw.rectangle") && !tb->isOn ("tool.move"),
           "#202: R over Move: the Rectangle tool is lit, Move no longer");
    key ('v');
    CHECK (!spec->isPendingDraw() && app.moveTool && tb->isOn ("tool.move"), "#202: V gives Move back (it is not turned off)");
    key ('o');
    win->runToolbarCommand ("tool.move");
    CHECK (!spec->isPendingDraw() && app.moveTool, "#202: the toolbar's Move button too");

    // ---- Del with the Move tool deletes the selected drawings -------------------
    const auto lengthBefore = app.audioEngine().numSamples();
    DrawingItem a, b;
    a.kind = DrawingItem::Kind::Rectangle;
    a.points = { { 0.2, 500.0 }, { 0.5, 1500.0 } };
    b.kind = DrawingItem::Kind::Ellipse;
    b.points = { { 1.0, 500.0 }, { 1.4, 1500.0 } };
    app.addDrawing (a);
    app.addDrawing (b);
    app.setSelection ({ 0.1, 0.6 });   // a time selection too: Del must not cut it
    app.setDrawingSelection ({ 1 });
    CHECK (key (juce::KeyPress::deleteKey), "#202: Del is handled");
    CHECK (d->drawings.size() == 1 && d->drawings[0].kind == DrawingItem::Kind::Rectangle && app.selectedDrawings.empty(),
           "#202: Del with the Move tool deletes the selected drawing");
    CHECK (app.audioEngine().numSamples() == lengthBefore, "#202: and not the audio");
    const juce::String undoLabel = app.undo().canUndo() ? juce::String (app.undo().undoAt (app.undo().undoSize() - 1).description)
                                                        : juce::String();
    CHECK (undoLabel.contains ("Drawing"), "#202: one undo step: " + undoLabel);
    key ('z', juce::ModifierKeys::commandModifier);
    CHECK (d->drawings.size() == 2 && d->drawings[1].kind == DrawingItem::Kind::Ellipse, "#202: undone: the drawing is back");
    key ('y', juce::ModifierKeys::commandModifier);
    CHECK (d->drawings.size() == 1, "#202: redone: gone again");
    key ('z', juce::ModifierKeys::commandModifier);
    // Backspace too, and several at once.
    app.setDrawingSelection ({ 0, 1 });
    key (juce::KeyPress::backspaceKey);
    CHECK (d->drawings.empty() && app.audioEngine().numSamples() == lengthBefore,
           "#202: Backspace deletes every selected drawing");
    key ('z', juce::ModifierKeys::commandModifier);
    CHECK (d->drawings.size() == 2, "#202: both back in one undo");
    // With a selection tool, Del is the audio's Delete as before.
    key ('m');
    app.setDrawingSelection ({ 0 });
    app.setSelection ({ 0.1, 0.6 });
    key (juce::KeyPress::deleteKey);
    CHECK (d->drawings.size() == 2 && app.audioEngine().numSamples() < lengthBefore,
           "#202: with a selection tool, Del deletes the selected audio, not the drawing");

    win.reset();
    wav.deleteFile();
}
