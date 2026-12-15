// Issues #262 and #264 (Max): the Markers and Selection panels end with the
// same strip: Add Marker (F8) / Add Selection (Shift+F8), then a search field
// that keeps the entries whose text matches (the Media panel's operators);
// Delete, Folder... and Recall are gone; the chevron stays in the Markers
// panel only. The strip never overlaps the list, folded or not (#262). The
// AI control calls a marker's title "title" (#262; "name" still accepted).
// Included by tests/UnitTests.cpp after control.inc.

namespace lists262
{
    static juce::var call (Application& app, const juce::String& cmd, const juce::String& json)
    {
        sc::control::InvokeOptions io;
        io.source = "test";
        return sc::control::CommandRegistry::instance().invoke (app, cmd, juce::JSON::parse (json), {}, io);
    }

    static juce::StringArray buttonTexts (juce::Component& c)
    {
        juce::StringArray out;
        for (auto* child : c.getChildren())
            if (auto* b = dynamic_cast<juce::Button*> (child))
                out.add (b->getButtonText());
        return out;
    }

    static juce::StringArray markerTitles (MarkerListPanel& mp, Application& app)
    {
        juce::StringArray out;
        auto& t = mp.listTable();
        mp.refresh();
        for (int r = 0; r < t.getListBoxModel()->getNumRows(); ++r)
            if (mp.lineRows().lineOfRow (r) == 0)
                out.add (app.markers().markers()[(size_t) mp.lineRows().itemOfRow (r)].name);
        return out;
    }
}

static void testMarkersStripAndSearch262()
{
    using namespace lists262;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("lists262.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("lists262.wav");
    writeWav (wav, 1, 8000.0, 8000 * 6, [] (int, int64_t, double) { return 0.2f; });   // 6 s
    {
        Application app (store);
        CHECK (app.openFile (wav), "#262: wav opened");
        auto& mm = app.markers();
        mm.addPointMarker (1.0, "Door slam");
        mm.setComment (mm.markers()[0].id, "kitchen");
        mm.addRegionMarker (2.0, 3.0, "Engine");
        mm.addPointMarker (4.0, "Door bell");
        mm.setComment (mm.markers()[2].id, "front\nporch");

        MarkerListPanel mp (app);
        mp.setShowMultipleLines (true);
        for (const bool folded : { false, true })
        {
            mp.setDetailsCollapsed (folded);
            mp.setSize (360, 460);
            mp.resized();
            const juce::String how = folded ? " (folded)" : " (unfolded)";
            auto& add = mp.addMarkerButton();
            auto& search = mp.searchField();
            auto& chevron = mp.detailsToggle();
            CHECK (add.getButtonText() == "Add Marker (F8)" && search.isVisible() && chevron.isVisible(),
                   "#264: Add Marker (F8), the search field and the chevron" + how);
            CHECK (search.getX() > add.getRight() && chevron.getX() > search.getRight()
                       && search.getBounds().getCentreY() == add.getBounds().getCentreY()
                       && std::abs (chevron.getBounds().getCentreY() - add.getBounds().getCentreY()) <= 1,
                   "#264: in one row: button, field, chevron" + how);
            CHECK (mp.listTable().getBottom() < add.getY() && mp.listTable().getBottom() < chevron.getY()
                       && mp.listTable().getBottom() < search.getY(),
                   "#262: the strip does not overlap the list" + how + ": list bottom "
                       + juce::String (mp.listTable().getBottom()) + ", strip top " + juce::String (add.getY()));
            CHECK (mp.getLocalBounds().contains (search.getBounds()) && mp.getLocalBounds().contains (chevron.getBounds()),
                   "#264: inside the panel" + how);
            // SC_LISTS262_SNAPSHOT=<folder>: pictures of the panel.
            if (const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_LISTS262_SNAPSHOT", {}); dir.isNotEmpty())
            {
                juce::File (dir).createDirectory();
                const auto img = mp.createComponentSnapshot (mp.getLocalBounds());
                juce::FileOutputStream os (juce::File (dir).getChildFile (folded ? "markers-folded.png" : "markers.png"));
                if (os.openedOk()) { os.setPosition (0); os.truncate(); juce::PNGImageFormat().writeImageToStream (img, os); }
            }
        }
        mp.setDetailsCollapsed (false);
        const auto buttons = buttonTexts (mp);
        CHECK (! buttons.contains ("Delete") && ! buttons.contains ("Folder..."),
               "#262 / #264: no Delete, no Folder... button: " + buttons.joinIntoString (", "));
        // A narrow panel keeps the chevron inside.
        mp.setSize (170, 460);
        CHECK (mp.getLocalBounds().contains (mp.detailsToggle().getBounds()) && mp.searchField().getWidth() >= 0,
               "#264: a narrow panel keeps the chevron");
        mp.setSize (360, 460);

        // The search: titles and comments, operators, case left aside.
        CHECK (markerTitles (mp, app) == juce::StringArray ({ "Door slam", "Engine", "Door bell" }), "#262: every marker");
        mp.selectRow (0);
        mp.setSearchText ("door");
        CHECK (markerTitles (mp, app) == juce::StringArray ({ "Door slam", "Door bell" }), "#262: \"door\" keeps two");
        CHECK (mp.selectedRowIndices() == std::vector<int> { 0 }, "#262: the selected marker stays selected");
        mp.setSearchText ("door && !bell");
        CHECK (markerTitles (mp, app) == juce::StringArray ({ "Door slam" }), "#262: AND / NOT");
        mp.setSearchText ("KITCHEN || porch");
        CHECK (markerTitles (mp, app) == juce::StringArray ({ "Door slam", "Door bell" }), "#262: comments, OR, any case");
        CHECK (mp.listTable().getListBoxModel()->getNumRows() == 3, "#262: Door bell keeps its two lines");
        mp.setSearchText ("engine");
        CHECK (markerTitles (mp, app) == juce::StringArray ({ "Engine" }) && mp.selectedRowIndices().empty()
                   && mp.primaryRow() == -1,
               "#262: a hidden marker leaves the selection");
        mp.selectRow (1);
        CHECK (mp.selectedRowIndices() == std::vector<int> { 1 }, "#262: the shown one is selected");
        // Find (Ctrl+F) stays within the shown markers.
        mp.setFindQuery ("door");
        CHECK (! mp.findNext(), "#262: Find does not pick a hidden marker");
        // Esc clears the field.
        mp.searchField().keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
        scPumpUntil ([&] { return mp.searchField().getText().isEmpty(); });   // JUCE posts the key's message
        CHECK (mp.searchField().getText().isEmpty() && markerTitles (mp, app).size() == 3, "#262: Esc clears the search");

        // Add Marker with a search that would hide the new marker: the search goes.
        mp.setSearchText ("engine");
        app.setSelection ({});
        app.setPlayhead (5.0);
        mp.addMarkerButton().triggerClick();
        scPumpUntil ([&] { return mm.count() == 4; });
        CHECK (mm.count() == 4 && mp.searchField().getText().isEmpty() && markerTitles (mp, app).size() == 4,
               "#262: a new marker the search would hide clears the search");
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#262: no JUCE assertion (Markers)");
}

static void testSelectionStripAndSearch264()
{
    using namespace lists262;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("lists264.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("lists264.wav");
    writeWav (wav, 1, 8000.0, 8000 * 4, [] (int, int64_t n, double) { return (float) (0.3 * std::sin ((double) n * 0.2)); });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#264: wav opened");
        auto* d = app.doc();
        if (d == nullptr) { wav.deleteFile(); return; }
        auto storeOne = [&] (const juce::String& name, const juce::String& comment, double t0)
        {
            SavedSpectralSelection s;
            s.name = name;
            s.comment = comment;
            s.data.addRect (t0, t0 + 0.5, 100.0, 900.0, false);
            d->addSavedSelection (std::move (s));
        };
        storeOne ("Hum", "mains", 0.2);
        storeOne ("Whistle", "", 1.0);
        storeOne ("Click", "mains too", 2.0);
        storeOne ("Tone", "", 3.0);
        app.groupSavedSelections ({ 1, 3 });
        app.renameSelectionGroup (d->savedSelections[1].group, "Tonal");

        SelectionPanel sp (app);
        sp.setSize (320, 300);
        sp.refresh();
        auto& add = sp.addSelectionButton();
        auto& search = sp.searchField();
        CHECK (add.getButtonText() == "Add Selection (Shift+F8)" && search.isVisible()
                   && search.getX() > add.getRight() && search.getBounds().getCentreY() == add.getBounds().getCentreY(),
               "#264: Add Selection (Shift+F8), then the search field");
        CHECK (sp.listTable().getBottom() < add.getY(), "#264: the strip does not overlap the list");
        if (const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_LISTS262_SNAPSHOT", {}); dir.isNotEmpty())
        {
            juce::File (dir).createDirectory();
            const auto img = sp.createComponentSnapshot (sp.getLocalBounds());
            juce::FileOutputStream os (juce::File (dir).getChildFile ("selection.png"));
            if (os.openedOk()) { os.setPosition (0); os.truncate(); juce::PNGImageFormat().writeImageToStream (img, os); }
        }
        const auto buttons = buttonTexts (sp);
        CHECK (buttons == juce::StringArray ({ "Add Selection (Shift+F8)" }), "#264: no Recall, no Delete: " + buttons.joinIntoString (", "));

        auto names = [&]
        {
            juce::StringArray out;
            for (int r = 0; r < sp.numListRows(); ++r)
            {
                const auto row = sp.listRow (r);
                out.add (row.item >= 0 ? d->savedSelections[(size_t) row.item].name : "[" + d->selectionGroups.nameOf (row.group) + "]");
            }
            return out;
        };
        CHECK (names() == juce::StringArray ({ "Hum", "[Tonal]", "Whistle", "Tone", "Click" }), "#264: every row: " + names().joinIntoString (", "));
        sp.setSearchText ("mains");
        CHECK (names() == juce::StringArray ({ "Hum", "Click" }), "#264: comments match: " + names().joinIntoString (", "));
        sp.setSearchText ("tone");
        CHECK (names() == juce::StringArray ({ "[Tonal]", "Tone" }),
               "#264: a member shows with its group's row, not the others: " + names().joinIntoString (", "));
        sp.setSearchText ("tonal");
        CHECK (names() == juce::StringArray ({ "[Tonal]", "Whistle", "Tone" }),
               "#264: a group whose name matches shows all its selections: " + names().joinIntoString (", "));
        sp.setSearchText ("whistle");
        CHECK (names() == juce::StringArray ({ "[Tonal]", "Whistle" }), "#264: a member shows with its group's row: " + names().joinIntoString (", "));
        sp.setSearchText ("hum || click");
        CHECK (names() == juce::StringArray ({ "Hum", "Click" }), "#264: OR");
        sp.listTable().selectRow (1);   // Click
        CHECK (d->spectralSel.count() == 1 && std::abs (d->spectralSel.shapes()[0].t0 - 2.0) < 1e-9,
               "#264: a click on a shown row recalls it (no Recall button needed)");
        sp.setSearchText ("click");
        CHECK (sp.selectedRowIndices() == std::vector<int> { 0 } && sp.itemOfRow (0) == 2, "#264: the selection follows its row");

        // Add Selection with a search that would hide it: the search goes.
        app.setSelectionTool (SpectralSelMode::TimeRange);
        app.setSelection ({ 0.5, 1.5 });
        add.triggerClick();
        scPumpUntil ([&] { return d->savedSelections.size() == 5; });
        CHECK (d->savedSelections.size() == 5 && search.getText().isEmpty() && sp.numListRows() == 6,
               "#264: a new selection the search would hide clears the search");
        sp.setSearchText ({});
    }
    {
        // Shift+F8 in the main window stores the selection; the key is taken.
        Application app (store);
        CHECK (app.openFile (wav), "#264: wav opened (window)");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "lists264"));
        win->setSize (1200, 800);
        win->resized();
        auto* d = app.doc();
        const size_t before = d != nullptr ? d->savedSelections.size() : 0;
        app.setSelection ({ 1.0, 2.0 });
        CHECK (win->keyPressed (juce::KeyPress (juce::KeyPress::F8Key, juce::ModifierKeys::shiftModifier, 0), nullptr)
                   && d != nullptr && d->savedSelections.size() == before + 1,
               "#264: Shift+F8 stores the selection");
        CHECK (win->shortcutUsedBy ("shift+f8").isNotEmpty(), "#264: Shift+F8 is reserved");
        win.reset();
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#264: no JUCE assertion (Selection)");
}

static void testMarkerTitleInAiControl262()
{
    using namespace lists262;
    Application app;
    const juce::File wav = ctlMakeWav ("lists262_ai.wav", 1, 8000.0, 16000);
    CHECK (app.openFile (wav), "#262: open (AI control)");
    auto r = call (app, "markers.add", R"({"title":"Knock","start":0.5})");
    CHECK (ctlOk (r) && app.markers().count() == 1 && app.markers().markers()[0].name == "Knock", "#262: markers.add {title}");
    r = call (app, "markers.add", R"({"name":"Older","start":1.0})");
    CHECK (ctlOk (r) && app.markers().markers()[1].name == "Older", "#262: markers.add {name} still works");
    r = call (app, "markers.update", R"({"index":0,"title":"Knock twice"})");
    CHECK (ctlOk (r) && app.markers().markers()[0].name == "Knock twice", "#262: markers.update {title}");
    CHECK (ctlCode (call (app, "markers.update", R"({"index":0,"title":"  "})")) == "invalid_params",
           "#262: an empty title is refused");
    const auto list = ctlResult (call (app, "markers.list", "{}"))["markers"];
    CHECK (list.size() == 2 && list[0]["title"].toString() == "Knock twice" && list[0]["name"].toString() == "Knock twice",
           "#262: markers.list gives the title (and name, for older clients)");
    wav.deleteFile();
}
