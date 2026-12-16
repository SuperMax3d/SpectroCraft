// Issue #285 (Max): Stereo Pan Control improvements.
//  - A dock panel opened from Window > Stereo Pan Control (no longer under
//    Effects), without a Close button: Apply at the right edge.
//  - The degree sign comes from its code point (it showed as two other
//    characters on Windows).
//  - Apply: a sound moved from the left to the right now goes from blue to red
//    on the Stereo Pan colour maps. The microphones are cardioids pointing left
//    and right, so the level difference follows the angle (two omni
//    microphones 20 cm apart barely differed in level: it stayed green).
//  - The map's right-click menu: Copy Data, Copy Keyframes, Paste Keyframes
//    (tab-separated text a spreadsheet pastes into cells), Store Preset...,
//    Presets, Clear Keyframes, Apply.
// Included by tests/UnitTests.cpp (uses CHECK, makeTempFile, writeWav) and
// the helpers of stereo_pan_247.inc.

namespace pan285
{
/** The Stereo Pan colour maps' pan of a level difference (left over right,
    dB): (R - L) / (R + L) of the magnitudes, -1 = left (blue), +1 = right (red). */
inline double panOfIld (double ildDb)
{
    const double ratio = std::pow (10.0, ildDb / 20.0);   // L / R
    return (1.0 - ratio) / (1.0 + ratio);
}

/** The mean level difference of the located frames with u in [u0, u1]. */
inline double meanIld (const std::vector<sc::panctl::Frame>& frames, double u0, double u1)
{
    double sum = 0.0;
    int n = 0;
    for (const auto& f : frames)
        if (f.valid && f.u >= u0 && f.u <= u1) { sum += f.ildDb; ++n; }
    return n > 0 ? sum / n : 0.0;
}

inline juce::String menuText (const juce::PopupMenu& m)
{
    juce::StringArray out;
    for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
        out.add (it.getItem().isSeparator ? juce::String ("---") : it.getItem().text);
    return out.joinIntoString ("|");
}

inline const juce::PopupMenu* subMenu (const juce::PopupMenu& m, const juce::String& text)
{
    for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
        if (it.getItem().text == text) return it.getItem().subMenu.get();
    return nullptr;
}

inline bool enabledIn (const juce::PopupMenu& m, int id)
{
    for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
        if (it.getItem().itemID == id) return it.getItem().isEnabled;
    return false;
}
}

static void testStereoPanModel285()
{
    namespace pc = sc::panctl;
    progress ("regression #285: Stereo Pan Control, the level follows the angle");
    const pc::Geometry g;

    // The model: far away the level difference says the angle (pan = sin a).
    {
        const double hardLeft = pan285::panOfIld (pc::ildOf (pc::fromPolar (-90.0, 1.9), g));
        const double right60 = pan285::panOfIld (pc::ildOf (pc::fromPolar (60.0, 1.5), g));
        const double ahead = pan285::panOfIld (pc::ildOf (pc::fromPolar (0.0, 1.0), g));
        const double left30 = pan285::panOfIld (pc::ildOf (pc::fromPolar (-30.0, 2.0), g));
        CHECK (hardLeft < -0.9 && right60 > 0.8 && std::abs (ahead) < 1e-9 && std::abs (left30 + 0.5) < 0.06,
               "#285: the model's pan: hard left " + juce::String (hardLeft, 2) + ", 60 deg " + juce::String (right60, 2)
                   + ", ahead " + juce::String (ahead, 2) + ", -30 deg " + juce::String (left30, 2) + " (sin: -0.5)");
        // Near the microphones the nearer side is louder still: the distance.
        CHECK (pc::ildOf (pc::fromPolar (-40.0, 0.3), g) > pc::ildOf (pc::fromPolar (-40.0, 1.5), g) + 1.5,
               "#285: nearer, louder on its side");
    }

    // Max's case: a centred sound moved from the far left at the start to the
    // right at the end shows blue -> green -> red on the Stereo Pan maps.
    const double rate = 16000.0;
    const auto noise = sp247Noise ((int64_t) (rate * 1.5), 21u);
    const std::vector<std::vector<float>> centred { noise, noise };
    const pc::Range whole { 0.0, 1.5 };
    pc::ProcessParams pp;
    pp.fftSize = 1024;
    pp.keys = { { 0.0, pc::fromPolar (-88.0, 1.9) }, { 1.0, pc::fromPolar (60.0, 1.5) } };
    std::vector<std::vector<float>> out;
    CHECK (pc::process (centred, rate, 0.0, whole, nullptr, pp, out), "#285: processed");
    pc::AnalyseParams ap;
    ap.fftSize = 1024;
    ap.maxFrames = 150;
    std::vector<pc::Frame> frames;
    pc::analyse (out, rate, 0.0, whole, nullptr, ap, frames);
    const double panStart = pan285::panOfIld (pan285::meanIld (frames, 0.02, 0.1));
    const double panMiddle = pan285::panOfIld (pan285::meanIld (frames, 0.45, 0.55));
    const double panEnd = pan285::panOfIld (pan285::meanIld (frames, 0.9, 0.98));
    // The keyframes join in a straight line on the map: halfway is at about
    // -36 degrees, 0.5 m.
    const double panWanted = pan285::panOfIld (pc::ildOf (pc::targetAt (pp.keys, 0.5), g));
    CHECK (panStart < -0.6 && panEnd > 0.6 && std::abs (panMiddle - panWanted) < 0.15,
           "#285: after Apply the Stereo Pan goes from the left (" + juce::String (panStart, 2) + ") through ("
               + juce::String (panMiddle, 2) + ", the model: " + juce::String (panWanted, 2) + ") to the right ("
               + juce::String (panEnd, 2) + ")");
    // ...and the map still finds the keyframes' places.
    const auto early = sp247Median (frames, 0.02, 0.1), late = sp247Median (frames, 0.9, 0.98);
    CHECK (pc::angleOf (early) < -60.0 && pc::angleOf (late) > 40.0,
           "#285: the map shows it on the left (" + sp247Text (early) + "), then on the right (" + sp247Text (late) + ")");

    // ---- Copy / paste as tab-separated text ------------------------------------
    {
        const auto data = pc::framesToTsv (frames);
        juce::StringArray rows;
        rows.addLines (data);
        rows.removeEmptyStrings();
        int valid = 0;
        for (const auto& f : frames) if (f.valid) ++valid;
        CHECK (rows[0] == "Time (s)\tPosition\tAngle (deg)\tDistance (m)\tX (m)\tY (m)\tLevel (dB)\tTime difference (ms)\tLevel difference (dB)"
                   && rows.size() == valid + 1,
               "#285: Copy Data: a title row and one row per located moment, " + juce::String (rows.size()));
        // A moment inside the range (the first one's window is half before it,
        // where the sound was not moved).
        int row = 1;
        for (const auto& f : frames)
        {
            if (! f.valid) continue;
            if (f.u >= 0.05) break;
            ++row;
        }
        juce::StringArray cells;
        cells.addTokens (rows[row], "\t", {});
        CHECK (cells.size() == 9 && cells[1].getDoubleValue() >= 0.05 && cells[2].getDoubleValue() < -50.0 && ! rows[row].containsChar (','),
               "#285: Copy Data's cells are numbers with a decimal point: " + rows[row]);
    }
    {
        const std::vector<pc::Keyframe> keys { { 0.0, pc::fromPolar (-45.0, 1.0) }, { 0.5, pc::fromPolar (0.0, 0.5) },
                                               { 1.0, pc::fromPolar (30.0, 1.5) } };
        const pc::Range r { 2.0, 4.0 };
        const auto text = pc::keyframesToTsv (keys, r);
        CHECK (text.startsWith ("Position\tTime (s)\tAngle (deg)\tDistance (m)\tX (m)\tY (m)\n0\t2\t-45\t1\t"),
               "#285: Copy Keyframes: " + text.upToFirstOccurrenceOf ("\n0.5", false, false));
        const auto back = pc::keyframesFromText (text, r, g);
        bool same = back.size() == keys.size();
        for (size_t i = 0; same && i < keys.size(); ++i)
            same = std::abs (back[i].u - keys[i].u) < 1e-4 && std::abs (back[i].p.x - keys[i].p.x) < 1e-3
                   && std::abs (back[i].p.y - keys[i].p.y) < 1e-3;
        CHECK (same, "#285: Paste Keyframes reads Copy Keyframes back");
        // From a spreadsheet: other columns, a decimal comma, CRLF; times in the range.
        const auto excel = pc::keyframesFromText ("Time (s)\tDistance (m)\tAngle (deg)\r\n2,5\t1,2\t-60\r\n3,5\t0,8\t20\r\n", r, g);
        CHECK (excel.size() == 2 && std::abs (excel[0].u - 0.25) < 1e-9 && std::abs (pc::angleOf (excel[0].p) + 60.0) < 1e-6
                   && std::abs (pc::distanceOf (excel[1].p) - 0.8) < 1e-6,
               "#285: pasted from a spreadsheet: titles in any order, decimal commas, times");
        const auto plain = pc::keyframesFromText ("0, -30, 1\n1, 30, 1\n", r, g);
        CHECK (plain.size() == 2 && std::abs (plain[1].u - 1.0) < 1e-9 && pc::angleOf (plain[1].p) > 29.0,
               "#285: three columns without titles: Position, Angle, Distance");
        juce::String why;
        CHECK (pc::keyframesFromText ("hello world", r, g, &why).empty() && why.isNotEmpty(), "#285: text without keyframes: none, and why");
        // (Not named "far" / "near": Windows headers define them as macros.)
        const auto offMap = pc::keyframesFromText ("Position\tX (m)\tY (m)\n0.5\t9\t9\n", r, g);
        CHECK (offMap.size() == 1 && pc::distanceOf (offMap[0].p) <= g.maxDistance + 1e-9, "#285: a pasted place is kept on the map");
    }

    // ---- Presets -------------------------------------------------------------------
    {
        std::vector<pc::Preset> presets;
        const std::vector<pc::Keyframe> keys { { 0.0, pc::fromPolar (-45.0, 1.0) } };
        CHECK (pc::storePreset (presets, "Zeta", keys) && pc::storePreset (presets, "alpha", keys)
                   && ! pc::storePreset (presets, "  ", keys) && ! pc::storePreset (presets, "Empty", {}),
               "#285: presets need a name and a keyframe");
        CHECK (presets.size() == 2 && presets[0].name == "alpha", "#285: presets sorted by name");
        CHECK (pc::storePreset (presets, "ZETA", { { 0.5, pc::fromPolar (10.0, 0.5) } }) && presets.size() == 2
                   && presets[1].name == "ZETA" && std::abs (presets[1].keys[0].u - 0.5) < 1e-12,
               "#285: the same name (any case) replaces the preset");
        const auto back = pc::parsePresets (pc::serialisePresets (presets));
        CHECK (back.size() == 2 && back[1].name == "ZETA" && back[1].keys.size() == 1 && pc::parsePresets ("nope").empty(),
               "#285: presets saved and read back");
    }
}

static void testStereoPanPanel285()
{
    namespace pc = sc::panctl;
    progress ("regression #285: the Stereo Pan Control panel and its map's menu");
    const int assertsBefore = scAssertCounter().count.load();
    const double rate = 16000.0;
    const auto lr = pc::placeSource (sp247Noise ((int64_t) (rate * 2.0), 5u), rate, pc::fromPolar (-30.0, 0.8), pc::Geometry {});
    const juce::File wav = makeTempFile ("pan285.wav");
    writeWav (wav, 2, rate, (int64_t) lr[0].size(), [&] (int ch, int64_t n, double) { return lr[(size_t) ch][(size_t) n]; });
    const juce::File store = makeTempFile ("pan285.recent");
    store.deleteFile();
    {
        Application app (store);
        CHECK (app.openFile (wav), "#285: open");
        pc::PanControlView v (app);
        v.setSize (640, 560);
        v.analyseNow();

        // No Close button; Apply at the right edge, Clear Keyframes beside it.
        bool closeBtn = false;
        for (auto* c : v.getChildren())
            if (auto* b = dynamic_cast<juce::Button*> (c); b != nullptr && b->getButtonText() == "Close") closeBtn = true;
        CHECK (! closeBtn && v.applyButton().getRight() == v.getWidth() - 12
                   && v.clearButton().getRight() < v.applyButton().getX(),
               "#285: no Close button; Apply at the right edge, Clear Keyframes on its left");

        // The map's menu.
        const auto menu = v.buildMapMenu (-1);
        CHECK (pan285::menuText (menu) == "Copy Data|Copy Keyframes|Paste Keyframes|---|Store Preset...|Presets|---|Clear Keyframes|Apply",
               "#285: the map's right-click menu: " + pan285::menuText (menu));
        CHECK (pan285::enabledIn (menu, pc::PanControlView::menuCopyData) && ! pan285::enabledIn (menu, pc::PanControlView::menuCopyKeyframes)
                   && ! pan285::enabledIn (menu, pc::PanControlView::menuApply)
                   && ! pan285::enabledIn (menu, pc::PanControlView::menuStorePreset),
               "#285: without keyframes: only the data can be copied");
        CHECK (v.dataText().startsWith ("Time (s)\t") && v.dataText().contains ("\n"), "#285: Copy Data's text");

        // Paste keyframes, then the menu on one of them.
        CHECK (v.pasteKeyframes ("Position\tAngle (deg)\tDistance (m)\n0\t-60\t1\n1\t40\t0.5\n") && v.keyframes().size() == 2
                   && v.statusText() == "Pasted 2 keyframes.",
               "#285: Paste Keyframes: " + v.statusText());
        CHECK (! v.pasteKeyframes ("nothing here") && v.keyframes().size() == 2 && v.statusText().isNotEmpty(),
               "#285: a text without keyframes changes nothing and says why");
        CHECK (pc::keyframesFromText (v.keyframesText(), v.range(), pc::Geometry {}).size() == 2, "#285: Copy Keyframes' text");
        const auto onKey = v.buildMapMenu (0);
        CHECK (pan285::menuText (onKey).startsWith ("Remove Keyframe|---|Copy Data") && pan285::enabledIn (onKey, pc::PanControlView::menuApply),
               "#285: on a keyframe: Remove Keyframe first; Apply on: " + pan285::menuText (onKey));

        // Store Preset... asks for a name; Presets lists them; a preset loads.
        int asked = 0;
        v.presetNameForTests = [&asked] { ++asked; return juce::String ("Left to right"); };
        v.runMapMenuItem (pc::PanControlView::menuStorePreset, -1);
        CHECK (asked == 1 && v.presets().size() == 1 && v.presets()[0].name == "Left to right"
                   && app.recentStore->getValue ("pan_control_presets").contains ("Left to right"),
               "#285: Store Preset asks for a name and keeps it in the settings");
        v.presetNameForTests = [] { return juce::String(); };
        v.runMapMenuItem (pc::PanControlView::menuStorePreset, -1);
        CHECK (v.presets().size() == 1, "#285: Cancel stores nothing");
        {
            const auto m = v.buildMapMenu (-1);
            const auto* sub = pan285::subMenu (m, "Presets");
            CHECK (sub != nullptr && pan285::menuText (*sub) == "Left to right|---|Delete Preset",
                   "#285: the Presets submenu: " + (sub != nullptr ? pan285::menuText (*sub) : juce::String ("none")));
        }
        v.runMapMenuItem (pc::PanControlView::menuClearKeyframes, -1);
        CHECK (v.keyframes().empty(), "#285: Clear Keyframes from the menu");
        v.runMapMenuItem (pc::PanControlView::menuPresetBase + 0, -1);
        CHECK (v.keyframes().size() == 2 && pc::angleOf (v.keyframes()[0].p) < -59.0, "#285: the preset's keyframes are back");
        v.runMapMenuItem (pc::PanControlView::menuRemoveKeyframe, 1);
        CHECK (v.keyframes().size() == 1, "#285: Remove Keyframe from the menu");

        // Apply from the menu.
        int applied = 0;
        v.onApply = [&applied] (const std::vector<pc::Keyframe>&, int) { ++applied; };
        v.runMapMenuItem (pc::PanControlView::menuApply, -1);
        CHECK (applied == 1, "#285: Apply from the menu");
        v.onApply = nullptr;

        // Delete a preset; a second panel reads the stored ones.
        CHECK (v.deletePreset (0) && v.presets().empty() && ! app.recentStore->getValue ("pan_control_presets").contains ("Left to right"),
               "#285: Delete Preset");
        v.storePreset ("Kept");
        pc::PanControlView v2 (app);
        CHECK (v2.presets().size() == 1 && v2.presets()[0].name == "Kept", "#285: presets are remembered");
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#285: no JUCE assertion");
    wav.deleteFile();
    store.deleteFile();
}
