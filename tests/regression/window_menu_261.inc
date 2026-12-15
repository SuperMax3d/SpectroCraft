// Issue #261 (Max): the Window menu lists the panels in alphabetical order.
// The menu ids stay the canonical list's indices, so each item still opens its
// own panel. Included by tests/UnitTests.cpp.

static void testWindowMenuAlphabetical261()
{
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("window261.recent");
    store.deleteFile();
    {
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "window261"));
        win->setSize (1200, 800);
        win->resized();

        // The panels' section: between the separator under Maximize Panel
        // Group and the one above Keyboard Shortcuts...
        const int wIdx = win->getMenuBarNames().indexOf ("Window");
        const auto wm = win->getMenuForIndex (wIdx, "Window");
        juce::StringArray section;
        juce::Array<int> ids;
        int separators = 0;
        for (juce::PopupMenu::MenuItemIterator it (wm); it.next();)
        {
            const auto& item = it.getItem();
            if (item.isSeparator) { ++separators; continue; }
            if (separators == 1)
            {
                section.add (item.text);
                ids.add (item.itemID);
            }
        }
        CHECK (section.size() >= 12, "#261: the panels' section, " + section.joinIntoString (", "));
        juce::StringArray sorted (section);
        sorted.sortNatural();
        CHECK (section == sorted, "#261: the panels in alphabetical order: " + section.joinIntoString (", "));
        CHECK (section.indexOf ("Actions") == 0 && section.contains ("Configuration") && section.contains ("Video")
                   && ! section.contains ("Help"),
               "#261: Actions first, Help still in the Help menu only");

        // The canonical list (default layouts, docking) keeps its own order.
        const auto order = MainWindow::panelMenuOrder ({ { "b", "beta", true }, { "a", "Alpha", true },
                                                         { "c", "Gamma", false }, { "d", "Delta", false } });
        CHECK ((order == std::vector<size_t> { 1, 0, 3, 2 }), "#261: the order, case left aside");

        // Each item still opens its own panel.
        auto idOf = [&] (const juce::String& name) { const int i = section.indexOf (name); return i >= 0 ? ids[i] : 0; };
        const int cfg = idOf ("Configuration"), info = idOf ("File Info");
        CHECK (cfg != 0 && info != 0 && ! win->isPanelOpen ("config") && ! win->isPanelOpen ("fileinfo"),
               "#261: Configuration and File Info listed, closed for a new user");
        win->menuItemSelected (cfg, wIdx);
        CHECK (win->isPanelOpen ("config") && ! win->isPanelOpen ("fileinfo"), "#261: Configuration opens the Configuration panel");
        win->menuItemSelected (info, wIdx);
        CHECK (win->isPanelOpen ("fileinfo"), "#261: File Info opens the File Info panel");
        win.reset();
    }
    store.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#261: no JUCE assertion");
}
