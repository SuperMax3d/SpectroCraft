// Issue #183: the Markers and Selection lists' columns are resized by dragging
// the edges of their titles, as in the Transcription list. The last column
// (Comment) still fills the room the others leave, may be dragged wider (the
// list then scrolls sideways), and the widths chosen are remembered.
// sc::ui::FillLastColumn (include/ColumnWidths.h) does it for both panels.
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, persist_sineWav,
// scPumpUntil...).

namespace columns183
{
    static juce::MouseEvent mouseAt (juce::Component& on, float x, float downX, bool dragged)
    {
        const juce::Point<float> p { x, 6.0f }, down { downX, 6.0f };
        const auto now = juce::Time::getCurrentTime ();
        return juce::MouseEvent (juce::Desktop::getInstance ().getMainMouseSource (), p,
                                 juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &on, &on, now, down, now, 1, dragged);
    }

    // Drags a column title's edge at fromX (header coordinates) to toX, as the mouse does.
    static void dragEdge (juce::TableHeaderComponent& h, int fromX, int toX)
    {
        h.mouseDown (mouseAt (h, (float) fromX, (float) fromX, false));
        h.mouseDrag (mouseAt (h, (float) toX, (float) fromX, true));
        h.mouseUp (mouseAt (h, (float) toX, (float) fromX, true));
    }

    static int rightEdge (juce::TableHeaderComponent& h, int columnId)
    {
        return h.getColumnPosition (h.getIndexOfColumnId (columnId, true)).getRight ();
    }

    // The header tells its listeners later, and the stretched column's new
    // width posts one more update: deliver them all.
    static void settle()
    {
        for (int i = 0; i < 3; ++i)
            scDeliverPostedMessages (2000);
    }

    static juce::String widths (juce::TableHeaderComponent& h)
    {
        juce::StringArray w;
        for (int i = 0; i < h.getNumColumns (true); ++i)
            w.add (juce::String (h.getColumnWidth (h.getColumnIdOfIndex (i, true))));
        return w.joinIntoString (" ");
    }
}

static void testMarkerColumns183()
{
    const juce::File wav = makeTempFile ("columns_183.wav");
    persist_sineWav (wav);
    const juce::File store = makeTempFile ("columns183.recent");
    store.deleteFile ();
    const int assertsBefore = scAssertCounter ().count;
    {
        Application app (store);
        CHECK (app.openFile (wav), "#183: open wav");
        app.markers ().addPointMarker (0.05, "Alpha");
        app.markers ().addRegionMarker (0.1, 0.2, "Beta");

        auto panel = std::make_unique<MarkerListPanel> (app);
        panel->setSize (520, 420);
        panel->refresh ();
        auto& table = panel->listTable ();
        auto& h = table.getHeader ();
        auto& cols = panel->listColumns ();
        const auto room = [&table] { return table.getVisibleContentWidth (); };

        // Unchanged look: Title 120, Begin 75, End 75, Comment over the rest.
        CHECK (h.getColumnWidth (1) == 120 && h.getColumnWidth (2) == 75 && h.getColumnWidth (3) == 75
               && h.getTotalWidth () == room () && h.getColumnWidth (4) == room () - 270,
               "#183: the default widths, Comment fills the list: " + columns183::widths (h)
               + " in " + juce::String (room ()));
        CHECK (cols.fillColumn () == 4 && cols.toString ().isEmpty (), "#183: Comment is the stretched column, no width chosen yet");

        // Title's edge, dragged 50 px to the right: Title wider, Comment narrower.
        const int comment0 = h.getColumnWidth (4);
        columns183::dragEdge (h, columns183::rightEdge (h, 1) - 1, columns183::rightEdge (h, 1) + 49);
        scPumpUntil ([&] { return cols.userWidth (1) == 170; }, 3000);
        columns183::settle ();
        CHECK (h.getColumnWidth (1) == 170 && h.getColumnWidth (2) == 75 && h.getColumnWidth (3) == 75
               && h.getColumnWidth (4) == comment0 - 50 && h.getTotalWidth () == room (),
               "#183: dragging Title's edge resizes Title, Comment takes the rest: " + columns183::widths (h));
        CHECK (app.recentStore->getValue ("markers_column_widths") == "1:170",
               "#183: the width chosen is remembered: " + app.recentStore->getValue ("markers_column_widths"));

        // Begin and End too.
        columns183::dragEdge (h, columns183::rightEdge (h, 3) - 1, columns183::rightEdge (h, 3) + 19);
        scPumpUntil ([&] { return cols.userWidth (3) == 95; }, 3000);
        columns183::settle ();
        CHECK (h.getColumnWidth (3) == 95 && h.getColumnWidth (4) == comment0 - 70 && h.getTotalWidth () == room (),
               "#183: dragging End's edge: " + columns183::widths (h));

        // Comment's own edge: wider than the list (it then scrolls sideways)...
        const int comment1 = h.getColumnWidth (4);
        columns183::dragEdge (h, columns183::rightEdge (h, 4) - 1, columns183::rightEdge (h, 4) + 199);
        scPumpUntil ([&] { return cols.userWidth (4) == comment1 + 200; }, 3000);
        columns183::settle ();
        CHECK (h.getColumnWidth (4) == comment1 + 200 && h.getTotalWidth () > room (),
               "#183: Comment dragged wider than the list: " + columns183::widths (h) + " in " + juce::String (room ()));
        // ... and never narrower than the room left.
        columns183::dragEdge (h, columns183::rightEdge (h, 4) - 1, columns183::rightEdge (h, 4) - 400);
        scPumpUntil ([&] { return cols.userWidth (4) != comment1 + 200; }, 3000);
        columns183::settle ();
        CHECK (h.getColumnWidth (4) == comment1 && h.getTotalWidth () == room (),
               "#183: Comment dragged narrower still fills the list: " + columns183::widths (h));

        // A wider panel: the chosen widths stay, Comment takes the new room.
        panel->setSize (760, 420);
        CHECK (h.getColumnWidth (1) == 170 && h.getColumnWidth (3) == 95 && h.getTotalWidth () == room (),
               "#183: a wider panel widens Comment only: " + columns183::widths (h));

        // Comment moved first: End is stretched, Comment gets back its own width.
        const juce::String chosen = cols.toString ();
        h.moveColumn (4, 0);
        columns183::settle ();
        CHECK (cols.fillColumn () == 3 && h.getColumnWidth (4) == cols.userWidth (4) && h.getColumnWidth (1) == 170
               && h.getTotalWidth () == room () && cols.toString () == chosen,
               "#183: the last column is the stretched one: " + columns183::widths (h) + " / " + cols.toString ());
        h.moveColumn (4, 3);
        columns183::settle ();
        CHECK (cols.fillColumn () == 4 && h.getColumnWidth (3) == 95 && h.getTotalWidth () == room () && cols.toString () == chosen,
               "#183: back in place: " + columns183::widths (h));

        // Comment hidden from the titles' menu, then shown again.
        h.setColumnVisible (4, false);
        columns183::settle ();
        CHECK (cols.fillColumn () == 3 && h.getTotalWidth () == room (), "#183: Comment hidden, End fills: " + columns183::widths (h));
        h.setColumnVisible (4, true);
        columns183::settle ();
        CHECK (cols.fillColumn () == 4 && h.getColumnWidth (3) == 95 && h.getTotalWidth () == room () && cols.toString () == chosen,
               "#183: Comment shown again: " + columns183::widths (h));

        // Many markers: the vertical scroll bar takes room, Comment gives it (no sideways scrolling).
        for (int i = 0; i < 60; ++i)
            app.markers ().addPointMarker (0.3 + i * 0.001, "M" + juce::String (i));
        panel->refresh ();
        scPumpUntil ([&] { return table.getVerticalScrollBar ().isVisible () && h.getTotalWidth () == room (); }, 3000);
        columns183::settle ();
        CHECK (table.getVerticalScrollBar ().isVisible () && h.getTotalWidth () == room ()
               && ! table.getHorizontalScrollBar ().isVisible (),
               "#183: with the vertical scroll bar Comment still ends at the list's edge: " + columns183::widths (h)
               + " in " + juce::String (room ()) + ", rows " + juce::String (table.getNumRows ())
               + ", bars " + juce::String ((int) table.getVerticalScrollBar ().isVisible ())
               + juce::String ((int) table.getHorizontalScrollBar ().isVisible ())
               + ", table " + table.getBounds ().toString ());

        // A new Markers panel (or the next session) keeps the widths.
        panel.reset ();
        MarkerListPanel again (app);
        again.setSize (520, 420);
        auto& h2 = again.listTable ().getHeader ();
        CHECK (h2.getColumnWidth (1) == 170 && h2.getColumnWidth (3) == 95
               && h2.getTotalWidth () == again.listTable ().getVisibleContentWidth (),
               "#183: the widths come back: " + columns183::widths (h2));
    }
    CHECK (scAssertCounter ().count == assertsBefore,
           "#183: no JUCE assertion: " + juce::String (scAssertCounter ().count - assertsBefore));
    store.deleteFile ();
    wav.deleteFile ();
}

static void testSelectionColumns183()
{
    const juce::File wav = makeTempFile ("columns_183_sel.wav");
    persist_sineWav (wav);
    const juce::File store = makeTempFile ("columns183sel.recent");
    store.deleteFile ();
    const int assertsBefore = scAssertCounter ().count;
    {
        Application app (store);
        CHECK (app.openFile (wav), "#183: open wav");
        auto panel = std::make_unique<SelectionPanel> (app);
        panel->setSize (360, 380);
        panel->refresh ();
        auto& table = panel->listTable ();
        auto& h = table.getHeader ();
        auto& cols = panel->listColumns ();
        const int room = table.getVisibleContentWidth ();
        CHECK (h.getColumnWidth (1) == 120 && h.getTotalWidth () == room && cols.fillColumn () == 2,
               "#183: Name 120, Comment fills the list: " + columns183::widths (h) + " in " + juce::String (room));

        columns183::dragEdge (h, columns183::rightEdge (h, 1) - 1, columns183::rightEdge (h, 1) + 59);
        scPumpUntil ([&] { return cols.userWidth (1) == 180; }, 3000);
        columns183::settle ();
        CHECK (h.getColumnWidth (1) == 180 && h.getColumnWidth (2) == room - 180 && h.getTotalWidth () == room,
               "#183: dragging Name's edge resizes Name, Comment takes the rest: " + columns183::widths (h));
        CHECK (app.recentStore->getValue ("selections_column_widths") == "1:180",
               "#183: the Selection list remembers it: " + app.recentStore->getValue ("selections_column_widths"));

        const int comment = h.getColumnWidth (2);
        columns183::dragEdge (h, columns183::rightEdge (h, 2) - 1, columns183::rightEdge (h, 2) + 99);
        scPumpUntil ([&] { return cols.userWidth (2) == comment + 100; }, 3000);
        columns183::settle ();
        CHECK (h.getColumnWidth (2) == comment + 100 && h.getTotalWidth () > table.getVisibleContentWidth (),
               "#183: Comment dragged wider than the list: " + columns183::widths (h));

        panel.reset ();
        SelectionPanel again (app);
        again.setSize (360, 380);
        auto& h2 = again.listTable ().getHeader ();
        CHECK (h2.getColumnWidth (1) == 180 && h2.getColumnWidth (2) == comment + 100,
               "#183: the widths come back: " + columns183::widths (h2));

    }
    {
        // Saved text from elsewhere: unknown columns and bad widths are skipped.
        juce::TableListBox t;
        t.getHeader ().addColumn ("A", 1, 100, 30, -1, juce::TableHeaderComponent::notSortable);
        t.getHeader ().addColumn ("B", 2, 100, 30, -1, juce::TableHeaderComponent::notSortable);
        sc::ui::FillLastColumn probe (t);
        probe.begin ("9:300,1:-4,2:abc,1:150");
        t.setSize (400, 200);
        probe.layout ();
        CHECK (probe.toString () == "1:150" && t.getHeader ().getColumnWidth (1) == 150
               && t.getHeader ().getTotalWidth () == t.getVisibleContentWidth (),
               "#183: only known columns and real widths are restored: " + probe.toString ());
    }
    CHECK (scAssertCounter ().count == assertsBefore,
           "#183: no JUCE assertion: " + juce::String (scAssertCounter ().count - assertsBefore));
    store.deleteFile ();
    wav.deleteFile ();
}
