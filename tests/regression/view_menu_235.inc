// Issue #235 (Max): View > Show All Channels sits in the channels' section,
// just above Channel 1, Channel 2, ... (MainWindow::getMenuForIndex).
// Included by tests/UnitTests.cpp.

static void testViewMenuShowAllChannels235()
{
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("viewmenu235.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("viewmenu235.wav");
    writeWav (wav, 3, 8000.0, 8000, [] (int c, int64_t n, double) { return (float) (0.1 * (c + 1) * std::sin ((double) n * 0.05)); });
    {
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "viewmenu235"));
        win->setSize (1200, 800);
        const int vIdx = win->getMenuBarNames().indexOf ("View");

        // The menu's items in order, a separator as "-".
        auto itemsOf = [&] {
            juce::StringArray out;
            const auto vm = win->getMenuForIndex (vIdx, "View");
            for (juce::PopupMenu::MenuItemIterator it (vm); it.next();)
                out.add (it.getItem().isSeparator ? juce::String ("-")
                                                  : it.getItem().text.upToFirstOccurrenceOf ("\t", false, false));
            return out;
        };

        // Without a file: the item heads the last section, greyed.
        {
            const auto items = itemsOf();
            const int i = items.indexOf ("Show All Channels");
            CHECK (i > 0 && items[i - 1] == "-" && i == items.size() - 1, "#235: no file: Show All Channels heads the last section");
        }

        CHECK (app.openFile (wav), "#235: open a 3-channel file");
        const auto items = itemsOf();
        const int i = items.indexOf ("Show All Channels");
        CHECK (i > 0 && items[i - 1] == "-", "#235: a separator just above Show All Channels");
        CHECK (items[i + 1] == "Channel 1" && items[i + 2] == "Channel 2" && items[i + 3] == "Channel 3"
                   && i + 4 == items.size(),
               "#235: Show All Channels just above Channel 1, 2, 3, in the same section: " + items.joinIntoString (" | "));
        CHECK (items.indexOf ("Spectrogram View") >= 0 && items[items.indexOf ("Spectrogram View") + 1] == "Side Panels Visible",
               "#235: no longer under Spectrogram View");

        // It still shows every channel.
        app.toggleChannelVisible (1);
        CHECK (! app.isChannelVisible (1), "#235: a channel hidden");
        win->menuItemSelected (MainWindow::MenuIDs::ViewShowAllChannels, vIdx);
        CHECK (app.isChannelVisible (0) && app.isChannelVisible (1) && app.isChannelVisible (2), "#235: Show All Channels shows them all");
        win.reset();
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#235: no JUCE assertion");
    wav.deleteFile();
    store.deleteFile();
}
