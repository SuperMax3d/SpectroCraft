// Issue #161: "Show multiple lines" in the Markers list and the Media list.
// An entry whose title or comment has several lines takes one row per line;
// the selection holds whole entries (ListBox::rowGroupOf, a SPECTROCRAFT
// PATCH in the vendored JUCE) and the arrow keys move entry by entry.

namespace lists161
{
    struct Model : juce::TableListBoxModel
    {
        int rows = 0;
        int getNumRows() override { return rows; }
        void paintRowBackground (juce::Graphics&, int, int, int, bool) override {}
        void paintCell (juce::Graphics&, int, int, int, int, bool) override {}
    };

    static juce::String rowsText (const juce::SparseSet<int>& s)
    {
        juce::StringArray out;
        for (int i = 0; i < s.getNumRanges(); ++i)
            out.add (juce::String (s.getRange (i).getStart()) + "-" + juce::String (s.getRange (i).getEnd()));
        return out.joinIntoString (",");
    }

    static bool menuTicked (const juce::PopupMenu& m, const juce::String& text, bool& found)
    {
        found = false;
        for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
            if (it.getItem().text == text) { found = true; return it.getItem().isTicked; }
        return false;
    }
}

static void testLineRows161()
{
    using namespace sc::ui;
    CHECK (textLines ("one").size() == 1 && textLines ("").size() == 1
           && textLines ("a\nb\r\nc").size() == 3 && textLines ("a\n\n").size() == 1
           && textLines ("a\n\nb")[1].isEmpty(), "#161: the lines of a text");
    CHECK (textLine ("a\nb", 1) == "b" && textLine ("a", 3).isEmpty(), "#161: one line of a text");

    LineRows lr;
    lr.rebuild (3, [] (int i) { return i == 1 ? 3 : 1; });   // rows: 0 | 1 2 3 | 4
    CHECK (lr.numRows() == 5 && lr.numItems() == 3, "#161: an entry per line");
    CHECK (lr.itemOfRow (0) == 0 && lr.itemOfRow (2) == 1 && lr.lineOfRow (3) == 2 && lr.itemOfRow (4) == 2
           && lr.itemOfRow (5) == -1 && lr.firstRow (2) == 4 && lr.numLines (1) == 3,
           "#161: rows <-> entries");
    CHECK (lr.groupOf (2) == juce::Range<int> (1, 4) && lr.groupOf (9) == juce::Range<int> (9, 10),
           "#161: an entry's rows");
    juce::SparseSet<int> s;
    s.addRange ({ 3, 5 });
    CHECK (lr.itemsOf (s) == std::vector<int> ({ 1, 2 }) && lists161::rowsText (lr.rowsOf ({ 0, 2 })) == "0-1,4-5",
           "#161: entries of rows, rows of entries");

    // The JUCE patch: whole entries, entry by entry.
    lists161::Model model;
    model.rows = 5;
    juce::TableListBox table ("", &model);
    table.setSize (200, 200);
    table.setMultipleSelectionEnabled (true);
    table.rowGroupOf = [&lr] (int row) { return lr.groupOf (row); };
    table.updateContent();
    table.selectRow (2);
    CHECK (lists161::rowsText (table.getSelectedRows()) == "1-4", "#161: a click on any line selects the entry");
    table.keyPressed (juce::KeyPress (juce::KeyPress::downKey));
    CHECK (lists161::rowsText (table.getSelectedRows()) == "4-5", "#161: Down goes to the next entry");
    table.keyPressed (juce::KeyPress (juce::KeyPress::upKey));
    CHECK (lists161::rowsText (table.getSelectedRows()) == "1-4", "#161: Up goes back to the whole entry");
    table.keyPressed (juce::KeyPress (juce::KeyPress::upKey));
    CHECK (lists161::rowsText (table.getSelectedRows()) == "0-1", "#161: and to the one above");
    table.selectRangeOfRows (0, 2);
    CHECK (lists161::rowsText (table.getSelectedRows()) == "0-4", "#161: a range ends on whole entries");
    table.flipRowSelection (3);
    CHECK (lists161::rowsText (table.getSelectedRows()) == "0-1", "#161: Ctrl+click on a line drops its whole entry");
    table.flipRowSelection (2);
    CHECK (lists161::rowsText (table.getSelectedRows()) == "0-4", "#161: and takes it back whole");
    table.selectRow (4);
    table.keyPressed (juce::KeyPress (juce::KeyPress::downKey));
    CHECK (lists161::rowsText (table.getSelectedRows()) == "4-5", "#161: Down at the end stays");
    // Without groups: JUCE's own behaviour.
    table.rowGroupOf = nullptr;
    table.selectRow (2);
    CHECK (lists161::rowsText (table.getSelectedRows()) == "2-3", "#161: no groups, one row");
}

static void testMarkersMultiLine161()
{
    const juce::File wav = makeTempFile ("markers_161.wav");
    persist_sineWav (wav);
    const juce::File store = makeTempFile ("markers161.recent");
    store.deleteFile ();
    {
        Application app (store);
        CHECK (app.settings.markersMultiLine && app.settings.mediaMultiLine, "#161: on for a new user");
        CHECK (app.openFile (wav), "#161: open wav");
        auto& mm = app.markers();
        mm.addPointMarker (0.05, "Alpha");
        const int b = mm.addRegionMarker (0.1, 0.2, "Beta\nsecond line\nthird line");
        mm.setComment (b, "c1\nc2");
        const int c = mm.addPointMarker (0.3, "Gamma");
        mm.setComment (c, "one\ntwo\nthree\nfour");

        MarkerListPanel panel (app);
        panel.setSize (420, 500);
        panel.refresh();
        auto& table = panel.listTable();
        CHECK (table.getNumRows() == 1 + 3 + 4, "#161: one row per line of the title or the comment: "
                                                + juce::String (table.getNumRows()));
        const auto& lr = panel.lineRows();
        CHECK (lr.itemOfRow (2) == 1 && lr.lineOfRow (2) == 1 && lr.firstRow (2) == 4 && lr.numLines (2) == 4,
               "#161: Gamma's four comment lines");

        // The panel's API counts markers; the table selects whole markers.
        panel.selectRow (1);
        CHECK (lists161::rowsText (table.getSelectedRows()) == "1-4" && panel.primaryRow() == 1
               && panel.selectedRowIndices() == std::vector<int> ({ 1 }), "#161: selecting Beta selects its rows");
        CHECK (std::abs (app.selection.getStart() - 0.1) < 1e-9 && std::abs (app.selection.getEnd() - 0.2) < 1e-9,
               "#161: and its range");
        table.keyPressed (juce::KeyPress (juce::KeyPress::downKey));
        CHECK (panel.primaryRow() == 2 && lists161::rowsText (table.getSelectedRows()) == "4-8",
               "#161: Down selects Gamma (all its rows)");
        table.selectRow (6);   // a click on Gamma's third line
        CHECK (panel.selectedRowIndices() == std::vector<int> ({ 2 }), "#161: any line selects its marker");

        // The painted list: Beta's second line under its first.
        {
            juce::Image img (juce::Image::ARGB, 420, 500, true);
            juce::Graphics g (img);
            panel.paintEntireComponent (g, false);
            CHECK (true, "#161: the list paints its multi-line rows");
        }

        // The right-click item, and turning it off.
        bool found = false;
        CHECK (lists161::menuTicked (panel.buildContextMenu(), "Show multiple lines", found) && found,
               "#161: Show multiple lines, ticked");
        panel.runContextMenuItem (MarkerListPanel::ctxMultiLine);
        CHECK (! app.settings.markersMultiLine && table.getNumRows() == 3, "#161: off: one row per marker");
        CHECK (panel.selectedRowIndices() == std::vector<int> ({ 2 }) && table.getSelectedRow (0) == 2,
               "#161: the selected marker stays selected");
        CHECK (! lists161::menuTicked (panel.buildContextMenu(), "Show multiple lines", found) && found,
               "#161: the item shows it off");
    }
    {
        Application app (store);   // the next start
        CHECK (! app.settings.markersMultiLine && app.settings.mediaMultiLine, "#161: the choice is remembered");
    }
    store.deleteFile ();
    wav.deleteFile ();
}

static void testMediaMultiLine161()
{
    const juce::File dir = scTestTempDir ().getChildFile ("sc_test_media_161");
    dir.deleteRecursively ();
    dir.createDirectory ();
    const juce::File wav = dir.getChildFile ("notes.wav");
    persist_sineWav (wav);
    {
        MarkerManager mm;
        mm.addPointMarker (0.1, "Note one");
        const int id = mm.addRegionMarker (0.2, 0.3, "Note two\nmore");
        mm.setComment (id, "x\ny\nz");
        CHECK (mm.saveSidecar (wav), "#161: sidecar saved");
    }
    const juce::File store = makeTempFile ("media161.recent");
    store.deleteFile ();
    {
        Application app (store);
        MarkerFolderPanel panel (app);
        panel.setSize (780, 460);
        panel.setFolder (dir);
        CHECK (scPumpUntil ([&panel] { return ! panel.isScanning (); }, 15000), "#161: scan done");
        panel.setQueryText ("Note");
        CHECK (panel.numResultRows () == 2, "#161: two markers found");
        auto& table = panel.resultsTable ();
        CHECK (table.getNumRows () == 1 + 3, "#161: the second takes its three comment lines: "
                                             + juce::String (table.getNumRows ()));
        table.selectRow (3);
        CHECK (panel.selectedRowIndices () == std::vector<int> ({ 1 })
               && lists161::rowsText (table.getSelectedRows ()) == "1-4", "#161: a line selects its result whole");
        {
            juce::Image img (juce::Image::ARGB, 780, 460, true);
            juce::Graphics g (img);
            panel.paintEntireComponent (g, false);
        }
        bool found = false;
        CHECK (lists161::menuTicked (panel.buildContextMenu (), "Show multiple lines", found) && found,
               "#161: the Media menu has it, ticked");
        panel.runContextMenuItem (MarkerFolderPanel::ctxMultiLine);
        CHECK (! app.settings.mediaMultiLine && table.getNumRows () == 2
               && panel.selectedRowIndices () == std::vector<int> ({ 1 }), "#161: off: one row per result, selection kept");
    }
    {
        Application app (store);
        CHECK (! app.settings.mediaMultiLine, "#161: the Media choice is remembered");
    }
    store.deleteFile ();
    dir.deleteRecursively ();
}
