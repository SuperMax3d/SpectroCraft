// Issue #303 (Max): the Stereo Pan Control panel's layout.
//  - How to use it is in the map's and the color bar's tooltips, no longer in
//    a text at the top.
//  - "Needs a stereo file (two channels)" shows only for a file that is not
//    stereo, in red over the map.
//  - The other panels' margins, the buttons right under the color bar.
// SC_PAN303_SNAPSHOT=<folder> writes pictures.
// Included by tests/UnitTests.cpp (uses CHECK, makeTempFile, writeWav) and the
// helpers of stereo_pan_247.inc.

static void testStereoPanLayout303()
{
    namespace pc = sc::panctl;
    progress ("regression #303: the Stereo Pan Control panel's layout");
    const int assertsBefore = scAssertCounter().count.load();
    const double rate = 16000.0;
    const auto lr = pc::placeSource (sp247Noise ((int64_t) (rate * 2.0), 303u), rate, pc::fromPolar (-30.0, 0.8), pc::Geometry {});
    const juce::File stereo = makeTempFile ("pan303_stereo.wav"), mono = makeTempFile ("pan303_mono.wav");
    writeWav (stereo, 2, rate, (int64_t) lr[0].size(), [&] (int ch, int64_t n, double) { return lr[(size_t) ch][(size_t) n]; });
    writeWav (mono, 1, rate, (int64_t) lr[0].size(), [&] (int, int64_t n, double) { return lr[0][(size_t) n]; });
    const juce::File store = makeTempFile ("pan303.recent");
    store.deleteFile();

    const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_PAN303_SNAPSHOT", {});
    auto snapshot = [&dir] (juce::Component& c, const juce::String& name)
    {
        if (dir.isEmpty()) return;
        juce::File (dir).createDirectory();
        const juce::File f (juce::File (dir).getChildFile (name + ".png"));
        f.deleteFile();
        juce::FileOutputStream os (f);
        juce::PNGImageFormat().writeImageToStream (c.createComponentSnapshot (c.getLocalBounds(), false, 2.0f), os);
    };
    // Reddish pixels over the map (the warning's colour).
    auto redPixels = [] (pc::PanControlView& v)
    {
        const auto img = v.createComponentSnapshot (v.map().getBounds(), false, 1.0f);
        int n = 0;
        for (int y = 0; y < img.getHeight(); ++y)
            for (int x = 0; x < img.getWidth(); ++x)
            {
                const auto p = img.getPixelAt (x, y);
                if (p.getRed() > 200 && p.getGreen() < 130 && p.getBlue() < 130) ++n;
            }
        return n;
    };
    {
        Application app (store);
        pc::PanControlView v (app);
        v.setSize (640, 450);

        // ---- The message: only for a file that is not stereo ----------------------
        v.analyseNow();
        CHECK (v.map().warning().isEmpty() && v.rangeText().isEmpty(), "#303: no file open: no message");
        CHECK (app.openFile (mono), "#303: open the mono file");
        v.analyseNow();
        CHECK (v.map().warning() == "Needs a stereo file (two channels)" && v.rangeText().isEmpty() && v.statusText().isEmpty(),
               "#303: a mono file: the message is over the map only: " + v.map().warning());
        const int redMono = redPixels (v);
        CHECK (redMono > 100, "#303: ... in red (" + juce::String (redMono) + " pixels)");
        snapshot (v, "pan303_mono");
        CHECK (app.openFile (stereo), "#303: open the stereo file");
        v.analyseNow();
        CHECK (v.map().warning().isEmpty() && v.rangeText().startsWith ("Whole file"), "#303: a stereo file: no message: " + v.rangeText());

        // ---- The instructions are in the tooltips ---------------------------------
        const auto mapTip = v.map().getTooltip(), barTip = v.timeBar().getTooltip();
        CHECK (mapTip.contains ("Pick a moment on the color bar") && mapTip.contains ("phase and level differences")
                   && mapTip.contains ("only its frequencies move") && mapTip.contains ("Right-click"),
               "#303: the map's tooltip says how to use it");
        CHECK (barTip.contains ("blue = start, green = middle, red = end") && barTip.contains ("Before the first keyframe"),
               "#303: the color bar's tooltip too");
        for (auto* c : v.getChildren())
            if (auto* l = dynamic_cast<juce::Label*> (c))
                CHECK (! l->getText().contains ("Pick a moment"), "#303: no instructions in the panel: " + l->getText());

        // ---- The margins, at the floating size and docked narrow ------------------
        v.setMoment (0.0);
        v.placeAt (pc::fromPolar (-90.0, 2.0));   // the disc's edge: drawn whole
        v.setMoment (1.0);
        v.placeAt (pc::fromPolar (60.0, 0.5));
        for (const int w : { 640, 400, 300 })
        {
            v.setSize (w, w == 640 ? 450 : 380);
            const juce::String at = " (" + juce::String (w) + " px wide)";
            const auto& map = v.map();
            const auto& bar = v.timeBar();
            const auto disc = map.plotBounds() + map.getPosition().toFloat();
            const auto grad = bar.barBounds() + bar.getPosition().toFloat();
            CHECK (grad.getX() <= 10.0f && (float) w - grad.getRight() <= 10.0f, "#303: the color bar spans the panel" + at);
            if (disc.getHeight() < (float) map.getHeight() - 36.0f)   // the width limits it, not the height
                CHECK (disc.getX() <= 10.0f && (float) w - disc.getRight() <= 10.0f, "#303: so does the map" + at);
            CHECK (disc.getX() >= 8.0f && disc.getHeight() > 60.0f, "#303: a keyframe at the map's edge fits" + at);
            // The buttons: right under the bar (only the keyframes' marks
            // between), 4 px from the panel's bottom, none cut or overlapping.
            int top = v.getHeight(), bottom = 0;
            std::vector<juce::Rectangle<int>> low;
            for (auto* c : v.getChildren())
                if (c->getY() > bar.getY() && c != &bar)
                {
                    top = std::min (top, c->getY());
                    bottom = std::max (bottom, c->getBottom());
                    low.push_back (c->getBounds());
                    CHECK (! c->getBounds().isEmpty() && v.getLocalBounds().reduced (4).contains (c->getBounds()),
                           "#303: " + c->getName() + " " + c->getBounds().toString() + " is inside the panel" + at);
                }
            for (size_t i = 0; i < low.size(); ++i)
                for (size_t k = i + 1; k < low.size(); ++k)
                    CHECK (! low[i].intersects (low[k]), "#303: no control over another" + at);
            CHECK (low.size() == 6 && (float) top - grad.getBottom() <= 17.0f, "#303: the buttons follow the color bar" + at + ": "
                                                                                  + juce::String ((float) top - grad.getBottom(), 1) + " px");
            CHECK (v.getHeight() - bottom == 4, "#303: the other panels' margin under the buttons" + at);
            v.setStatus ("Moved (2 keyframes).");
            snapshot (v, "pan303_" + juce::String (w));
        }
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#303: no JUCE assertion");
    stereo.deleteFile();
    mono.deleteFile();
    store.deleteFile();
}
