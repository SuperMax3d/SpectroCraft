// Issue #265 (Max): View > Hide Selection (Ctrl+Shift+H). The time and
// spectral selections stay (edits and Play still use them) but no track draws
// them until another selection is made. Included by tests/UnitTests.cpp.

namespace hide265
{
    template <typename View>
    static juce::Image render (View& v)
    {
        juce::Image img (juce::Image::ARGB, v.getWidth(), v.getHeight(), true);
        juce::Graphics g (img);
        v.paint (g);
        return img;
    }

    static int differingPixels (const juce::Image& a, const juce::Image& b, juce::Rectangle<int> area)
    {
        int n = 0;
        for (int y = area.getY(); y < area.getBottom(); ++y)
            for (int x = area.getX(); x < area.getRight(); ++x)
                if (a.getPixelAt (x, y) != b.getPixelAt (x, y)) ++n;
        return n;
    }
}

static void testHideSelectionViews265()
{
    using namespace hide265;
    const int assertsBefore = scAssertCounter().count.load();
    // Silence: both tracks are one colour, so anything drawn over them shows.
    const juce::File wav = makeTempFile ("hide265.wav");
    writeWav (wav, 1, 8000.0, 8000 * 4, [] (int, int64_t, double) { return 0.0f; });
    Application app;
    CHECK (app.openFile (wav), "#265: wav opened");
    auto* d = app.doc();
    if (d == nullptr) { wav.deleteFile(); return; }

    CHECK (! app.hasAnySelection() && ! app.isSelectionHidden(), "#265: no selection at the start");
    app.setSelectionHidden (true);
    CHECK (! app.isSelectionHidden(), "#265: nothing to hide without a selection");

    WaveformView wave (app);
    wave.setSize (600, 200);
    wave.setVisibleChannels ({ 0 });
    wave.setViewRange (0.0, 4.0);
    SpectralView spec (app);
    spec.setSize (600, 300);
    spec.setVisibleChannels ({ 0 });
    spec.setSettings (app.settings);
    spec.setViewRange (0.0, 4.0);
    auto sync = [&] { wave.setSelection (app.selection); spec.setSelection (app.selection); };

    sync();
    const auto waveNone = render (wave), specNone = render (spec);

    // A time selection: drawn, then hidden, still the selection.
    app.setSelection ({ 1.0, 2.0 });
    sync();
    CHECK (differingPixels (waveNone, render (wave), wave.plotRect()) > 500, "#265: the time selection shows in the waveform");
    CHECK (differingPixels (specNone, render (spec), spec.plotRect()) > 500, "#265: and in the spectrogram");
    app.setSelectionHidden (true);
    CHECK (app.isSelectionHidden() && app.selection == juce::Range<double> (1.0, 2.0) && app.hasAnySelection(),
           "#265: hidden, still the selection");
    CHECK (differingPixels (waveNone, render (wave), wave.plotRect()) == 0, "#265: the waveform does not draw it (nor its volume handle)");
    CHECK (differingPixels (specNone, render (spec), spec.plotRect()) == 0, "#265: the spectrogram does not draw it");

    // Another selection shows again, and stays shown when the first one comes back.
    app.setSelection ({ 1.5, 3.0 });
    sync();
    CHECK (! app.isSelectionHidden() && differingPixels (waveNone, render (wave), wave.plotRect()) > 500,
           "#265: a new selection is visible");
    app.setSelection ({ 1.0, 2.0 });
    CHECK (! app.isSelectionHidden(), "#265: the hidden one made again is visible too");

    // A spectral selection: its shapes and its time band are hidden; a
    // change of the shapes (another tool drag) shows them again.
    d->spectralSel.addRect (1.0, 2.0, 500.0, 1500.0, false);
    app.refreshSpectralSelectionUI();
    sync();
    const auto specShown = render (spec);
    CHECK (differingPixels (specNone, specShown, spec.plotRect()) > 500, "#265: the spectral selection shows");
    app.setSelectionHidden (true);
    CHECK (app.isSelectionHidden() && ! d->spectralSel.empty(), "#265: the spectral selection hidden, still there");
    CHECK (differingPixels (specNone, render (spec), spec.plotRect()) == 0, "#265: its shapes and time band are not drawn");
    // Line tool: the hidden line's bars and handles are not drawn either.
    app.setSelectionTool (SpectralSelMode::Line);
    d->spectralSel.addLine ({ SpectralShape::lineBarFor (1.0, 600.0, 0.3), SpectralShape::lineBarFor (2.5, 900.0, 0.3) }, false, true);
    app.refreshSpectralSelectionUI();
    sync();
    CHECK (! app.isSelectionHidden(), "#265: a new spectral selection shows");
    const auto lineShown = render (spec);
    app.setSelectionHidden (true);
    const auto lineHidden = render (spec);
    CHECK (differingPixels (lineShown, lineHidden, spec.plotRect()) > 200, "#265: the line's bars and handles go too");
    d->spectralSel.addRect (0.5, 1.0, 200.0, 400.0, false, false);   // Shift + drag: added to it
    CHECK (! app.isSelectionHidden(), "#265: a shape added to the selection shows it again");
    app.setSelectionTool (SpectralSelMode::TimeRange);
    d->spectralSel.clear();
    app.refreshSpectralSelectionUI();

    // Switching documents shows the other document's selection.
    app.setSelection ({ 0.5, 1.0 });
    app.setSelectionHidden (true);
    CHECK (app.isSelectionHidden(), "#265: hidden again");
    const juce::File wav2 = makeTempFile ("hide265b.wav");
    writeWav (wav2, 1, 8000.0, 8000, [] (int, int64_t, double) { return 0.0f; });
    CHECK (app.openFile (wav2) && ! app.isSelectionHidden(), "#265: another document does not stay hidden");

    CHECK (scAssertCounter().count.load() == assertsBefore, "#265: no JUCE assertion (views)");
    wav.deleteFile();
    wav2.deleteFile();
}

static void testHideSelectionMenu265()
{
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("hide265.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("hide265m.wav");
    writeWav (wav, 1, 8000.0, 8000 * 2, [] (int, int64_t n, double) { return (float) (0.5 * std::sin ((double) n * 0.05)); });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#265: open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "hide265"));
        win->setSize (1200, 800);
        win->resized();

        const int vIdx = win->getMenuBarNames().indexOf ("View");
        auto item = [&] () -> std::tuple<int, bool, bool, juce::String>
        {
            const auto vm = win->getMenuForIndex (vIdx, "View");
            for (juce::PopupMenu::MenuItemIterator it (vm); it.next();)
                if (it.getItem().text.startsWith ("Hide Selection"))
                    return { it.getItem().itemID, it.getItem().isEnabled, it.getItem().isTicked, it.getItem().text };
            return { 0, false, false, {} };
        };
        {
            const auto [id, enabled, ticked, text] = item();
            CHECK (id != 0 && text == "Hide Selection\tCtrl+Shift+H" && ! enabled && ! ticked,
                   "#265: View > Hide Selection (Ctrl+Shift+H), disabled without a selection");
        }
        CHECK (win->shortcutUsedBy ("cmd+shift+h").isNotEmpty(), "#265: Ctrl+Shift+H is taken: no custom key gets it");

        app.setSelection ({ 0.5, 1.0 });
        {
            const auto [id, enabled, ticked, text] = item();
            CHECK (enabled && ! ticked, "#265: enabled with a selection");
            win->menuItemSelected (id, vIdx);
        }
        CHECK (app.isSelectionHidden() && std::get<2> (item()), "#265: the menu hides it and is checked");
        win->menuItemSelected (std::get<0> (item()), vIdx);
        CHECK (! app.isSelectionHidden(), "#265: chosen again, it shows");

        // Ctrl+Shift+H does the same; Ctrl+H keeps the harmonic markers.
        const juce::KeyPress ctrlShiftH ('h', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0);
        const bool harmBefore = app.settings.specHarmVisible;
        CHECK (win->keyPressed (ctrlShiftH, nullptr) && app.isSelectionHidden() && app.settings.specHarmVisible == harmBefore,
               "#265: Ctrl+Shift+H hides the selection");
        CHECK (win->keyPressed (ctrlShiftH, nullptr) && ! app.isSelectionHidden(), "#265: and shows it again");
        win->keyPressed (ctrlShiftH, nullptr);
        CHECK (app.isSelectionHidden(), "#265: hidden");
        app.selectAll();
        CHECK (! app.isSelectionHidden(), "#265: Select All makes another selection: shown");
        win.reset();
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#265: no JUCE assertion (menu)");
}
