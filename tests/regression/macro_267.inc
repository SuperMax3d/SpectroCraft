// Issue #267 (Max): Shift+F2 (Ctrl+F2 until issue #279) runs a short macro on the text F2 would edit in
// the focused list: several find / replace rules (regular expressions), one
// per line, applied together so they can cycle words; set in Window >
// Configuration > View, with examples. Also Max's answer on PR #259: F2 on a
// transcription segment edits its Text. Included by tests/UnitTests.cpp.

static void testTextMacroRules267()
{
    namespace sm = sc::macro;
    const auto& ex = sm::examples();
    CHECK (ex.size() >= 2, "#267: examples offered");
    if (ex.size() < 2) return;

    // Example 1: <TODO> added at the start, or taken away.
    const auto todo = sm::parse (ex[0].text);
    CHECK (todo.errors.isEmpty() && todo.rules.size() == 2, "#267: the <TODO> example reads: " + sm::describe (todo));
    CHECK (sm::apply (todo, "fix the hum") == "<TODO> fix the hum", "#267: <TODO> added: " + sm::apply (todo, "fix the hum"));
    CHECK (sm::apply (todo, "<TODO> fix the hum") == "fix the hum", "#267: <TODO> taken away");
    CHECK (sm::apply (todo, "") == "<TODO> ", "#267: an empty text gets it too");

    // Example 2: the three words cycle, all at once (they do not chain).
    const auto cycle = sm::parse (ex[1].text);
    CHECK (cycle.errors.isEmpty() && cycle.rules.size() == 3, "#267: the cycle example reads");
    CHECK (sm::apply (cycle, "<TODO> a") == "<IN PROGRESS> a" && sm::apply (cycle, "<IN PROGRESS> a") == "<DONE> a"
               && sm::apply (cycle, "<DONE> a") == "<TODO> a",
           "#267: <TODO> -> <IN PROGRESS> -> <DONE> -> <TODO>");
    CHECK (sm::apply (cycle, "<TODO> x <DONE> y <IN PROGRESS>") == "<IN PROGRESS> x <TODO> y <DONE>",
           "#267: every word of the text moves once: " + sm::apply (cycle, "<TODO> x <DONE> y <IN PROGRESS>"));
    const auto numbers = sm::parse ("<1> => <2>\n<2> => <3>\n<3> => <1>");
    CHECK (sm::apply (numbers, "<1><2><3>") == "<2><3><1>", "#267: <1> by <2>, <2> by <3>, <3> by <1>");
    CHECK (sm::apply (numbers, "no tag") == "no tag", "#267: nothing matches: the text stays");

    // The end of the text: added, or taken away (not put back at once).
    const auto end = sm::parse (" ?\\[checked\\]$ => \n$ =>  [checked]");
    CHECK (end.errors.isEmpty() && sm::apply (end, "take 2") == "take 2 [checked]"
               && sm::apply (end, "take 2 [checked]") == "take 2",
           "#267: [checked] at the end, both ways: " + sm::apply (end, "take 2 [checked]"));

    // Groups, $& and $$, \n; comments and empty lines left out.
    const auto groups = sm::parse ("# swap the two words around @\n\n(\\w+)@(\\w+) => $2@$1\nprice => $$ $&");
    CHECK (groups.errors.isEmpty() && groups.rules.size() == 2, "#267: comments and empty lines left out");
    CHECK (sm::apply (groups, "left@right") == "right@left", "#267: $1 and $2 are the rule's own groups");
    CHECK (sm::apply (groups, "a price") == "a $ price", "#267: $$ and $&: " + sm::apply (groups, "a price"));
    CHECK (sm::apply (sm::parse ("; => \\n"), "a;b") == "a\nb", "#267: \\n is a new line");
    CHECK (sm::apply (sm::parse ("(a)(b) => x\n(c) => [$1]"), "abc") == "x[c]",
           "#267: a later rule's groups are its own, not the earlier rules'");

    // Errors: the line is named, the other rules still work.
    const auto bad = sm::parse ("no arrow here\n( => x\nok => fine");
    CHECK (bad.errors.size() == 2 && bad.errors[0].startsWith ("Line 1") && bad.errors[1].startsWith ("Line 2")
               && bad.rules.size() == 1 && sm::apply (bad, "ok") == "fine",
           "#267: bad lines named, left out: " + bad.errors.joinIntoString (" / "));
    CHECK (sm::describe (sm::parse ("")).containsIgnoreCase ("no rule") && sm::apply (sm::parse (""), "same") == "same",
           "#267: no macro: the text stays");
    CHECK (sm::describe (cycle).startsWith ("3 rules"), "#267: the state line: " + sm::describe (cycle));
}

static void testTextMacroLists267()
{
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("macro267.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("macro267.wav");
    writeWav (wav, 1, 8000.0, 32000, [] (int, int64_t, double) { return 0.25f; });   // 4 s
    {
        Application app (store);
        CHECK (app.openFile (wav), "#267: wav opened");
        app.markers().addRegionMarker (0.5, 1.0, "<TODO> door");
        app.markers().addPointMarker (2.0, "step");
        app.markers().addPointMarker (3.0, "<DONE> bell");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "macro267"));
        win->setSize (1200, 800);
        win->resized();

        // Window > Configuration > View: the macro's field, its state, the examples.
        auto* cfg = win->configurationPanel();
        CHECK (cfg != nullptr && cfg->viewTextFor ("macro") != nullptr && app.settings.textMacro.isEmpty(),
               "#267: the View tab has the macro field, empty for a new user");
        if (cfg == nullptr) return;
        auto* mp = win->markersPanelComp();
        if (mp == nullptr) return;
        mp->refresh();
        mp->selectRow (1);
        auto& table = mp->listTable();
        CHECK (win->macroListSelection (&table) && app.markers().markers()[1].name == "step"
                   && win->lastNoticeForTests().contains ("Configuration"),
               "#267: no macro: Shift+F2 says where to set one: " + win->lastNoticeForTests());

        CHECK (cfg->pickViewTextExample ("macro", 1) && app.settings.textMacro == sc::macro::examples()[1].text
                   && cfg->viewTextStatus ("macro").startsWith ("3 rules"),
               "#267: Examples fills the field and the setting: " + cfg->viewTextStatus ("macro"));
        CHECK (app.recentStore->getValue ("text_macro") == app.settings.textMacro, "#267: the macro is saved");
        cfg->setViewText ("macro", "( => x");
        CHECK (cfg->viewTextStatus ("macro").startsWith ("Line 1"), "#267: an error is shown: " + cfg->viewTextStatus ("macro"));
        cfg->pickViewTextExample ("macro", 1);

        // Shift+F2 on the selected markers (their Title, what F2 edits).
        juce::SparseSet<int> all;
        all.addRange ({ 0, table.getNumRows() });
        table.setSelectedRows (all, juce::sendNotificationSync);
        CHECK (win->macroListSelection (table.getViewport()), "#267: Shift+F2 with the Markers list focused");
        const auto& m = app.markers().markers();
        CHECK (m.size() == 3 && m[0].name == "<IN PROGRESS> door" && m[1].name == "step" && m[2].name == "<TODO> bell",
               "#267: every selected marker's title cycles: " + m[0].name + " | " + m[1].name + " | " + m[2].name);
        CHECK (win->lastNoticeForTests().contains ("2 texts"), "#267: the notice counts them: " + win->lastNoticeForTests());
        mp->selectRow (0);
        win->macroListSelection (&table);
        CHECK (app.markers().markers()[0].name == "<DONE> door" && app.markers().markers()[2].name == "<TODO> bell",
               "#267: one selected: that one only");

        // With the field open (F2), Shift+F2 changes the field's text.
        auto& ed = mp->cellEditor();
        CHECK (ed.editSelection() && ed.isEditing(), "#267: F2 opens the field");
        ed.field().setText ("<TODO> typed", false);
        CHECK (ed.applyToSelection ([] (const juce::String& t) { return t + "!"; }) == 1
                   && ed.field().getText() == "<TODO> typed!" && ed.isEditing(),
               "#267: the open field's text is changed, the edit goes on");
        ed.cancel();

        // Not in a list: nothing; the key is reserved.
        CHECK (! win->macroListSelection (win->spectralViewComp()) && ! win->macroListSelection (nullptr),
               "#267: the focus outside the lists: nothing");
        // Issue #279: Shift+F2 (Ctrl+F2 before) is the main window's key; Ctrl+F2 is free.
        CHECK (win->shortcutUsedBy ("shift+f2").isNotEmpty() && win->shortcutUsedBy ("cmd+f2").isEmpty(),
               "#279: Shift+F2 is the main window's key, Ctrl+F2 no longer");
        using LK = MainWindow::ListKey;
        CHECK (MainWindow::listKeyFor (juce::KeyPress (juce::KeyPress::F2Key, juce::ModifierKeys::shiftModifier, 0)) == LK::macro
                   && MainWindow::listKeyFor (juce::KeyPress (juce::KeyPress::F2Key, juce::ModifierKeys::commandModifier, 0)) == LK::none
                   && MainWindow::listKeyFor (juce::KeyPress (juce::KeyPress::F2Key, juce::ModifierKeys::noModifiers, 0)) == LK::edit,
               "#279: Shift+F2 runs the macro, Ctrl+F2 does nothing, F2 edits");

        // The Selection list: a stored selection's Name.
        if (auto* sp = win->selectionPanelComp())
        {
            SavedSpectralSelection s;
            s.name = "<TODO> band";
            s.data.addRect (0.1, 0.4, 100.0, 300.0, false);
            app.doc()->savedSelections.push_back (s);
            sp->refresh();
            sp->listTable().selectRow (0);
            CHECK (win->macroListSelection (&sp->listTable()) && app.doc()->savedSelections[0].name == "<IN PROGRESS> band",
                   "#267: Shift+F2 on a stored selection's Name");
        }
        win.reset();
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#267: no JUCE assertion");
}

#if defined(SC_ENABLE_AI) && SC_ENABLE_AI
static void testTextMacroTranscription267()
{
    const juce::File wav = makeTempFile ("macro267t.wav");
    writeWav (wav, 1, 8000.0, 16000, [] (int, int64_t, double) { return 0.25f; });
    {
        Application app;
        CHECK (app.openFile (wav), "#267: wav opened");
        app.doc()->setTranscription ({ { 0.1, 0.5, "hello" }, { 1.0, 1.4, "world" } });
        TranscriptionPanel tp (app);
        tp.setSize (320, 300);
        tp.refresh();
        tp.listTable().selectRow (0);
        auto& ed = tp.cellEditor();
        CHECK (ed.editColumnFor (0) == 4, "#259: F2 on a segment opens its Text");
        CHECK (ed.applyToSelection ([] (const juce::String& t) { return "<TODO> " + t; }) == 1
                   && app.doc()->sctt.segments[0].text == "<TODO> hello" && app.doc()->sctt.segments[1].text == "world",
               "#267: Shift+F2 changes the segment's Text");
    }
    wav.deleteFile();
}
#endif
