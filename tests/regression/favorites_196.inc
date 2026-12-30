// Issue #196: File > Open Favorite, just under Open Recent. Files, folders
// (their files listed again at every start and when one has gone) and groups
// ("a/b" nests submenus); "Add as Favorite" in the right-click menus of an Open
// Recent item, a Loaded Files item, an Editor tab and the Media panel; the
// right-click menus of a favorite file (Open, Remove from Favorite, Change
// Group..., Add Folder..., Open Containing Folder) and of a group / folder
// (Remove Group / Remove Folder, Open All - asked first above 10 files).
// The model is include/Favorites.h; the menus are MainWindow's.
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, makeTempFile,
// persist_sineWav, mkMouse, scTestTempDir).

namespace fav196
{
    static juce::String names (const juce::PopupMenu& m)
    {
        juce::StringArray out;
        for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
        {
            const auto& item = it.getItem();
            if (item.isSeparator)
                continue;
            out.add (item.text + (item.isTicked ? "*" : "") + (item.isEnabled ? "" : "-")
                     + (item.subMenu != nullptr ? ">" : ""));
        }
        return out.joinIntoString ("|");
    }

    static const juce::PopupMenu::Item* item (const juce::PopupMenu& m, const juce::String& text)
    {
        for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
            if (it.getItem().text == text)
                return &it.getItem();
        return nullptr;
    }

    static juce::PopupMenu fileMenu (MainWindow& win)
    {
        const int idx = win.getMenuBarNames().indexOf ("File");
        return win.getMenuForIndex (idx, "File");
    }

    static juce::PopupMenu favoriteMenu (MainWindow& win)
    {
        const auto m = fileMenu (win);
        const auto* it = item (m, "Open Favorite");
        return it != nullptr && it->subMenu != nullptr ? *it->subMenu : juce::PopupMenu();
    }

    // A press as the global mouse listener would see it (#188's tracker).
    static void press (MainWindow& win, bool right)
    {
        juce::Component c;
        c.setSize (10, 10);
        const juce::ModifierKeys mods (right ? juce::ModifierKeys::rightButtonModifier
                                             : juce::ModifierKeys::leftButtonModifier);
        win.menuPresses().notePress (mkMouse (c, 2, 2, mods));
    }

    static juce::File freshDir (const juce::String& name)
    {
        const juce::File dir = scTestTempDir().getChildFile (name);
        dir.deleteRecursively();
        dir.createDirectory();
        return dir;
    }
}

static void testFavoritesModel196()
{
    using namespace sc::fav;
    CHECK (normaliseGroup (" a // b / ") == "a/b" && normaliseGroup ("a\\b") == "a/b" && normaliseGroup ("  ").isEmpty(),
           "#196: groups are trimmed names joined by /: " + normaliseGroup (" a // b / "));
    CHECK (isInGroup ("a/b", "a") && isInGroup ("a", "a") && ! isInGroup ("ab", "a") && isInGroup ("x", ""),
           "#196: a sub-group is in its parent, a longer name is not");

    const juce::File dir = fav196::freshDir ("sc_test_fav196_model");
    const juce::File one = dir.getChildFile ("one.wav"), two = dir.getChildFile ("two.wav");
    const juce::File folder = dir.getChildFile ("takes");
    folder.createDirectory();
    for (const auto& f : { one, two, folder.getChildFile ("b take.wav"), folder.getChildFile ("a take.flac") })
        f.replaceWithText ("x");
    folder.getChildFile ("notes.txt").replaceWithText ("x");      // not a file the app opens
    folder.getChildFile (".hidden.wav").replaceWithText ("x");    // hidden
    folder.getChildFile ("sub").createDirectory();                // sub-folders are not listed
    folder.getChildFile ("sub").getChildFile ("deep.wav").replaceWithText ("x");

    Favorites f;
    f.setExtensions (juce::StringArray { ".wav", ".flac" });
    CHECK (f.empty() && f.tree().children.empty(), "#196: no favorites at first");
    CHECK (f.addFile (two) && f.addFile (one, "Mix/Final") && ! f.addFile (one), "#196: files added once");
    CHECK (f.addFolder (folder, "Mix") && ! f.addFolder (folder), "#196: a folder added once");
    const auto listed = f.filesInFolder (folder);
    CHECK (listed.size() == 2 && listed[0].getFileName() == "a take.flac" && listed[1].getFileName() == "b take.wav",
           "#196: a folder lists the files the app opens, by name, not the hidden ones nor its sub-folders: "
               + juce::String ((int) listed.size()));
    CHECK (f.isFavoriteFile (one) && ! f.isFavoriteFile (listed[0]) && ! f.isFavoriteFile (folder),
           "#196: a folder's file is not a favorite of its own");
    CHECK (f.groups().joinIntoString ("|") == "Mix|Mix/Final", "#196: the groups in use: " + f.groups().joinIntoString ("|"));

    // The menu: submenus (groups, folders) first by name, then the files.
    const Node root = f.tree();
    CHECK (root.children.size() == 2 && root.children[0].kind == Node::Kind::Group && root.children[0].name == "Mix"
               && root.children[1].kind == Node::Kind::File && root.children[1].path == two,
           "#196: top: the Mix group, then two.wav");
    if (root.children.size() == 2)
    {
        const Node& mix = root.children[0];
        CHECK (mix.children.size() == 2 && mix.children[0].kind == Node::Kind::Group && mix.children[0].group == "Mix/Final"
                   && mix.children[1].kind == Node::Kind::Folder && mix.children[1].name == "takes"
                   && mix.children[1].children.size() == 2 && mix.children[1].children[0].folder == folder,
               "#196: Mix holds the Final sub-group and the takes folder with its files");
    }
    const auto inMix = f.filesInGroup ("Mix");
    CHECK (inMix.size() == 3 && inMix[0] == one && inMix[1] == listed[0], "#196: Open All on Mix: the sub-group's and the folder's files");
    CHECK (f.filesInGroup ("").size() == 4 && f.filesInGroup ("nope").empty(), "#196: the whole menu / an unknown group");

    // A folder is listed again from disk.
    folder.getChildFile ("b take.wav").deleteFile();
    folder.getChildFile ("c take.wav").replaceWithText ("x");
    CHECK (f.refreshFolder (folder) && f.filesInFolder (folder).back().getFileName() == "c take.wav"
               && ! f.refreshFolder (folder),
           "#196: refreshing a folder follows the disk (and says when nothing changed)");

    // Saved and read back: the entries, not the folders' lists.
    const auto back = Favorites::fromJson (f.toJson());
    CHECK (back.entries().size() == 3 && back.find (one) != nullptr && back.find (one)->group == "Mix/Final"
               && back.find (folder) != nullptr && back.find (folder)->kind == Entry::Kind::Folder
               && back.find (folder)->files.empty(),
           "#196: the JSON keeps kind, path and group: " + f.toJson());
    CHECK (Favorites::fromJson ("not json").empty()
               && Favorites::fromJson (R"({"entries":[{"kind":"file","path":"relative.wav"}]})").empty(),
           "#196: unreadable or relative entries are dropped");

    // Change Group, Remove, Remove Group (sub-groups too).
    CHECK (f.setGroup (two, " Mix / Final ") && f.find (two)->group == "Mix/Final", "#196: Change Group");
    CHECK (f.removeGroup ("") == 0 && f.removeGroup ("Mix/Final") == 2 && f.entries().size() == 1,
           "#196: Remove Group removes its files; the top is not a group");
    CHECK (f.removeGroup ("Mix") == 1 && f.empty(), "#196: removing Mix takes its folder");
    CHECK (f.addFile (one) && f.remove (one) && ! f.remove (one) && f.empty(), "#196: Remove from Favorite");
    dir.deleteRecursively();
}

static void testOpenFavoriteMenu196()
{
    using namespace fav196;
    const juce::File dir = freshDir ("sc_test_fav196_menu");
    const juce::File a = dir.getChildFile ("alpha.wav"), b = dir.getChildFile ("beta.wav");
    const juce::File folder = dir.getChildFile ("folder");
    folder.createDirectory();
    persist_sineWav (a);
    persist_sineWav (b);
    persist_sineWav (folder.getChildFile ("f1.wav"));
    persist_sineWav (folder.getChildFile ("f2.wav"));
    folder.getChildFile ("readme.txt").replaceWithText ("not audio");
    const juce::File store = makeTempFile ("fav196.recent");
    store.deleteFile();
    {
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "fav196 menu"));
        win->setSize (1200, 800);
        juce::Array<juce::PopupMenu> shown;
        win->fileItemMenuForTests = [&] (const juce::PopupMenu& m) { shown.add (m); };

        // Just under Open Recent; empty: a placeholder, Add Folder... and (no
        // file open) a greyed Add Open Files... (issue #215).
        {
            const auto m = fileMenu (*win);
            juce::StringArray top;
            for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
                top.add (it.getItem().text);
            CHECK (top.indexOf ("Open Favorite") == top.indexOf ("Open Recent") + 1 && top.contains ("Open Favorite"),
                   "#196: Open Favorite just under Open Recent: " + top.joinIntoString ("|"));
            CHECK (names (favoriteMenu (*win)) == "(No favorites)-|Add Folder...|Add Open Files...-",
                   "#196: an empty Open Favorite: " + names (favoriteMenu (*win)));
        }

        win->addFavoriteFiles ({ a, b });
        CHECK (app.favorites.entries().size() == 2 && win->lastNoticeForTests().contains ("2 files"),
               "#196: two favorites, said in the status bar: " + win->lastNoticeForTests());
        win->addFavoriteFiles ({ a });
        CHECK (app.favorites.entries().size() == 2 && win->lastNoticeForTests().contains ("already"),
               "#196: adding again changes nothing: " + win->lastNoticeForTests());

        // Left click on a file opens it; a right-click shows its menu.
        auto menu = favoriteMenu (*win);
        CHECK (names (menu) == "alpha.wav|beta.wav|Add Folder...|Add Open Files...-", "#196: the files by name: " + names (menu));
        const auto* alphaItem = item (menu, "alpha.wav");
        CHECK (alphaItem != nullptr && win->favoriteRefForId (alphaItem->itemID) != nullptr
                   && win->favoriteRefForId (alphaItem->itemID)->path == a,
               "#196: the item maps back to its file");
        if (alphaItem == nullptr)
            return;
        const int alphaId = alphaItem->itemID;
        press (*win, true);
        win->menuItemSelected (alphaId, 0);
        CHECK (shown.size() == 1 && app.numDocs() == 0, "#196: a right-click shows the file's menu, opens nothing");
        if (shown.size() == 1)
            CHECK (names (shown[0]) == "Open|Remove from Favorite|Change Group...|Add Folder...|Open Containing Folder|Copy Full Filename",
                   "#196: a favorite file's menu: " + names (shown[0]));
        press (*win, false);
        win->menuItemSelected (alphaId, 0);
        CHECK (app.numDocs() == 1 && app.doc() != nullptr && app.doc()->file == a, "#196: a left click opens the file");

        // Change Group (Cancel, then a nested group).
        const auto* ref = win->favoriteRefForId (alphaId);
        const MainWindow::FavoriteRef alphaRef = *ref;
        win->favoriteGroupForTests = [] (const juce::String& current) -> std::optional<juce::String>
        { return current.isEmpty() ? std::optional<juce::String>() : std::optional<juce::String> ("x"); };
        win->runFavoriteItemMenuItem (alphaRef, MainWindow::FavChangeGroup);
        CHECK (app.favorites.find (a)->group.isEmpty(), "#196: Cancel keeps the group");
        win->favoriteGroupForTests = [] (const juce::String&) -> std::optional<juce::String> { return juce::String ("Takes / Best"); };
        win->runFavoriteItemMenuItem (alphaRef, MainWindow::FavChangeGroup);
        CHECK (app.favorites.find (a)->group == "Takes/Best", "#196: Change Group nests: " + app.favorites.find (a)->group);
        menu = favoriteMenu (*win);
        CHECK (names (menu) == "Takes>|beta.wav|Add Folder...|Add Open Files...", "#196: the group is a submenu: " + names (menu));
        const auto* takes = item (menu, "Takes");
        CHECK (takes != nullptr && takes->subMenu != nullptr && names (*takes->subMenu) == "Best>",
               "#196: Takes holds Best");

        // Add Folder... from the file's menu: the chooser starts at its folder,
        // the folder goes in its group.
        juce::File askedAt;
        win->favoriteFolderForTests = [&] (const juce::File& start) { askedAt = start; return folder; };
        win->runFavoriteItemMenuItem (alphaRef, MainWindow::FavAddFolder);
        const auto* fe = app.favorites.find (folder);
        CHECK (askedAt == dir && fe != nullptr && fe->kind == sc::fav::Entry::Kind::Folder && fe->group == "Takes/Best"
                   && app.favorites.filesInFolder (folder).size() == 2,
               "#196: Add Folder: started at " + askedAt.getFullPathName() + ", "
                   + juce::String ((int) app.favorites.filesInFolder (folder).size()) + " audio files listed");

        // A click on a group's or folder's title shows its menu.
        menu = favoriteMenu (*win);
        const auto* takesNow = item (menu, "Takes");
        const auto* best = takesNow != nullptr && takesNow->subMenu != nullptr ? item (*takesNow->subMenu, "Best") : nullptr;
        CHECK (best != nullptr && best->subMenu != nullptr && best->itemID >= MainWindow::FavMenuBase
                   && names (*best->subMenu) == "folder>|alpha.wav",
               "#196: Best holds the folder and alpha.wav; its title has an id");
        if (best == nullptr || best->subMenu == nullptr)
            return;
        const int bestId = best->itemID;
        const auto* folderItem = item (*best->subMenu, "folder");
        CHECK (folderItem != nullptr && folderItem->subMenu != nullptr && names (*folderItem->subMenu) == "f1.wav|f2.wav",
               "#196: the folder lists its audio files");
        shown.clear();
        press (*win, false);
        win->menuItemSelected (bestId, 0);
        CHECK (shown.size() == 1 && names (shown[0]) == "Remove Group|Open All", "#196: a group's menu: "
                   + (shown.isEmpty() ? juce::String() : names (shown[0])));
        if (folderItem == nullptr || folderItem->subMenu == nullptr)
            return;
        press (*win, true);
        win->menuItemSelected (folderItem->itemID, 0);
        CHECK (shown.size() == 2 && names (shown[1]) == "Remove Folder|Open All|Change Group...",
               "#196: a folder's menu: " + (shown.size() < 2 ? juce::String() : names (shown[1])));

        // A folder's file: it cannot be removed on its own.
        const auto* f1 = item (*folderItem->subMenu, "f1.wav");
        CHECK (f1 != nullptr, "#196: f1.wav item");
        if (f1 == nullptr)
            return;
        const MainWindow::FavoriteRef f1Ref = *win->favoriteRefForId (f1->itemID);
        CHECK (f1Ref.folder == folder, "#196: f1 is listed by the folder");
        CHECK (names (win->favoriteItemMenu (f1Ref))
                   == "Open|Remove from Favorite-|Change Group...-|Add Folder...|Open Containing Folder|Copy Full Filename",
               "#196: a folder's file: " + names (win->favoriteItemMenu (f1Ref)));

        // A file gone from the folder: picking it lists the folder again.
        folder.getChildFile ("f1.wav").moveFileTo (folder.getChildFile ("renamed.wav"));
        const int docsBefore = app.numDocs();
        press (*win, false);
        win->menuItemSelected (f1->itemID, 0);
        const auto now = app.favorites.filesInFolder (folder);
        CHECK (app.numDocs() == docsBefore && now.size() == 2 && now[0].getFileName() == "f2.wav"
                   && now[1].getFileName() == "renamed.wav" && win->lastNoticeForTests().contains ("refreshed"),
               "#196: a missing file refreshes its folder: " + win->lastNoticeForTests());

        // Open All on the group: the folder's files and alpha (open already).
        win->runFavoriteItemMenuItem (*win->favoriteRefForId (bestId), MainWindow::FavGroupOpenAll);
        CHECK (app.numDocs() == 3, "#196: Open All opens the group's files: " + juce::String (app.numDocs()));

        // Remove Group: the group, its folder and its file go; beta stays.
        win->runFavoriteItemMenuItem (*win->favoriteRefForId (bestId), MainWindow::FavGroupRemove);
        CHECK (app.favorites.entries().size() == 1 && app.favorites.isFavoriteFile (b)
                   && names (favoriteMenu (*win)) == "beta.wav|Add Folder...|Add Open Files...",
               "#196: Remove Group: " + names (favoriteMenu (*win)));
        // Remove from Favorite.
        menu = favoriteMenu (*win);
        win->runFavoriteItemMenuItem (*win->favoriteRefForId (item (menu, "beta.wav")->itemID), MainWindow::FavRemove);
        CHECK (app.favorites.empty(), "#196: Remove from Favorite");

        // Open Containing Folder.
        win->runFavoriteItemMenuItem (alphaRef, MainWindow::FavContainingFolder);
        CHECK (sc::files::lastRevealedForTests() == a, "#196: Open Containing Folder shows the file");

        // Kept for the next start: a file in a group and a folder.
        win->addFavoriteFiles ({ b });
        app.favorites.setGroup (b, "Keep");
        win->addFavoriteFolder (folder, {});
        app.saveFavorites();
        win.reset();
    }
    persist_sineWav (folder.getChildFile ("f3.wav"));   // added while the app was closed
    {
        Application app (store);   // the next start
        CHECK (app.favorites.entries().size() == 2 && app.favorites.find (b) != nullptr
                   && app.favorites.find (b)->group == "Keep",
               "#196: favorites come back at the next start");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "fav196 restart"));
        CHECK (app.favorites.filesInFolder (folder).size() == 3,
               "#196: the folder is listed again at start: " + juce::String ((int) app.favorites.filesInFolder (folder).size()));
        CHECK (names (favoriteMenu (*win)) == "folder>|Keep>|Add Folder...|Add Open Files...-", "#196: menu after a restart: " + names (favoriteMenu (*win)));
    }
    store.deleteFile();
    dir.deleteRecursively();
}

static void testOpenAllAsks196()
{
    using namespace fav196;
    const juce::File folder = freshDir ("sc_test_fav196_many");
    for (int i = 0; i < 11; ++i)
        persist_sineWav (folder.getChildFile ("take" + juce::String (i).paddedLeft ('0', 2) + ".wav"));
    const juce::File store = makeTempFile ("fav196many.recent");
    store.deleteFile();
    {
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "fav196 many"));
        win->setSize (1200, 800);
        win->addFavoriteFolder (folder, "Many");
        CHECK (app.favorites.filesInFolder (folder).size() == 11, "#196: 11 files listed");
        int asked = -1;
        win->favoriteOpenAllForTests = [&asked] (int n) { asked = n; return false; };
        MainWindow::FavoriteRef group;
        group.kind = sc::fav::Node::Kind::Group;
        group.group = "Many";
        win->runFavoriteItemMenuItem (group, MainWindow::FavGroupOpenAll);
        CHECK (asked == 11 && app.numDocs() == 0, "#196: more than 10 files: asked first, No opens nothing");

        // 10 files: no question.
        folder.getChildFile ("take10.wav").deleteFile();
        asked = -1;
        MainWindow::FavoriteRef dirRef;
        dirRef.kind = sc::fav::Node::Kind::Folder;
        dirRef.path = folder;
        dirRef.group = "Many";
        win->runFavoriteItemMenuItem (dirRef, MainWindow::FavGroupOpenAll);
        CHECK (asked == -1 && app.numDocs() == 10, "#196: 10 files open without a question (the folder listed again): "
                   + juce::String (app.numDocs()));
    }
    store.deleteFile();
    folder.deleteRecursively();
}

static void testAddAsFavorite196()
{
    using namespace fav196;
    const juce::File dir = freshDir ("sc_test_fav196_add");
    const juce::File a = dir.getChildFile ("a.wav"), b = dir.getChildFile ("b.wav"), c = dir.getChildFile ("c.wav");
    for (const auto& f : { a, b, c })
        persist_sineWav (f);
    const juce::File store = makeTempFile ("fav196add.recent");
    store.deleteFile();
    {
        Application app (store);
        app.recentFiles.clear();
        CHECK (app.openFile (a) && app.openFile (b), "#196: a and b open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "fav196 add"));
        win->setSize (1200, 800);

        // Open Recent's right-click menu.
        CHECK (names (win->recentFileMenu (c)) == "Open|Open Containing Folder|Copy Full Filename|Add as Favorite",
               "#196: Open Recent item: " + names (win->recentFileMenu (c)));
        win->runRecentFileMenuItem (c, MainWindow::FileItemFavorite);
        CHECK (app.favorites.isFavoriteFile (c) && names (win->recentFileMenu (c)).endsWith ("Add as Favorite*-"),
               "#196: added from Open Recent, then ticked: " + names (win->recentFileMenu (c)));

        // Loaded Files' right-click menu.
        const int idA = app.docs[0]->id;
        win->runLoadedFileMenuItem (idA, MainWindow::FileItemFavorite);
        CHECK (app.favorites.isFavoriteFile (a) && names (win->loadedFileMenu (idA)).endsWith ("Add as Favorite*-"),
               "#196: added from Loaded Files: " + names (win->loadedFileMenu (idA)));

        // File > Loaded Files' own item, for the active document (b).
        app.favorites = {};
        {
            const auto m = fileMenu (*win);
            const auto* loaded = item (m, "Loaded Files");
            const auto* add = loaded != nullptr && loaded->subMenu != nullptr ? item (*loaded->subMenu, "Add as Favorite") : nullptr;
            CHECK (add != nullptr && add->isEnabled && add->itemID == MainWindow::DocFavorite,
                   "#196: File > Loaded Files > Add as Favorite (the active document)");
        }
        win->menuItemSelected (MainWindow::DocFavorite, 0);
        CHECK (app.favorites.entries().size() == 1 && app.favorites.isFavoriteFile (app.doc()->file),
               "#196: the active document is a favorite");
        app.favorites = {};

        // An Editor tab's menu (the file name in the panel title): b, not active... a is.
        auto& dock = win->dockManager();
        const juce::String tabB = win->editorTabOfDoc (app.docs[1]->id);
        app.activate (0);   // a is the active one
        {
            juce::PopupMenu m;
            if (dock.panelMenuExtender) dock.panelMenuExtender (m, tabB);
            CHECK (names (m) == "Open Containing Folder|Copy Full Filename|Add as Favorite|Scale...|Close\tCtrl+W",
                   "#196: an Editor tab's menu: " + names (m));
        }
        dock.runPanelMenuResult (MainWindow::PanelFavoriteId, tabB, 0);
        CHECK (app.favorites.isFavoriteFile (b) && ! app.favorites.isFavoriteFile (a)
                   && app.doc() != nullptr && app.doc()->id == idA,
               "#196: added from b's tab without making it active");

        // The Media panel's right-click menu, on its selected files.
        app.favorites = {};
        auto* panel = dynamic_cast<MarkerFolderPanel*> (win->panelForId ("markersfolder"));
        CHECK (panel != nullptr, "#196: the Media panel");
        if (panel != nullptr)
        {
            panel->setFolder (dir);
            panel->scanNow();
            panel->resultsTable().selectRangeOfRows (0, panel->resultsTable().getNumRows() - 1, true);
            CHECK (panel->selectedFiles().size() == 3, "#196: three files selected");
            const auto* addItem = item (panel->buildContextMenu(), "Add as Favorite");
            CHECK (addItem != nullptr && addItem->isEnabled, "#196: Media panel: Add as Favorite");
            panel->runContextMenuItem (MarkerFolderPanel::ctxAddFavorite);
            CHECK (app.favorites.entries().size() == 3 && app.favorites.isFavoriteFile (c),
                   "#196: the selected files are favorites");
            const auto* again = item (panel->buildContextMenu(), "Add as Favorite");
            CHECK (again != nullptr && ! again->isEnabled && again->isTicked, "#196: then ticked and greyed");
        }
    }
    {
        Application app (store);
        CHECK (app.favorites.entries().size() == 3, "#196: saved at once");
    }
    store.deleteFile();
    dir.deleteRecursively();
}
