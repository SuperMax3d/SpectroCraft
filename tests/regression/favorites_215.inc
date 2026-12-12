// Issue #215: File > Open Favorite > Add Open Files..., after Add Folder...:
// asks for a group name, then makes every open document's file a favorite in
// that group (a file that already is a favorite moves to it; documents with no
// file yet are left out). Greyed while no file is open.
// The menu is MainWindow's (addOpenFilesToFavorites); helpers from
// tests/regression/favorites_196.inc (fav196::) and tests/UnitTests.cpp.

static void testAddOpenFilesToFavorites215()
{
    using namespace fav196;
    const juce::File dir = freshDir ("sc_test_fav215");
    const juce::File a = dir.getChildFile ("a.wav"), b = dir.getChildFile ("b.wav"), c = dir.getChildFile ("c.wav");
    for (const auto& f : { a, b, c })
        persist_sineWav (f);
    const juce::File store = makeTempFile ("fav215.recent");
    store.deleteFile();
    {
        Application app (store);
        app.recentFiles.clear();
        std::unique_ptr<MainWindow> win (new MainWindow (app, "fav215"));
        win->setSize (1200, 800);
        int asked = 0;
        juce::String askedWith = "unset";
        std::optional<juce::String> reply;
        win->favoriteGroupForTests = [&] (const juce::String& current)
        {
            ++asked;
            askedWith = current;
            return reply;
        };

        // No file open: the item is there, at the end, and greyed.
        CHECK (names (favoriteMenu (*win)) == "(No favorites)-|Add Folder...|Add Open Files...-",
               "#215: Add Open Files... after Add Folder..., greyed with no file open: " + names (favoriteMenu (*win)));
        win->addOpenFilesToFavorites();
        CHECK (asked == 0 && app.favorites.empty() && win->lastNoticeForTests().contains ("No open file"),
               "#215: nothing open: no question, nothing added: " + win->lastNoticeForTests());

        // a and b open, plus a new document that has no file yet; c already is
        // a favorite (top of the menu), b one in another group.
        CHECK (app.openFile (a) && app.openFile (b) && app.newFile (1, 48000.0) && app.numDocs() == 3,
               "#215: a, b and a new document open");
        app.favorites.addFile (c);
        app.favorites.addFile (b, "Old");
        auto menu = favoriteMenu (*win);
        CHECK (names (menu) == "Old>|c.wav|Add Folder...|Add Open Files...",
               "#215: enabled once a file is open: " + names (menu));
        const auto* addItem = item (menu, "Add Open Files...");
        CHECK (addItem != nullptr && addItem->itemID == MainWindow::FavMenuAddOpenFiles, "#215: its id");

        // Cancel: nothing changes.
        reply.reset();
        win->menuItemSelected (MainWindow::FavMenuAddOpenFiles, 0);
        CHECK (asked == 1 && askedWith.isEmpty() && app.favorites.entries().size() == 2
                   && app.favorites.find (b)->group == "Old" && app.favorites.find (a) == nullptr,
               "#215: the group is asked (empty at first); Cancel adds nothing");

        // A nested group name: a is added, b moves there, c (not open) stays.
        reply = juce::String (" Session / Today ");
        win->menuItemSelected (MainWindow::FavMenuAddOpenFiles, 0);
        const auto* ea = app.favorites.find (a);
        CHECK (asked == 2 && app.favorites.entries().size() == 3 && ea != nullptr
                   && ea->kind == sc::fav::Entry::Kind::File && ea->group == "Session/Today"
                   && app.favorites.find (b)->group == "Session/Today" && app.favorites.find (c)->group.isEmpty(),
               "#215: every open file is a favorite in the group: " + app.favorites.toJson());
        const auto inGroup = app.favorites.filesInGroup ("Session/Today");
        CHECK (inGroup.size() == 2 && inGroup[0] == a && inGroup[1] == b,
               "#215: the group's Open All gives the open files back: " + juce::String ((int) inGroup.size()));
        const auto notice = win->lastNoticeForTests();
        CHECK (notice.contains ("Added 2 open files to the group Session/Today") && notice.contains ("1 moved")
                   && notice.contains ("1 document has no file yet"),
               "#215: said in the status bar: " + notice);
        menu = favoriteMenu (*win);
        const auto* session = item (menu, "Session");
        CHECK (names (menu) == "Session>|c.wav|Add Folder...|Add Open Files..."
                   && session != nullptr && session->subMenu != nullptr && names (*session->subMenu) == "Today>",
               "#215: the menu shows the new group (Old is gone, empty): " + names (menu));

        // Again in the same group: nothing to add.
        win->menuItemSelected (MainWindow::FavMenuAddOpenFiles, 0);
        CHECK (app.favorites.entries().size() == 3 && win->lastNoticeForTests().contains ("already are in"),
               "#215: again: already there: " + win->lastNoticeForTests());

        // Empty name: the top of the menu.
        reply = juce::String();
        win->menuItemSelected (MainWindow::FavMenuAddOpenFiles, 0);
        CHECK (app.favorites.find (a)->group.isEmpty() && app.favorites.find (b)->group.isEmpty()
                   && names (favoriteMenu (*win)) == "a.wav|b.wav|c.wav|Add Folder...|Add Open Files...",
               "#215: an empty name puts them at the top: " + names (favoriteMenu (*win)));

        // A file listed by a favorite folder becomes a favorite of its own.
        app.favorites = {};
        win->addFavoriteFolder (dir, "Folder");
        reply = juce::String ("Mine");
        win->addOpenFilesToFavorites();
        CHECK (app.favorites.isFavoriteFile (a) && app.favorites.find (a)->group == "Mine"
                   && app.favorites.find (dir) != nullptr && app.favorites.find (dir)->group == "Folder",
               "#215: a file of a favorite folder is added on its own; the folder stays");
        win.reset();
    }
    {
        Application app (store);   // saved at once
        CHECK (app.favorites.entries().size() == 3 && app.favorites.find (b) != nullptr
                   && app.favorites.find (b)->group == "Mine",
               "#215: kept for the next start");
    }
    store.deleteFile();
    dir.deleteRecursively();
}
