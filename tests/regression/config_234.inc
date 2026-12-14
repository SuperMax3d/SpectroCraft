// Issue #234 (Max): Window > Configuration, a panel closed for a new user that
// floats the first time it is opened, with the waveform's colour, the
// selection's transparency, the spectral selection's time band transparency
// and other colours (include/Appearance.h, include/ConfigurationPanel.h).
// Included by tests/UnitTests.cpp.

static void testConfiguration234()
{
    const int assertsBefore = scAssertCounter().count.load();
    // The defaults are the colours the app always had.
    {
        const sc::look::Appearance a;
        CHECK (a.waveform == juce::Colour (0, 212, 170) && a.trackBackground == juce::Colour (30, 30, 30)
                   && a.playhead == juce::Colour (255, 60, 60),
               "#234: the default colours");
        CHECK (a.selectionFill() == juce::Colour::fromRGBA (70, 130, 255, 80) && a.spectralBandFill() == juce::Colour::fromRGBA (70, 130, 255, 40)
                   && a.selectionEdge() == juce::Colour (96, 150, 255),
               "#234: the default selection fill, time band fill and edge");
        sc::look::Appearance b;
        b.waveform = juce::Colours::orange;
        b.selectionTransparency = 0.25f;
        CHECK (sc::look::fromJson (sc::look::toJson (b)) == b && sc::look::fromJson ("broken") == a
                   && sc::look::fromJson ("{\"waveform\": \"zz\"}") == a,
               "#234: saved as JSON and read back; broken text gives the defaults");
        CHECK (sc::look::options().size() >= 9, "#234: the options");
    }

    const juce::File store = makeTempFile ("config234.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("config234.wav");
    writeWav (wav, 1, 8000.0, 8000 * 2, [] (int, int64_t n, double) { return (float) (0.8 * std::sin ((double) n * 0.07)); });
    {
        Application app (store);
        CHECK (sc::look::get() == sc::look::Appearance(), "#234: a new user has the defaults");
        CHECK (app.openFile (wav), "#234: open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "config234"));
        win->setSize (1200, 800);
        win->resized();

        // Window > Configuration: listed, unchecked, closed for a new user.
        const int wIdx = win->getMenuBarNames().indexOf ("Window");
        auto itemOf = [&] () -> std::pair<int, bool>
        {
            const auto wm = win->getMenuForIndex (wIdx, "Window");
            for (juce::PopupMenu::MenuItemIterator it (wm); it.next();)
                if (it.getItem().text == "Configuration") return { it.getItem().itemID, it.getItem().isTicked };
            return { 0, false };
        };
        const auto [id, ticked] = itemOf();
        CHECK (id != 0 && ! ticked && ! win->isPanelOpen ("config"), "#234: Window > Configuration, closed for a new user");
        win->menuItemSelected (id, wIdx);
        CHECK (win->isPanelOpen ("config") && win->dockManager().isFloating ("config") && itemOf().second,
               "#234: it opens floating the first time, and the menu checks it");
        auto* panel = dynamic_cast<ConfigurationPanel*> (win->panelForId ("config"));
        CHECK (panel != nullptr && panel->numRows() == (int) sc::look::options().size(), "#234: one row per option");
        if (panel == nullptr) { win.reset(); return; }
        if (const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_CONFIG234_SNAPSHOT", {}); dir.isNotEmpty())
        {
            panel->setSize (440, 380);
            const auto img = panel->createComponentSnapshot (panel->getLocalBounds());
            juce::File (dir).createDirectory();
            juce::File f (juce::File (dir).getChildFile ("config234_panel.png"));
            f.deleteFile();
            juce::FileOutputStream os (f);
            juce::PNGImageFormat().writeImageToStream (img, os);
        }

        // The waveform's colour: set, saved, drawn.
        auto* wv = win->waveformViewComp();
        CHECK (panel->setColour ("waveform", juce::Colour (250, 40, 200)), "#234: Waveform Color");
        CHECK (sc::look::get().waveform == juce::Colour (250, 40, 200) && app.recentStore->getValue ("appearance").containsIgnoreCase ("fffa28c8"),
               "#234: in use and saved at once");
        if (wv != nullptr)
        {
            app.setSelection ({});
            const auto img = wv->createComponentSnapshot (wv->getLocalBounds(), true, 1.0f);
            int pink = 0, teal = 0;
            for (int y = 0; y < img.getHeight(); y += 2)
                for (int x = 0; x < img.getWidth(); x += 2)
                {
                    const auto c = img.getPixelAt (x, y);
                    pink += (c.getRed() > 200 && c.getGreen() < 80 && c.getBlue() > 160) ? 1 : 0;
                    teal += (c.getRed() < 30 && c.getGreen() > 180 && c.getBlue() > 140 && c.getBlue() < 200) ? 1 : 0;
                }
            CHECK (pink > 100 && teal == 0, "#234: the waveform is drawn in the new colour: " + juce::String (pink) + " / " + juce::String (teal));

            // Selection Transparency: 0 % = opaque.
            panel->setColour ("waveform", sc::look::Appearance().waveform);
            panel->setColour ("trackBackground", juce::Colours::black);
            CHECK (panel->setTransparency ("selectionTransparency", 0.0f) && sc::look::get().selectionFill().getAlpha() == 255,
                   "#234: Selection Transparency 0 %");
            app.setSelection ({ 0.5, 1.5 });
            const auto pr = wv->plotRect();
            const int sx = (int) std::lround (wv->timeToX (1.0));
            const auto img2 = wv->createComponentSnapshot (wv->getLocalBounds(), true, 1.0f);
            CHECK (img2.getPixelAt (sx, pr.getY() + 2) == juce::Colour (70, 130, 255), "#234: an opaque selection shows its own colour");
            panel->setTransparency ("selectionTransparency", 1.0f);
            const auto img3 = wv->createComponentSnapshot (wv->getLocalBounds(), true, 1.0f);
            CHECK (img3.getPixelAt (sx, pr.getY() + 2) == juce::Colours::black, "#234: an invisible one lets the background through");
            app.setSelection ({});
        }
        // The spectral selection's time band has its own transparency.
        CHECK (panel->setTransparency ("spectralBandTransparency", 0.5f)
                   && std::abs (sc::look::get().spectralBandFill().getFloatAlpha() - 0.5f) < 0.01f,
               "#234: Spectral Band Transparency");
        // Reset one, then all.
        panel->resetOption ("spectralBandTransparency");
        CHECK (std::abs (sc::look::get().spectralBandTransparency - sc::look::Appearance().spectralBandTransparency) < 1e-6f,
               "#234: Reset puts one option back");
        panel->setColour ("playhead", juce::Colours::yellow);
        CHECK (sc::look::get().playhead == juce::Colours::yellow, "#234: Playhead Color");
        win.reset();
    }
    // The next launch reads them back.
    {
        sc::look::set ({});
        Application app (store);
        CHECK (sc::look::get().playhead == juce::Colours::yellow && sc::look::get().trackBackground == juce::Colours::black,
               "#234: remembered for the next launch");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "config234b"));
        auto* panel = dynamic_cast<ConfigurationPanel*> (win->panelForId ("config"));
        CHECK (panel != nullptr && panel->appearance() == sc::look::get(), "#234: the panel shows them");
        if (panel != nullptr) panel->resetAll();
        CHECK (sc::look::get() == sc::look::Appearance(), "#234: Reset All");
        win.reset();
    }
    sc::look::set ({});
    CHECK (scAssertCounter().count.load() == assertsBefore, "#234: no JUCE assertion");
    wav.deleteFile();
    store.deleteFile();
}
