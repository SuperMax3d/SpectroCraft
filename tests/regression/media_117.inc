// Issue #117 (the Media panel: file name field, one row per file, live rows,
// "(open)", typed folder) and the document tabs' header menu (Open Containing
// Folder / Scale... / Close, issues #109 and #117). Included by
// tests/UnitTests.cpp; uses its helpers (CHECK, persist_sineWav, mkMouse...).

static void testMediaPanel()
{
    const juce::File dir = scTestTempDir ().getChildFile ("sc_test_media_117");
    dir.deleteRecursively ();
    dir.createDirectory ();
    const juce::File alpha = dir.getChildFile ("alpha take.wav");
    const juce::File beta  = dir.getChildFile ("beta.wav");
    const juce::File gamma = dir.getChildFile ("gamma.wav");
    const juce::File delta = dir.getChildFile ("sub").getChildFile ("delta.wav");
    delta.getParentDirectory ().createDirectory ();
    for (const auto& f : { alpha, beta, gamma, delta })
        persist_sineWav (f);   // 0.5 s each
    {
        MarkerManager mm;
        mm.addPointMarker (0.1, "door slam");
        CHECK (mm.saveSidecar (alpha), "#117: alpha's marker");
        MarkerManager md;
        md.addPointMarker (0.2, "door");
        CHECK (md.saveSidecar (delta), "#117: delta's marker (subfolder)");
        ScttData sctt;
        sctt.segments.push_back ({ 0.10, 0.30, "the door bell rings" });
        std::string err;
        CHECK (replaceScttChunkInWav (beta, scttToJson (sctt), &err), "#117: beta's transcription " + juce::String (err));
    }

    const juce::File store = makeTempFile ("media117.recent");
    store.deleteFile ();
    {
        Application app (store);
        MarkerFolderPanel panel (app);
        panel.setSize (780, 460);
        panel.setFolder (dir);
        panel.scanNow ();

        // Nothing typed: every file once, markers or not, with its length.
        CHECK (panel.numResultRows () == 3, "#117: an empty search lists each file once: " + juce::String (panel.numResultRows ()));
        bool filesOnly = true, lengths = true;
        for (int i = 0; i < panel.numResultRows (); ++i)
        {
            filesOnly = filesOnly && panel.resultRow (i).fileOnly;
            lengths = lengths && std::abs (panel.resultRow (i).m.end - 0.5) < 1e-6;
        }
        CHECK (filesOnly && lengths, "#117: file rows carry the file's duration");
        CHECK (panel.statusText ().contains ("3 files match"), "#117: the status counts files: " + panel.statusText ());

        // The file name field, with the same operators.
        panel.setFileQueryText ("alpha || gamma");
        CHECK (panel.numResultRows () == 2, "#117: file name OR");
        panel.setFileQueryText ("!alpha");
        CHECK (panel.numResultRows () == 2 && panel.resultRow (0).file == beta, "#117: file name NOT");
        panel.setFileQueryText ("TAKE");
        CHECK (panel.numResultRows () == 1 && panel.resultRow (0).file == alpha, "#117: file name, any case");
        panel.setFileQueryText ("");

        // Text in the second field: the markers (and segments) of those files.
        CHECK (panel.transcriptionToggle ().getButtonText () == "Transcriptions", "#117: the box reads Transcriptions");
        panel.setQueryText ("door");
        CHECK (panel.numResultRows () == 1 && ! panel.resultRow (0).fileOnly && panel.resultRow (0).m.name == "door slam",
               "#117: a search lists matching markers");
        panel.transcriptionToggle ().setToggleState (true, juce::sendNotificationSync);
        CHECK (panel.numResultRows () == 2, "#117: Transcriptions adds the matching segment");
        panel.setFileQueryText ("beta");
        CHECK (panel.numResultRows () == 1 && panel.resultRow (0).transcription, "#117: both fields together");
        panel.setFileQueryText ("");

        // The boxes sit to the right of their field.
        CHECK (panel.transcriptionToggle ().getX () > panel.searchField ().getRight ()
                   && panel.transcriptionToggle ().getY () == panel.searchField ().getY (),
               "#117: Titles / Comments / Transcriptions on the search field's right");
        CHECK (panel.fileField ().getBottom () <= panel.searchField ().getY (), "#117: the file name field above it");

        // Subfolders on, then off again: the subfolder's file comes and goes.
        panel.setQueryText ("door");
        for (auto* c : panel.getChildren ())
            if (auto* b = dynamic_cast<juce::ToggleButton*> (c); b != nullptr && b->getButtonText () == "Include subfolders")
            {
                b->setToggleState (true, juce::sendNotificationSync);
                CHECK (scPumpUntil ([&panel] { return ! panel.isScanning (); }, 15000), "#117: subfolder scan");
                CHECK (panel.numResultRows () == 3, "#117: the subfolder's marker joins: " + juce::String (panel.numResultRows ()));
                b->setToggleState (false, juce::sendNotificationSync);
                CHECK (scPumpUntil ([&panel] { return ! panel.isScanning (); }, 15000), "#117: rescan");
                CHECK (panel.numResultRows () == 2, "#117: unticked, the subfolder's file leaves the list: "
                                                        + juce::String (panel.numResultRows ()));
            }
        panel.setQueryText ("");

        // Already open in SpectroCraft.
        CHECK (app.openFile (gamma), "#117: gamma opened");
        panel.refreshOpenFiles ();
        CHECK (panel.isOpenInApp (gamma) && ! panel.isOpenInApp (alpha), "#117: the open file is marked");

        // Double-clicking a file row opens that file.
        juce::File opened;
        panel.onOpenFile = [&opened] (const juce::File& f) { opened = f; };
        if (auto* tm = panel.resultsTable ().getTableListBoxModel ())
            tm->cellDoubleClicked (1, 1, mkMouse (panel, 5, 5, {}, 2));
        CHECK (opened == panel.resultRow (1).file, "#117: a file row opens its file");

        // A file row exports the whole file.
        const juce::File outDir = scTestTempDir ().getChildFile ("sc_test_media_117_out");
        outDir.deleteRecursively ();
        outDir.createDirectory ();
        panel.resultsTable ().selectRow (2);
        juce::String err;
        CHECK (panel.exportSelectedTrimmedWavs (outDir, "{file}", &err) == 1, "#117: file row exported " + err);
        {
            juce::AudioFormatManager fm;
            fm.registerBasicFormats ();
            const auto files = outDir.findChildFiles (juce::File::findFiles, false, "*.wav");
            std::unique_ptr<juce::AudioFormatReader> r (files.isEmpty () ? nullptr : fm.createReaderFor (files[0]));
            CHECK (r != nullptr && r->lengthInSamples == 4000, "#117: the whole file is exported");
        }
        outDir.deleteRecursively ();

        // A typed folder.
        panel.pathField ().setText (delta.getParentDirectory ().getFullPathName (), false);
        CHECK (panel.applyTypedFolder () && panel.getFolder () == delta.getParentDirectory (), "#117: a typed folder is used");
        CHECK (scPumpUntil ([&panel] { return ! panel.isScanning (); }, 15000) && panel.numResultRows () == 1,
               "#117: ...and scanned");
        panel.pathField ().setText (dir.getChildFile ("no such folder").getFullPathName (), false);
        CHECK (! panel.applyTypedFolder () && panel.getFolder () == delta.getParentDirectory ()
                   && panel.statusText ().startsWith ("No such folder"),
               "#117: a missing folder is reported, the list stays");
        panel.pathField ().setText ("relative/path", false);
        CHECK (! panel.applyTypedFolder (), "#117: a relative path is not a folder");

        // Rows appear while the scan runs.
        panel.setLiveRefreshIntervalForTests (0);
        panel.setFolder (dir);
        CHECK (scPumpUntil ([&panel] { return ! panel.isScanning (); }, 15000), "#117: live scan finished");
        CHECK (panel.liveRefreshCount () > 0, "#117: the list was filled in during the scan");
        CHECK (panel.numResultRows () == 3, "#117: and holds every file at the end");
    }
    store.deleteFile ();
    dir.deleteRecursively ();
}

// The header menu of a document's tab acts on that tab's file (#109: its
// items did nothing; #117: Close).
static void testDocTabHeaderMenu()
{
    const juce::File a = makeTempFile ("tabmenu_a.wav");
    const juce::File b = makeTempFile ("tabmenu_b.wav");
    persist_sineWav (a);
    persist_sineWav (b);
    Application app;
    CHECK (app.openFile (a) && app.openFile (b), "#109: two files open");
    std::unique_ptr<MainWindow> win (new MainWindow (app, "tab menu"));
    win->setSize (1200, 800);
    FileDoc* da = app.docs[0].get ();
    FileDoc* db = app.docs[1].get ();
    const juce::String tabA = win->editorTabOfDoc (da->id), tabB = win->editorTabOfDoc (db->id);
    CHECK (tabA.isNotEmpty () && tabB.isNotEmpty () && tabA != tabB, "#109: each file has a tab: " + tabA + " " + tabB);
    CHECK (win->docForEditorTab (tabA) == da && win->docForEditorTab (tabB) == db, "#109: tab -> document");

    auto& dock = win->dockManager ();
    juce::StringArray items;
    {
        juce::PopupMenu m;
        if (dock.panelMenuExtender) dock.panelMenuExtender (m, tabA);
        for (juce::PopupMenu::MenuItemIterator it (m); it.next ();)
            items.add (it.getItem ().text);
    }
    CHECK (items.joinIntoString ("|") == "Open Containing Folder|Scale...|Close\tCtrl+W",
           "#117: Close after Scale... in a file tab's menu: " + items.joinIntoString ("|"));
    {
        juce::PopupMenu m;
        if (dock.panelMenuExtender) dock.panelMenuExtender (m, "markers");
        CHECK (m.getNumItems () == 0, "#109: other panels get no file items");
    }

    // Open Containing Folder from the other tab: that file becomes active and is shown.
    CHECK (app.doc () == db, "#109: b is active");
    dock.runPanelMenuResult (MainWindow::PanelFolderId, tabA, 0);
    CHECK (app.doc () == da && sc::files::lastRevealedForTests () == a,
           "#109: the tab's file is revealed: " + sc::files::lastRevealedForTests ().getFullPathName ());

    // Close closes the tab's file, not the panel.
    dock.runPanelMenuResult (MainWindow::PanelCloseId, tabB, 0);
    scDeliverPostedMessages ();
    CHECK (app.numDocs () == 1 && app.doc () == da, "#117: Close closes that file: " + juce::String (app.numDocs ()));
    CHECK (win->isPanelOpen ("editor"), "#117: the Editor panel stays");
    win.reset ();
    a.deleteFile ();
    b.deleteFile ();
}

