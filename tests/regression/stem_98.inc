// Issue #98: in the Stem Separation window's simple view, Sam Audio's Run
// said "Enter a description first." even with a description typed (a
// dangling else never read the simple view's text). Included by
// tests/UnitTests.cpp; uses its helpers (CHECK, writeWav, makeTempFile...).

static void testStemSimpleViewDescription()
{
    const juce::File wav = makeTempFile ("stem98.wav");
    writeWav (wav, 1, 8000.0, 2000, [] (int, int64_t, double) { return 0.1f; });
    const juce::File store = makeTempFile ("stem98.recent");
    store.deleteFile ();
    Application app (store);
    CHECK (app.openFile (wav), "#98: wav opened");
    std::unique_ptr<MainWindow> win (new MainWindow (app, "stem98"));
    win->menuItemSelected (MainWindow::MenuIDs::ToolsStemSeparate, 5);
    StemSeparationWindow* dlg = win->stemSepWindow ();
    CHECK (dlg != nullptr, "#98: the window opened");
    if (dlg == nullptr) { win.reset (); wav.deleteFile (); return; }

    dlg->setAdvancedForTest (false);
    dlg->descriptionEditor ()->setText ("a dog barking", false);
    auto descs = dlg->collectDescriptions ();
    CHECK (descs.size () == 1 && descs[0].text == "a dog barking",
           "#98: the simple view's description is used (it was ignored)");
    dlg->descriptionEditor ()->setText ("   ", false);
    CHECK (dlg->collectDescriptions ().empty (), "#98: a blank description is still refused");

    // Advanced view: only its non-empty rows, never the simple view's text.
    dlg->descriptionEditor ()->setText ("hidden simple text", false);
    dlg->setAdvancedForTest (true);
    auto& rows = dlg->descriptionsForTest ();
    rows.clear ();
    rows.push_back ({ "speech", {} });
    rows.push_back ({ "", {} });
    descs = dlg->collectDescriptions ();
    CHECK (descs.size () == 1 && descs[0].text == "speech",
           "#98: the advanced view takes its rows only (an empty row added the simple text)");

    win.reset ();
    store.deleteFile ();
    wav.deleteFile ();
}
