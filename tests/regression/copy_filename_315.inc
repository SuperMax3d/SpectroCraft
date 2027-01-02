// Issue #315: "Copy Full Filename", under every "Open Containing Folder": the
// file's full path on the clipboard (the Media panel: one line per selected
// file). Included by tests/UnitTests.cpp; uses its helpers (CHECK,
// makeTempFile, persist_sineWav, clipboardRetry).

static void testCopyFullFilename315()
{
    const juce::File store = makeTempFile ("copy315.recent");
    store.deleteFile();
    const juce::File a = makeTempFile ("copy315 a.wav");   // a space: copied as it is, without quotes
    const juce::File b = makeTempFile ("copy315_b.wav");
    persist_sineWav (a);
    persist_sineWav (b);

    // The clipboard after `run`, which starts from another text.
    const auto copies = [] (const std::function<void()>& run, const juce::String& expected)
    {
        return clipboardRetry ([&]
        {
            juce::SystemClipboard::copyTextToClipboard ("before");
            run();
            return juce::SystemClipboard::getTextFromClipboard() == expected;
        });
    };

    CHECK (copies ([&] { sc::files::copyFullFilenames ({ a, juce::File(), b }); },
                   a.getFullPathName() + juce::NewLine::getDefault() + b.getFullPathName()),
           "#315: several files, one line each, a file without a path left out");
    CHECK (copies ([] { sc::files::copyFullFilenames ({ juce::File() }); }, "before"),
           "#315: no path: the clipboard is left alone");
    {
        Application app (store);
        CHECK (app.openFile (a) && app.openFile (b), "#315: two files open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "copy315"));
        win->setSize (1200, 800);
        const int idA = app.docs[0]->id;
        FileDoc* const db = app.docs[1].get();
        CHECK (app.doc() == db, "#315: b is active");

        CHECK (copies ([&] { win->runRecentFileMenuItem (a, MainWindow::FileItemCopyName); }, a.getFullPathName()),
               "#315: an Open Recent item");
        CHECK (win->lastNoticeForTests() == "Copied: " + a.getFullPathName(),
               "#315: said in the footer: " + win->lastNoticeForTests());
        CHECK (copies ([&] { win->runLoadedFileMenuItem (idA, MainWindow::FileItemCopyName); }, a.getFullPathName()),
               "#315: a Loaded Files item");
        CHECK (copies ([&] { win->menuItemSelected (MainWindow::DocCopyName, 0); }, b.getFullPathName()),
               "#315: File > Loaded Files: the active document's");
        CHECK (copies ([&] { win->handleContextMenuAction ((int) ContextMenuIDs::CtxCopyFullFilename); }, b.getFullPathName()),
               "#315: the waveform's and spectrogram's menu: the active document's");
        CHECK (copies ([&] { win->dockManager().runPanelMenuResult (MainWindow::PanelCopyNameId, win->editorTabOfDoc (idA), 0); },
                       a.getFullPathName()),
               "#315: an Editor tab: that tab's file");
        CHECK (app.doc() == db, "#315: the active file is unchanged by all that");

        MainWindow::FavoriteRef fav;
        fav.path = a;
        CHECK (copies ([&] { win->runFavoriteItemMenuItem (fav, MainWindow::FavCopyName); }, a.getFullPathName()),
               "#315: a favorite");

        // A new document has no file yet: greyed, and nothing is copied.
        CHECK (app.newFile (1, 8000.0), "#315: a new file");
        CHECK (copies ([&] { win->handleContextMenuAction ((int) ContextMenuIDs::CtxCopyFullFilename); }, "before"),
               "#315: a new document: the clipboard is left alone");
        win.reset();
    }
    store.deleteFile();
    a.deleteFile();
    b.deleteFile();
}
