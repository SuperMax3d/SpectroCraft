// Issue #188: an item of File > Open Recent or File > Loaded Files right-clicked
// (Ctrl+clicked on macOS) gets its own menu instead of running: Open (Activate
// for a loaded file) and Open Containing Folder, for that item's file. JUCE's
// menus run an item on any button's release, so MainWindow asks its
// sc::ui::MenuPressTracker (include/MenuPress.h) whether the press was a
// right-click. Also: File > Open Recent > Clear Recent Files had DocBase's id
// and never cleared the list.
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, makeTempFile,
// persist_sineWav, mkMouse, scDeliverPostedMessages).

namespace open188
{
    static juce::StringArray itemTexts (const juce::PopupMenu& m, juce::Array<bool>* enabled = nullptr)
    {
        juce::StringArray out;
        for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
        {
            out.add (it.getItem().text);
            if (enabled != nullptr) enabled->add (it.getItem().isEnabled);
        }
        return out;
    }

    // A press as the global mouse listener would see it.
    static void press (MainWindow& win, bool right)
    {
        juce::Component c;
        c.setSize (10, 10);
        const juce::ModifierKeys mods (right ? juce::ModifierKeys::rightButtonModifier
                                             : juce::ModifierKeys::leftButtonModifier);
        win.menuPresses().notePress (mkMouse (c, 2, 2, mods));
    }
}

static void testMenuIds188()
{
    using W = MainWindow;
    const bool clearOutsideRecent = W::ClearRecent < W::RecentBase
                                    || W::ClearRecent >= W::RecentBase + Application::kMaxRecentFiles;
    const bool clearOutsideDocs = W::ClearRecent < W::DocBase || W::ClearRecent > W::DocScaleForm;
    CHECK (clearOutsideRecent && clearOutsideDocs,
           "#188: Clear Recent Files has an id of its own (it was DocBase's): " + juce::String ((int) W::ClearRecent));
}

static void testRecentFileMenu188()
{
    using namespace open188;
    const juce::File store = makeTempFile ("open188.recent");
    store.deleteFile();
    const juce::File a = makeTempFile ("open188_a.wav");
    const juce::File b = makeTempFile ("open188_b.wav");
    const juce::File gone = makeTempFile ("open188_gone.wav");
    persist_sineWav (a);
    persist_sineWav (b);
    persist_sineWav (gone);
    {
        Application app (store);
        app.recentFiles.clear();
        CHECK (app.openFile (a), "#188: a open");
        app.addRecentFile (gone);
        app.addRecentFile (b);   // Open Recent: b, gone, a
        gone.deleteFile();       // moved away since
        std::unique_ptr<MainWindow> win (new MainWindow (app, "open188 recent"));
        win->setSize (1200, 800);
        juce::Array<juce::PopupMenu> shown;
        win->fileItemMenuForTests = [&] (const juce::PopupMenu& m) { shown.add (m); };
        CHECK (app.recentFiles.size() == 3 && app.recentFiles[0] == b && app.recentFiles[1] == gone,
               "#188: three recent files");

        // Right-click on b: its menu, b is not opened.
        press (*win, true);
        win->menuItemSelected (MainWindow::RecentBase + 0, 0);
        CHECK (shown.size() == 1 && app.numDocs() == 1, "#188: a right-click shows the item's menu, opens nothing");
        if (shown.size() == 1)
        {
            juce::Array<bool> en;
            CHECK (itemTexts (shown[0], &en).joinIntoString ("|") == "Open|Open Containing Folder|Copy Full Filename|Add as Favorite"
                       && en[0] && en[1] && en[2] && en[3],   // Copy Full Filename: issue #315; Add as Favorite: #196
                   "#188: Open and Open Containing Folder: " + itemTexts (shown[0]).joinIntoString ("|"));
        }
        win->runRecentFileMenuItem (b, MainWindow::FileItemFolder);
        CHECK (sc::files::lastRevealedForTests() == b && app.numDocs() == 1,
               "#188: Open Containing Folder shows that file: " + sc::files::lastRevealedForTests().getFullPathName());

        // The press is answered once: the next pick by keyboard runs the item.
        CHECK (! win->menuPresses().takeRightClick(), "#188: a right-click is answered once");

        // A file that is gone: Open is greyed, its folder can still be shown.
        press (*win, true);
        win->menuItemSelected (MainWindow::RecentBase + 1, 0);
        CHECK (shown.size() == 2, "#188: the gone file's menu");
        if (shown.size() == 2)
        {
            juce::Array<bool> en;
            itemTexts (shown[1], &en);
            CHECK (en.size() == 4 && ! en[0] && en[1] && en[2] && ! en[3], "#188: gone file: Open greyed, folder still there");
        }
        win->runRecentFileMenuItem (gone, MainWindow::FileItemFolder);
        CHECK (sc::files::lastRevealedForTests() == gone, "#188: the gone file's folder is shown");
        CHECK (app.recentFiles.size() == 3, "#188: showing the folder keeps the entry");

        // Open from the menu opens the file.
        win->runRecentFileMenuItem (b, MainWindow::FileItemOpen);
        scDeliverPostedMessages();
        CHECK (app.numDocs() == 2 && app.doc() != nullptr && app.doc()->file == b, "#188: Open opens it");

        // A left click still opens the file at once (a is open: it becomes active), no menu.
        press (*win, false);
        const int before = shown.size();
        const auto at = std::find (app.recentFiles.begin(), app.recentFiles.end(), a);
        CHECK (at != app.recentFiles.end(), "#188: a is in Open Recent");
        win->menuItemSelected (MainWindow::RecentBase + (int) (at - app.recentFiles.begin()), 0);
        scDeliverPostedMessages();
        CHECK (shown.size() == before && app.doc() != nullptr && app.doc()->file == a,
               "#188: a left click opens the file as before");

        // Clear Recent Files clears the list, even with files open (it used to
        // activate the first loaded file instead).
        CHECK (app.numDocs() >= 1, "#188: a file is open");
        win->menuItemSelected (MainWindow::ClearRecent, 0);
        CHECK (app.recentFiles.empty(), "#188: Clear Recent Files clears the list");

        win.reset();
    }
    store.deleteFile();
    a.deleteFile();
    b.deleteFile();
}

static void testLoadedFileMenu188()
{
    using namespace open188;
    const juce::File store = makeTempFile ("open188_loaded.recent");
    store.deleteFile();
    const juce::File a = makeTempFile ("open188_la.wav");
    const juce::File b = makeTempFile ("open188_lb.wav");
    persist_sineWav (a);
    persist_sineWav (b);
    {
        Application app (store);
        CHECK (app.openFile (a) && app.openFile (b), "#188: two files loaded");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "open188 loaded"));
        win->setSize (1200, 800);
        juce::Array<juce::PopupMenu> shown;
        win->fileItemMenuForTests = [&] (const juce::PopupMenu& m) { shown.add (m); };
        FileDoc* da = app.docs[0].get();
        FileDoc* db = app.docs[1].get();
        CHECK (app.doc() == db, "#188: b is active");

        // Right-click on a (not active): its menu, b stays active.
        press (*win, true);
        win->menuItemSelected (MainWindow::DocBase + 0, 0);
        CHECK (shown.size() == 1 && app.doc() == db, "#188: a right-click shows the file's menu, nothing changes");
        if (shown.size() == 1)
        {
            juce::Array<bool> en;
            CHECK (itemTexts (shown[0], &en).joinIntoString ("|") == "Activate|Open Containing Folder|Copy Full Filename|Add as Favorite"
                       && en[0] && en[1] && en[2] && en[3],   // Copy Full Filename: issue #315; Add as Favorite: #196
                   "#188: Activate and Open Containing Folder: " + itemTexts (shown[0]).joinIntoString ("|"));
        }
        win->runLoadedFileMenuItem (da->id, MainWindow::FileItemFolder);
        CHECK (sc::files::lastRevealedForTests() == a && app.doc() == db,
               "#188: that file's folder, the active file unchanged");

        // The active file: Activate is greyed.
        {
            juce::Array<bool> en;
            itemTexts (win->loadedFileMenu (db->id), &en);
            CHECK (en.size() == 4 && ! en[0] && en[1], "#188: the active file: Activate greyed");
        }
        win->runLoadedFileMenuItem (da->id, MainWindow::FileItemOpen);
        CHECK (app.doc() == da, "#188: Activate makes it the active file");

        // A left click activates as before.
        press (*win, false);
        win->menuItemSelected (MainWindow::DocBase + 1, 0);
        CHECK (app.doc() == db && shown.size() == 1, "#188: a left click activates the file, no menu");

        // A new file has no folder yet.
        CHECK (app.newFile (1, 8000.0), "#188: a new file");
        {
            juce::Array<bool> en;
            itemTexts (win->loadedFileMenu (app.doc()->id), &en);
            CHECK (en.size() == 4 && ! en[1] && ! en[2] && ! en[3], "#188: a new file: Open Containing Folder greyed");
        }
        // A closed file's menu does nothing.
        win->runLoadedFileMenuItem (-12345, MainWindow::FileItemOpen);
        CHECK (app.numDocs() == 3, "#188: an unknown file id is ignored");
        win.reset();
    }
    store.deleteFile();
    a.deleteFile();
    b.deleteFile();
}

// The tracker: a right-click (or Ctrl+click on macOS) counts once; a left click does not.
static void testMenuPressTracker188()
{
    sc::ui::MenuPressTracker t;
    juce::Component c;
    c.setSize (10, 10);
    t.notePress (mkMouse (c, 1, 1, juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier)));
    CHECK (t.takeRightClick() && ! t.takeRightClick(), "#188 tracker: a right press counts once");
    t.notePress (mkMouse (c, 1, 1, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier)));
    CHECK (! t.takeRightClick(), "#188 tracker: a left press does not count");
   #if JUCE_MAC
    t.notePress (mkMouse (c, 1, 1, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier
                                                       | juce::ModifierKeys::ctrlModifier)));
    CHECK (t.takeRightClick(), "#188 tracker: Ctrl+click is a right-click on macOS");
   #endif
}
