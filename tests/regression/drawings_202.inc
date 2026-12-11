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
    if (auto* ed = view.textEditor()) ed->insertTextAtCaret ("one");
    view.mouseDown (mkMouse (view, pr.getX() + 150, pr.getY() + 100, lmb));
    view.mouseUp   (mkMouse (view, pr.getX() + 150, pr.getY() + 100, lmb));
    if (auto* ed = view.textEditor()) ed->insertTextAtCaret ("two");
    view.endTextEdit (true);
    CHECK (d->drawings.size() == 4 && d->drawings[2].text == "one" && d->drawings[3].text == "two" && view.isPendingDraw(),
           "#202: the Text tool places one text per click and stays");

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

    // ---- #202 review: a text is typed on the spectrogram, no dialog -------------
    {
        const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
        const auto spr = spec->plotRect();
        const size_t before = d->drawings.size();
        key ('t');
        spec->mouseDown (mkMouse (*spec, spr.getX() + 50, spr.getY() + 50, lmb));
        spec->mouseUp   (mkMouse (*spec, spr.getX() + 50, spr.getY() + 50, lmb));
        CHECK (spec->isEditingText() && juce::ModalComponentManager::getInstance()->getNumModalComponents() == 0,
               "#202 text: T and a click open the typing on the spectrogram, no dialog");
        CHECK (win->currentModeText().contains ("Typing text"), "#202 text: the status bar says how it ends: "
                                                                    + win->currentModeText());
        if (auto* ed = spec->textEditor()) ed->insertTextAtCaret ("label");
        if (auto* ed = spec->textEditor(); ed != nullptr && ed->onReturnKey) ed->onReturnKey();
        CHECK (!spec->isEditingText() && d->drawings.size() == before + 1 && d->drawings.back().text == "label"
                   && spec->isPendingDraw(),
               "#202 text: Enter places it; the Text tool stays");
        key (juce::KeyPress::escapeKey);
    }

    win.reset();
    wav.deleteFile();
}

// The #202 review: a text is typed on the spectrogram itself, drawn as it
// will stay (no dialog); the Text tool's click on a text, or Move's
// double-click on it, edits that text where it is.
static void testDrawingTextInPlace202()
{
    using namespace draw202;
    const juce::File wav = makeTempFile ("draw202_text.wav");
    writeWav (wav, 1, 8000.0, 16000, [] (int, int64_t, double) { return 0.0f; });
    const juce::File wav2 = makeTempFile ("draw202_text2.wav");
    writeWav (wav2, 1, 8000.0, 16000, [] (int, int64_t, double) { return 0.0f; });
    Application app;
    CHECK (app.openFile (wav), "#202 text: wav opened");
    auto* d = app.doc();
    if (d == nullptr) { wav.deleteFile(); wav2.deleteFile(); return; }
    const int assertsBefore = scAssertCounter().count.load();

    SpectralView view (app);
    view.setSize (500, 260);
    view.setViewRange (0.0, 2.0);
    view.setVisibleChannels ({ 0 });
    view.setSettings (app.settings);
    const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
    const auto pr = view.plotRect();
    auto click = [&] (int x, int y)
    {
        view.mouseDown (mkMouse (view, x, y, lmb));
        view.mouseUp   (mkMouse (view, x, y, lmb));
    };
    auto doubleClick = [&] (int x, int y)
    {
        click (x, y);
        view.mouseDown (mkMouse (view, x, y, lmb, 2));
        view.mouseUp   (mkMouse (view, x, y, lmb, 2));
        view.mouseDoubleClick (mkMouse (view, x, y, lmb, 2));
    };
    auto lastUndo = [&]
    {
        return app.undo().canUndo() ? juce::String (app.undo().undoAt (app.undo().undoSize() - 1).description)
                                    : juce::String();
    };

    // ---- A click with the Text tool: the text is typed right there -------------
    const int ax = pr.getX() + 60, ay = pr.getY() + 120;
    view.startPendingDraw (DrawingItem::Kind::Text);
    click (ax, ay);
    auto* ed = view.textEditor();
    CHECK (view.isEditingText() && view.textEditItem() == -1 && ed != nullptr && ed->isVisible()
               && ed->getParentComponent() == &view,
           "#202 text: a click with the Text tool opens the typing on the spectrogram");
    CHECK (juce::ModalComponentManager::getInstance()->getNumModalComponents() == 0, "#202 text: no dialog");
    if (ed == nullptr) { wav.deleteFile(); wav2.deleteFile(); return; }
    CHECK (ed->getBounds().contains (ax + 1, ay + 3), "#202 text: the editor sits at the click: "
                                                        + ed->getBounds().toString());
    {
        const auto img = render (view, "text-empty");
        CHECK (inkAround (img, ax + 15, ay + 3, 6) < 3, "#202 text: nothing written yet");
    }
    ed->insertTextAtCaret ("Hello");
    const float ts = app.settings.drawTextSize;
    const juce::Font font { juce::FontOptions (ts) };
    const float helloW = juce::GlyphArrangement::getStringWidth (font, "Hello");
    {
        const auto img = render (view, "text-typing");
        CHECK (inkAround (img, ax + (int) (helloW / 2), ay + 3, 6) > 5,
               "#202 text: what is typed is drawn on the spectrogram as it goes");
        CHECK (ed->getRight() > ax + (int) helloW + 10, "#202 text: the editor grows with the text");
        // The caret, drawn by the transparent editor, sits at the end of the
        // text the view draws.
        const auto caret = ed->getCaretRectangleForCharIndex (ed->getCaretPosition()) + ed->getPosition();
        CHECK (ed->getCaretPosition() == 5 && std::abs ((float) caret.getX() - ((float) ax + helloW)) <= 3.0f
                   && std::abs ((float) caret.getCentreY() - ((float) ay + 0.25f * ts)) <= 2.0f,
               "#202 text: the caret is at the end of the drawn text: " + caret.toString()
                   + ", text ends at x " + juce::String ((float) ax + helloW, 1)
                   + ", its line's centre at y " + juce::String ((float) ay + 0.25f * ts, 1));
    }
    // Enter keeps it: one Text drawing at the click; the tool stays.
    ed->onReturnKey();
    CHECK (!view.isEditingText() && !ed->isVisible() && d->drawings.size() == 1 && view.isPendingDraw(),
           "#202 text: Enter places it; the Text tool stays");
    if (d->drawings.size() != 1) { wav.deleteFile(); wav2.deleteFile(); return; }
    CHECK (d->drawings[0].kind == DrawingItem::Kind::Text && d->drawings[0].text == "Hello"
               && std::abs (d->drawings[0].t0 - view.xToTime (ax)) < 1e-9
               && std::abs (d->drawings[0].f0 - view.freqAtY (ay)) < 1e-6
               && d->drawings[0].t1 > d->drawings[0].t0 && d->drawings[0].f1 > d->drawings[0].f0,
           "#202 text: the text, anchored at the click, its box to its right and above");
    {
        const auto img = render (view, "text-placed");
        CHECK (inkAround (img, ax + (int) (helloW / 2), ay + 3, 6) > 5, "#202 text: and drawn there");
    }

    // Esc drops a new text; an empty one is not placed.
    const int bx = pr.getX() + 300, by = pr.getY() + 40;
    click (bx, by);
    ed->insertTextAtCaret ("dropped");
    ed->onEscapeKey();
    CHECK (!view.isEditingText() && d->drawings.size() == 1, "#202 text: Esc drops a new text");
    click (bx, by);
    ed->onReturnKey();
    CHECK (d->drawings.size() == 1, "#202 text: an empty text is not placed");
    // A click elsewhere keeps the text being typed, and the Text tool starts
    // the next one there.
    click (bx, by);
    ed->insertTextAtCaret ("Second");
    click (bx, pr.getY() + 200);
    CHECK (d->drawings.size() == 2 && d->drawings[1].text == "Second" && view.isEditingText()
               && view.textEditItem() == -1,
           "#202 text: a click elsewhere keeps the text; the next one is typed there");
    view.endTextEdit (true);
    CHECK (d->drawings.size() == 2, "#202 text: (that one left empty)");

    // ---- The Text tool's click on a text edits it --------------------------------
    const int undoBefore = app.undo().undoSize();
    const float heW = juce::GlyphArrangement::getStringWidth (font, "He");
    click (ax + (int) heW, ay + 3);   // between "He" and "llo"
    CHECK (view.isEditingText() && view.textEditItem() == 0 && d->drawings.size() == 2,
           "#202 text: a click on a text with the Text tool edits it, no new text");
    CHECK (ed->getText() == "Hello" && ed->getCaretPosition() == 2,
           "#202 text: its text, the caret where it was clicked: " + juce::String (ed->getCaretPosition()));
    {
        // While edited, it is drawn once, from the editor: emptied, nothing shows.
        ed->setText ({}, false);
        const auto img = render (view, "text-editing-emptied");
        CHECK (inkAround (img, ax + (int) (helloW / 2), ay + 3, 6) < 3,
               "#202 text: the drawing being edited is not drawn under the typing");
        ed->setText ("Hello", false);
        ed->setCaretPosition (2);
    }
    ed->insertTextAtCaret ("XX");
    ed->onReturnKey();
    CHECK (!view.isEditingText() && d->drawings.size() == 2 && d->drawings[0].text == "HeXXllo"
               && app.undo().undoSize() == undoBefore + 1 && lastUndo() == "Edit Text",
           "#202 text: Enter keeps the change, one undo step: " + lastUndo());
    CHECK (std::abs (d->drawings[0].t0 - view.xToTime (ax)) < 1e-9, "#202 text: the text stays where it was");
    app.undoStep();
    CHECK (d->drawings.size() == 2 && d->drawings[0].text == "Hello", "#202 text: undone");
    app.redoStep();
    CHECK (d->drawings[0].text == "HeXXllo", "#202 text: redone");
    // Esc on an existing text leaves it as it was.
    const int undoAfter = app.undo().undoSize();
    click (ax + 4, ay + 3);
    CHECK (view.textEditItem() == 0, "#202 text: editing it again");
    ed->insertTextAtCaret ("zzz");
    ed->onEscapeKey();
    CHECK (d->drawings[0].text == "HeXXllo" && app.undo().undoSize() == undoAfter,
           "#202 text: Esc leaves the text unchanged, no undo step");

    // ---- With Move, a double-click on a text edits it ----------------------------
    app.setMoveTool (true);
    CHECK (!view.isPendingDraw(), "#202 text: Move puts the Text tool down");
    app.setSelection ({ 0.0, 0.0 });
    doubleClick (bx + 5, by + 3);
    CHECK (view.isEditingText() && view.textEditItem() == 1 && ed->getText() == "Second",
           "#202 text: Move's double-click on a text edits it");
    CHECK (app.selection.getLength() == 0.0, "#202 text: and does not select the whole file");
    ed->selectAll();
    ed->insertTextAtCaret ("Renamed");
    click (pr.getX() + 200, pr.getY() + 200);   // a click elsewhere keeps it
    CHECK (!view.isEditingText() && d->drawings[1].text == "Renamed" && lastUndo() == "Edit Text",
           "#202 text: a click elsewhere keeps the change");
    // Emptied and kept: the text is deleted, one undo step.
    doubleClick (bx + 5, by + 3);
    ed->setText ({}, false);
    ed->onReturnKey();
    CHECK (d->drawings.size() == 1 && lastUndo().contains ("Delete"), "#202 text: an emptied text is deleted: " + lastUndo());
    app.undoStep();
    CHECK (d->drawings.size() == 2 && d->drawings[1].text == "Renamed", "#202 text: undone, it is back");
    // A double-click on another drawing opens no typing.
    {
        DrawingItem r;
        r.kind = DrawingItem::Kind::Rectangle;
        r.points = { { view.xToTime (pr.getX() + 100), view.freqAtY (pr.getY() + 180) },
                     { view.xToTime (pr.getX() + 160), view.freqAtY (pr.getY() + 220) } };
        app.addDrawing (r);
        doubleClick (pr.getX() + 100, pr.getY() + 200);
        CHECK (!view.isEditingText(), "#202 text: a double-click on a rectangle types nothing");
    }

    // ---- Another document shown meanwhile: what was typed is dropped -------------
    doubleClick (ax + 4, ay + 3);
    ed->insertTextAtCaret ("lost");
    CHECK (app.openFile (wav2) && app.doc() != d, "#202 text: a second file opened and shown");
    view.endTextEdit (true);
    CHECK (app.doc() != nullptr && app.doc()->drawings.empty(), "#202 text: nothing written into the other file");
    app.activate (0);
    CHECK (app.doc() == d && d->drawings[0].text == "HeXXllo", "#202 text: nor into the first one");

    CHECK (scAssertCounter().count.load() == assertsBefore, "#202 text: no assertion");
    wav.deleteFile();
    wav2.deleteFile();
}

// Max's answer on #204: Shift+Enter starts a new line in the text typed on
// the spectrogram (Enter alone keeps the text). The lines are drawn under
// the first one, which stays where a single line goes; the text's box, the
// editor and the caret follow them.
static void testDrawingTextLines202()
{
    using namespace draw202;
    const juce::File wav = makeTempFile ("draw202_lines.wav");
    writeWav (wav, 1, 8000.0, 16000, [] (int, int64_t, double) { return 0.0f; });
    Application app;
    CHECK (app.openFile (wav), "#202 lines: wav opened");
    auto* d = app.doc();
    if (d == nullptr) { wav.deleteFile(); return; }
    const int assertsBefore = scAssertCounter().count.load();

    // ---- The key ----------------------------------------------------------------
    const juce::KeyPress enter (juce::KeyPress::returnKey);
    const juce::KeyPress shiftEnter (juce::KeyPress::returnKey, juce::ModifierKeys::shiftModifier, 0);
    CHECK (sc::ui::isLineBreakKey (shiftEnter) && !sc::ui::isLineBreakKey (enter)
               && !sc::ui::isLineBreakKey (juce::KeyPress (juce::KeyPress::returnKey,
                                                           juce::ModifierKeys::shiftModifier
                                                               | juce::ModifierKeys::commandModifier, 0))
               && !sc::ui::isLineBreakKey (juce::KeyPress (juce::KeyPress::returnKey,
                                                           juce::ModifierKeys::shiftModifier
                                                               | juce::ModifierKeys::altModifier, 0)),
           "#202 lines: Shift+Enter alone is the line break (not Enter, not Ctrl+Shift+Enter, not Alt)");
    {
        // The Drawing panel's Edit... field: Shift+Enter starts a line, Enter
        // goes on to the dialog's OK button.
        sc::ui::LineBreakEditor field;
        field.setEscapeAndReturnKeysConsumed (false);
        field.setText ("one", false);
        field.moveCaretToEnd();
        const bool lineBreakTaken = field.keyPressed (shiftEnter);
        field.insertTextAtCaret ("two");
        CHECK (lineBreakTaken && field.getText() == "one\ntwo" && !field.keyPressed (enter)
                   && field.getText() == "one\ntwo",
               "#202 lines: the dialog's field takes Shift+Enter, passes Enter on: " + field.getText().quoted());
    }

    // ---- Typing on the spectrogram -------------------------------------------------
    SpectralView view (app);
    view.setSize (500, 260);
    view.setViewRange (0.0, 2.0);
    view.setVisibleChannels ({ 0 });
    view.setSettings (app.settings);
    const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
    const auto pr = view.plotRect();
    auto click = [&] (int x, int y)
    {
        view.mouseDown (mkMouse (view, x, y, lmb));
        view.mouseUp   (mkMouse (view, x, y, lmb));
    };
    auto doubleClick = [&] (int x, int y)
    {
        click (x, y);
        view.mouseDown (mkMouse (view, x, y, lmb, 2));
        view.mouseUp   (mkMouse (view, x, y, lmb, 2));
        view.mouseDoubleClick (mkMouse (view, x, y, lmb, 2));
    };
    auto lastUndo = [&]
    {
        return app.undo().canUndo() ? juce::String (app.undo().undoAt (app.undo().undoSize() - 1).description)
                                    : juce::String();
    };
    const float ts = app.settings.drawTextSize;
    const juce::Font font { juce::FontOptions (ts) };
    const float step = SpectralView::textLineStep (ts);
    const float topW = juce::GlyphArrangement::getStringWidth (font, "Top");
    const float bottomW = juce::GlyphArrangement::getStringWidth (font, "Bottom line");

    const int ax = pr.getX() + 60, ay = pr.getY() + 50;
    view.startPendingDraw (DrawingItem::Kind::Text);
    click (ax, ay);
    auto* ed = view.textEditor();
    CHECK (view.isEditingText() && ed != nullptr && ed->isMultiLine(), "#202 lines: the typing starts, multi-line");
    if (ed == nullptr) { wav.deleteFile(); return; }
    ed->insertTextAtCaret ("Top");
    const int heightOneLine = ed->getHeight();
    CHECK (ed->keyPressed (shiftEnter) && view.isEditingText() && ed->getText() == "Top\n",
           "#202 lines: Shift+Enter starts a new line, the typing goes on: " + ed->getText().quoted());
    ed->insertTextAtCaret ("Bottom line");
    CHECK (ed->getHeight() > heightOneLine && (float) ed->getBottom() > (float) ay + 0.25f * ts + 1.5f * step,
           "#202 lines: the editor grows to hold the new line: " + ed->getBounds().toString());
    {
        // The caret, drawn by the transparent editor, sits at the end of the
        // second line the view draws, a line step under the first.
        const auto caret = ed->getCaretRectangleForCharIndex (ed->getCaretPosition()) + ed->getPosition();
        const float lineCentre = (float) ay + 0.25f * ts + step;
        CHECK (std::abs ((float) caret.getX() - ((float) ax + bottomW)) <= 3.0f
                   && std::abs ((float) caret.getCentreY() - lineCentre) <= 2.0f,
               "#202 lines: the caret is at the end of the drawn second line: " + caret.toString()
                   + ", the line ends at x " + juce::String ((float) ax + bottomW, 1) + ", its centre at y "
                   + juce::String (lineCentre, 1));
        const auto img = render (view, "text-lines-typing");
        CHECK (inkAround (img, ax + (int) (topW / 2), ay + 3, 6) > 5
                   && inkAround (img, ax + (int) (bottomW / 2), ay + 3 + (int) step, 6) > 5,
               "#202 lines: both lines are drawn as they are typed");
    }
    // Enter alone keeps the text (it adds no line).
    CHECK (ed->keyPressed (enter) && ed->getText() == "Top\nBottom line", "#202 lines: Enter adds no line");
    CHECK (scPumpUntil ([&] { return !view.isEditingText(); }), "#202 lines: Enter keeps the text");
    CHECK (d->drawings.size() == 1 && d->drawings[0].text == "Top\nBottom line"
               && std::abs (d->drawings[0].t0 - view.xToTime (ax)) < 1e-9
               && std::abs (d->drawings[0].f0 - view.freqAtY (ay)) < 1e-6,
           "#202 lines: one text, its two lines, anchored at the click");
    if (d->drawings.size() != 1) { wav.deleteFile(); return; }
    CHECK (d->drawings[0].t1 >= view.xToTime ((double) ax + bottomW) - 1e-9,
           "#202 lines: its box is as wide as its longest line");
    {
        const auto img = render (view, "text-lines-placed");
        CHECK (inkAround (img, ax + (int) (topW / 2), ay + 3, 6) > 5
                   && inkAround (img, ax + (int) (bottomW / 2), ay + 3 + (int) step, 6) > 5,
               "#202 lines: and drawn there, the second line under the first");
        CHECK (inkAround (img, ax + (int) (bottomW / 2), ay + 3 + (int) (2.0f * step), 4) < 3,
               "#202 lines: nothing under the last line");
    }
    const auto box = SpectralView::textScreenBox ((float) ax, (float) ay, d->drawings[0].text, ts);
    CHECK (box.getWidth() >= bottomW - 0.5f && box.getBottom() > (float) ay + 0.25f * ts + 1.4f * step,
           "#202 lines: the text's box holds both lines: " + box.toString());

    // ---- Move's double-click on the second line edits the text there -------------
    app.setMoveTool (true);
    app.setSelection ({ 0.0, 0.0 });
    const float bottW = juce::GlyphArrangement::getStringWidth (font, "Bott");
    doubleClick (ax + (int) bottW, ay + 3 + (int) step);
    CHECK (view.isEditingText() && view.textEditItem() == 0 && ed->getText() == "Top\nBottom line",
           "#202 lines: a double-click on the second line edits the text");
    CHECK (ed->getCaretPosition() == 8, "#202 lines: the caret where it was clicked, in the second line: "
                                            + juce::String (ed->getCaretPosition()));
    ed->moveCaretToEnd();
    ed->keyPressed (shiftEnter);
    ed->insertTextAtCaret ("third");
    ed->onReturnKey();
    CHECK (!view.isEditingText() && d->drawings[0].text == "Top\nBottom line\nthird" && lastUndo() == "Edit Text",
           "#202 lines: a third line, kept as one undo step: " + d->drawings[0].text.quoted());
    {
        const auto img = render (view, "text-lines-three");
        CHECK (inkAround (img, ax + 8, ay + 3 + (int) (2.0f * step), 6) > 5, "#202 lines: the third line is drawn");
    }
    // The third line is a part of the text too: a double-click on it edits it.
    doubleClick (ax + 8, ay + 3 + (int) (2.0f * step));
    CHECK (view.isEditingText() && view.textEditItem() == 0, "#202 lines: a double-click on the third line edits it");
    ed->onEscapeKey();
    app.undoStep();
    CHECK (d->drawings[0].text == "Top\nBottom line", "#202 lines: undone, two lines again");

    // ---- Line breaks at either end are dropped; Windows line breaks become one ----
    app.setSelectionTool (SpectralSelMode::Marquee);
    view.startPendingDraw (DrawingItem::Kind::Text);
    click (pr.getX() + 300, pr.getY() + 200);
    ed->setText ("\n\nmiddle\r\nend\n\n", false);
    ed->onReturnKey();
    CHECK (d->drawings.size() == 2 && d->drawings[1].text == "middle\nend",
           "#202 lines: line breaks at the ends dropped: " + (d->drawings.size() == 2 ? d->drawings[1].text.quoted()
                                                                                       : juce::String ("none")));
    view.cancelPendingDraw();

    // ---- Saved with the file: the lines come back --------------------------------
    {
        sc::MetaBundle b;
        b.drawings = d->drawings;
        sc::MetaBundle back;
        CHECK (sc::parseBundle (juce::String (sc::serialiseBundle (b, false)), back)
                   && back.drawings.size() == 2 && back.drawings[0].text == "Top\nBottom line",
               "#202 lines: the file's metadata keeps the lines");
    }

    CHECK (scAssertCounter().count.load() == assertsBefore, "#202 lines: no assertion");
    wav.deleteFile();
}
