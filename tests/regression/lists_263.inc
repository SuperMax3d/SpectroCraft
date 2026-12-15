// Issue #263 (Max): a marker on several lines is edited in the Markers list.
// The slow second click / F2 open the field on it (#257's fix: its rows are
// together the selection); the field covers all its rows and shows every line,
// Shift+Enter adds a line to a Title or a Comment, Enter keeps the text; a
// title with line breaks no longer trips JUCE's one-line Title field.
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, writeWav...).

static void testListsMultiLineEdit263()
{
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("lists263.recent");
    store.deleteFile ();
    const juce::File wav = makeTempFile ("lists263.wav");
    writeWav (wav, 1, 8000.0, 32000, [] (int, int64_t, double) { return 0.25f; });   // 4 s
    {
        Application app (store);
        CHECK (app.openFile (wav), "#263: wav opened");
        app.markers ().addRegionMarker (0.5, 1.0, "first");
        app.markers ().addPointMarker (2.0, "second");
        app.markers ().setComment (app.markers ().markers ()[1].id, "one\ntwo\nthree");

        MarkerListPanel mp (app);
        mp.setSize (360, 420);
        mp.setShowMultipleLines (true);
        mp.refresh ();
        auto& table = mp.listTable ();
        auto& ed = mp.cellEditor ();
        const juce::KeyPress shiftEnter (juce::KeyPress::returnKey, juce::ModifierKeys::shiftModifier, 0);
        const juce::KeyPress enter (juce::KeyPress::returnKey);

        // The marker takes three rows; a slow second click on its last one.
        mp.selectRow (1);
        CHECK (table.getNumSelectedRows () == 3, "#263: the marker takes three rows: " + juce::String (table.getNumSelectedRows ()));
        const int first = table.getSelectedRow (0), last = first + 2;
        ed.cellClicked (last, 4, l94Click (table, juce::Time::getCurrentTime ()));
        CHECK (ed.isPending (), "#263: a slow second click on the marker's last row edits it");
        ed.firePending ();
        CHECK (ed.isEditing () && ed.editingColumn () == 4 && ed.field ().getText () == "one\ntwo\nthree",
               "#263: the field opens with the whole comment");
        const auto top = table.getCellPosition (4, first, true), bottom = table.getCellPosition (4, last, true);
        CHECK (ed.field ().isMultiLine () && ed.field ().getY () <= top.getY ()
                   && ed.field ().getBottom () >= bottom.getBottom (),
               "#263: the field covers the marker's three rows");

        // Shift+Enter adds a line, Enter keeps the text.
        ed.field ().moveCaretToEnd ();
        CHECK (ed.pressKeyInField (shiftEnter) && ed.isEditing (), "#263: Shift+Enter keeps the field open");
        ed.field ().insertTextAtCaret ("four");
        CHECK (ed.field ().getText () == "one\ntwo\nthree\nfour", "#263: Shift+Enter starts a new line");
        ed.pressKeyInField (enter);
        scPumpUntil ([&] { return ! ed.isEditing (); });   // JUCE posts the Return key's message
        CHECK (! ed.isEditing () && app.markers ().markers ()[1].comment == "one\ntwo\nthree\nfour",
               "#263: Enter keeps the comment, four lines");
        mp.refresh ();
        mp.selectRow (1);
        CHECK (table.getNumSelectedRows () == 4, "#263: the marker now takes four rows");

        // Its Title: F2, two lines, kept; the one-line Title field takes it
        // without a JUCE assertion.
        const int assertsTitle = scAssertCounter().count.load();
        CHECK (ed.editSelection () && ed.editingColumn () == 1 && ed.field ().getText () == "second",
               "#263: F2 opens the Title of the marker on several rows");
        ed.field ().moveCaretToEnd ();
        ed.pressKeyInField (shiftEnter);
        ed.field ().insertTextAtCaret ("title line 2");
        ed.pressKeyInField (enter);
        scPumpUntil ([&] { return ! ed.isEditing (); });   // JUCE posts the Return key's message
        CHECK (app.markers ().markers ()[1].name == "second\ntitle line 2", "#263: a title on two lines is kept");
        CHECK (scAssertCounter().count.load() == assertsTitle, "#263: the Title field takes it without an assertion");
        mp.refresh ();
        mp.selectRow (0);
        mp.selectRow (1);   // the details show it again
        auto* titleEd = dynamic_cast<juce::TextEditor*> (mp.findChildWithID ("marker-title-edit"));
        if (titleEd == nullptr)
            for (auto* c : mp.getChildren ())
                if (c->getName () == "marker-title-edit") titleEd = dynamic_cast<juce::TextEditor*> (c);
        CHECK (titleEd != nullptr && titleEd->getText () == "second\ntitle line 2" && titleEd->isMultiLine (),
               "#263: the Title field shows both lines");
        CHECK (scAssertCounter().count.load() == assertsTitle, "#263: ...without an assertion");

        // Begin cannot hold a line break: Shift+Enter finishes the edit as Enter.
        CHECK (ed.beginEdit (table.getSelectedRow (0), 2) && ! ed.field ().isMultiLine (), "#263: Begin is one line");
        ed.pressKeyInField (shiftEnter);
        CHECK (! ed.isEditing () && std::abs (app.markers ().markers ()[1].start - 2.0) < 1e-6,
               "#263: Shift+Enter in Begin keeps it, no line break");

        // Show multiple lines off: one row, the field still shows every line.
        mp.setShowMultipleLines (false);
        mp.refresh ();
        mp.selectRow (1);
        CHECK (table.getNumSelectedRows () == 1, "#263: one row per marker");
        const int row = table.getSelectedRow (0);
        CHECK (ed.beginEdit (row, 4) && ed.field ().getHeight () > table.getRowHeight () * 2
                   && ed.field ().getHeight () >= 4 * (int) ed.field ().getFont ().getHeight (),
               "#263: the field is as tall as the comment's four lines: " + juce::String (ed.field ().getHeight ()));
        ed.cancel ();
        CHECK (app.markers ().markers ()[1].comment == "one\ntwo\nthree\nfour", "#263: Esc changes nothing");
    }
    store.deleteFile ();
    wav.deleteFile ();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#263: no JUCE assertion");
}
