// Issue #189: the user maps their own keyboard shortcuts to menu commands
// (Window > Keyboard Shortcuts..., like Visual Studio Code's editor): search a
// command, give it a key. The model is include/KeyBindings.h, the editor
// include/KeyBindingsEditor.h, the wiring MainWindow::setUserShortcut /
// shortcutRows / keyPressed / showUserKeysIn.
// SC_KEYS189_SNAPSHOT=<folder> writes a picture of the editor.
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, makeTempFile,
// persist_sineWav, scDeliverPostedMessages).

namespace keys189
{
    static const juce::String kPlaySpectral = "Transport > Play Spectral Selection";

    static juce::KeyPress keyOf (const juce::String& canonical)
    {
        return sc::toolbar::keyFromCanonical (canonical);
    }

    static const juce::PopupMenu::Item* findItem (const juce::PopupMenu& m, const juce::String& text)
    {
        for (juce::PopupMenu::MenuItemIterator it (m, true); it.next();)
            if (it.getItem().text.upToFirstOccurrenceOf ("\t", false, false).trim() == text)
                return &it.getItem();
        return nullptr;
    }
}

static void testKeyBindingsModel189()
{
    using sc::keys::Bindings;
    Bindings b;
    CHECK (b.empty() && b.keyFor ("Edit > Undo").isEmpty() && b.commandFor ("cmd+alt+p").isEmpty(),
           "#189 model: empty at first");
    b.set ("Transport > Play Spectral Selection", "cmd+alt+p");
    b.set ("Effects > Normalize...", "cmd+alt+n");
    CHECK (b.keyFor ("Transport > Play Spectral Selection") == "cmd+alt+p"
               && b.commandFor ("cmd+alt+n") == "Effects > Normalize...",
           "#189 model: a key per command, a command per key");
    b.set ("Transport > Play Spectral Selection", "cmd+alt+s");
    CHECK (b.all().size() == 2 && b.commandFor ("cmd+alt+p").isEmpty() && b.keyFor ("Transport > Play Spectral Selection") == "cmd+alt+s",
           "#189 model: a new key replaces the command's old one");
    b.set ("Selection > Lasso", "cmd+alt+n");
    CHECK (b.keyFor ("Effects > Normalize...").isEmpty() && b.commandFor ("cmd+alt+n") == "Selection > Lasso",
           "#189 model: a key given to another command leaves the first");
    const auto round = Bindings::parse (b.serialise());
    CHECK (round == b && round.all().size() == 2, "#189 model: saved and read back: " + b.serialise());
    b.set ("Selection > Lasso", {});
    CHECK (b.all().size() == 1 && b.keyFor ("Selection > Lasso").isEmpty(), "#189 model: \"\" takes the key away");
    CHECK (Bindings::parse ("not json").empty() && Bindings::parse ("[{\"command\":\"\",\"key\":\"x\"},{\"command\":\"A\"}]").empty(),
           "#189 model: broken text or entries give nothing");

    using sc::keys::matches;
    CHECK (matches ("", "Edit > Undo", {}) && matches ("play spec", "Transport > Play Spectral Selection", {})
               && matches ("SPECTRAL play", "Transport > Play Spectral Selection", {})
               && ! matches ("play record", "Transport > Play Spectral Selection", {}),
           "#189 search: every word, any order, any case");
    CHECK (matches ("ctrl+z", "Edit > Undo", { "Ctrl+Z" }) && matches ("undo ctrl", "Edit > Undo", { "Ctrl+Z" })
               && ! matches ("ctrl+y", "Edit > Undo", { "Ctrl+Z" }),
           "#189 search: by key too");
}

static void testUserShortcutsInApp189()
{
    using namespace keys189;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("keys189.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("keys189.wav");
    persist_sineWav (wav);
    {
        Application app (store);
        CHECK (app.openFile (wav), "#189: file open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "keys189"));
        win->setSize (1200, 800);

        // Window > Keyboard Shortcuts... is there.
        {
            const auto names = win->getMenuBarNames();
            const auto wm = win->getMenuForIndex (names.indexOf ("Window"), "Window");
            const auto* item = findItem (wm, "Keyboard Shortcuts...");
            CHECK (item != nullptr && item->isEnabled && item->itemID == MainWindow::WindowKeyboardShortcuts,
                   "#189: Window > Keyboard Shortcuts...");
        }

        // The rows: every menu command with its menu key; no recent / loaded file names.
        const auto rows = win->shortcutRows();
        const sc::keys::Row* play = nullptr;
        const sc::keys::Row* undo = nullptr;
        bool fileNames = false;
        for (const auto& r : rows)
        {
            if (r.command == kPlaySpectral) play = &r;
            if (r.command == "Edit > Undo") undo = &r;
            fileNames = fileNames || r.command.contains (wav.getFileName());
        }
        CHECK (play != nullptr && play->builtIn.isEmpty() && play->user.isEmpty(), "#189: Play Spectral Selection listed, no key");
        CHECK (undo != nullptr && undo->builtIn == sc::toolbar::displayText ("cmd+z"),
               "#189: Undo listed with its menu key: " + (undo != nullptr ? undo->builtIn : juce::String()));
        CHECK (! fileNames, "#189: the recent and loaded files' names are not commands");

        // Keys in use are refused, with what uses them.
        CHECK (win->setUserShortcut (kPlaySpectral, "cmd+z").contains ("Edit > Undo"), "#189: a menu's key is refused");
        CHECK (win->setUserShortcut (kPlaySpectral, "space").isNotEmpty(), "#189: a key of the main window is refused");
        CHECK (win->userShortcuts().empty(), "#189: nothing stored after a refusal");

        // Ryan's example: a key that toggles Play Spectral Selection.
        CHECK (win->setUserShortcut (kPlaySpectral, "cmd+alt+p").isEmpty()
                   && win->userShortcuts().keyFor (kPlaySpectral) == "cmd+alt+p",
               "#189: Ctrl+Alt+P given to Play Spectral Selection");
        CHECK (win->setUserShortcut (kPlaySpectral, "cmd+alt+p").isEmpty(), "#189: giving the same key again is fine");
        CHECK (win->setUserShortcut ("Selection > Lasso", "cmd+alt+p").contains (kPlaySpectral),
               "#189: another command cannot take it");
        CHECK (win->shortcutUsedBy ("cmd+alt+p").contains (kPlaySpectral), "#189: the custom buttons see it as used");

        // The menu shows the key.
        {
            const auto names = win->getMenuBarNames();
            const auto tm = win->getMenuForIndex (names.indexOf ("Transport"), "Transport");
            const auto* item = findItem (tm, "Play Spectral Selection");
            CHECK (item != nullptr && item->shortcutKeyDescription == sc::toolbar::displayText ("cmd+alt+p"),
                   "#189: the Transport menu shows the key: " + (item != nullptr ? item->shortcutKeyDescription : juce::String()));
        }

        // No spectral selection: the command is greyed, the key says so and changes nothing.
        CHECK (! app.hasSpectralSelection() && ! app.playSpectralSel, "#189: no spectral selection yet");
        CHECK (win->keyPressed (keyOf ("cmd+alt+p"), nullptr) && ! app.playSpectralSel,
               "#189: the key is taken, nothing toggled without a selection");
        CHECK (win->statusBarComp() == nullptr || win->statusBarComp()->getModeText().contains ("not available"),
               "#189: the status bar says why");

        // With one, the key toggles it on and off.
        if (auto* d = app.doc())
        {
            d->spectralSel.addRect (0.1, 0.5, 200.0, 2000.0, false, true);
            app.refreshSpectralSelectionUI();
        }
        CHECK (app.hasSpectralSelection(), "#189: a spectral selection");
        CHECK (win->keyPressed (keyOf ("cmd+alt+p"), nullptr) && app.playSpectralSel, "#189: the key turns it on");
        CHECK (win->keyPressed (keyOf ("cmd+alt+p"), nullptr) && ! app.playSpectralSel, "#189: and off");

        // Saved: a new window reads the keys back.
        win.reset();
        win.reset (new MainWindow (app, "keys189 again"));
        CHECK (win->userShortcuts().keyFor (kPlaySpectral) == "cmd+alt+p", "#189: the keys survive a restart");

        // Removed: the key is free again and does nothing of its own.
        CHECK (win->setUserShortcut (kPlaySpectral, {}).isEmpty() && win->userShortcuts().empty()
                   && win->shortcutUsedBy ("cmd+alt+p").isEmpty(),
               "#189: the key taken away");
        CHECK (win->keyPressed (keyOf ("cmd+alt+p"), nullptr) == false || ! app.playSpectralSel,
               "#189: the key no longer toggles");
        win.reset();
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#189: no JUCE assertion");
}

static void testShortcutsEditor189()
{
    using namespace keys189;
    const juce::File store = makeTempFile ("keys189_editor.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("keys189_editor.wav");
    persist_sineWav (wav);
    {
        Application app (store);
        CHECK (app.openFile (wav), "#189 editor: file open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "keys189 editor"));
        win->setSize (1200, 800);
        auto ed = win->createShortcutsEditor();
        ed->setSize (680, 440);
        const int all = ed->numShown();
        CHECK (all > 50, "#189 editor: every menu command listed: " + juce::String (all));

        // Search by words, then by key.
        ed->setQuery ("play spectral");
        bool found = false;
        for (int i = 0; i < ed->numShown(); ++i) found = found || ed->shownRow (i)->command == kPlaySpectral;
        CHECK (found && ed->numShown() < 5, "#189 editor: \"play spectral\" finds it: " + juce::String (ed->numShown()));
        ed->setQuery (sc::toolbar::displayText ("cmd+z"));
        found = false;
        for (int i = 0; i < ed->numShown(); ++i) found = found || ed->shownRow (i)->command == "Edit > Undo";
        CHECK (found, "#189 editor: a key finds its command");
        ed->setQuery ({});
        CHECK (ed->numShown() == all, "#189 editor: an empty search shows everything");

        // Nothing picked: Assign says what to do.
        CHECK (! ed->assignKey ("cmd+alt+j") && ed->statusText().contains ("Pick a command"), "#189 editor: pick a command first");

        // Pick, press, Enter.
        ed->setQuery ("play spectral");
        CHECK (ed->selectCommand (kPlaySpectral) && ed->selectedCommand() == kPlaySpectral, "#189 editor: command picked");
        ed->keyField().keyPressed (keyOf ("cmd+alt+j"));
        CHECK (ed->keyField().key == "cmd+alt+j", "#189 editor: the key field records the keys");
        CHECK (ed->assignKey (ed->keyField().key) && win->userShortcuts().keyFor (kPlaySpectral) == "cmd+alt+j"
                   && ed->keyField().key.isEmpty(),
               "#189 editor: Assign stores it: " + ed->statusText());
        CHECK (ed->statusText().startsWith (sc::toolbar::displayText ("cmd+alt+j") + " now runs"),
               "#189 editor: the status line names the key: " + ed->statusText());
        const auto* row = ed->shownRow (ed->table().getSelectedRow());
        CHECK (row != nullptr && row->command == kPlaySpectral && row->user == "cmd+alt+j",
               "#189 editor: the row shows the new key, still picked");

        // SC_KEYS189_SNAPSHOT=<folder>: a picture of the editor for a look.
        if (const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_KEYS189_SNAPSHOT", {}); dir.isNotEmpty())
        {
            ed->setQuery ("play");
            ed->selectCommand (kPlaySpectral);
            const auto img = ed->createComponentSnapshot (ed->getLocalBounds());
            juce::File (dir).createDirectory();
            juce::File f (juce::File (dir).getChildFile ("keys189_editor.png"));
            f.deleteFile();
            juce::FileOutputStream out (f);
            juce::PNGImageFormat().writeImageToStream (img, out);
        }

        // A key in use: refused, said in the status line.
        CHECK (! ed->assignKey ("cmd+z") && ed->statusText().contains ("Edit > Undo")
                   && win->userShortcuts().keyFor (kPlaySpectral) == "cmd+alt+j",
               "#189 editor: a key in use is refused: " + ed->statusText());

        // The search finds a command by the user's key.
        ed->setQuery ("cmd+alt+j");
        CHECK (ed->numShown() == 1 && ed->shownRow (0)->command == kPlaySpectral, "#189 editor: found by the user's key");

        // Remove Key.
        ed->selectCommand (kPlaySpectral);
        ed->removeKey();
        CHECK (win->userShortcuts().empty() && ed->statusText().contains ("no longer"), "#189 editor: Remove Key");

        // A binding for a command not in the menus now stays listed (to remove it).
        CHECK (win->setUserShortcut ("Effects > Some Effect Not There", "cmd+alt+u").isEmpty(), "#189 editor: a kept binding");
        ed->setQuery ({});
        ed->refresh();
        bool missing = false;
        for (int i = 0; i < ed->numShown(); ++i)
            if (ed->shownRow (i)->command == "Effects > Some Effect Not There") missing = ed->shownRow (i)->missing;
        CHECK (missing, "#189 editor: a command not in the menus is listed, marked");
        CHECK (win->keyPressed (keyOf ("cmd+alt+u"), nullptr), "#189: its key does nothing harmful");
        ed.reset();
        win.reset();
    }
    store.deleteFile();
    wav.deleteFile();
}
