// Desktop issues #103-#110: Resample presets, Ctrl+Shift+C, unsaved-changes
// question, footer "View:" range and double-clicks, Markers - Folder
// (shortcut, folder, transcription search) and the file-browser helpers.
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, writeWav,
// makeTempFile, mkMouse, scPumpUntil, persist_sineWav...).

static juce::File d103WriteWav (const juce::String& name, int chans = 1, double rate = 8000.0)
{
    const juce::File wav = makeTempFile (name);
    writeWav (wav, chans, rate, 4000, [] (int, int64_t f, double r)
             { return 0.25f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 300.0 * (double) f / r); });
    return wav;
}

// #107: with no selection the footer's range fields show the viewed range,
// read-only, behind "View:"; a selection takes them back ("Sel:").
// #110: double-clicking "View:" / the sample rate / "Diagnostic log".
static void testFooterViewRange()
{
    StatusBar bar;
    bar.setSize (1100, 20);
    CHECK (! bar.selFieldsVisible () && bar.rangeLabelText ().isEmpty (), "#107: nothing to show at first");

    bar.setViewRange (2.0, 6.0);
    CHECK (bar.selFieldsVisible (), "#107: the viewed range shows without a selection");
    CHECK (bar.showsViewRange () && bar.rangeLabelText () == "View:", "#107: labelled View:");
    CHECK (bar.getSelStartText () == "2.000" && bar.getSelStopText () == "6.000" && bar.getSelLenText () == "4.000",
           "#107: View: 2.000-6.000 (4.000), got " + bar.getSelStartText () + "-" + bar.getSelStopText ()
               + " (" + bar.getSelLenText () + ")");
    CHECK (bar.selStartField ().isReadOnly () && bar.selLenField ().isReadOnly (), "#107: read-only in View mode");

    bool edited = false;
    bar.onSelectionEdited = [&] (double, double) { edited = true; };
    bar.selStartField ().setText ("3", true);
    CHECK (scDeliverPostedMessages (), "#107: posted messages delivered");
    CHECK (! edited, "#107: the viewed range never becomes a selection by itself");

    bar.setSelection (1.0, 1.5);
    CHECK (! bar.showsViewRange () && bar.rangeLabelText () == "Sel:", "#107: a selection shows Sel:");
    CHECK (bar.getSelStartText () == "1.000" && bar.getSelLenText () == "0.500", "#107: selection values unchanged");
    CHECK (! bar.selStartField ().isReadOnly (), "#107: the selection fields stay editable");

    bar.setViewRange (3.0, 5.0);   // zooming while selected changes nothing visible
    CHECK (bar.getSelStartText () == "1.000", "#107: the selection keeps its fields while the view moves");
    bar.setSelection (0.0, 0.0);
    CHECK (bar.rangeLabelText () == "View:" && bar.getSelStartText () == "3.000" && bar.getSelStopText () == "5.000",
           "#107: unselecting shows the current view again");
    bar.setViewRange (0.0, 0.0);
    CHECK (! bar.selFieldsVisible (), "#107: no file, no range");

    // #110: double-clicks on the three items.
    bar.setFileName ("take.wav");
    bar.setSampleRate (48000.0);
    bar.setDiagActive (true);
    bar.setViewRange (0.0, 2.0);
    int rangeHits = 0, rateHits = 0, diagHits = 0;
    bar.onRangeLabelDoubleClicked = [&] { ++rangeHits; };
    bar.onSampleRateDoubleClicked = [&] { ++rateHits; };
    bar.onDiagLogDoubleClicked    = [&] { ++diagHits; };
    const auto rangeR = bar.rangeLabelBounds (), rateR = bar.sampleRateBounds (), diagR = bar.diagLogBounds ();
    CHECK (! rangeR.isEmpty () && ! rateR.isEmpty () && ! diagR.isEmpty (), "#110: the three items have bounds");
    CHECK (! rateR.intersects (diagR) && ! rateR.intersects (rangeR) && ! diagR.intersects (rangeR),
           "#110: the items do not overlap");
    bar.mouseDoubleClick (mkMouse (bar, rangeR.getCentreX (), 10, {}, 2));
    bar.mouseDoubleClick (mkMouse (bar, rateR.getCentreX (), 10, {}, 2));
    bar.mouseDoubleClick (mkMouse (bar, diagR.getCentreX (), 10, {}, 2));
    bar.mouseDoubleClick (mkMouse (bar, 3, 10, {}, 2));   // on the file name: nothing
    CHECK (rangeHits == 1 && rateHits == 1 && diagHits == 1,
           "#110: each double-click reaches its own action: " + juce::String (rangeHits) + juce::String (rateHits)
               + juce::String (diagHits));
    bar.setDiagActive (false);
    CHECK (bar.diagLogBounds ().isEmpty (), "#110: no log indicator, nothing to double-click");

    // In the window: the footer follows the views, and "View:" selects them.
    const juce::File store = makeTempFile ("d103_footer.recent");
    store.deleteFile ();
    const juce::File wav = d103WriteWav ("d103_footer.wav");
    {
        Application app (store);
        CHECK (app.openFile (wav), "#107: wav opened");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "d103 footer"));
        win->setSize (1300, 800);
        auto* sb = win->statusBarComp ();
        CHECK (sb != nullptr, "#107: the window has a footer");
        app.setSelection (juce::Range<double> (0.0, 0.0));
        win->applyTimeWindow (0.1, 0.3);
        if (sb != nullptr)
            CHECK (sb->showsViewRange () && sb->getSelStartText () == "0.100" && sb->getSelStopText () == "0.300",
                   "#107: the footer shows the window's view: " + sb->getSelStartText () + "-" + sb->getSelStopText ());
        if (sb != nullptr && sb->onRangeLabelDoubleClicked)
            sb->onRangeLabelDoubleClicked ();
        CHECK (std::abs (app.selection.getStart () - 0.1) < 1e-9 && std::abs (app.selection.getEnd () - 0.3) < 1e-9,
               "#110: double-clicking View: selects the visible range");
        if (sb != nullptr)
            CHECK (sb->rangeLabelText () == "Sel:", "#110: ...which the footer then shows as Sel:");
        win.reset ();
    }
    store.deleteFile ();
    wav.deleteFile ();
}

// #103: Resample presets (44100 / 48000 Hz, 1 / 2 channels), editable and
// remembered; integer rates without decimals.
static void testResamplePresets()
{
    const juce::File store = makeTempFile ("d103_resample.recent");
    store.deleteFile ();
    const juce::File wav = d103WriteWav ("d103_resample.wav", 2, 8000.0);
    auto findAll = [] (juce::Component& root, auto pred)
    {
        std::vector<juce::Component*> out, stack { &root };
        while (! stack.empty ())
        {
            auto* c = stack.back ();
            stack.pop_back ();
            if (pred (c)) out.push_back (c);
            for (int i = 0; i < c->getNumChildComponents (); ++i)
                stack.push_back (c->getChildComponent (i));
        }
        return out;
    };
    auto named = [&findAll] (juce::Component& root, const juce::String& name) -> juce::Component*
    {
        const auto v = findAll (root, [&name] (juce::Component* c) { return c->getName () == name; });
        return v.empty () ? nullptr : v.front ();
    };
    {
        Application app (store);
        CHECK (app.openFile (wav), "#103: wav opened");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "d103 resample"));
        std::unique_ptr<juce::AlertWindow> w (win->createResampleDialog ());
        auto* rate = dynamic_cast<juce::TextEditor*> (named (*w, "newRate"));
        auto* chans = dynamic_cast<juce::TextEditor*> (named (*w, "newChans"));
        CHECK (rate != nullptr && chans != nullptr, "#103: rate and channel fields found");
        if (rate != nullptr)
            CHECK (rate->getText () == "8000", "#103: an integer rate shows without decimals: " + rate->getText ());
        auto* r0 = dynamic_cast<juce::TextButton*> (named (*w, "newRatePreset0"));
        auto* r1 = dynamic_cast<juce::TextButton*> (named (*w, "newRatePreset1"));
        auto* c0 = dynamic_cast<juce::TextButton*> (named (*w, "newChansPreset0"));
        auto* c1 = dynamic_cast<juce::TextButton*> (named (*w, "newChansPreset1"));
        CHECK (r0 && r1 && c0 && c1, "#103: four preset buttons");
        if (r0 && r1 && c0 && c1 && rate && chans)
        {
            CHECK (r0->getButtonText () == "44100" && r1->getButtonText () == "48000", "#103: default rate presets");
            CHECK (c0->getButtonText () == "1" && c1->getButtonText () == "2", "#103: default channel presets");
            CHECK (r1->getRight () <= r1->getParentComponent ()->getWidth ()
                       && rate->getRight () <= r0->getX (), "#103: the buttons sit after the field");
            r1->onClick ();
            CHECK (rate->getText () == "48000", "#103: a click puts the preset in the field");
            c0->onClick ();
            CHECK (chans->getText () == "1", "#103: the channel preset too");
            CHECK (! r1->getTooltip ().isEmpty (), "#103: the buttons explain the right-click");
        }
        w.reset ();

        CHECK (win->setResamplePreset (true, 1, "96000"), "#103: a rate preset can be changed");
        CHECK (win->setResamplePreset (false, 0, "6"), "#103: a channel preset can be changed");
        CHECK (! win->setResamplePreset (true, 0, "fast"), "#103: text is refused");
        CHECK (! win->setResamplePreset (true, 0, "-5"), "#103: a negative rate is refused");
        CHECK (! win->setResamplePreset (false, 1, "0"), "#103: zero channels is refused");
        CHECK (! win->setResamplePreset (false, 1, "1.5"), "#103: a fractional channel count is refused");
        std::unique_ptr<juce::AlertWindow> w2 (win->createResampleDialog ());
        auto* r1b = dynamic_cast<juce::TextButton*> (named (*w2, "newRatePreset1"));
        auto* c0b = dynamic_cast<juce::TextButton*> (named (*w2, "newChansPreset0"));
        CHECK (r1b && r1b->getButtonText () == "96000" && c0b && c0b->getButtonText () == "6",
               "#103: the next dialog shows the edited presets");
        w2.reset ();
        win.reset ();
    }
    {
        Application app (store);
        CHECK (app.settings.resampleRatePresets[1] == 96000.0 && app.settings.resampleChanPresets[0] == 6
                   && app.settings.resampleRatePresets[0] == 44100.0,
               "#103: the presets are remembered between sessions");
    }
    store.deleteFile ();
    wav.deleteFile ();
}

// #105: "File: x.wav has unsaved changes. Save changes?" Yes / No / Cancel,
// when closing a file and when quitting. #104: Ctrl+Shift+C.
static void testUnsavedQuestion()
{
    const juce::File store = makeTempFile ("d103_unsaved.recent");
    store.deleteFile ();
    const juce::File a = d103WriteWav ("d103_unsaved_a.wav");
    const juce::File b = d103WriteWav ("d103_unsaved_b.wav");
    Application app (store);
    CHECK (app.openFile (a), "#105: a opened");
    std::unique_ptr<MainWindow> win (new MainWindow (app, "d103 unsaved"));
    juce::StringArray asked;
    MainWindow::SaveChoice answer = MainWindow::SaveChoice::cancel;
    win->saveChoiceForTests = [&] (const juce::String& name) { asked.add (name); return answer; };

    const int jobs0 = sc::WorkProgressDialog::numActive ();
    app.markers ().addPointMarker (0.2, "unsaved marker");
    app.doc ()->metaDirty = true;
    CHECK (app.docIsUnsaved (*app.doc ()), "#105: the document has unsaved changes");

    CHECK (MainWindow::unsavedQuestionText ("x.wav") == "File: x.wav has unsaved changes.\n\nSave changes?",
           "#105: the question's wording");
    answer = MainWindow::SaveChoice::cancel;
    CHECK (! win->handleCloseFile () && app.numDocs () == 1, "#105: Cancel keeps the file open");
    CHECK (asked.size () == 1 && asked[0] == a.getFileName (), "#105: asked about the file by name: " + asked.joinIntoString (", "));

    answer = MainWindow::SaveChoice::save;
    win->handleCloseFile ();
    CHECK (scPumpUntil ([&] { return app.numDocs () == 0; }, 15000), "#105: Yes saves, then closes");
    CHECK (sc::WorkProgressDialog::numActive () <= jobs0, "#105: the save finished");
    {
        const auto ms = sc::readFileMarkers (a);
        CHECK (ms.size () == 1 && ms[0].name == "unsaved marker", "#105: the marker was saved before closing");
    }

    // No: closed without saving.
    CHECK (app.openFile (b), "#105: b opened");
    app.markers ().addPointMarker (0.3, "dropped");
    app.doc ()->metaDirty = true;
    answer = MainWindow::SaveChoice::discard;
    CHECK (win->handleCloseFile () && app.numDocs () == 0, "#105: No closes at once");
    CHECK (sc::readFileMarkers (b).empty (), "#105: ...without saving");

    // Quit with two unsaved files: one question each; Yes saves a, No skips b.
    CHECK (app.openFile (a) && app.openFile (b), "#105: both reopened");
    for (auto& d : app.docs)
    {
        d->markers.addPointMarker (0.35, "quit marker");
        d->metaDirty = true;
    }
    asked.clear ();
    int quits = 0;
    win->saveChoiceForTests = [&] (const juce::String& name)
    {
        asked.add (name);
        return name.contains ("_a") ? MainWindow::SaveChoice::save : MainWindow::SaveChoice::discard;
    };
    std::vector<FileDoc*> unsaved;
    for (auto& d : app.docs)
        unsaved.push_back (d.get ());
    win->resolveUnsavedThen (unsaved, "Quit SpectroCraft", [&] { ++quits; });
    CHECK (scPumpUntil ([&] { return quits == 1; }, 15000), "#105: quitting goes on once both are answered");
    CHECK (asked.size () == 2, "#105: one question per unsaved file: " + asked.joinIntoString (", "));
    CHECK (sc::readFileMarkers (a).size () == 2, "#105: Yes saved a");
    CHECK (sc::readFileMarkers (b).empty (), "#105: No left b unsaved");
    CHECK (! win->resolvingUnsaved (), "#105: nothing left pending");

    // Cancel on the second file stops the quit.
    asked.clear ();
    quits = 0;
    win->saveChoiceForTests = [&] (const juce::String& name)
    {
        asked.add (name);
        return MainWindow::SaveChoice::cancel;
    };
    win->resolveUnsavedThen (unsaved, "Quit SpectroCraft", [&] { ++quits; });
    CHECK (quits == 0 && asked.size () == 1, "#105: Cancel keeps the app open");

    // #104: Ctrl+Shift+C copies the selection into a new file.
    app.activate (0);
    app.setSelection (juce::Range<double> (0.1, 0.2));
    const int before = app.numDocs ();
    win->keyPressed (juce::KeyPress ('c', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0), nullptr);
    CHECK (app.numDocs () == before + 1, "#104: Ctrl+Shift+C makes a new file");
    if (app.numDocs () == before + 1)
        CHECK (std::abs (app.audioEngine ().duration () - 0.1) < 1e-3,
               "#104: ...holding the selection: " + juce::String (app.audioEngine ().duration ()));
    CHECK (win->shortcutUsedBy ("cmd+shift+c", -1).isNotEmpty () && win->shortcutUsedBy ("cmd+shift+f", -1).isNotEmpty ()
               && win->shortcutUsedBy ("cmd+shift+r", -1).isNotEmpty (),
           "#104/#108: the new keys are reserved against custom shortcuts");

    win->saveChoiceForTests = [] (const juce::String&) { return MainWindow::SaveChoice::discard; };
    win.reset ();
    store.deleteFile ();
    a.deleteFile ();
    b.deleteFile ();
    sc::fileMetaSidecarPath (a).deleteFile ();
    sc::fileMetaSidecarPath (b).deleteFile ();
}

// #108: Markers - Folder: Ctrl+Shift+F, the open file's folder, the focus,
// and the Transcription option.
static void testMarkersFolderTranscription()
{
    const juce::File dir = scTestTempDir ().getChildFile ("sc_test_markers_folder_108");
    dir.deleteRecursively ();
    dir.createDirectory ();
    const juce::File other = scTestTempDir ().getChildFile ("sc_test_markers_folder_108_other");
    other.deleteRecursively ();
    other.createDirectory ();

    const juce::File wav = dir.getChildFile ("speech.wav");
    persist_sineWav (wav);
    ScttData sctt;
    sctt.segments.push_back ({ 0.10, 0.20, "hello world" });
    sctt.segments.push_back ({ 0.25, 0.40, "second sentence" });
    std::string err;
    CHECK (replaceScttChunkInWav (wav, scttToJson (sctt), &err), "#108: transcription embedded " + juce::String (err));
    {
        const auto t = sc::readFileTranscription (wav);
        CHECK (t.segments.size () == 2 && t.segments[0].text == "hello world", "#108: transcription read back");
    }
    MarkerManager mm;
    mm.addPointMarker (0.05, "hello marker");
    CHECK (mm.saveSidecar (wav), "#108: a marker beside the transcription");
    const juce::File plain = other.getChildFile ("plain.wav");
    persist_sineWav (plain);

    const juce::File store = makeTempFile ("d108.recent");
    store.deleteFile ();
    {
        Application app (store);
        MarkerFolderPanel panel (app);
        {
            auto o = panel.options ();   // #142 ticks Transcriptions for a new user
            o.searchTranscription = false;
            panel.setOptions (o);
        }
        panel.setFolder (dir);
        CHECK (panel.scanNow () >= 0 && ! panel.isScanning (), "#108: scanned");
        panel.setQueryText ("hello");
        CHECK (panel.numResultRows () == 1 && ! panel.resultRow (0).transcription,
               "#108: without Transcription only the marker matches");
        panel.toggleOption (MarkerFolderPanel::optTranscriptions);
        CHECK (panel.options ().searchTranscription, "#108: the option follows its menu item");
        CHECK (panel.numResultRows () == 2, "#108: the matching segment joins the marker: "
                                                 + juce::String (panel.numResultRows ()));
        bool sawSegment = false;
        for (int i = 0; i < panel.numResultRows (); ++i)
            if (panel.resultRow (i).transcription)
            {
                sawSegment = true;
                CHECK (panel.resultRow (i).m.name == "hello world"
                           && std::abs (panel.resultRow (i).m.start - 0.10) < 1e-9
                           && std::abs (panel.resultRow (i).m.end - 0.20) < 1e-9,
                       "#108: the row carries the segment's text and times");
            }
        CHECK (sawSegment, "#108: a transcription row");
        panel.setQueryText ("sentence");
        CHECK (panel.numResultRows () == 1 && panel.resultRow (0).transcription, "#108: a segment-only match");
        juce::File openedFile;
        double t0 = -1.0, t1 = -1.0;
        panel.onOpenRange = [&] (const juce::File& f, double a, double b) { openedFile = f; t0 = a; t1 = b; };
        panel.resultsTable ().selectRow (0);
        // A double-click on a segment row opens its file on the segment.
        if (auto* tm = panel.resultsTable ().getTableListBoxModel ())
            tm->cellDoubleClicked (0, 2, mkMouse (panel, 5, 5, {}, 2));
        CHECK (openedFile == wav && std::abs (t0 - 0.25) < 1e-9 && std::abs (t1 - 0.40) < 1e-9,
               "#108: opening a segment row selects its time range");

        // The open file's folder.
        CHECK (app.openFile (plain), "#108: a file in another folder opened");
        panel.useActiveFileFolder ();
        CHECK (panel.getFolder () == other, "#108: the panel follows the open file's folder");
    }
    {
        Application app (store);
        CHECK (app.openFile (wav), "#108: wav opened");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "d108 window"));
        win->keyPressed (juce::KeyPress ('f', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0), nullptr);
        CHECK (win->isPanelOpen ("markersfolder"), "#108: Ctrl+Shift+F opens Markers - Folder");
        auto* panel = dynamic_cast<MarkerFolderPanel*> (win->panelForId ("markersfolder"));
        CHECK (panel != nullptr && panel->getFolder () == dir, "#108: ...on the open file's folder");
        win->keyPressed (juce::KeyPress ('f', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0), nullptr);
        CHECK (win->isPanelOpen ("markersfolder"), "#108: pressing it again keeps it open (raised)");
        scDeliverPostedMessages ();
        win.reset ();
    }
    store.deleteFile ();
    dir.deleteRecursively ();
    other.deleteRecursively ();
}

// #109: the file-browser helpers never launch anything from the tests, and
// Explorer is an absolute path on Windows (juce::File ("explorer.exe") was a
// path relative to the current folder, so nothing opened).
static void testFileBrowserHelpers()
{
    const auto exe = sc::files::windowsExplorer ();
   #if JUCE_WINDOWS
    CHECK (juce::File::isAbsolutePath (exe.getFullPathName ()) && exe.getFileName ().equalsIgnoreCase ("explorer.exe"),
           "#109: explorer.exe as an absolute path: " + exe.getFullPathName ());
    CHECK (exe.existsAsFile (), "#109: ...that exists");
   #else
    CHECK (exe == juce::File (), "#109: no Explorer outside Windows");
   #endif
    CHECK (sc::alert::isHeadless (), "#109: the tests run headless");
    // Headless: these return without launching a browser or an editor.
    sc::files::revealInFileBrowser (scTestTempDir ());
    sc::files::openFolderInFileBrowser (scTestTempDir ());
    sc::files::openInTextEditor (makeTempFile ("d109_never_opened.txt"));
}
