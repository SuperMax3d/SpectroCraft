// Issue #258 (Max): an issue tracker. Window > Issues (closed for a new user,
// the first time in the top-left group); an issue keeps the selection (its
// spectral shapes too) or the playhead, a description, a severity, a status
// and a discussion of stamped comments; Ctrl+F8 or the views' Create Issue
// (while the panel is open) asks for it in a short popup; the panel sorts,
// filters, expands, edits in place, deletes; everything through AI control
// (issues.*); the Media panel searches the files' stored selections and
// issues. Included by tests/UnitTests.cpp after mcp_207.inc (mcp207::call).

namespace issues258
{
    static juce::String rowsText (IssuesPanel& p)
    {
        juce::StringArray out;
        for (int r = 0; r < p.numRows(); ++r)
            if (p.rowAt (r).line == 0)   // an entry once (several lines take several rows, #288)
                out.add (juce::String (p.rowAt (r).issueId) + (p.rowAt (r).commentId >= 0 ? "." + juce::String (p.rowAt (r).commentId) : juce::String()));
        return out.joinIntoString (",");
    }

    static bool hasItem (const juce::PopupMenu& m, int id)
    {
        for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
            if (it.getItem().itemID == id) return true;
        return false;
    }
}

static void testIssuesModel258()
{
    namespace si = sc::issues;
    si::IssueList l;
    CHECK (l.empty(), "#258: an empty list");
    si::Issue a;
    a.description = "click at the start";
    a.time = 1000;
    a.start = 1.0;
    a.end = 2.0;
    const int idA = l.add (a).id;
    si::Issue b;
    b.description = "hum";
    b.severity = si::Severity::High;
    b.time = 2000;
    b.start = 3.0;   // a point
    const int idB = l.add (b).id;
    CHECK (idA == 1 && idB == 2 && l.find (idB)->isPoint() && ! l.find (idA)->isPoint(), "#258: ids, a range and a point");
    auto* c1 = l.addComment (idA, "first", 1500);
    auto* c2 = l.addComment (idA, "second", 1600);
    CHECK (c1 != nullptr && c2 != nullptr && l.find (idA)->discussion.size() == 2, "#258: comments added");
    const int c2id = l.find (idA)->discussion[1].id;
    CHECK (l.removeComment (idA, c2id) && l.find (idA)->discussion.size() == 1 && ! l.removeComment (idA, c2id),
           "#258: a comment deleted once");

    // Saved and read back, ids kept and new ones after the highest.
    si::IssueList back;
    CHECK (si::IssueList::fromVar (juce::JSON::parse (juce::JSON::toString (l.toVar())), back) && back.items.size() == 2
               && back.find (idA)->description == "click at the start" && back.find (idB)->severity == si::Severity::High
               && back.find (idA)->discussion.size() == 1 && back.find (idA)->discussion[0].text == "first"
               && back.find (idA)->discussion[0].time == 1500 && back.find (idB)->isPoint() && back.nextId == 3,
           "#258: JSON round trip: " + juce::JSON::toString (back.toVar(), true));
    CHECK (back.add ({}).id == 3 && back.addComment (idA, "x", 0)->id > l.find (idA)->discussion[0].id,
           "#258: new ids after the read ones");

    // Sort and filters.
    si::Filter f;
    auto order = si::shownOrder (l, f);
    CHECK (order.size() == 2 && l.items[(size_t) order[0]].id == idB, "#258: newest first by default");
    f.newestFirst = false;
    order = si::shownOrder (l, f);
    CHECK (l.items[(size_t) order[0]].id == idA, "#258: oldest first");
    f.severities[(int) si::Severity::High] = false;
    CHECK (si::shownOrder (l, f).size() == 1, "#258: a severity hidden");
    l.find (idA)->status = si::Status::Resolved;
    f.showResolved = false;
    CHECK (si::shownOrder (l, f).empty(), "#258: resolved hidden");

    // Time stamps: shown in local time, read back.
    juce::int64 ms = 0;
    const juce::int64 now = (juce::Time::currentTimeMillis() / 1000) * 1000;
    CHECK (si::parseTimeText (si::timeText (now), ms) && ms == now, "#258: a time stamp read back: " + si::timeText (now));
    CHECK (si::parseTimeText ("2026-12-15 14:05", ms) && si::timeText (ms) == "2026-12-15 14:05:00", "#258: without seconds");
    CHECK (! si::parseTimeText ("yesterday", ms) && ! si::parseTimeText ("2026-13-01 10:00", ms), "#258: not a date");
    si::Severity sv;
    CHECK (si::severityFromName ("critical", sv) && sv == si::Severity::Critical && ! si::severityFromName ("huge", sv),
           "#258: severity names");
}

static void testIssuesApplication258()
{
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("issues258.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("issues258.wav");
    writeWav (wav, 1, 8000.0, 8000 * 4, [] (int, int64_t n, double) { return (float) (0.3 * std::sin ((double) n * 0.07)); });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#258: open");
        auto* d = app.doc();
        if (d == nullptr) return;
        int changes = 0;
        app.onIssuesChanged = [&changes] { ++changes; };

        // On the selection; at the playhead without one.
        app.setSelection ({ 1.0, 1.5 });
        const int a = app.createIssue ("pop", sc::issues::Severity::High);
        app.setSelection ({});
        app.setPlayhead (2.5);
        const int b = app.createIssue ("hiss", sc::issues::Severity::Medium);
        const auto* ia = d->issues.find (a);
        const auto* ib = d->issues.find (b);
        CHECK (ia != nullptr && ib != nullptr && ia->start == 1.0 && ia->end == 1.5 && ib->isPoint() && ib->start == 2.5
                   && ia->severity == sc::issues::Severity::High && ia->time > 0 && changes == 2 && d->metaDirty,
               "#258: an issue on the selection, one at the playhead");

        // With a spectral selection: its shapes and its band are kept.
        app.setSelection ({ 0.2, 0.6 });
        d->spectralSel.addRect (0.2, 0.6, 300.0, 900.0, false);
        app.refreshSpectralSelectionUI();
        const int c = app.createIssue ("whistle", sc::issues::Severity::Low);
        const auto* ic = d->issues.find (c);
        CHECK (ic != nullptr && ic->hasSpectral() && std::abs (ic->lowHz - 300.0) < 1e-6 && std::abs (ic->highHz - 900.0) < 1e-6
                   && ic->spectral.isNotEmpty(),
               "#258: the spectral selection kept with the issue");

        // Focus: the place selected and in view (from a narrower view it
        // zooms out to it; issue #277: a wider view only pans, see issues_277.inc).
        double w0 = -1.0, w1 = -1.0;
        app.onSetTimeWindow = [&] (double t0, double t1) { w0 = t0; w1 = t1; };
        app.viewStart = 2.0;
        app.viewEnd = 2.2;
        app.clearSpectralSelection();
        CHECK (app.focusIssue (c) && app.selection == juce::Range<double> (0.2, 0.6) && ! d->spectralSel.empty()
                   && w0 < 0.2 && w1 > 0.6 && w1 - w0 < 1.0,
               "#258: focus selects the issue's range and shapes, zooms around it: " + juce::String (w0) + " - " + juce::String (w1));
        CHECK (app.focusIssue (b) && app.selection.isEmpty() && d->spectralSel.empty() && std::abs (app.playhead - 2.5) < 1e-9,
               "#258: a point issue: no selection, the playhead there");
        CHECK (! app.focusIssue (999), "#258: no such issue");

        // A cut before them moves them; undo puts them back.
        app.setSelection ({ 0.0, 0.5 });
        CHECK (app.del(), "#258: cut 0.5 s");
        CHECK (std::abs (d->issues.find (a)->start - 0.5) < 1e-3 && std::abs (d->issues.find (b)->start - 2.0) < 1e-3,
               "#258: the issues follow the cut");
        d->issues.addComment (a, "kept through undo", 5);
        app.undoSteps (1);
        CHECK (std::abs (d->issues.find (a)->start - 1.0) < 1e-3 && std::abs (d->issues.find (b)->start - 2.5) < 1e-3
                   && d->issues.find (a)->discussion.size() == 1,
               "#258: undo puts their places back (a comment added since stays)");

        // Saved in the WAV, read back.
        std::string err;
        CHECK (app.saveActiveDocMeta (&err), "#258: Save Metadata: " + juce::String (err));
        const auto saved = juce::JSON::toString (d->issues.toVar());
        app.onIssuesChanged = nullptr;
        app.onSetTimeWindow = nullptr;
        {
            Application app2 (store);
            CHECK (app2.openFile (wav) && app2.doc() != nullptr && app2.doc()->issues.items.size() == 3
                       && juce::JSON::toString (app2.doc()->issues.toVar()) == saved,
                   "#258: the issues are saved with the file and read back");
        }
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#258: no JUCE assertion (application)");
}

static void testIssuesPanel258()
{
    using namespace issues258;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("issues258p.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("issues258p.wav");
    writeWav (wav, 1, 8000.0, 8000 * 4, [] (int, int64_t n, double) { return (float) (0.3 * std::sin ((double) n * 0.05)); });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#258: open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "issues258"));
        win->setSize (1200, 800);
        win->resized();
        auto* panel = win->issuesPanel();
        CHECK (panel != nullptr, "#258: the panel exists");
        if (panel == nullptr) return;

        // Window > Issues, closed for a new user; opened, in the top-left group.
        const int wIdx = win->getMenuBarNames().indexOf ("Window");
        int issuesItem = 0;
        bool ticked = true;
        juce::StringArray windowItems;
        const auto windowMenu = win->getMenuForIndex (wIdx, "Window");
        for (juce::PopupMenu::MenuItemIterator it (windowMenu); it.next();)
        {
            windowItems.add (it.getItem().text);
            if (it.getItem().text == "Issues") { issuesItem = it.getItem().itemID; ticked = it.getItem().isTicked; }
        }
        CHECK (issuesItem != 0 && ! ticked && ! win->isPanelOpen ("issues"), "#258: Window > Issues, closed by default: " + windowItems.joinIntoString ("|"));

        // The views offer Create Issue only while the panel is open.
        const std::array<int, 3> mr { 1024, 4096, 16384 };
        CHECK (! hasItem (SpectralView::contextMenuFor (app, 0.5, 440.0, false, 4096, mr, -1, -1), CtxCreateIssue),
               "#258: no Create Issue while the panel is closed");
        win->menuItemSelected (issuesItem, wIdx);
        CHECK (win->isPanelOpen ("issues") && win->dockManager().groupTabs ("issues").contains ("fft"),
               "#258: checked, it opens beside Frequency Analysis (the top-left group): "
                   + win->dockManager().groupTabs ("issues").joinIntoString (","));
        CHECK (hasItem (SpectralView::contextMenuFor (app, 0.5, 440.0, false, 4096, mr, -1, -1), CtxCreateIssue),
               "#258: the spectrogram's menu has Create Issue");
        CHECK (win->shortcutUsedBy ("cmd+f8").isNotEmpty(), "#258: Ctrl+F8 is taken");

        // Ctrl+F8: the popup's answer makes the issue; Cancel makes none.
        int asked = 0;
        std::optional<std::pair<juce::String, sc::issues::Severity>> answer;
        win->createIssueAnswerForTests = [&] { ++asked; return answer; };
        const juce::KeyPress ctrlF8 (juce::KeyPress::F8Key, juce::ModifierKeys::commandModifier, 0);
        app.setSelection ({ 1.0, 2.0 });
        CHECK (win->keyPressed (ctrlF8, nullptr) && asked == 1 && app.doc()->issues.empty(), "#258: Cancel makes no issue");
        answer = std::make_pair (juce::String ("click"), sc::issues::Severity::Medium);
        win->keyPressed (ctrlF8, nullptr);
        CHECK (app.doc()->issues.items.size() == 1 && panel->numRows() == 1 && panel->selectedIssueIds() == std::vector<int> { 1 },
               "#258: Ctrl+F8 makes the issue, selected in the panel: " + rowsText (*panel));
        // From the context menu, with the panel closed it opens again.
        win->setPanelVisible ("issues", false);
        app.setSelection ({});
        app.setPlayhead (3.0);
        answer = std::make_pair (juce::String ("rumble\nlow"), sc::issues::Severity::Critical);
        win->handleContextMenuAction (CtxCreateIssue);
        CHECK (win->isPanelOpen ("issues") && app.doc()->issues.items.size() == 2 && app.doc()->issues.find (2)->isPoint()
                   && app.doc()->issues.find (2)->severity == sc::issues::Severity::Critical,
               "#258: Create Issue at the playhead; the panel opens to show it");
        win->createIssueAnswerForTests = nullptr;

        // The real popup: Submit needs a description; Medium by default.
        {
            IssueCreateView v ("At the playhead");
            juce::String got;
            sc::issues::Severity sev = sc::issues::Severity::Low;
            v.onSubmit = [&] (const juce::String& t, sc::issues::Severity s) { got = t; sev = s; };
            CHECK (! v.submitButton().isEnabled() && v.severityBox().getText() == "Medium", "#258: the popup: empty, Medium");
            v.descriptionField().setText ("  noise burst ", false);
            v.descriptionField().onTextChange();
            CHECK (v.submitButton().isEnabled(), "#258: Submit enabled with a text");
            v.severityBox().setSelectedId (3, juce::sendNotificationSync);
            v.submit();
            CHECK (got == "noise burst" && sev == sc::issues::Severity::High, "#258: Submit gives the text and the severity");
        }

        // Newest first; a click on an issue selects its place.
        CHECK (rowsText (*panel) == "2,1", "#258: newest first: " + rowsText (*panel));
        panel->listTable().selectRow (panel->rowOfIssue (1));
        CHECK (app.selection == juce::Range<double> (1.0, 2.0), "#258: a click on the issue selects its range");
        panel->sortBox().setSelectedId (2, juce::sendNotificationSync);
        CHECK (rowsText (*panel) == "1,2" && ! panel->filter().newestFirst, "#258: oldest first");

        // A discussion: Add Comment, expand / collapse.
        panel->listTable().selectRow (0);
        panel->commentField().setText ("checked twice", false);
        CHECK (panel->addComment ({}) && rowsText (*panel) == "1,1.1,2" && panel->commentField().isEmpty(),
               "#258: Add Comment shows the discussion: " + rowsText (*panel));
        panel->setExpanded (1, false);
        CHECK (rowsText (*panel) == "1,2", "#258: collapsed: the description only");
        panel->setAllExpanded (true);
        CHECK (rowsText (*panel) == "1,1.1,2", "#258: Expand All");

        // Edited in place: a comment's text and its time stamp.
        auto& ed = panel->cellEditor();
        CHECK (ed.onCommit (1, 5, "checked three times") && app.doc()->issues.find (1)->discussion[0].text == "checked three times",
               "#258: a comment edited");
        CHECK (ed.onCommit (1, 2, "2026-01-02 03:04:05")
                   && sc::issues::timeText (app.doc()->issues.find (1)->discussion[0].time) == "2026-01-02 03:04:05",
               "#258: a comment's time stamp edited");
        CHECK (! ed.onCommit (0, 2, "not a date") && ed.onCommit (0, 5, "click, again"), "#258: a bad date refused; the description edited");
        CHECK (ed.allowsLineBreaks (0, 5) && ! ed.allowsLineBreaks (0, 2), "#258: Shift+Enter in the texts only");

        // Several selected: Resolve, Severity, the Show menu.
        juce::SparseSet<int> all;
        all.addRange ({ 0, panel->numRows() });
        panel->listTable().setSelectedRows (all, juce::sendNotificationSync);
        CHECK (panel->selectedIssueIds().size() == 2, "#258: two issues selected");
        panel->runContextMenuItem (IssuesPanel::ctxResolve, 0);
        CHECK (app.doc()->issues.find (1)->status == sc::issues::Status::Resolved
                   && app.doc()->issues.find (2)->status == sc::issues::Status::Resolved,
               "#258: both resolved from the right-click menu");
        panel->runContextMenuItem (IssuesPanel::ctxSeverityBase + 0, 0);
        CHECK (app.doc()->issues.find (2)->severity == sc::issues::Severity::Low, "#258: severity changed for both");
        panel->listTable().selectRow (0);
        panel->runContextMenuItem (IssuesPanel::ctxReopen, 0);
        panel->runContextMenuItem (IssuesPanel::ctxSeverityBase + 2, 0);
        CHECK (app.doc()->issues.find (1)->status == sc::issues::Status::Open
                   && app.doc()->issues.find (1)->severity == sc::issues::Severity::High
                   && app.doc()->issues.find (2)->status == sc::issues::Status::Resolved,
               "#258: one reopened, High again");
        auto f = panel->filter();
        f.showResolved = false;
        panel->setFilter (f);
        CHECK (rowsText (*panel) == "1,1.1", "#258: Show: resolved hidden: " + rowsText (*panel));
        f.showResolved = true;
        f.severities[(int) sc::issues::Severity::Low] = false;
        panel->setFilter (f);
        CHECK (rowsText (*panel) == "1,1.1", "#258: Show: Low hidden");
        f.severities[(int) sc::issues::Severity::Low] = true;
        panel->setFilter (f);
        CHECK (app.recentStore->getValue ("issues_filter").contains ("\"newestFirst\": false"), "#258: sort and filters remembered");

        // DEL: a comment row alone deletes the comment; an issue row the issue.
        panel->listTable().selectRow (1);
        panel->deleteSelected();
        CHECK (app.doc()->issues.find (1)->discussion.empty() && app.doc()->issues.items.size() == 2, "#258: a comment deleted");
        panel->listTable().selectRow (panel->rowOfIssue (2));
        panel->deleteSelected();
        CHECK (app.doc()->issues.items.size() == 1 && app.doc()->issues.find (2) == nullptr, "#258: DEL deletes the selected issue");

        // F2 on the list edits the issue's description (issue #277).
        panel->listTable().selectRow (0);
        CHECK (ed.editSelection(), "#258: F2 opens a field");
        ed.cancel();
        win.reset();
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#258: no JUCE assertion (panel)");
}

static void testIssuesMcp258()
{
    using mcp207::call;
    Application app;
    const juce::File wav = makeTempFile ("issues258m.wav");
    writeWav (wav, 1, 8000.0, 8000 * 3, [] (int, int64_t n, double) { return (float) (0.3 * std::sin ((double) n * 0.05)); });
    CHECK (app.openFile (wav), "#258: open");
    const int assertsBefore = scAssertCounter().count.load();

    app.setSelection ({ 0.5, 1.0 });
    auto r = call (app, "issues.create", mcp207::parse (R"({"description":"pop","severity":"High"})"));
    CHECK (ctlOk (r) && (int) ctlResult (r)["id"] == 1 && mcp207::closeTo (ctlResult (r)["start"], 0.5)
               && mcp207::closeTo (ctlResult (r)["end"], 1.0) && ctlResult (r)["severity"].toString() == "High",
           "#258: issues.create on the selection: " + scctl::toLine (r));
    r = call (app, "issues.create", mcp207::parse (R"({"description":"tick","start":2.0,"time":"2026-12-01 10:00:00"})"));
    CHECK (ctlOk (r) && (bool) ctlResult (r)["point"] && ctlResult (r)["time"].toString() == "2026-12-01 10:00:00"
               && ctlResult (r)["severity"].toString() == "Medium",
           "#258: issues.create at a given time, its own stamp: " + scctl::toLine (r));
    CHECK (ctlCode (call (app, "issues.create", mcp207::parse (R"({"description":"x","start":9.0})"))) == "invalid_params"
               && ctlCode (call (app, "issues.create", mcp207::parse (R"({"description":" "})"))) == "invalid_params",
           "#258: outside the file or no description: refused");

    r = call (app, "issues.addComment", mcp207::parse (R"({"id":1,"text":"seen again"})"));
    const int cid = (int) ctlResult (r)["comment"]["commentId"];
    CHECK (ctlOk (r) && cid > 0, "#258: issues.addComment: " + scctl::toLine (r));
    r = call (app, "issues.updateComment", juce::JSON::parse ("{\"id\":1,\"commentId\":" + juce::String (cid)
                                                              + ",\"text\":\"seen twice\",\"time\":\"2026-12-02 08:30:00\"}"));
    CHECK (ctlOk (r) && ctlResult (r)["comment"]["text"].toString() == "seen twice"
               && ctlResult (r)["comment"]["time"].toString() == "2026-12-02 08:30:00",
           "#258: issues.updateComment: " + scctl::toLine (r));
    r = call (app, "issues.update", mcp207::parse (R"({"id":2,"description":"tick tick","severity":"Critical","start":1.5,"end":2.5})"));
    CHECK (ctlOk (r) && ! (bool) ctlResult (r)["point"] && ctlResult (r)["description"].toString() == "tick tick",
           "#258: issues.update: " + scctl::toLine (r));
    r = call (app, "issues.setStatus", mcp207::parse (R"({"ids":[1,2],"status":"Resolved"})"));
    CHECK (ctlOk (r) && (int) ctlResult (r)["changed"] == 2, "#258: issues.setStatus");
    r = call (app, "issues.list", mcp207::parse (R"({"status":"Resolved","sort":"oldest"})"));
    CHECK (ctlOk (r) && (int) ctlResult (r)["count"] == 2 && (int) ctlResult (r)["issues"][0]["id"] == 2
               && ctlResult (r)["issues"][1]["discussion"].size() == 1,
           "#258: issues.list, oldest first (by time stamp): " + scctl::toLine (r).substring (0, 300));
    r = call (app, "issues.list", mcp207::parse (R"({"severity":"High"})"));
    CHECK (ctlOk (r) && (int) ctlResult (r)["count"] == 1, "#258: issues.list by severity");
    r = call (app, "issues.focus", mcp207::parse (R"({"id":2})"));
    CHECK (ctlOk (r) && app.selection == juce::Range<double> (1.5, 2.5), "#258: issues.focus selects its place");
    r = call (app, "issues.deleteComment", juce::JSON::parse ("{\"id\":1,\"commentId\":" + juce::String (cid) + "}"));
    CHECK (ctlOk (r) && ctlResult (r)["discussion"].size() == 0, "#258: issues.deleteComment");
    r = call (app, "issues.get", mcp207::parse (R"({"id":1})"));
    CHECK (ctlOk (r) && ctlResult (r)["description"].toString() == "pop", "#258: issues.get");
    CHECK (ctlCode (call (app, "issues.get", mcp207::parse (R"({"id":42})"))) == "invalid_params", "#258: no such issue");
    r = call (app, "issues.delete", mcp207::parse (R"({"ids":[1,2]})"));
    CHECK (ctlOk (r) && (int) ctlResult (r)["deleted"] == 2 && app.doc()->issues.empty(), "#258: issues.delete");

    CHECK (scAssertCounter().count.load() == assertsBefore, "#258: no JUCE assertion (AI control)");
    wav.deleteFile();
}

static void testIssuesMediaSearch258()
{
    const juce::File dir = scTestTempDir().getChildFile ("sc_test_issues_258");
    dir.deleteRecursively();
    dir.createDirectory();
    const juce::File wav = dir.getChildFile ("take.wav");
    persist_sineWav (wav);
    const juce::File store = makeTempFile ("issues258s.recent");
    store.deleteFile();
    {
        Application app (store);
        CHECK (app.openFile (wav), "#258: open");
        auto* d = app.doc();
        SavedSpectralSelection s;
        s.name = "Harmonic band";
        s.comment = "rattle under the voice";
        s.data.addRect (0.1, 0.3, 200.0, 800.0, false);
        d->savedSelections.push_back (s);
        app.setSelection ({ 0.2, 0.4 });
        const int id = app.createIssue ("buzz in the left channel", sc::issues::Severity::Medium);
        d->issues.addComment (id, "maybe the cable", 0);
        std::string err;
        CHECK (app.saveActiveDocMeta (&err), "#258: saved: " + juce::String (err));

        MarkerFolderPanel panel (app);
        panel.setSize (780, 460);
        CHECK (panel.options().searchSelectionNames && panel.options().searchSelectionComments
                   && panel.options().searchIssueDescriptions && panel.options().searchIssueDiscussions,
               "#258: the four new filters ticked for a new user");
        panel.setFolder (dir);
        panel.scanNow();
        auto rowsFor = [&] (const juce::String& q)
        {
            panel.setQueryText (q);
            juce::StringArray out;
            for (int i = 0; i < panel.numResultRows(); ++i)
                out.add (panel.resultRow (i).selection ? "selection" : panel.resultRow (i).issue ? "issue" : "other");
            return out.joinIntoString (",");
        };
        CHECK (rowsFor ("harmonic") == "selection", "#258: a selection name found: " + rowsFor ("harmonic"));
        CHECK (rowsFor ("rattle") == "selection", "#258: a selection comment found");
        CHECK (rowsFor ("buzz") == "issue", "#258: an issue description found");
        CHECK (rowsFor ("cable") == "issue", "#258: an issue discussion found");
        panel.toggleOption (MarkerFolderPanel::optIssueDiscussions);
        CHECK (rowsFor ("cable").isEmpty() && ! app.settings.mediaIssueDiscussions, "#258: Issue Discussions unticked: not found");
        panel.toggleOption (MarkerFolderPanel::optSelectionNames);
        CHECK (rowsFor ("harmonic").isEmpty() && rowsFor ("rattle") == "selection", "#258: Selection Names unticked");
        panel.setQueryText ("buzz");
        CHECK (panel.numResultRows() == 1 && std::abs (panel.resultRow (0).m.start - 0.2) < 1e-6
                   && std::abs (panel.resultRow (0).m.end - 0.4) < 1e-6,
               "#258: the issue's row carries its place");
    }
    store.deleteFile();
    dir.deleteRecursively();
}
