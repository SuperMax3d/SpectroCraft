// Issue #257 (Max): F2 no longer adds a marker (F8 alone does); with a list
// focused it edits the selected item in place, as a slow second click does,
// in the first column (in the order shown) that can be edited.
// TableCellEditor::editSelection, MainWindow::editListSelection. Included by
// tests/UnitTests.cpp; uses its helpers (CHECK, writeWav, makeTempFile...).

// F2 on a list: the field opens on `row` / `col`; `text` is typed and kept.
static bool l257Rename (sc::ui::TableCellEditor& ed, int row, int col, const juce::String& text)
{
    if (! ed.editSelection () || ! ed.isEditing () || ed.editingRow () != row || ed.editingColumn () != col)
        return false;
    ed.field ().setText (text, false);
    ed.commit ();
    return ! ed.isEditing ();
}

static void testListsF2Edit257()
{
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("lists257.recent");
    store.deleteFile ();
    const juce::File wav = makeTempFile ("lists257.wav");
    writeWav (wav, 1, 8000.0, 32000, [] (int, int64_t, double) { return 0.25f; });   // 4 s
    {
        Application app (store);
        CHECK (app.openFile (wav), "#257: wav opened");
        auto* d = app.doc ();
        if (d == nullptr) { wav.deleteFile (); return; }

        // ---- Markers: Title first, even when it is empty -----------------------
        app.markers ().addRegionMarker (0.5, 1.0, "first");
        app.markers ().addPointMarker (2.0, "");
        app.markers ().addPointMarker (3.0, "third");
        {
            MarkerListPanel mp (app);
            mp.setSize (360, 420);
            mp.setShowMultipleLines (true);
            mp.refresh ();
            auto& ed = mp.cellEditor ();
            CHECK (! ed.editSelection () && ! ed.isEditing (), "#257: nothing selected: F2 opens nothing");
            mp.selectRow (0);
            CHECK (ed.editSelection () && ed.isEditing () && ed.editingColumn () == 1 && ed.field ().getText () == "first",
                   "#257: F2 opens the selected marker's Title with its text");
            CHECK (ed.editSelection () && ed.isEditing () && ed.editingColumn () == 1,
                   "#257: F2 again keeps the open field");
            ed.cancel ();
            CHECK (l257Rename (ed, 0, 1, "renamed") && app.markers ().markers ()[0].name == "renamed",
                   "#257: F2, typing and Enter rename the marker");
            mp.selectRow (1);
            CHECK (l257Rename (ed, 1, 1, "named now") && app.markers ().markers ()[1].name == "named now",
                   "#257: a marker without a title gets one (its Title, not its Begin)");

            // Two markers selected: no single item to edit.
            mp.listTable ().selectRangeOfRows (0, 1);
            CHECK (! ed.editSelection () && ! ed.isEditing (), "#257: two selected markers: F2 opens nothing");

            // The first column in the order shown: Comment dragged to the front.
            mp.selectRow (0);
            mp.listTable ().getHeader ().moveColumn (4, 0);
            CHECK (l257Rename (ed, 0, 4, "a note") && app.markers ().markers ()[0].comment == "a note",
                   "#257: the first column shown is the one edited");
            mp.listTable ().getHeader ().moveColumn (4, 3);

            // A marker shown on two rows (#161, a two-line comment): its rows
            // together are the selection.
            app.markers ().setComment (app.markers ().markers ()[2].id, "line one\nline two");
            mp.refresh ();
            mp.selectRow (2);
            auto& table = mp.listTable ();
            const int firstRow = table.getSelectedRow (0);
            CHECK (table.getNumSelectedRows () == 2, "#257: the marker takes two rows: "
                                                         + juce::String (table.getNumSelectedRows ()));
            CHECK (ed.editSelection () && ed.isEditing () && ed.editingRow () == firstRow && ed.editingColumn () == 1
                       && ed.field ().getText () == "third",
                   "#257: F2 edits a marker shown on several rows, on its first row");
            ed.field ().setText ("third renamed", false);
            ed.commit ();
            CHECK (app.markers ().markers ()[2].name == "third renamed", "#257: ...and renames it");
            // ...and its slow second click works too (it waited for one row alone).
            mp.refresh ();
            mp.selectRow (2);
            CHECK (table.getNumSelectedRows () == 2, "#257: still two rows");
            ed.cellClicked (table.getSelectedRow (0), 1, l94Click (table, juce::Time::getCurrentTime ()));
            CHECK (ed.isPending (), "#257: a slow second click on a marker shown on two rows edits it");
            ed.cellDoubleClicked ();
        }

        // ---- Selection: Name -----------------------------------------------------
        {
            SpectralSelection sa;
            sa.addRect (1.0, 2.0, 0.0, 4000.0, false);
            SavedSpectralSelection saved;
            saved.name = "A";
            saved.data = sa;
            d->savedSelections.push_back (saved);
            SelectionPanel sp (app);
            sp.setSize (300, 240);
            sp.refresh ();
            sp.listTable ().selectRow (0);
            CHECK (l257Rename (sp.cellEditor (), 0, 1, "Hum") && d->savedSelections[0].name == "Hum",
                   "#257: F2 renames a stored selection (Name)");
        }

        // ---- Drawing: Comment (Show and Type cannot be edited), a group's name --------
        {
            DrawingItem r1;
            r1.kind = DrawingItem::Kind::Rectangle;
            r1.t0 = 1.0; r1.f0 = 50.0; r1.t1 = 1.2; r1.f1 = 80.0;
            app.addDrawing (r1);
            app.addDrawing (r1);
            DrawingPanel dp (app);
            dp.setSize (300, 240);
            dp.refresh ();
            dp.listTable ().selectRow (0);
            CHECK (l257Rename (dp.cellEditor (), 0, 3, "the hum") && d->drawings[0].comment == "the hum",
                   "#257: F2 on a drawing edits its Comment");
            app.groupDrawings ({ 0, 1 });
            dp.refresh ();
            int groupRow = -1;
            for (int r = 0; r < dp.numListRows (); ++r)
                if (dp.groupOfRow (r) != 0) { groupRow = r; break; }
            CHECK (groupRow >= 0, "#257: a group row");
            if (groupRow >= 0)
            {
                dp.listTable ().selectRow (groupRow);
                CHECK (l257Rename (dp.cellEditor (), groupRow, 2, "Group F2")
                           && d->drawingGroups.nameOf (dp.groupOfRow (groupRow)) == "Group F2",
                       "#257: F2 on a group's row renames the group");
            }
        }

        // ---- Tables: Name (after the eye and the colour) -------------------------------
        {
            std::string err;
            CHECK (app.addTableFromCsv ("T", "t,v\n0,1\n1,2\n", &err), "#257: a table " + juce::String (err));
            TablesPanel tp (app);
            tp.setSize (320, 260);
            tp.refresh ();
            tp.listTable ().selectRow (0);
            CHECK (l257Rename (tp.cellEditor (), 0, 3, "Speed log") && d->tables[0].name == "Speed log",
                   "#257: F2 renames a table (Name, not Show or Colour)");
        }

        // ---- Transcription: the first column that can be edited (Start) ------------------
#if defined(SC_ENABLE_AI) && SC_ENABLE_AI
        {
            d->setTranscription ({ { 0.1, 0.5, "hello" }, { 1.0, 1.4, "world" } });
            TranscriptionPanel tp (app);
            tp.setSize (320, 300);
            tp.refresh ();
            tp.listTable ().selectRow (1);
            auto& ed = tp.cellEditor ();
            CHECK (ed.editSelection () && ed.editingRow () == 1 && ed.editingColumn () == 2,
                   "#257: F2 on a segment edits its Start (# cannot be edited)");
            ed.cancel ();
        }
#endif

        // ---- The main window: F2 goes to the focused list, F8 adds a marker -------------
        {
            std::unique_ptr<MainWindow> win (new MainWindow (app, "lists257"));
            win->setSize (1200, 800);
            auto* mp = win->markersPanelComp ();
            CHECK (mp != nullptr, "#257: the Markers panel");
            if (mp != nullptr)
            {
                mp->refresh ();
                const size_t before = app.markers ().count ();
                win->keyPressed (juce::KeyPress (juce::KeyPress::F2Key), nullptr);
                CHECK (app.markers ().count () == before, "#257: F2 no longer adds a marker");
                CHECK (win->keyPressed (juce::KeyPress (juce::KeyPress::F8Key), nullptr)
                           && app.markers ().count () == before + 1,
                       "#257: F8 still adds a marker");
                mp->refresh ();
                mp->selectRow (0);
                auto& table = mp->listTable ();
                CHECK (! win->editListSelection (win->spectralViewComp ()) && ! mp->cellEditor ().isEditing (),
                       "#257: the focus outside the lists: F2 edits nothing");
                CHECK (! win->editListSelection (nullptr), "#257: no focus: F2 edits nothing");
                // The focus is on the list itself or on one of its parts (its viewport).
                juce::Component* part = table.getViewport ();
                CHECK (part != nullptr && win->editListSelection (part) && mp->cellEditor ().isEditing ()
                           && mp->cellEditor ().editingColumn () == 1,
                       "#257: the focus in the Markers list: F2 edits the selected marker's first column");
                mp->cellEditor ().cancel ();
                if (auto* tp = win->tablesPanelComp (); tp != nullptr)
                {
                    tp->refresh ();
                    tp->listTable ().selectRow (0);
                    CHECK (win->editListSelection (&tp->listTable ()) && tp->cellEditor ().isEditing ()
                               && tp->cellEditor ().editingColumn () == 3 && ! mp->cellEditor ().isEditing (),
                           "#257: the focus in the Tables list: F2 edits that list, not another one");
                    tp->cellEditor ().cancel ();
                }
                if (auto* sp = win->selectionPanelComp (); sp != nullptr)
                {
                    sp->refresh ();
                    sp->listTable ().selectRow (0);
                    CHECK (win->editListSelection (&sp->listTable ()) && sp->cellEditor ().editingColumn () == 1,
                           "#257: the focus in the Selection list: F2 edits its Name");
                    sp->cellEditor ().cancel ();
                }
            }
            CHECK (win->shortcutUsedBy ("f2").isNotEmpty () && ! win->shortcutUsedBy ("f2").containsIgnoreCase ("marker"),
                   "#257: F2 stays the main window's key, no longer Add Marker: " + win->shortcutUsedBy ("f2"));
            CHECK (win->shortcutUsedBy ("f8") == "Add Marker", "#257: F8 is Add Marker");
            win.reset ();
        }
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#257: no JUCE assertion");
    wav.deleteFile ();
    store.deleteFile ();
}
