// Issue #288 (Max): the stored selections' names and comments, the issues'
// descriptions (and their discussion's comments) and the drawings' comments
// show every line in their lists, like the markers (#161): an entry with
// several lines takes one row per line, the list selects it as a whole and its
// field covers its rows (Shift+Enter adds a line). Included by
// tests/UnitTests.cpp; uses its helpers (CHECK, writeWav, makeTempFile) and
// l94Click (lists_94.inc).

namespace lists288
{
    static juce::String rangesText (const juce::SparseSet<int>& s)
    {
        juce::StringArray out;
        for (int i = 0; i < s.getNumRanges(); ++i)
            out.add (juce::String (s.getRange (i).getStart()) + "-" + juce::String (s.getRange (i).getEnd()));
        return out.joinIntoString (",");
    }

    /** What a cell paints, read back as the colour of its pixels' brightest
        part: true when anything was drawn. */
    static bool cellDrawsSomething (juce::TableListBox& table, int row, int col)
    {
        auto* m = table.getTableListBoxModel();
        if (m == nullptr) return false;
        juce::Image img (juce::Image::ARGB, 200, table.getRowHeight(), true);
        {
            juce::Graphics g (img);
            m->paintCell (g, row, col, 200, table.getRowHeight(), false);
        }
        for (int y = 0; y < img.getHeight(); ++y)
            for (int x = 0; x < img.getWidth(); ++x)
                if (img.getPixelAt (x, y).getAlpha() > 0) return true;
        return false;
    }
}

static void testListsMultiLine288()
{
    progress ("regression #288: multi-line selections, issues and drawings in their lists");
    using lists288::rangesText;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("lists288.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("lists288.wav");
    writeWav (wav, 1, 8000.0, 32000, [] (int, int64_t, double) { return 0.25f; });   // 4 s
    {
        Application app (store);
        CHECK (app.openFile (wav), "#288: open");
        auto* d = app.doc();
        if (d == nullptr) { wav.deleteFile(); return; }

        // The row helpers.
        {
            using sc::groups::Row;
            const std::vector<Row> base { { 0, 0 }, { -1, 5 }, { 1, 5 }, { 2, 0 } };
            const auto rows = sc::groups::withLines (base, [] (int item) { return item == 1 ? 3 : 1; });
            CHECK (rows.size() == 6 && rows[2].item == 1 && rows[2].line == 0 && rows[4].line == 2 && rows[5].item == 2
                       && rows[1].item == -1 && rows[1].line == 0,
                   "#288: an item on three lines takes three rows, a group's row one");
            CHECK (sc::groups::entryRows (rows, 3) == juce::Range<int> (2, 5) && sc::groups::entryRows (rows, 5) == juce::Range<int> (5, 6)
                       && sc::groups::entryRows (rows, 9) == juce::Range<int> (9, 10),
                   "#288: an entry's rows");
            CHECK (rangesText (sc::groups::entryRange (rows, 5, 3)) == "2-6", "#288: a range, whole entries at both ends");
        }

        // ---- Selection: Name and Comment ----------------------------------------
        {
            SpectralSelection sa;
            sa.addRect (1.0, 2.0, 0.0, 4000.0, false);
            SavedSpectralSelection s1, s2;
            s1.name = "Hum";
            s1.comment = "first line\nsecond line\nthird line";
            s1.data = sa;
            s2.name = "Two\nlines";
            s2.data = sa;
            d->savedSelections.push_back (s1);
            d->savedSelections.push_back (s2);
            SelectionPanel sp (app);
            sp.setSize (320, 300);
            sp.refresh();
            CHECK (sp.numListRows() == 5 && sp.itemOfRow (2) == 0 && sp.listRow (2).line == 2 && sp.itemOfRow (3) == 1
                       && sp.listRow (4).line == 1,
                   "#288 selections: three rows for a three-line comment, two for a two-line name: " + juce::String (sp.numListRows()));
            auto& table = sp.listTable();
            CHECK (table.getNumRows() == 5, "#288 selections: the table shows them");
            CHECK (lists288::cellDrawsSomething (table, 1, 2) && lists288::cellDrawsSomething (table, 4, 1)
                       && ! lists288::cellDrawsSomething (table, 1, 1),
                   "#288 selections: each row draws its line (the name has one: nothing under it)");
            // A click on the second line selects the whole entry.
            sp.simulateCellClick (1, 1, l94Click (table, juce::Time::getCurrentTime()));
            CHECK (rangesText (table.getSelectedRows()) == "0-3" && sp.primaryRow() == 0, "#288 selections: a click selects every line: "
                       + rangesText (table.getSelectedRows()));
            // F2 edits it, the field over its rows; Shift+Enter allowed.
            auto& ed = sp.cellEditor();
            CHECK (ed.editSelection() && ed.isEditing() && ed.editingRow() == 0 && ed.editingColumn() == 1 && ed.field().getText() == "Hum",
                   "#288 selections: F2 edits the entry shown on several rows");
            CHECK (ed.allowsLineBreaks && ed.allowsLineBreaks (0, 1) && ed.allowsLineBreaks (0, 2), "#288 selections: Shift+Enter in the name and comment");
            ed.field().setText ("Hum\nbelow 100 Hz", false);
            ed.commit();
            CHECK (d->savedSelections[0].name == "Hum\nbelow 100 Hz" && sp.numListRows() == 5, "#288 selections: the name kept its new line");
            // Shift+click from the first entry to the second line of the second.
            sp.simulateCellClick (0, 1, l94Click (table, juce::Time::getCurrentTime()));
            sp.simulateCellClick (3, 1, l94Click (table, juce::Time::getCurrentTime(), juce::ModifierKeys (juce::ModifierKeys::shiftModifier)));
            CHECK (rangesText (table.getSelectedRows()) == "0-5", "#288 selections: Shift+click takes whole entries: "
                       + rangesText (table.getSelectedRows()));
            // A slow second click on the entry shown on several rows edits it.
            sp.simulateCellClick (4, 1, l94Click (table, juce::Time::getCurrentTime()));
            CHECK (rangesText (table.getSelectedRows()) == "3-5", "#288 selections: the second entry alone");
            ed.cellClicked (3, 2, l94Click (table, juce::Time::getCurrentTime()));
            CHECK (ed.isPending(), "#288 selections: a slow second click on it edits it");
            ed.cellDoubleClicked();
            // In a group: its row stays one row, the members under it keep their lines.
            app.groupSavedSelections ({ 0, 1 });
            sp.refresh();
            CHECK (sp.numListRows() == 6 && sp.groupOfRow (0) != 0 && sp.entryRows (0) == juce::Range<int> (0, 1)
                       && sp.entryRows (2) == juce::Range<int> (1, 4),
                   "#288 selections: a group's row and its members' lines: " + juce::String (sp.numListRows()));
        }

        // ---- Issues: the description, a comment -------------------------------------
        {
            app.setSelection ({ 1.0, 1.5 });
            const int a = app.createIssue ("pop\nat the start", sc::issues::Severity::High);
            app.setSelection ({ 2.0, 2.5 });
            const int b = app.createIssue ("hiss", sc::issues::Severity::Low);
            d->issues.addComment (a, "checked\ntwice", 1000);
            d->issues.find (a)->time = 1000;   // a first, oldest first
            d->issues.find (b)->time = 2000;
            IssuesPanel panel (app);
            panel.setSize (700, 300);
            panel.resized();
            panel.setFilter ([] { sc::issues::Filter f; f.newestFirst = false; return f; }());
            CHECK (panel.numRows() == 3 && panel.rowAt (1).issueId == a && panel.rowAt (1).line == 1 && panel.rowAt (2).issueId == b,
                   "#288 issues: a two-line description takes two rows: " + juce::String (panel.numRows()));
            CHECK (panel.rowOfIssue (b) == 2 && panel.entryRows (1) == juce::Range<int> (0, 2), "#288 issues: rows of an issue");
            panel.setExpanded (a, true);
            CHECK (panel.numRows() == 5 && panel.rowAt (2).commentId >= 0 && panel.rowAt (3).line == 1,
                   "#288 issues: its two-line comment takes two rows too");
            auto& table = panel.listTable();
            table.selectRow (1);
            CHECK (rangesText (table.getSelectedRows()) == "0-2" && panel.selectedIssueIds() == std::vector<int> { a },
                   "#288 issues: a click selects the whole description");
            auto& ed = panel.cellEditor();
            CHECK (ed.editSelection() && ed.isEditing() && ed.editingRow() == 0 && ed.field().getText() == "pop\nat the start",
                   "#288 issues: F2 edits the description shown on two rows");
            ed.cancel();
            // A slow second click works on it (the selection is the entry's rows).
            ed.cellClicked (1, 5, l94Click (table, juce::Time::getCurrentTime()));
            CHECK (ed.isPending(), "#288 issues: a slow second click on it edits it");
            ed.cellDoubleClicked();
            // Each line draws its text; the time only on the first.
            CHECK (lists288::cellDrawsSomething (table, 1, 5) && ! lists288::cellDrawsSomething (table, 1, 2)
                       && lists288::cellDrawsSomething (table, 0, 2),
                   "#288 issues: the second row draws the second line, the time is on the first");
            // DEL on the comment's rows deletes it once.
            table.selectRow (3);
            CHECK (rangesText (table.getSelectedRows()) == "2-4", "#288 issues: the comment's rows");
            panel.deleteSelected();
            CHECK (d->issues.find (a) != nullptr && d->issues.find (a)->discussion.empty() && panel.numRows() == 3,
                   "#288 issues: the comment deleted, the issue kept");
        }

        // ---- Drawings: the comment ------------------------------------------------------
        {
            DrawingItem r1;
            r1.kind = DrawingItem::Kind::Rectangle;
            r1.t0 = 1.0; r1.f0 = 50.0; r1.t1 = 1.2; r1.f1 = 80.0;
            r1.comment = "a\nb\nc";
            app.addDrawing (r1);
            r1.comment = "single";
            app.addDrawing (r1);
            DrawingPanel dp (app);
            dp.setSize (320, 300);
            dp.refresh();
            CHECK (dp.numListRows() == 4 && dp.itemOfRow (2) == 0 && dp.listRow (2).line == 2 && dp.itemOfRow (3) == 1,
                   "#288 drawings: a three-line comment takes three rows: " + juce::String (dp.numListRows()));
            auto& table = dp.listTable();
            CHECK (lists288::cellDrawsSomething (table, 1, 3) && ! lists288::cellDrawsSomething (table, 1, 2)
                       && ! lists288::cellDrawsSomething (table, 1, 1),
                   "#288 drawings: the next lines draw the comment only (no type, no eye)");
            table.selectRow (2);
            CHECK (rangesText (table.getSelectedRows()) == "0-3" && app.selectedDrawings == std::vector<int> { 0 },
                   "#288 drawings: a click selects the whole drawing: " + rangesText (table.getSelectedRows()));
            auto& ed = dp.cellEditor();
            CHECK (ed.editSelection() && ed.isEditing() && ed.editingRow() == 0 && ed.editingColumn() == 3
                       && ed.field().getText() == "a\nb\nc",
                   "#288 drawings: F2 edits the comment shown on several rows");
            CHECK (ed.allowsLineBreaks && ed.allowsLineBreaks (0, 3), "#288 drawings: Shift+Enter in the comment");
            ed.field().setText ("one line", false);
            ed.commit();
            dp.refresh();
            CHECK (d->drawings[0].comment == "one line" && dp.numListRows() == 2, "#288 drawings: back to one row each");
        }
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#288: no JUCE assertion");
}
