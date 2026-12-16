// Issue #277 (Max): improvements to the Issues panel.
//  - A click on an issue keeps the zoom like a click on a stored selection in
//    the Selection panel: the views pan just enough, and zoom out only when the
//    issue is wider than the view (never in). Already in view: nothing moves.
//  - F2 on an issue edits its Description (a comment's row: its text), not its
//    time stamp.
//  - The columns: Description, Status, Severity, Time; Description takes the
//    room the others leave.
// Included by tests/UnitTests.cpp after issues_258.inc (uses CHECK, makeTempFile,
// writeWav, scAssertCounter).

namespace issues277
{
    // The time window the views would show: onSetTimeWindow moves it, as
    // MainWindow does.
    struct Views
    {
        Application& app;
        int moves = 0;
        explicit Views (Application& a) : app (a)
        {
            app.onSetTimeWindow = [this] (double t0, double t1) { ++moves; app.viewStart = t0; app.viewEnd = t1; };
        }
        ~Views() { app.onSetTimeWindow = nullptr; }
        void show (double t0, double t1) { app.viewStart = t0; app.viewEnd = t1; moves = 0; }
        juce::String text() const { return juce::String (app.viewStart, 3) + " - " + juce::String (app.viewEnd, 3); }
    };

    static bool approx (double a, double b) { return std::abs (a - b) < 1e-6; }   // not "near": a macro on Windows
}

static void testIssuesFocus277()
{
    using issues277::approx;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File wav = makeTempFile ("issues277.wav");
    writeWav (wav, 1, 8000.0, 8000 * 4, [] (int, int64_t n, double) { return (float) (0.3 * std::sin ((double) n * 0.05)); });
    {
        Application app;
        CHECK (app.openFile (wav), "#277: open");
        FileDoc* d = app.doc();
        if (d == nullptr) { wav.deleteFile(); return; }
        app.setSelection ({ 1.0, 1.5 });
        const int a = app.createIssue ("short", sc::issues::Severity::Medium);
        app.setSelection ({ 0.5, 3.5 });
        const int wide = app.createIssue ("long", sc::issues::Severity::Low);
        app.setSelection ({});
        app.setPlayhead (3.0);
        const int point = app.createIssue ("tick", sc::issues::Severity::High);
        issues277::Views v (app);

        // In view: the zoom stays, nothing moves (a wide view never zooms in).
        v.show (0.0, 4.0);
        CHECK (app.focusIssue (a) && v.moves == 0 && app.selection == juce::Range<double> (1.0, 1.5),
               "#277: an issue in view: selected, the views stay where they are: " + v.text());
        CHECK (app.focusIssue (wide) && v.moves == 0, "#277: a wide issue in a wider view: no zoom in");

        // Out of view, narrower than the view: the views pan, the span kept.
        v.show (2.5, 3.5);
        CHECK (app.focusIssue (a) && v.moves == 1 && approx (app.viewEnd - app.viewStart, 1.0)
                   && app.viewStart <= 1.0 && app.viewEnd >= 1.5,
               "#277: an issue left of the view: the views pan to it, the zoom kept: " + v.text());
        v.show (0.0, 1.2);
        CHECK (app.focusIssue (a) && v.moves == 1 && approx (app.viewEnd - app.viewStart, 1.2)
                   && app.viewStart <= 1.0 && app.viewEnd >= 1.5,
               "#277: an issue past the view's end: the views pan just enough, the zoom kept: " + v.text());

        // Wider than the view: zoom out to it (10 % on each side), never in.
        v.show (1.0, 2.0);
        CHECK (app.focusIssue (wide) && v.moves == 1 && approx (app.viewStart, 0.2) && approx (app.viewEnd, 3.8),
               "#277: an issue wider than the view: the views zoom out to it: " + v.text());
        v.show (2.0, 2.2);
        CHECK (app.focusIssue (a) && approx (app.viewStart, 0.95) && approx (app.viewEnd, 1.55),
               "#277: a narrow view zooms out to a shorter issue too: " + v.text());

        // A point: in view, nothing moves; out of view, it comes to the middle.
        v.show (2.5, 3.5);
        CHECK (app.focusIssue (point) && v.moves == 0 && approx (app.playhead, 3.0), "#277: a point in view: the views stay");
        v.show (0.0, 1.0);
        CHECK (app.focusIssue (point) && v.moves == 1 && approx (app.viewStart, 2.5) && approx (app.viewEnd, 3.5),
               "#277: a point out of view comes to the middle, the zoom kept: " + v.text());
        juce::ignoreUnused (d);
    }
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#277: no JUCE assertion (focus)");
}

static void testIssuesPanel277()
{
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("issues277p.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("issues277p.wav");
    writeWav (wav, 1, 8000.0, 8000 * 4, [] (int, int64_t n, double) { return (float) (0.3 * std::sin ((double) n * 0.05)); });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#277: open (panel)");
        app.setSelection ({ 1.0, 1.5 });
        const int id = app.createIssue ("first line\nsecond line", sc::issues::Severity::Medium);
        app.doc()->issues.addComment (id, "a comment", 1000);

        IssuesPanel panel (app);
        panel.setSize (900, 400);
        panel.resized();
        auto& h = panel.listTable().getHeader();

        // The columns: the arrow, Description, Status, Severity, Time.
        juce::StringArray names;
        for (int i = 0; i < h.getNumColumns (true); ++i)
            names.add (h.getColumnName (h.getColumnIdOfIndex (i, true)));
        CHECK (names.joinIntoString ("|") == "|Description|Status|Severity|Time",
               "#277: the columns' order: " + names.joinIntoString ("|"));
        auto idOf = [&] (const juce::String& name)
        {
            for (int i = 0; i < h.getNumColumns (false); ++i)
                if (h.getColumnName (h.getColumnIdOfIndex (i, false)) == name) return h.getColumnIdOfIndex (i, false);
            return 0;
        };
        const int descCol = idOf ("Description"), timeCol = idOf ("Time");
        const int room = panel.listTable().getVisibleContentWidth();
        CHECK (h.getColumnWidth (timeCol) == 128 && h.getTotalWidth() == room && h.getColumnWidth (descCol) > 500,
               "#277: Description takes the room left, Time keeps its width: " + juce::String (h.getColumnWidth (descCol))
                   + " / " + juce::String (h.getColumnWidth (timeCol)) + " in " + juce::String (room));

        // F2 on an issue: its Description; on a comment's row: its text.
        auto& ed = panel.cellEditor();
        panel.setExpanded (id, true);
        CHECK (panel.numRows() == 3, "#277: the issue (two lines, #288) and its comment");
        CHECK (ed.editColumnFor (0) == descCol && ed.editColumnFor (2) == descCol,
               "#277: F2's column is Description, for the issue and its comment");
        panel.listTable().selectRow (0);
        CHECK (ed.editSelection() && ed.editingColumn() == descCol && ed.field().getText() == "first line\nsecond line",
               "#277: F2 edits the description: " + ed.field().getText().quoted());
        ed.field().setText ("edited", false);
        ed.commit();
        CHECK (app.doc()->issues.find (id)->description == "edited", "#277: the description changed through F2");
        panel.listTable().selectRow (1);
        CHECK (ed.editSelection() && ed.editingColumn() == descCol && ed.field().getText() == "a comment",
               "#277: F2 on a comment's row edits its text");
        ed.cancel();
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#277: no JUCE assertion (panel)");
}
