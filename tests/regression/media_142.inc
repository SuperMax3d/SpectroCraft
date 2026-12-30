// Issue #142 (the Media panel): the check boxes moved into the menus of two
// chevrons (Include Subfolders beside the folder path; Marker Titles, Marker
// Comments, Transcriptions, Case Sensitive, Whole Word beside the search
// field, on its right since #164), a new user's defaults, the options kept in the settings, and the
// right-click menu's Close / Open Containing Folder / Run Action. Included by
// tests/UnitTests.cpp; uses its helpers (CHECK, persist_sineWav, scPumpUntil...).

namespace media142
{
    /** "text" or "text*" (ticked) for each top-level item, separators left out. */
    static juce::String menuItems (const juce::PopupMenu& m)
    {
        juce::StringArray out;
        for (juce::PopupMenu::MenuItemIterator it (m); it.next ();)
        {
            const auto& item = it.getItem ();
            if (item.isSeparator)
                continue;
            out.add (item.text + (item.isTicked ? "*" : "") + (item.isEnabled ? "" : "-"));
        }
        return out.joinIntoString ("|");
    }

    static const juce::PopupMenu* subMenu (const juce::PopupMenu& m, const juce::String& text)
    {
        for (juce::PopupMenu::MenuItemIterator it (m); it.next ();)
            if (it.getItem ().text == text)
                return it.getItem ().subMenu.get ();
        return nullptr;
    }

    static void selectFileRow (MarkerFolderPanel& panel, const juce::File& f)
    {
        for (int i = 0; i < panel.numResultRows (); ++i)
            if (panel.resultRow (i).file == f)
            {
                panel.resultsTable ().selectRow (i);
                return;
            }
    }
}

static void testMediaPanelOptions142()
{
    const juce::File dir = scTestTempDir ().getChildFile ("sc_test_media_142");
    dir.deleteRecursively ();
    dir.createDirectory ();
    const juce::File top = dir.getChildFile ("top.wav");
    const juce::File deep = dir.getChildFile ("sub").getChildFile ("deep.wav");
    deep.getParentDirectory ().createDirectory ();
    persist_sineWav (top);
    persist_sineWav (deep);

    const juce::File store = makeTempFile ("media142.recent");
    store.deleteFile ();
    {
        Application app (store);
        MarkerFolderPanel panel (app);
        panel.setSize (780, 460);

        // A new user's options.
        const auto& o = panel.options ();
        CHECK (o.includeSubfolders && o.searchTitles && o.searchComments && o.searchTranscription
                   && ! o.caseSensitive && ! o.wholeWord,
               "#142: Include Subfolders, Marker Titles, Marker Comments and Transcriptions ticked for a new user");

        // No check box left; the chevrons sit where the issue puts them.
        int boxes = 0;
        for (auto* c : panel.getChildren ())
            if (dynamic_cast<juce::ToggleButton*> (c) != nullptr)
                ++boxes;
        CHECK (boxes == 0, "#142: no check boxes in the panel: " + juce::String (boxes));
        const auto folderChev = panel.folderOptionsButton ().getBounds ();
        const auto searchChev = panel.searchOptionsButton ().getBounds ();
        CHECK (panel.pathField ().getRight () <= folderChev.getX ()
                   && folderChev.getRight () <= panel.browseButton ().getX ()
                   && folderChev.getCentreY () == panel.pathField ().getBounds ().getCentreY (),
               "#142: the folder chevron between the path and Browse...");
        CHECK (panel.searchField ().getRight () <= searchChev.getX ()
                   && searchChev.getCentreY () == panel.searchField ().getBounds ().getCentreY (),
               "#142: the search chevron beside the Titles / Comments / Transcriptions field (on its right since #164)");
        CHECK (panel.fileField ().getBottom () <= panel.searchField ().getY ()
                   && panel.pathField ().getBottom () <= panel.fileField ().getY (),
               "#142: path, file name, search field from top to bottom");

        // The menus, with their ticks.
        CHECK (media142::menuItems (panel.buildFolderOptionsMenu ()) == "Include Subfolders*",
               "#142: the folder chevron's menu: " + media142::menuItems (panel.buildFolderOptionsMenu ()));
        CHECK (media142::menuItems (panel.buildSearchOptionsMenu ())
                   == "Marker Titles*|Marker Comments*|Transcriptions*|Selection Names*|Selection Comments*|Issue Descriptions*|Issue Discussions*|Case Sensitive|Whole Word",
               "#142: the search chevron's menu: " + media142::menuItems (panel.buildSearchOptionsMenu ()));

        // Subfolders are scanned by default.
        panel.setFolder (dir);
        panel.scanNow ();
        CHECK (panel.numResultRows () == 2, "#142: the subfolder's file is listed by default: "
                                                + juce::String (panel.numResultRows ()));

        // Ticking an option: the rows follow, the settings keep it.
        panel.toggleOption (MarkerFolderPanel::optSubfolders);
        CHECK (scPumpUntil ([&panel] { return ! panel.isScanning (); }, 15000) && panel.numResultRows () == 1,
               "#142: unticking Include Subfolders rescans without the subfolder: " + juce::String (panel.numResultRows ()));
        panel.toggleOption (MarkerFolderPanel::optCaseSensitive);
        panel.toggleOption (MarkerFolderPanel::optComments);
        CHECK (panel.options ().caseSensitive && ! panel.options ().searchComments
                   && media142::menuItems (panel.buildSearchOptionsMenu ())
                          == "Marker Titles*|Marker Comments|Transcriptions*|Selection Names*|Selection Comments*|Issue Descriptions*|Issue Discussions*|Case Sensitive*|Whole Word",
               "#142: the menu shows the ticks: " + media142::menuItems (panel.buildSearchOptionsMenu ()));
        CHECK (! app.settings.mediaSubfolders && app.settings.mediaCaseSensitive && ! app.settings.mediaComments,
               "#142: the options are in the settings");
    }
    {
        Application app (store);   // the next start
        MarkerFolderPanel panel (app);
        const auto& o = panel.options ();
        CHECK (! o.includeSubfolders && o.caseSensitive && ! o.searchComments && o.searchTitles
                   && o.searchTranscription && ! o.wholeWord,
               "#142: the options come back at the next start");
    }
    store.deleteFile ();
    dir.deleteRecursively ();
}

static void testMediaPanelContextMenu142()
{
    const juce::File dir = scTestTempDir ().getChildFile ("sc_test_media_142_menu");
    dir.deleteRecursively ();
    dir.createDirectory ();
    const juce::File alpha = dir.getChildFile ("alpha.wav");
    const juce::File beta  = dir.getChildFile ("beta.wav");
    const juce::File gamma = dir.getChildFile ("gamma.wav");
    for (const auto& f : { alpha, beta, gamma })
        persist_sineWav (f);   // 0.5 s, 300 Hz

    const juce::File store = makeTempFile ("media142menu.recent");
    store.deleteFile ();
    {
        Application app (store);
        CHECK (app.openFile (gamma), "#142: gamma open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "media 142"));
        win->setSize (1200, 800);
        auto* panel = dynamic_cast<MarkerFolderPanel*> (win->panelForId ("markersfolder"));
        CHECK (panel != nullptr, "#142: the Media panel");
        if (panel == nullptr)
            return;
        panel->setFolder (dir);
        panel->scanNow ();
        CHECK (panel->numResultRows () == 3, "#142: three files: " + juce::String (panel->numResultRows ()));

        const int ai = app.actions.add ("Flip");
        if (auto* a = app.actions.get (ai))
        {
            sc::ActionStep st;
            st.type = sc::actionTypes::kInvert;
            a->steps.push_back (st);
        }

        // An open file: Close first; then the items for every file.
        media142::selectFileRow (*panel, gamma);
        const auto openMenu = panel->buildContextMenu ();
        CHECK (media142::menuItems (openMenu)
                   == "Close|Open Containing Folder|Copy Full Filename|Add as Favorite|Run Action|Copy Selected To Clipboard|Export Selected To CSV..."
                      "|Export Selected as Trimmed WAV files..."
                      "|Show multiple lines*",   // issue #161
               "#142: an open file's menu: " + media142::menuItems (openMenu));
        const auto* actions = media142::subMenu (openMenu, "Run Action");
        CHECK (actions != nullptr && media142::menuItems (*actions) == "Flip",
               "#142: Run Action lists the recorded actions: " + (actions != nullptr ? media142::menuItems (*actions) : juce::String ("none")));

        // A file that is not open: no Close.
        media142::selectFileRow (*panel, alpha);
        CHECK (media142::menuItems (panel->buildContextMenu ()).startsWith ("Open Containing Folder|Copy Full Filename|Add as Favorite|Run Action|"),
               "#142: a closed file's menu: " + media142::menuItems (panel->buildContextMenu ()));

        // Open Containing Folder shows the file in the system's file browser.
        panel->runContextMenuItem (MarkerFolderPanel::ctxOpenFolder);
        CHECK (sc::files::lastRevealedForTests () == alpha,
               "#142: Open Containing Folder reveals the file: " + sc::files::lastRevealedForTests ().getFullPathName ());

        // Close closes the open file.
        media142::selectFileRow (*panel, gamma);
        panel->runContextMenuItem (MarkerFolderPanel::ctxClose);
        scDeliverPostedMessages ();
        CHECK (app.numDocs () == 0, "#142: Close closes the file: " + juce::String (app.numDocs ()));

        // Run Action on two files: each is opened and the action runs on it.
        float before = 0.0f;
        {
            juce::AudioFormatManager fm;
            fm.registerBasicFormats ();
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (alpha));
            juce::AudioBuffer<float> buf (1, 1);
            if (r != nullptr && r->read (&buf, 0, 1, 1003, true, false))
                before = buf.getSample (0, 0);
        }
        juce::SparseSet<int> both;
        for (int i = 0; i < panel->numResultRows (); ++i)
            if (panel->resultRow (i).file == alpha || panel->resultRow (i).file == beta)
                both.addRange ({ i, i + 1 });
        panel->resultsTable ().setSelectedRows (both);
        CHECK (panel->selectedFiles ().size () == 2, "#142: two files selected");
        bool finished = false, finishedOk = false;
        juce::String finishText;
        win->onReplayFinished = [&] (bool ok, const juce::String& text) { finished = true; finishedOk = ok; finishText = text; };
        panel->runContextMenuItem (MarkerFolderPanel::ctxRunActionBase + ai);
        CHECK (scPumpUntil ([&finished] { return finished; }, 15000), "#142: Run Action finished");
        CHECK (finishedOk && finishText.contains ("finished on 2 files"), "#142: on both files: " + finishText);
        CHECK (app.numDocs () == 2, "#142: both files are open: " + juce::String (app.numDocs ()));
        bool bothInverted = app.numDocs () == 2;
        for (int i = 0; i < app.numDocs (); ++i)
        {
            app.activate (i);
            float after = 0.0f;
            app.audioEngine ().readSamples (0, 1003, 1, &after);
            bothInverted = bothInverted && std::abs (before) > 0.01f && std::abs (after + before) < 1.0e-4f;
        }
        CHECK (bothInverted, "#142: the action ran on each file (polarity inverted)");
        CHECK (! win->isReplaying () && win->onReplayFinished != nullptr,
               "#142: nothing left replaying, the caller's own hook is back");
        win->onReplayFinished = nullptr;
        win->saveChoiceForTests = [] (const juce::String&) { return MainWindow::SaveChoice::discard; };
        win.reset ();
    }
    store.deleteFile ();
    dir.deleteRecursively ();
}
