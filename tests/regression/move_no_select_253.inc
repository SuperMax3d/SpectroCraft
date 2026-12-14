// Issue #253: with the Move tool (V) chosen after a selection tool, a drag on
// the tracks still made a selection with that tool (Rectangle, Lasso,
// Paintbrush, or a time range). Move makes no selection now: a click moves the
// playhead and leaves the selection as it is, a drag selects nothing. What
// Move itself does (drawings, session files, notes; the spectral selection's
// drags with #245) is unchanged, and the selection tools work as before.
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, makeTempFile, writeWav, mkMouse).

static void testMoveToolMakesNoSelection253()
{
    const juce::File wav = makeTempFile ("move_253.wav");
    writeWav (wav, 1, 8000.0, 32000, [] (int, int64_t f, double rate)
    {
        return 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * (double) f / rate);
    });
    Application app;
    CHECK (app.openFile (wav), "#253: open the wav");
    auto* d = app.doc ();
    if (d == nullptr) { wav.deleteFile (); return; }
    const int assertsBefore = scAssertCounter ().count.load ();

    SpectralView view (app);
    view.setSize (400, 200);
    view.setViewRange (0.0, 4.0);
    view.setVisibleChannels ({ 0 });
    view.setSettings (app.settings);
    const auto pr = view.plotRect ();
    const int yTop = pr.getY () + 20, yBot = pr.getBottom () - 20, yMid = pr.getCentreY ();
    const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
    const juce::ModifierKeys shiftLmb (juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::shiftModifier);
    const juce::ModifierKeys altLmb (juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier);
    auto xAt = [&] (double t) { return (int) std::lround (view.timeToX (t)); };
    auto drag = [&] (juce::Component& c, double t0, double t1, int y0, int y1, juce::ModifierKeys mods,
                     std::function<int (double)> x)
    {
        c.mouseDown (mkMouse (c, x (t0), y0, mods));
        c.mouseDrag (mkMouse (c, x ((t0 + t1) * 0.5), y1, mods));
        c.mouseDrag (mkMouse (c, x (t1), y1, mods));
        c.mouseUp   (mkMouse (c, x (t1), y1, mods));
    };
    auto clearAll = [&]
    {
        d->spectralSel.clear ();
        app.refreshSpectralSelectionUI ();
        app.setSelection ({ 0.0, 0.0 });
        view.setSelection (app.selection);
    };

    struct Tool { SpectralSelMode mode; const char* name; };
    const Tool tools[] { { SpectralSelMode::Marquee, "Rectangle" }, { SpectralSelMode::Lasso, "Lasso" },
                         { SpectralSelMode::Paintbrush, "Paintbrush" }, { SpectralSelMode::TimeRange, "Time Range" } };
    for (const auto& tool : tools)
    {
        const juce::String name (tool.name);
        // The tool alone still selects.
        app.setSelectionTool (tool.mode);
        clearAll ();
        drag (view, 1.0, 2.0, yTop, yBot, lmb, xAt);
        CHECK (app.selection.getLength () > 0.5, "#253 " + name + ": the tool alone selects");

        // Move chosen after it: a drag selects nothing...
        clearAll ();
        app.setMoveTool (true);
        CHECK (app.moveTool && app.selMode == tool.mode, "#253 " + name + ": Move on, the tool remembered");
        drag (view, 1.0, 2.0, yTop, yBot, lmb, xAt);
        CHECK (d->spectralSel.empty () && app.selection.getLength () < 1e-9,
               "#253 " + name + ": with Move, a drag makes no selection");
        CHECK (std::abs (app.playhead - view.xToTime (xAt (1.0))) < 1e-9,
               "#253 " + name + ": with Move, the press still moves the playhead");
        // ... nor with Shift (add) or Alt (ellipse, polygon, straight stroke).
        drag (view, 1.0, 2.0, yTop, yBot, shiftLmb, xAt);
        view.mouseDown (mkMouse (view, xAt (1.5), yMid, altLmb));
        view.mouseUp   (mkMouse (view, xAt (1.5), yMid, altLmb));
        drag (view, 1.0, 2.0, yTop, yBot, altLmb, xAt);
        CHECK (d->spectralSel.empty () && app.selection.getLength () < 1e-9 && ! view.isPolygonDrafting (),
               "#253 " + name + ": nor with Shift or Alt");
        app.setMoveTool (false);
    }

    // A selection made before: a click or a drag with Move leaves it alone.
    app.setSelectionTool (SpectralSelMode::Marquee);
    clearAll ();
    drag (view, 1.0, 2.0, yTop, yBot, lmb, xAt);
    const auto spectralBefore = d->spectralSel.shapes ();
    const auto rangeBefore = app.selection;
    CHECK (spectralBefore.size () == 1 && rangeBefore.getLength () > 0.5, "#253: a rectangle selected");
    app.setMoveTool (true);
    view.mouseDown (mkMouse (view, xAt (3.0), yMid, lmb));
    view.mouseUp   (mkMouse (view, xAt (3.0), yMid, lmb));
    CHECK (d->spectralSel.shapes ().size () == 1 && app.selection == rangeBefore,
           "#253: a click with Move outside the selection keeps it");
    CHECK (std::abs (app.playhead - view.xToTime (xAt (3.0))) < 1e-9, "#253: the click moves the playhead");
    drag (view, 2.5, 3.5, yTop, yBot, lmb, xAt);
    CHECK (d->spectralSel.shapes ().size () == 1 && app.selection == rangeBefore,
           "#253: a drag with Move beside the selection keeps it");
    app.setMoveTool (false);

    // The waveform: Move makes no time selection there either.
    {
        WaveformView wv (app);
        wv.setSize (400, 200);
        wv.setViewRange (0.0, 4.0);
        wv.setVisibleChannels ({ 0 });
        auto wx = [&] (double t) { return (int) std::lround (wv.timeToX (t)); };
        const int wy = wv.getHeight () / 2;
        app.setSelectionTool (SpectralSelMode::TimeRange);
        clearAll ();
        wv.setSelection (app.selection);
        drag (wv, 1.0, 2.0, wy - 10, wy + 10, lmb, wx);
        CHECK (app.selection.getLength () > 0.5, "#253 waveform: a drag selects a time range");
        const auto before = app.selection;
        app.setMoveTool (true);
        drag (wv, 2.5, 3.5, wy - 10, wy + 10, lmb, wx);
        CHECK (app.selection == before, "#253 waveform: with Move, a drag keeps the selection as it was");
        CHECK (std::abs (app.playhead - wv.xToTime (wx (2.5))) < 1e-9, "#253 waveform: the press moves the playhead");
        app.setMoveTool (false);
    }

    CHECK (scAssertCounter ().count.load () == assertsBefore, "#253: no assertion");
    wav.deleteFile ();
}
