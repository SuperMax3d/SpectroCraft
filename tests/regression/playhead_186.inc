// Issue #186: a single click with the Rectangle or Lasso selection tool moves the
// playhead to the clicked time, as the Time Range tool does, instead of leaving it
// where it was. A plain click also clears the selection; SHIFT / CTRL clicks keep it.
// A press that moves by a few pixels or less is still a click; a real drag commits
// its shape and puts the playhead at the selection's start, as before.
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, makeTempFile, writeWav, mkMouse).

static void testToolClickMovesPlayhead186()
{
    const juce::File wav = makeTempFile ("tool_click_186.wav");
    writeWav (wav, 1, 8000.0, 32000, [] (int, int64_t f, double rate)
    {
        return 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * (double) f / rate);
    });

    Application app;
    CHECK (app.openFile (wav), "#186: open the wav");
    auto* d = app.doc ();
    if (d == nullptr) { wav.deleteFile (); return; }

    SpectralView view (app);
    view.setSize (400, 200);
    view.setViewRange (0.0, 4.0);
    view.setVisibleChannels ({ 0 });
    view.setSettings (app.settings);

    // The other view hears about the new playhead too.
    double pushedPlayhead = -1.0;
    app.onPlayheadChanged = [&] (double t) { pushedPlayhead = t; };

    const auto pr = view.plotRect ();
    const int yTop = pr.getY () + 20, yBot = pr.getBottom () - 20, yMid = pr.getCentreY ();
    const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
    const juce::ModifierKeys shiftLmb (juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::shiftModifier);
    const juce::ModifierKeys ctrlLmb (juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::ctrlModifier);
    auto xAt = [&] (double t) { return (int) std::lround (view.timeToX (t)); };

    auto dragBox = [&] (double t0, double t1)
    {
        view.mouseDown (mkMouse (view, xAt (t0), yTop, lmb));
        view.mouseDrag (mkMouse (view, xAt (t1), yBot, lmb));
        view.mouseUp   (mkMouse (view, xAt (t1), yBot, lmb));
    };
    auto dragLasso = [&] (double t0, double t1)
    {
        view.mouseDown (mkMouse (view, xAt (t0), yTop, lmb));
        view.mouseDrag (mkMouse (view, xAt (t1), yTop, lmb));
        view.mouseDrag (mkMouse (view, xAt (t1), yBot, lmb));
        view.mouseDrag (mkMouse (view, xAt (t0), yBot, lmb));
        view.mouseUp   (mkMouse (view, xAt (t0), yBot, lmb));
    };
    auto click = [&] (int x, int y, juce::ModifierKeys mods, int jitter = 0)
    {
        view.mouseDown (mkMouse (view, x, y, mods));
        if (jitter != 0)
            view.mouseDrag (mkMouse (view, x + jitter, y - jitter, mods));
        view.mouseUp   (mkMouse (view, x + jitter, y - jitter, mods));
    };

    for (const auto mode : { SpectralSelMode::Marquee, SpectralSelMode::Lasso })
    {
        const juce::String name = mode == SpectralSelMode::Marquee ? "Rectangle" : "Lasso";
        app.setSelectionTool (mode);

        // A real drag still selects, and the playhead goes to the selection's start.
        if (mode == SpectralSelMode::Marquee) dragBox (1.0, 2.0); else dragLasso (1.0, 2.0);
        CHECK (! d->spectralSel.empty () && app.selection.getLength () > 0.5,
               "#186 " + name + ": a drag still commits a selection");
        CHECK (std::abs (app.playhead - app.selection.getStart ()) < 1e-9,
               "#186 " + name + ": after a drag the playhead is at the selection's start");

        // SHIFT / CTRL click: the selection stays, the playhead moves.
        click (xAt (3.0), yMid, shiftLmb);
        CHECK (! d->spectralSel.empty () && app.selection.getLength () > 0.5,
               "#186 " + name + ": a SHIFT click keeps the selection");
        CHECK (std::abs (app.playhead - view.xToTime (xAt (3.0))) < 1e-9,
               "#186 " + name + ": a SHIFT click moves the playhead");
        click (xAt (0.5), yMid, ctrlLmb);
        CHECK (! d->spectralSel.empty () && app.selection.getLength () > 0.5,
               "#186 " + name + ": a CTRL click keeps the selection");
        CHECK (std::abs (app.playhead - view.xToTime (xAt (0.5))) < 1e-9,
               "#186 " + name + ": a CTRL click moves the playhead");

        // A plain click: no selection any more, the playhead at the clicked time,
        // told to the other views.
        pushedPlayhead = -1.0;
        click (xAt (3.25), yMid, lmb);
        CHECK (d->spectralSel.empty () && app.selection.isEmpty (),
               "#186 " + name + ": a plain click clears the selection");
        CHECK (std::abs (app.playhead - view.xToTime (xAt (3.25))) < 1e-9,
               "#186 " + name + ": a plain click moves the playhead to the clicked time");
        CHECK (std::abs (pushedPlayhead - app.playhead) < 1e-9,
               "#186 " + name + ": the new playhead is pushed to the other views");
        CHECK (std::abs (view.getPlayhead () - app.playhead) < 1e-9,
               "#186 " + name + ": the view draws the new playhead");

        // A click whose pointer shakes by a few pixels is still a click, not a tiny shape.
        if (mode == SpectralSelMode::Marquee) dragBox (1.0, 2.0); else dragLasso (1.0, 2.0);
        click (xAt (2.75), yMid, lmb, 2);
        CHECK (d->spectralSel.empty () && app.selection.isEmpty (),
               "#186 " + name + ": a click that moves 2 px selects nothing");
        CHECK (std::abs (app.playhead - view.xToTime (xAt (2.75))) < 1e-9,
               "#186 " + name + ": ... and moves the playhead to where the button went down");
    }

    // The Time Range tool behaves as before: the reference the issue asks for.
    app.setSelectionTool (SpectralSelMode::TimeRange);
    click (xAt (1.5), yMid, lmb);
    CHECK (std::abs (app.playhead - view.xToTime (xAt (1.5))) < 1e-9 && app.selection.isEmpty (),
           "#186 Time Range: a click moves the playhead, no selection");

    app.onPlayheadChanged = nullptr;
    wav.deleteFile ();
}
