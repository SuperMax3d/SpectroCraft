// Issue #94: the Markers panel's fold chevron, editing list cells in place
// by a slow second click (Markers, Transcription, Selection, Drawing,
// Tables), and DEL in every list. Included by tests/UnitTests.cpp; uses its
// helpers (CHECK, writeWav, makeTempFile...).

// A click as JUCE delivers it on the release of an already-selected row:
// pressed after `after`, released later.
static juce::MouseEvent l94Click (juce::Component& c, juce::Time after, juce::ModifierKeys mods = {}, int clicks = 1)
{
    const juce::Time down = after + juce::RelativeTime::milliseconds (50);
    const juce::Time up = down + juce::RelativeTime::milliseconds (80);
    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), { 5.0f, 5.0f }, mods,
                             0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, up, { 5.0f, 5.0f }, down, clicks, false);
}

// Opens the cell's field the way a slow second click does and types `text`.
static bool l94Edit (sc::ui::TableCellEditor& ed, juce::TableListBox& table, int row, int col, const juce::String& text)
{
    ed.cellClicked (row, col, l94Click (table, juce::Time::getCurrentTime()));
    if (! ed.isPending ())
        return false;
    ed.firePending ();
    if (! ed.isEditing () || ed.editingRow () != row || ed.editingColumn () != col)
        return false;
    ed.field ().setText (text, false);
    ed.commit ();
    return ! ed.isEditing ();
}

static void testListsInPlaceEditing()
{
    const juce::File store = makeTempFile ("lists94.recent");
    store.deleteFile ();
    const juce::File wav = makeTempFile ("lists94.wav");
    writeWav (wav, 1, 8000.0, 32000, [] (int, int64_t, double) { return 0.25f; });   // 4 s
    Application app (store);
    CHECK (app.openFile (wav), "#94: wav opened");
    auto* d = app.doc ();
    if (d == nullptr) { wav.deleteFile (); return; }
    const juce::KeyPress del (juce::KeyPress::deleteKey);

    // ---- The slow-click rules (on the Markers list) -------------------------
    app.markers ().addRegionMarker (0.5, 1.0, "first");
    app.markers ().addPointMarker (2.0, "second");
    {
        MarkerListPanel mp (app);
        mp.setSize (320, 420);
        mp.refresh ();
        auto& table = mp.listTable ();
        auto& ed = mp.cellEditor ();
        mp.selectRow (0);
        const juce::Time now = juce::Time::getCurrentTime ();

        // The click that selected the row (cellClicked from the press: same
        // press and event time) is not a rename.
        ed.cellClicked (0, 1, mkMouse (table, 5, 5, {}, 1));
        CHECK (! ed.isPending (), "#94: the selecting click does not edit");
        // A double-click never edits.
        ed.cellClicked (0, 1, l94Click (table, now));
        CHECK (ed.isPending (), "#94: a slow second click waits for the double-click delay");
        ed.cellDoubleClicked ();
        CHECK (! ed.isPending (), "#94: ...and a double-click cancels it");
        ed.cellClicked (0, 1, l94Click (table, now, {}, 2));
        CHECK (! ed.isPending (), "#94: the second click of a double-click does not edit");
        // Modifiers, another row, or a selection changed during the click: no edit.
        ed.cellClicked (0, 1, l94Click (table, now, juce::ModifierKeys::shiftModifier));
        CHECK (! ed.isPending (), "#94: Shift+click does not edit");
        ed.cellClicked (1, 1, l94Click (table, now));
        CHECK (! ed.isPending (), "#94: a row that is not the selected one does not edit");
        ed.cellClicked (0, 1, l94Click (table, now - juce::RelativeTime::seconds (5.0)));
        CHECK (! ed.isPending (), "#94: a selection made during the click does not edit");
        CHECK (sc::ui::TableCellEditor::delayMs () >= 500, "#94: the delay is at least the double-click time");

        // Esc keeps the old text.
        ed.cellClicked (0, 1, l94Click (table, juce::Time::getCurrentTime ()));
        ed.firePending ();
        CHECK (ed.isEditing () && ed.field ().getText () == "first" && ed.field ().isVisible (),
               "#94: the field opens over the cell with its text");
        ed.field ().setText ("changed", false);
        ed.cancel ();
        CHECK (app.markers ().markers ()[0].name == "first" && ! ed.field ().isVisible (), "#94: Esc cancels");

        // Markers: Title, Begin, End, Comment.
        CHECK (l94Edit (ed, table, 0, 1, "renamed"), "#94: marker title edited");
        CHECK (app.markers ().markers ()[0].name == "renamed", "#94: the marker is renamed");
        CHECK (l94Edit (ed, table, 0, 4, "a note"), "#94: marker comment edited");
        CHECK (app.markers ().markers ()[0].comment == "a note", "#94: the comment is set");
        CHECK (l94Edit (ed, table, 0, 2, "0.25"), "#94: marker begin edited");
        CHECK (std::abs (app.markers ().markers ()[0].start - 0.25) < 1e-6, "#94: the marker moved");
        CHECK (l94Edit (ed, table, 0, 3, "1.5"), "#94: marker end edited");
        CHECK (std::abs (app.markers ().markers ()[0].end - 1.5) < 1e-6, "#94: the region ends there");
        CHECK (l94Edit (ed, table, 0, 2, "not a time"), "#94: a bad time closes the field");
        CHECK (std::abs (app.markers ().markers ()[0].start - 0.25) < 1e-6, "#94: ...and changes nothing");

        // The fold chevron.
        juce::Component* titleEd = nullptr;
        for (auto* c : mp.getChildren ())
            if (c->getName () == "marker-title-edit") titleEd = c;
        CHECK (titleEd != nullptr && titleEd->isVisible (), "#94: the fields show at first");
        const int listH = table.getHeight ();
        mp.setDetailsCollapsed (true);
        CHECK (mp.detailsCollapsed () && titleEd != nullptr && ! titleEd->isVisible (), "#94: folded: the fields hide");
        CHECK (table.getHeight () > listH + 60, "#94: ...and the list takes their room");
        CHECK (mp.detailsToggle ().isVisible () && ! mp.detailsToggle ().getBounds ().isEmpty ()
                   && mp.detailsToggle ().getX () > mp.getWidth () / 2 - 40,
               "#94: the chevron sits after the buttons: " + mp.detailsToggle ().getBounds ().toString ());
    }
    {
        MarkerListPanel again (app);
        CHECK (again.detailsCollapsed (), "#94: the folded state is remembered");
        again.setDetailsCollapsed (false);
    }

    // ---- Transcription: Start, End, Text; DEL ----------------------------------
#if defined(SC_ENABLE_AI) && SC_ENABLE_AI
    {
        d->setTranscription ({ { 0.1, 0.5, "hello" }, { 1.0, 1.4, "world" } });
        TranscriptionPanel tp (app);
        tp.setSize (320, 300);
        tp.refresh ();
        auto& table = tp.listTable ();
        table.selectRow (0);
        CHECK (l94Edit (tp.cellEditor (), table, 0, 4, "hi there"), "#94: segment text edited");
        CHECK (d->sctt.segments[0].text == "hi there", "#94: the segment text changed");
        table.selectRow (0);
        CHECK (l94Edit (tp.cellEditor (), table, 0, 3, "0.75"), "#94: segment end edited");
        CHECK (std::abs (d->sctt.segments[0].endSec - 0.75) < 1e-6, "#94: the segment ends there");
        table.selectRow (1);
        CHECK (table.keyPressed (del), "#94: DEL is taken by the transcription list");
        CHECK (d->sctt.segments.size () == 1 && d->sctt.segments[0].text == "hi there",
               "#94: DEL removes the selected segment (it did nothing before)");
    }
#endif

    // ---- Selection: Name, Comment -----------------------------------------------
    {
        SpectralSelection sa;
        sa.addRect (1.0, 2.0, 0.0, 4000.0, false);
        d->savedSelections.push_back ({ "A", sa });
        SelectionPanel sp (app);
        sp.setSize (300, 240);
        sp.refresh ();
        sp.listTable ().selectRow (0);
        CHECK (l94Edit (sp.cellEditor (), sp.listTable (), 0, 1, "Hum"), "#94: selection name edited");
        sp.listTable ().selectRow (0);
        CHECK (l94Edit (sp.cellEditor (), sp.listTable (), 0, 2, "50 Hz"), "#94: selection comment edited");
        CHECK (d->savedSelections[0].name == "Hum" && d->savedSelections[0].comment == "50 Hz",
               "#94: the stored selection got both");
        sp.listTable ().selectRow (0);
        CHECK (l94Edit (sp.cellEditor (), sp.listTable (), 0, 1, "   "), "#94: an empty name closes the field");
        CHECK (d->savedSelections[0].name == "Hum", "#94: ...and keeps the name");
    }

    // ---- Drawing: Comment, group name ------------------------------------------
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
        CHECK (! dp.cellEditor ().canEdit (0, 2) && dp.cellEditor ().canEdit (0, 3),
               "#94: a drawing's Comment can be edited, not its Type");
        CHECK (l94Edit (dp.cellEditor (), dp.listTable (), 0, 3, "the hum"), "#94: drawing comment edited");
        CHECK (d->drawings[0].comment == "the hum", "#94: the drawing's comment changed");
        app.groupDrawings ({ 0, 1 });
        dp.refresh ();
        int groupRow = -1;
        for (int r = 0; r < dp.numListRows (); ++r)
            if (dp.groupOfRow (r) != 0) groupRow = r;
        CHECK (groupRow >= 0, "#94: a group row");
        if (groupRow >= 0)
        {
            dp.listTable ().selectRow (groupRow);
            CHECK (l94Edit (dp.cellEditor (), dp.listTable (), groupRow, 2, "Group X"), "#94: group name edited");
            CHECK (d->drawingGroups.nameOf (dp.groupOfRow (groupRow)) == "Group X", "#94: the group is renamed");
        }
    }

    // ---- Tables: Name, Comment ---------------------------------------------------
    {
        std::string err;
        CHECK (app.addTableFromCsv ("T", "t,v\n0,1\n1,2\n", &err), "#94: a table " + juce::String (err));
        TablesPanel tp (app);
        tp.setSize (320, 260);
        tp.refresh ();
        tp.listTable ().selectRow (0);
        CHECK (! tp.cellEditor ().canEdit (0, 1) && ! tp.cellEditor ().canEdit (0, 2), "#94: the eye and colour are not text");
        CHECK (l94Edit (tp.cellEditor (), tp.listTable (), 0, 3, "Speed log"), "#94: table name edited");
        CHECK (d->tables[0].name == "Speed log", "#94: the table is renamed");
        tp.listTable ().selectRow (0);
        CHECK (l94Edit (tp.cellEditor (), tp.listTable (), 0, 4, "from the logger"), "#94: table comment edited");
        CHECK (d->tables[0].comment == "from the logger" && tp.commentForRow (0) == "from the logger",
               "#94: the table's comment changed");
        tp.listTable ().selectRow (1);   // its parameter
        CHECK (l94Edit (tp.cellEditor (), tp.listTable (), 1, 3, "rpm"), "#94: parameter name edited");
        CHECK (! d->tables[0].params.empty () && d->tables[0].params[0].name == "rpm", "#94: the parameter is renamed");
    }

    // ---- Actions: DEL -------------------------------------------------------------
    {
        app.actions.add ("one");
        app.actions.add ("two");
        ActionsPanel ap (app);
        ap.setSize (300, 240);
        ap.listTable ().updateContent ();
        ap.listTable ().selectRow (0);
        const int before = ap.numActions ();
        CHECK (ap.listTable ().keyPressed (del), "#94: DEL is taken by the actions list");
        CHECK (ap.numActions () == before - 1, "#94: DEL removes the selected action");
    }

    store.deleteFile ();
    wav.deleteFile ();
}
