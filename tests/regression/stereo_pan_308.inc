// Issue #308 (Max): the Stereo Pan Control panel.
//  - What the hollow ring is: its tooltip says so, with the moment and place.
//  - A keyframe under the mouse shows its time, angle and distance above it.
//  - No more "Whole file 0.00 s - ..." nor "Moved (n keyframes)": no line of
//    text at the top, the map takes its room.
// SC_PAN308_SNAPSHOT=<folder> writes pictures.
// Included by tests/UnitTests.cpp (uses CHECK, makeTempFile, writeWav, mkMouse)
// and the helpers of stereo_pan_247.inc.

static void testStereoPanTips308()
{
    namespace pc = sc::panctl;
    progress ("regression #308: the Stereo Pan Control's keyframe and ring texts");
    const int assertsBefore = scAssertCounter().count.load();
    const double rate = 16000.0;
    // Straight ahead and far all along, as Max's file: every dot at one place.
    const auto lr = pc::placeSource (sp247Noise ((int64_t) (rate * 4.0), 308u), rate, pc::fromPolar (0.0, 2.0), pc::Geometry {});
    const juce::File stereo = makeTempFile ("pan308_stereo.wav"), silent = makeTempFile ("pan308_silent.wav");
    writeWav (stereo, 2, rate, (int64_t) lr[0].size(), [&] (int ch, int64_t n, double) { return lr[(size_t) ch][(size_t) n]; });
    writeWav (silent, 2, rate, (int64_t) rate, [] (int, int64_t, double) { return 0.0f; });
    const juce::File store = makeTempFile ("pan308.recent");
    store.deleteFile();

    const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_PAN308_SNAPSHOT", {});
    auto snapshot = [&dir] (juce::Component& c, const juce::String& name)
    {
        if (dir.isEmpty()) return;
        juce::File (dir).createDirectory();
        const juce::File f (juce::File (dir).getChildFile (name + ".png"));
        f.deleteFile();
        juce::FileOutputStream os (f);
        juce::PNGImageFormat().writeImageToStream (c.createComponentSnapshot (c.getLocalBounds(), false, 2.0f), os);
    };
    const juce::String deg = juce::String::charToString ((juce::juce_wchar) 0x00B0);
    {
        Application app (store);
        pc::PanControlView v (app);
        v.setSize (427, 370);
        CHECK (app.openFile (stereo), "#308: open the stereo file");
        v.analyseNow();
        auto& map = v.map();
        auto hover = [&map] (juce::Point<float> p) { map.mouseMove (mkMouse (map, (int) std::lround (p.x), (int) std::lround (p.y), {})); };

        // ---- No text line: the map starts at the panel's margin ---------------
        CHECK (map.getY() <= 4, "#308: the map takes the former line's room: y = " + juce::String (map.getY()));
        auto shownTexts = [&v]
        {
            juce::StringArray out;
            for (auto* c : v.getChildren())
                if (auto* l = dynamic_cast<juce::Label*> (c))
                    if (l->isVisible()) out.add (l->getText());
            return out;
        };
        CHECK (shownTexts().joinIntoString ("|") == "FFT size|Mic spacing", "#308: no other text: " + shownTexts().joinIntoString ("|"));

        // ---- The ring -----------------------------------------------------------
        v.setMoment (0.5);
        juce::Point<float> ring;
        CHECK (map.ringAt (ring), "#308: the ring shows");
        const auto ringTip = map.tooltipAt (ring);
        CHECK (ringTip.startsWith ("The ring is where the selected sound is at the chosen moment (2.00 s")
                   && ringTip.contains (deg + ", ") && ringTip.contains ("The small dots"), "#308: the ring's tooltip: " + ringTip);
        CHECK (map.tooltipAt (ring.translated (0.0f, 10.0f)) == ringTip, "#308: also on its edge");
        const auto mapTip = map.tooltipAt (map.toScreen ({ -0.8, 0.5 }));
        CHECK (mapTip.contains ("Pick a moment on the color bar") && mapTip.contains ("The ring: the sound at the chosen moment"),
               "#308: elsewhere, how to use the map");
        v.setMoment (0.25);
        CHECK (map.ringAt (ring) && map.tooltipAt (ring).contains ("(1.00 s"), "#308: it follows the chosen moment");

        // ---- The keyframes: time and place above the point ----------------------
        v.setMoment (0.0);
        v.placeAt (pc::fromPolar (-68.0, 2.0));
        v.setMoment (0.5);
        v.placeAt (pc::fromPolar (35.0, 1.53));
        v.setMoment (1.0);
        v.placeAt (pc::fromPolar (83.0, 1.68));
        CHECK (map.keyframeText (1) == "2.00 s\n35.0" + deg + ", 1.53 m", "#308: a keyframe's text: " + map.keyframeText (1));
        CHECK (map.keyframeText (0).startsWith ("0.00 s\n-68.0") && map.keyframeText (2).startsWith ("4.00 s\n83.0")
                   && map.keyframeText (3).isEmpty() && map.keyframeText (-1).isEmpty(), "#308: the others'");
        hover ({ 2.0f, 2.0f });
        CHECK (map.hoveredKeyframe() == -1, "#308: no bubble away from the keyframes");
        for (int i = 0; i < 3; ++i)
        {
            const auto s = map.toScreen (v.keyframes()[(size_t) i].p);
            hover (s);
            const auto r = map.keyframeBubble (i);
            CHECK (map.hoveredKeyframe() == i && r.getBottom() < s.y - 7.0f && r.getX() <= s.x && r.getRight() >= s.x
                       && map.getLocalBounds().toFloat().contains (r),
                   "#308: keyframe " + juce::String (i) + ": the bubble above it, whole: " + r.toString());
            CHECK (map.tooltipAt (s).isEmpty(), "#308: ... in place of the map's tooltip");
            snapshot (v, "pan308_key" + juce::String (i));
        }
        // It is drawn (the same view with and without the mouse on the point).
        {
            const auto r = map.keyframeBubble (1);
            hover (map.toScreen (v.keyframes()[1].p));
            const auto on = map.createComponentSnapshot (map.getLocalBounds(), false, 1.0f);
            map.mouseExit (mkMouse (map, 0, 0, {}));
            const auto off = map.createComponentSnapshot (map.getLocalBounds(), false, 1.0f);
            int diff = 0;
            for (int y = (int) r.getY(); y < (int) r.getBottom(); ++y)
                for (int x = (int) r.getX(); x < (int) r.getRight(); ++x)
                    if (on.getPixelAt (x, y) != off.getPixelAt (x, y)) ++diff;
            CHECK (diff > (int) (r.getWidth() * r.getHeight() * 0.5f), "#308: the bubble is drawn: " + juce::String (diff) + " pixels");
        }
        // Dragged: it follows. At the map's top: under the point, still whole.
        {
            const auto from = map.toScreen (v.keyframes()[1].p);
            const auto to = map.toScreen (pc::fromPolar (0.0, 2.0));
            const auto left = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
            map.mouseDown (mkMouse (map, (int) from.x, (int) from.y, left));
            map.mouseDrag (mkMouse (map, (int) to.x, (int) to.y - 12, left));
            const auto s = map.toScreen (v.keyframes()[1].p);
            const auto r = map.keyframeBubble (1);
            CHECK (map.hoveredKeyframe() == 1 && map.keyframeText (1).contains ("2.00 m") && r.getY() > s.y + 7.0f
                       && map.getLocalBounds().toFloat().contains (r), "#308: dragged to the map's top: " + map.keyframeText (1)
                                                                          + " " + r.toString());
            snapshot (v, "pan308_drag");
            map.mouseUp (mkMouse (map, (int) to.x, (int) to.y, left));
        }

        // ---- Apply says nothing; a copy does, over the map, for a while ---------
        int applied = 0;
        v.onApply = [&applied] (const std::vector<pc::Keyframe>&, int) { ++applied; };
        v.apply();
        CHECK (applied == 1 && v.statusText().isEmpty() && shownTexts().size() == 2, "#308: no \"Moved\" message");
        v.runMapMenuItem (pc::PanControlView::menuCopyKeyframes, -1);
        CHECK (v.statusText().startsWith ("Keyframes copied") && shownTexts().size() == 3 && map.getY() <= 4,
               "#308: a copy is still confirmed, over the map: " + shownTexts().joinIntoString ("|"));
        snapshot (v, "pan308_message");
        CHECK (scPumpUntil ([&v] { return v.statusText().isEmpty(); }, 12000) && shownTexts().size() == 2, "#308: and goes away by itself");

        // ---- Nothing to locate: said over the map --------------------------------
        CHECK (app.openFile (silent), "#308: open a silent file");
        v.analyseNow();
        CHECK (v.map().warning().startsWith ("Nothing to locate") && ! map.ringAt (ring), "#308: a silent file: " + v.map().warning());
        CHECK (app.openFile (stereo), "#308: back to the first file");
        v.analyseNow();
        CHECK (v.map().warning().isEmpty(), "#308: no message left");
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#308: no JUCE assertion");
    stereo.deleteFile();
    silent.deleteFile();
    store.deleteFile();
}
