// Issue #119: File > Metadata with no file open sets where new documents, and
// WAV files opened without metadata, keep their metadata. Included by
// tests/UnitTests.cpp; uses its helpers (CHECK, persist_sineWav...).

static void testMetaDefault119()
{
    const juce::File store = makeTempFile ("meta119.recent");
    store.deleteFile ();
    const juce::File plain = makeTempFile ("meta119_plain.wav");
    const juce::File withSidecar = makeTempFile ("meta119_sidecar.wav");
    persist_sineWav (plain);
    persist_sineWav (withSidecar);
    {
        MarkerManager mm;
        mm.addPointMarker (0.1, "kept");
        CHECK (mm.saveSidecar (withSidecar), "#119: a file with its own (external) metadata");
    }
    auto findItem = [] (const juce::PopupMenu& m, int id) -> const juce::PopupMenu::Item*
    {
        for (juce::PopupMenu::MenuItemIterator it (m, true); it.next ();)
            if (it.getItem ().itemID == id)
                return &it.getItem ();
        return nullptr;
    };
    {
        Application app (store);
        CHECK (app.defaultMetaMode () == sc::MetaMode::Embedded && FileDoc::defaultMetaMode () == sc::MetaMode::Embedded,
               "#119: a new installation embeds");

        // No file open: the two choices are there and set the default.
        std::unique_ptr<MainWindow> win (new MainWindow (app, "meta119"));
        const int fileIdx = win->getMenuBarNames ().indexOf ("File");
        {
            const auto menu = win->getMenuForIndex (fileIdx, "File");
            const auto* emb = findItem (menu, MainWindow::MetaEmbedded);
            const auto* ext = findItem (menu, MainWindow::MetaExternal);
            CHECK (emb != nullptr && ext != nullptr && emb->isEnabled && ext->isEnabled && emb->isTicked && ! ext->isTicked,
                   "#119: with no file open both choices are enabled, Embedded ticked");
        }
        win->menuItemSelected (MainWindow::MetaExternal, fileIdx);
        CHECK (app.defaultMetaMode () == sc::MetaMode::External && FileDoc::defaultMetaMode () == sc::MetaMode::External,
               "#119: choosing External Json file sets the default");
        {
            const auto menu = win->getMenuForIndex (fileIdx, "File");
            const auto* ext = findItem (menu, MainWindow::MetaExternal);
            CHECK (ext != nullptr && ext->isTicked, "#119: the menu shows the new default");
        }

        // New documents and plain WAVs follow it; a file with metadata keeps its own.
        CHECK (app.newFile (1, 8000.0) && app.doc ()->metaMode == sc::MetaMode::External, "#119: a new file is external");
        CHECK (app.openFile (plain) && app.doc ()->metaMode == sc::MetaMode::External, "#119: a WAV without metadata too");

        // With a file open the menu changes that file, not the default; a
        // marker gives it something to embed.
        app.markers ().addPointMarker (0.2, "embedded");
        win->menuItemSelected (MainWindow::MetaEmbedded, fileIdx);
        CHECK (app.doc ()->metaMode == sc::MetaMode::Embedded && app.defaultMetaMode () == sc::MetaMode::External,
               "#119: with a file open the choice is that file's");
        CHECK (sc::wavHasMetadataChunks (plain), "#119: its metadata is in the WAV now");
        win.reset ();
    }
    {
        // Remembered; a file that already embeds keeps Embedded.
        Application app (store);
        CHECK (app.defaultMetaMode () == sc::MetaMode::External, "#119: the default is remembered");
        CHECK (app.openFile (plain) && app.doc ()->metaMode == sc::MetaMode::Embedded,
               "#119: a file with embedded metadata keeps it");
        CHECK (app.openFile (withSidecar) && app.doc ()->metaMode == sc::MetaMode::External, "#119: a sidecar stays external");
        app.setDefaultMetaMode (sc::MetaMode::Embedded);
        CHECK (app.newFile (1, 8000.0) && app.doc ()->metaMode == sc::MetaMode::Embedded, "#119: back to Embedded");
    }
    FileDoc::setDefaultMetaMode (sc::MetaMode::Embedded);   // for the tests that follow
    store.deleteFile ();
    sc::fileMetaSidecarPath (plain).deleteFile ();
    sc::fileMetaSidecarPath (withSidecar).deleteFile ();
    juce::File (withSidecar.getFullPathName () + ".markers.json").deleteFile ();
    plain.deleteFile ();
    withSidecar.deleteFile ();
}
