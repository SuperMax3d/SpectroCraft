// Issue #231 (Max): Shift+Home and Shift+End select from the playhead to the
// file's start / end (MainWindow::keyPressed, beside Home / End and the
// Shift+arrows' selection). Included by tests/UnitTests.cpp.

static void testShiftHomeEnd231()
{
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("shortcuts231.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("shortcuts231.wav");
    writeWav (wav, 1, 8000.0, 8000 * 4, [] (int, int64_t n, double) { return (float) (0.1 * std::sin ((double) n * 0.05)); });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#231: open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "shortcuts231"));
        win->setSize (1200, 800);
        const double dur = app.audioEngine().duration();
        const auto shift = juce::ModifierKeys (juce::ModifierKeys::shiftModifier);

        // Shift+Home: from the playhead back to the start.
        app.setSelection ({});
        app.setPlayhead (1.5);
        CHECK (win->keyPressed (juce::KeyPress (juce::KeyPress::homeKey, shift, 0), nullptr), "#231: Shift+Home is handled");
        CHECK (std::abs (app.selection.getStart()) < 1e-9 && std::abs (app.selection.getEnd() - 1.5) < 1e-9
                   && std::abs (app.playhead) < 1e-9,
               "#231: Shift+Home selects from the playhead to the start: " + juce::String (app.selection.getStart(), 3) + " - "
                   + juce::String (app.selection.getEnd(), 3) + " s");
        // Then Shift+End (Shift still held): from the same place to the end.
        CHECK (win->keyPressed (juce::KeyPress (juce::KeyPress::endKey, shift, 0), nullptr), "#231: Shift+End is handled");
        CHECK (std::abs (app.selection.getStart() - 1.5) < 1e-9 && std::abs (app.selection.getEnd() - dur) < 1e-9
                   && std::abs (app.playhead - dur) < 1e-9,
               "#231: then Shift+End selects from there to the end: " + juce::String (app.selection.getStart(), 3) + " - "
                   + juce::String (app.selection.getEnd(), 3) + " s");

        // A new Shift+End from another playhead (Shift released in between).
        win->resetShiftAnchorForTests();
        app.setSelection ({});
        app.setPlayhead (2.25);
        win->keyPressed (juce::KeyPress (juce::KeyPress::endKey, shift, 0), nullptr);
        CHECK (std::abs (app.selection.getStart() - 2.25) < 1e-9 && std::abs (app.selection.getEnd() - dur) < 1e-9,
               "#231: Shift+End selects from the playhead to the end");
        // Plain Home / End still only move the playhead.
        win->resetShiftAnchorForTests();
        win->keyPressed (juce::KeyPress (juce::KeyPress::homeKey), nullptr);
        CHECK (std::abs (app.playhead) < 1e-9 && std::abs (app.selection.getStart() - 2.25) < 1e-9,
               "#231: Home still moves the playhead only");
        // Custom shortcuts cannot take them.
        CHECK (win->shortcutUsedBy ("shift+home").isNotEmpty() && win->shortcutUsedBy ("shift+end").isNotEmpty(),
               "#231: Shift+Home / Shift+End are the main window's keys");
        win.reset();
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#231: no JUCE assertion");
    wav.deleteFile();
    store.deleteFile();
}
