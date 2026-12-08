// Issue #164 (the Media panel): the Titles / Comments / Transcriptions field's
// options chevron sits on its right, and right-clicking the column titles
// shows only the header's own menu (show or hide the columns) - the panel's
// right-click menu used to open as well. Every list that listens to its
// table's mouse events skips the header through sc::ui::isOnTableHeader.
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, persist_sineWav,
// scPumpUntil...).

namespace media164
{
    static juce::TableListBox* firstTable (juce::Component& c)
    {
        if (auto* t = dynamic_cast<juce::TableListBox*> (&c))
            return t;
        for (auto* child : c.getChildren ())
            if (auto* t = firstTable (*child))
                return t;
        return nullptr;
    }

    static juce::MouseEvent rightClick (juce::Component& on)
    {
        const juce::Point<float> p { 12.0f, 6.0f };
        const auto now = juce::Time::getCurrentTime ();
        return juce::MouseEvent (juce::Desktop::getInstance ().getMainMouseSource (), p,
                                 juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier),
                                 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &on, &on, now, p, now, 1, false);
    }
}

static void testMediaPanel164()
{
    const juce::File dir = scTestTempDir ().getChildFile ("sc_test_media_164");
    dir.deleteRecursively ();
    dir.createDirectory ();
    for (const auto* name : { "alpha.wav", "beta.wav" })
        persist_sineWav (dir.getChildFile (name));

    const juce::File store = makeTempFile ("media164.recent");
    store.deleteFile ();
    {
        Application app (store);
        MarkerFolderPanel panel (app);
        panel.setSize (780, 460);

        // The search options' chevron, right of the field, on its line.
        const auto field = panel.searchField ().getBounds ();
        const auto chev = panel.searchOptionsButton ().getBounds ();
        CHECK (field.getRight () <= chev.getX () && chev.getCentreY () == field.getCentreY (),
               "#164: the search chevron is right of the Titles / Comments / Transcriptions field");
        CHECK (chev.getRight () == panel.fileField ().getRight () && field.getX () == panel.fileField ().getX (),
               "#164: the field and its chevron span the File name field's width");

        panel.setFolder (dir);
        panel.scanNow ();
        CHECK (panel.numResultRows () == 2, "#164: two files: " + juce::String (panel.numResultRows ()));

        int menus = 0;
        juce::String lastMenu;
        panel.contextMenuForTests = [&] (const juce::PopupMenu& m)
        {
            ++menus;
            lastMenu = m.getNumItems () > 0 ? juce::String ("items") : juce::String ("empty");
        };

        // The column titles: only the header's own menu (the panel opens none).
        auto& table = panel.resultsTable ();
        auto& header = table.getHeader ();
        auto& asComponent = static_cast<juce::Component&> (panel);
        asComponent.mouseDown (media164::rightClick (header));
        CHECK (menus == 0, "#164: right-clicking the column titles opens no panel menu: " + juce::String (menus));
        CHECK (header.isPopupMenuActive (), "#164: the header keeps its menu that shows or hides the columns");
        for (auto* c : header.getChildren ())
            asComponent.mouseDown (media164::rightClick (*c));
        CHECK (menus == 0, "#164: nor on a column title's own component");

        // The rows still open the panel's menu, from a row or from the list's body.
        auto* rowComp = table.getComponentForRowNumber (0);
        CHECK (rowComp != nullptr, "#164: the first row is shown");
        if (rowComp != nullptr)
        {
            asComponent.mouseDown (media164::rightClick (*rowComp));
            CHECK (menus == 1 && lastMenu == "items", "#164: right-clicking a row opens the panel's menu: "
                                                          + juce::String (menus));
            CHECK (table.getNumSelectedRows () == 1 && table.isRowSelected (0), "#164: the row under the mouse is selected");
        }
        if (auto* vp = table.getViewport ())
        {
            asComponent.mouseDown (media164::rightClick (*vp));
            CHECK (menus == 2, "#164: from the list's body too: " + juce::String (menus));
        }
        panel.contextMenuForTests = nullptr;
    }
    store.deleteFile ();
    dir.deleteRecursively ();
}

// sc::ui::isOnTableHeader on the real table of each list whose panel shows a
// right-click menu from its table's mouse events.
static void testListHeadersRightClick164()
{
    CHECK (! sc::ui::isOnTableHeader (juce::TableListBox (), nullptr), "#164: no component, not the header");

    const juce::File store = makeTempFile ("lists164.recent");
    store.deleteFile ();
    {
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "lists 164"));
        win->setSize (1200, 800);
        for (const auto* id : { "markersfolder", "markers", "transcription", "selection", "drawing", "tables", "actions" })
        {
            auto* panel = win->panelForId (id);
            auto* table = panel != nullptr ? media164::firstTable (*panel) : nullptr;
            CHECK (table != nullptr, juce::String ("#164: the ") + id + " panel's list");
            if (table == nullptr)
                continue;
            auto& header = table->getHeader ();
            bool columnsOk = true;
            for (auto* c : header.getChildren ())
                columnsOk = columnsOk && sc::ui::isOnTableHeader (*table, c);
            CHECK (sc::ui::isOnTableHeader (*table, &header) && columnsOk,
                   juce::String ("#164: the ") + id + " list's column titles are its header");
            CHECK (! sc::ui::isOnTableHeader (*table, table) && ! sc::ui::isOnTableHeader (*table, table->getViewport ())
                       && ! sc::ui::isOnTableHeader (*table, panel),
                   juce::String ("#164: the ") + id + " list's rows and empty area are not its header");
            CHECK (header.isPopupMenuActive (), juce::String ("#164: the ") + id + " list's header has its column menu");
        }
        win->saveChoiceForTests = [] (const juce::String&) { return MainWindow::SaveChoice::discard; };
        win.reset ();
    }
    store.deleteFile ();
}
