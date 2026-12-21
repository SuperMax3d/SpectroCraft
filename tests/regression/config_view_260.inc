// Issue #260 (Max): Window > Configuration gets two tabs, Colors and View.
// The View tab holds what was in the View menu (Toolbar, Hide Title Bar, the
// axes' places, the grids, the indicators, Show File Borders), removed from
// the menu, and "F9 toggles:" (Both->Waveform->Spectrogram, the default, or
// Waveform->Spectrogram). Included by tests/UnitTests.cpp.

static void testConfigurationViewTab260()
{
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("config260.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("config260.wav");
    writeWav (wav, 2, 8000.0, 8000 * 2, [] (int, int64_t n, double) { return (float) (0.4 * std::sin ((double) n * 0.05)); });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#260: open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "config260"));
        win->setSize (1200, 800);
        win->resized();
        auto* cfg = win->configurationPanel();
        CHECK (cfg != nullptr, "#260: the Configuration panel");
        if (cfg == nullptr) { win.reset(); return; }

        // Two tabs.
        CHECK (cfg->tabNames() == juce::StringArray ({ "Colors", "View" }), "#260: tabs Colors and View");
        cfg->showTab (1);
        CHECK (cfg->currentTab() == 1, "#260: the View tab shows");
        cfg->showTab (0);

        // The View tab's check boxes; none of them left in the View menu.
        juce::StringArray want { "Toolbar", "Vertical Axis on Right", "Time Ruler at Bottom", "Show Amplitude Grid",
                                 "Show Frequency Grid", "Show 1/3 Octave Grid", "Show Dedicated Track Grid",
                                 "Marker Indicators", "Transcription Indicators", "Show File Borders" };
        if (MainWindow::titleBarHidingSupported()) want.insert (1, "Hide Title Bar");
       #if JUCE_WINDOWS
        want.add ("Taskbar Icon for Each Undocked Window");   // Max's review of PR #312
       #endif
        CHECK (cfg->viewToggleLabels() == want, "#260: the View tab: " + cfg->viewToggleLabels().joinIntoString (", "));
        const int vIdx = win->getMenuBarNames().indexOf ("View");
        const auto vm = win->getMenuForIndex (vIdx, "View");
        juce::StringArray menuTexts;
        for (juce::PopupMenu::MenuItemIterator it (vm, true); it.next();)
            menuTexts.add (it.getItem().text.upToFirstOccurrenceOf ("\t", false, false));
        bool anyLeft = false;
        for (const auto& t : want) anyLeft = anyLeft || menuTexts.contains (t);
        anyLeft = anyLeft || menuTexts.contains ("Hide Title Bar");
        CHECK (! anyLeft && menuTexts.contains ("Waveform View") && menuTexts.contains ("Side Panels Visible")
                   && menuTexts.contains ("Hide Selection"),
               "#260: removed from the View menu, the rest stays: " + menuTexts.joinIntoString (", "));

        // Each check box shows the state and changes it, saved at once.
        CHECK (cfg->viewToggleFor ("axisOnRight") != nullptr && ! cfg->viewToggleFor ("axisOnRight")->getToggleState()
                   && cfg->viewToggleFor ("ampGrid")->getToggleState() && cfg->viewToggleFor ("toolbar")->getToggleState(),
               "#260: the boxes show the defaults");
        CHECK (cfg->setViewToggle ("axisOnRight", true) && app.settings.trackAxisOnRight
                   && app.recentStore->getIntValue ("track_axis_right", -1) == 1,
               "#260: Vertical Axis on Right, saved");
        CHECK (cfg->setViewToggle ("rulerAtBottom", true) && app.settings.trackRulerAtBottom, "#260: Time Ruler at Bottom");
        CHECK (cfg->setViewToggle ("ampGrid", false) && ! app.settings.showAmpGrid, "#260: Show Amplitude Grid");
        CHECK (cfg->setViewToggle ("freqGrid", false) && ! app.settings.showFreqGrid, "#260: Show Frequency Grid");
        CHECK (cfg->setViewToggle ("thirdOctGrid", true) && app.settings.showThirdOctaveGrid, "#260: Show 1/3 Octave Grid");
        CHECK (cfg->setViewToggle ("dedTrackGrid", false) && ! app.settings.showDedicatedTrackGrid, "#260: Show Dedicated Track Grid");
        CHECK (cfg->setViewToggle ("markerIndicators", false) && ! app.settings.showMarkerIndicators, "#260: Marker Indicators");
        CHECK (cfg->setViewToggle ("transcriptIndicators", false) && ! app.settings.showTranscriptIndicators,
               "#260: Transcription Indicators");
        CHECK (cfg->setViewToggle ("toolbar", false) && ! win->isToolbarVisible(), "#260: Toolbar hides it");
        CHECK (cfg->setViewToggle ("toolbar", true) && win->isToolbarVisible(), "#260: and shows it");
        CHECK (cfg->setViewToggle ("axisOnRight", true) && app.settings.trackAxisOnRight, "#260: ticking a ticked box changes nothing");
        CHECK (! cfg->setViewToggle ("fileBorders", false) && ! cfg->viewToggleFor ("fileBorders")->isEnabled(),
               "#260: Show File Borders waits for a session");
        // A change made elsewhere (AI control, an old menu id) shows in the box.
        win->menuItemSelected (MainWindow::ViewAxisOnRight, vIdx);
        win->syncSharedState();
        CHECK (! app.settings.trackAxisOnRight && ! cfg->viewToggleFor ("axisOnRight")->getToggleState(),
               "#260: the box follows the state");

        // F9 toggles: the default cycles the three layouts.
        auto* f9 = cfg->viewChoiceFor ("f9");
        CHECK (f9 != nullptr && f9->getNumItems() == 2 && f9->getItemText (0) == "Both->Waveform->Spectrogram"
                   && f9->getItemText (1) == "Waveform->Spectrogram" && f9->getSelectedItemIndex() == 0,
               "#260: F9 toggles, Both->Waveform->Spectrogram by default");
        auto layout = [&] { return juce::String (win->isViewVisible ("waveform") ? "W" : "") + (win->isViewVisible ("spectral") ? "S" : ""); };
        const juce::KeyPress f9Key (juce::KeyPress::F9Key), shiftF9 (juce::KeyPress::F9Key, juce::ModifierKeys::shiftModifier, 0);
        CHECK (layout() == "WS", "#260: both views at the start");
        juce::StringArray seq;
        for (int i = 0; i < 3; ++i) { win->keyPressed (f9Key, nullptr); seq.add (layout()); }
        CHECK (seq == juce::StringArray ({ "W", "S", "WS" }), "#260: default F9: " + seq.joinIntoString (" "));

        // Waveform->Spectrogram: from both, the waveform; then the two single views.
        CHECK (cfg->setViewChoice ("f9", 1) && app.settings.f9WaveformSpectrogramOnly
                   && app.recentStore->getIntValue ("f9_two_views", -1) == 1,
               "#260: Waveform->Spectrogram chosen and saved");
        seq.clear();
        for (int i = 0; i < 4; ++i) { win->keyPressed (f9Key, nullptr); seq.add (layout()); }
        CHECK (seq == juce::StringArray ({ "W", "S", "W", "S" }), "#260: F9 toggles the two single views: " + seq.joinIntoString (" "));
        win->setViewVisible ("waveform", true);   // both again (the separator)
        win->setViewVisible ("spectral", true);
        CHECK (layout() == "WS", "#260: both views again");
        win->keyPressed (f9Key, nullptr);
        CHECK (layout() == "W", "#260: from both, F9 goes to the waveform");
        win->setViewVisible ("spectral", true);
        win->keyPressed (shiftF9, nullptr);
        CHECK (layout() == "S", "#260: from both, Shift+F9 goes to the spectrogram");
        win->keyPressed (shiftF9, nullptr);
        CHECK (layout() == "W", "#260: Shift+F9 toggles too");
        win.reset();
    }
    {
        // The next launch reads the F9 choice back.
        Application app (store);
        CHECK (app.settings.f9WaveformSpectrogramOnly, "#260: F9 toggles remembered");
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#260: no JUCE assertion");
}
