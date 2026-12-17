// Issue #293: Spectral Controls > Color Map is remembered between sessions.
// A Stereo Pan map picked on a stereo file is the stereo files' map; any other
// map (Coherence included) is the map of every other channel count, and of the
// stereo files too when it is picked on one. Saved by name (settings keys
// `colour_map` / `colour_map_stereo`), so the enum's values may move.
// Included by tests/UnitTests.cpp (uses CHECK, makeTempFile, progress) after
// fixes_124_129.inc (f124Wav, f127ResampleStep).

// The names: every map round-trips, no two share a name, an unknown name falls back.
static void testColourMapNames293()
{
    progress ("regression #293: colour map names");
    juce::StringArray seen;
    bool roundTrip = true;
    for (const auto& [map, name] : colourMapNames())
    {
        roundTrip = roundTrip && colourMapKey (map) == name && colourMapFromKey (name, ColourMap::Hot) == map;
        seen.addIfNotAlreadyThere (name);
    }
    CHECK (roundTrip, "#293: every map is read back from its name");
    CHECK (seen.size() == (int) colourMapNames().size() && seen.size() == (int) ColourMap::CoherenceRGB + 1,
           "#293: one name per map, every map named: " + seen.joinIntoString (","));
    CHECK (colourMapFromKey ("", ColourMap::Classic) == ColourMap::Classic
               && colourMapFromKey ("magma", ColourMap::Viridis) == ColourMap::Viridis,
           "#293: an empty or unknown name gives the fallback");
}

// The choices through the Color Map box, per channel count, kept across a restart.
static void testColourMapRemembered293()
{
    progress ("regression #293: the colour map is remembered");
    const juce::File mono = f124Wav ("cmap293_mono.wav", 1, 8000.0, 4000);
    const juce::File stereo = f124Wav ("cmap293_stereo.wav", 2, 8000.0, 4000);
    const juce::File four = f124Wav ("cmap293_four.wav", 4, 8000.0, 4000);
    const juce::File store = makeTempFile ("cmap293.recent");
    store.deleteFile();
    const int classic = (int) ColourMap::Classic + 1, viridis = (int) ColourMap::Viridis + 1,
              rgb = (int) ColourMap::PanRGB + 1, cohRgb = (int) ColourMap::CoherenceRGB + 1;

    {
        Application app (store);
        CHECK (app.colourMap == ColourMap::Classic && ! app.stereoPanMap, "#293: a new user starts on Classic");
        SpectralControlsPanel panel (app);
        panel.setSize (300, 600);
        auto& box = panel.colourMapComboRef();
        auto shown = [&] { panel.refresh(); return box.getSelectedId(); };

        // Stereo Pan on a stereo file: the stereo files only.
        CHECK (app.openFile (stereo), "#293: stereo file opened");
        box.setSelectedId (rgb, juce::sendNotificationSync);
        CHECK (app.colourMap == ColourMap::PanRGB && app.spectralEngine.getColourMap() == ColourMap::PanRGB
                   && app.stereoPanMap == ColourMap::PanRGB && app.colourMapForAll == ColourMap::Classic,
               "#293: Stereo Pan picked on the stereo file is the stereo files' map");
        CHECK (app.openFile (mono) && shown() == classic && app.colourMap == ColourMap::Classic,
               "#293: a mono file keeps the map of every file (Classic)");

        // Another map on the mono file: every channel count but the stereo files.
        box.setSelectedId (viridis, juce::sendNotificationSync);
        CHECK (app.colourMap == ColourMap::Viridis && app.colourMapForAll == ColourMap::Viridis
                   && app.stereoPanMap == ColourMap::PanRGB,
               "#293: Viridis picked on the mono file; the stereo files keep Stereo Pan");
        CHECK (app.openFile (four) && shown() == viridis && app.colourMap == ColourMap::Viridis,
               "#293: a 4-channel file takes Viridis");
        CHECK (app.openFile (stereo) && shown() == rgb && app.colourMap == ColourMap::PanRGB
                   && app.spectralEngine.getColourMap() == ColourMap::PanRGB,
               "#293: the stereo file is still drawn with Stereo Pan");
        CHECK (app.recentStore->getValue ("colour_map") == "viridis"
                   && app.recentStore->getValue ("colour_map_stereo") == "panRGB",
               "#293: saved by name: " + app.recentStore->getValue ("colour_map") + " / "
                   + app.recentStore->getValue ("colour_map_stereo"));
    }

    {   // After a restart: both choices are back.
        Application app (store);
        CHECK (app.colourMapForAll == ColourMap::Viridis && app.stereoPanMap == ColourMap::PanRGB
                   && app.colourMap == ColourMap::Viridis && app.spectralEngine.getColourMap() == ColourMap::Viridis,
               "#293: restart: Viridis for every file (no file open), Stereo Pan for the stereo files");
        SpectralControlsPanel panel (app);
        panel.setSize (300, 600);
        auto& box = panel.colourMapComboRef();
        auto shown = [&] { panel.refresh(); return box.getSelectedId(); };
        CHECK (shown() == viridis, "#293: restart: the box shows Viridis");
        CHECK (app.openFile (stereo) && shown() == rgb && app.colourMap == ColourMap::PanRGB,
               "#293: restart: the stereo file opens with Stereo Pan");
        CHECK (app.openFile (mono) && shown() == viridis && app.colourMap == ColourMap::Viridis,
               "#293: restart: the mono file opens with Viridis");

        // A normal map (a Coherence one) picked on a stereo file: every file, the Stereo Pan choice is gone.
        CHECK (app.openFile (stereo), "#293: the stereo file again");
        box.setSelectedId (cohRgb, juce::sendNotificationSync);
        CHECK (app.colourMap == ColourMap::CoherenceRGB && app.colourMapForAll == ColourMap::CoherenceRGB
                   && ! app.stereoPanMap,
               "#293: Coherence picked on the stereo file is the map of every file");
        CHECK (app.openFile (mono) && shown() == cohRgb && app.colourMap == ColourMap::CoherenceRGB,
               "#293: the mono file follows");
        CHECK (app.openFile (stereo) && shown() == cohRgb && app.colourMap == ColourMap::CoherenceRGB,
               "#293: the stereo file stays on Coherence");
        CHECK (app.recentStore->getValue ("colour_map") == "coherenceRGB"
                   && ! app.recentStore->containsKey ("colour_map_stereo"),
               "#293: saved without a stereo map");
    }

    {   // After a second restart; then Reset.
        Application app (store);
        CHECK (app.colourMap == ColourMap::CoherenceRGB && ! app.stereoPanMap,
               "#293: restart: Coherence for every file, no Stereo Pan");
        CHECK (app.openFile (stereo) && app.colourMap == ColourMap::CoherenceRGB,
               "#293: restart: the stereo file takes Coherence");
        app.resetColourMapChoice();
        CHECK (app.colourMap == ColourMap::Classic && app.colourMapForAll == ColourMap::Classic && ! app.stereoPanMap
                   && app.recentStore->getValue ("colour_map") == "classic",
               "#293: Reset: Classic for every file, saved");
    }

    {   // A damaged store: an unknown name, a Stereo Pan map as the map of every file.
        juce::PropertiesFile::Options opts;
        opts.millisecondsBeforeSaving = -1;
        {
            juce::PropertiesFile props (store, opts);
            props.setValue ("colour_map", "panPalette");
            props.setValue ("colour_map_stereo", "magma");
            props.save();
        }
        Application app (store);
        CHECK (app.colourMapForAll == ColourMap::Classic && ! app.stereoPanMap && app.colourMap == ColourMap::Classic,
               "#293: a Stereo Pan map is never the map of every file; an unknown name is no choice");
        {
            juce::PropertiesFile props (store, opts);
            props.setValue ("colour_map", "hot");
            props.setValue ("colour_map_stereo", "viridis");   // not a Stereo Pan map
            props.save();
        }
        Application app2 (store);
        CHECK (app2.colourMapForAll == ColourMap::Hot && ! app2.stereoPanMap,
               "#293: the stereo files' map is a Stereo Pan map or none");
    }

    mono.deleteFile();
    stereo.deleteFile();
    four.deleteFile();
    store.deleteFile();
}

// The open file's channel count changes (Resample to one channel, Undo): its map follows.
static void testColourMapFollowsChannels293()
{
    progress ("regression #293: the colour map follows the channel count");
    const juce::File stereo = f124Wav ("cmap293_edit.wav", 2, 8000.0, 4000);
    const juce::File store = makeTempFile ("cmap293e.recent");
    store.deleteFile();
    {
        Application app (store);
        app.chooseColourMap (ColourMap::Plasma);      // no file: every file
        CHECK (app.openFile (stereo), "#293: stereo file opened");
        app.chooseColourMap (ColourMap::PanPalette);   // the stereo files
        std::unique_ptr<MainWindow> win (new MainWindow (app, "cmap293"));
        win->setSize (1000, 700);
        win->syncSharedState();
        CHECK (app.colourMap == ColourMap::PanPalette, "#293: the stereo file with Stereo Pan");

        std::string err;
        CHECK (sc::applyActionStep (app, f127ResampleStep (8000.0, { { 0.5, 0.5 } }), &err, nullptr)
                   && app.audioEngine().numChannels() == 1,
               "#293: Resample to one channel (" + juce::String (err) + ")");
        win->syncSharedState();
        CHECK (app.colourMap == ColourMap::Plasma && app.spectralEngine.getColourMap() == ColourMap::Plasma,
               "#293: one channel now: the map of every file");
        if (auto* cp = win->controlsPanelComp())
        {
            cp->refresh();
            CHECK (cp->colourMapComboRef().getSelectedId() == (int) ColourMap::Plasma + 1, "#293: the box shows Plasma");
        }
        app.undoStep();
        win->syncSharedState();
        CHECK (app.audioEngine().numChannels() == 2 && app.colourMap == ColourMap::PanPalette
                   && app.spectralEngine.getColourMap() == ColourMap::PanPalette,
               "#293: Undo: stereo again, Stereo Pan again");

        app.closeFile();
        CHECK (! app.audioEngine().isFileLoaded() && app.colourMap == ColourMap::Plasma,
               "#293: no file left: the map of every file");
        win.reset();
    }
    stereo.deleteFile();
    store.deleteFile();
}
