// Issue #185: Effects > Directionality Extractor (stereo files only): the sound
// of chosen directions by the spectral stereo pan, one mono track per
// direction, presets Left only / Right only / Left / Right / Left / Center /
// Right, each direction set by four points on the pan axis (0% Start, 100%
// Start, 100% End, 0% End). The DSP is include/Directionality.h, the window
// include/DirectionalityWindow.h.
// SC_DIR185_SNAPSHOT=<folder> writes a picture of the window.
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, makeTempFile,
// writeWav, scPumpUntil, mkMouse).

namespace dir185
{
    static constexpr double kRate = 16000.0;

    // Three tones: 440 Hz hard left, 1000 Hz in the centre, 2500 Hz hard right.
    static float tone (double f, int64_t n, double amp = 0.3)
    {
        return (float) (amp * std::sin (2.0 * juce::MathConstants<double>::pi * f * (double) n / kRate));
    }
    static float leftSample (int64_t n)  { return tone (440.0, n) + tone (1000.0, n); }
    static float rightSample (int64_t n) { return tone (2500.0, n) + tone (1000.0, n); }

    /** Amplitude of the tone at f in x (a single-bin DFT over the middle, away from the edges). */
    static double levelAt (const std::vector<float>& x, double f)
    {
        const size_t a = x.size() / 4, b = x.size() * 3 / 4;
        double re = 0.0, im = 0.0;
        for (size_t n = a; n < b; ++n)
        {
            const double ph = 2.0 * juce::MathConstants<double>::pi * f * (double) n / kRate;
            re += x[n] * std::cos (ph);
            im += x[n] * std::sin (ph);
        }
        return 2.0 * std::sqrt (re * re + im * im) / (double) (b - a);
    }

    static std::vector<std::vector<float>> threeTones (int64_t len)
    {
        std::vector<std::vector<float>> in (2, std::vector<float> ((size_t) len));
        for (int64_t n = 0; n < len; ++n)
        {
            in[0][(size_t) n] = leftSample (n);
            in[1][(size_t) n] = rightSample (n);
        }
        return in;
    }

    static double dbOf (double ratio) { return 20.0 * std::log10 (std::max (ratio, 1e-12)); }
}

static void testDirectionalityDsp185()
{
    using namespace dir185;
    using sc::dir::Range;

    // The weight: 0 outside, 1 between the 100% points, ramps between.
    const Range r { "R", -0.5, -0.25, 0.25, 0.5 };
    CHECK (sc::dir::weight (r, -0.6) == 0.0 && sc::dir::weight (r, 0.0) == 1.0 && sc::dir::weight (r, 0.6) == 0.0
               && std::abs (sc::dir::weight (r, -0.375) - 0.5) < 1e-12 && std::abs (sc::dir::weight (r, 0.4375) - 0.25) < 1e-12,
           "#185: the weight of the four points");
    const Range hard { "L", -1.0, -1.0, -0.5, -0.2 };
    CHECK (sc::dir::weight (hard, -1.0) == 1.0, "#185: a 100% point at the end of the axis takes it in full");
    const auto n = sc::dir::normalised ({ "x", 0.5, -0.2, 2.0, -3.0 });
    CHECK (n.zeroStart == 0.5 && n.fullStart == 0.5 && n.fullEnd == 1.0 && n.zeroEnd == 1.0,
           "#185: points kept in order and on the axis");
    CHECK (sc::dir::panOf (1.0, 0.0) == -1.0 && sc::dir::panOf (0.0, 1.0) == 1.0 && sc::dir::panOf (0.3, 0.3) == 0.0
               && sc::dir::panOf (0.0, 0.0) == 0.0,
           "#185: the pan of a cell, as the Stereo Pan maps");

    // The presets: names, and the two- and three-way ones add up to 1 everywhere.
    CHECK (sc::dir::presetNames().joinIntoString ("|") == "Left only|Right only|Left / Right|Left / Center / Right",
           "#185: the four presets");
    for (auto p : { sc::dir::Preset::leftRight, sc::dir::Preset::leftCentreRight })
    {
        const auto rs = sc::dir::preset (p);
        double worst = 0.0;
        for (int i = 0; i <= 200; ++i)
        {
            const double pan = -1.0 + i / 100.0;
            double sum = 0.0;
            for (const auto& x : rs) sum += sc::dir::weight (x, pan);
            worst = std::max (worst, std::abs (sum - 1.0));
        }
        CHECK (worst < 1e-9, "#185: the preset's directions add up to 1: " + juce::String (worst));
    }
    CHECK (sc::dir::preset (sc::dir::Preset::leftOnly).size() == 1 && sc::dir::weight (sc::dir::preset (sc::dir::Preset::leftOnly)[0], 0.0) == 0.0
               && sc::dir::weight (sc::dir::preset (sc::dir::Preset::rightOnly)[0], 1.0) == 1.0,
           "#185: Left only leaves the centre out, Right only takes the right");

    // Left / Center / Right on three tones placed left, centre and right.
    const int64_t len = (int64_t) (kRate * 2.0);
    const auto in = threeTones (len);
    sc::dir::Params p;
    p.ranges = sc::dir::preset (sc::dir::Preset::leftCentreRight);
    p.fftSize = 2048;
    std::vector<std::vector<float>> out;
    std::string err;
    CHECK (sc::dir::extract (in, kRate, p, out, &err) && out.size() == 3 && out[0].size() == (size_t) len,
           "#185: three tracks of the input's length: " + juce::String (err));
    if (out.size() == 3)
    {
        const double fL = 440.0, fC = 1000.0, fR = 2500.0;
        const double a = 0.3;
        CHECK (std::abs (levelAt (out[0], fL) - a) < 0.02 && std::abs (levelAt (out[1], fC) - a) < 0.02
                   && std::abs (levelAt (out[2], fR) - a) < 0.02,
               "#185: each track has its direction's tone at its level: " + juce::String (levelAt (out[0], fL), 3) + " "
                   + juce::String (levelAt (out[1], fC), 3) + " " + juce::String (levelAt (out[2], fR), 3));
        const double leakL = std::max (levelAt (out[0], fC), levelAt (out[0], fR));
        const double leakC = std::max (levelAt (out[1], fL), levelAt (out[1], fR));
        const double leakR = std::max (levelAt (out[2], fL), levelAt (out[2], fC));
        CHECK (dbOf (leakL / a) < -40.0 && dbOf (leakC / a) < -40.0 && dbOf (leakR / a) < -40.0,
               "#185: the other directions stay out (dB): " + juce::String (dbOf (leakL / a), 1) + " "
                   + juce::String (dbOf (leakC / a), 1) + " " + juce::String (dbOf (leakR / a), 1));
    }

    // One direction over the whole axis gives the mono estimate back: L = R = x gives x.
    {
        std::vector<std::vector<float>> same (2, std::vector<float> ((size_t) 4000));
        juce::Random rnd (185);
        for (size_t i = 0; i < same[0].size(); ++i) same[0][i] = same[1][i] = rnd.nextFloat() - 0.5f;
        sc::dir::Params all;
        all.ranges = { { "All", -1.0, -1.0, 1.0, 1.0 } };
        all.fftSize = 512;
        std::vector<std::vector<float>> o;
        CHECK (sc::dir::extract (same, kRate, all, o) && o.size() == 1, "#185: the whole axis");
        double worst = 0.0;
        if (o.size() == 1)
            for (size_t i = 0; i < same[0].size(); ++i) worst = std::max (worst, (double) std::abs (o[0][i] - same[0][i]));
        CHECK (worst < 1e-4, "#185: the whole axis gives a centred sound back exactly: " + juce::String (worst));
    }

    // Left / Right add up to the whole axis.
    {
        sc::dir::Params lr, all;
        lr.ranges = sc::dir::preset (sc::dir::Preset::leftRight);
        all.ranges = { { "All", -1.0, -1.0, 1.0, 1.0 } };
        lr.fftSize = all.fftSize = 1024;
        std::vector<std::vector<float>> a, b;
        CHECK (sc::dir::extract (in, kRate, lr, a) && sc::dir::extract (in, kRate, all, b) && a.size() == 2 && b.size() == 1,
               "#185: Left / Right and the whole axis");
        double worst = 0.0;
        if (a.size() == 2 && b.size() == 1)
            for (size_t i = 0; i < b[0].size(); ++i) worst = std::max (worst, (double) std::abs (a[0][i] + a[1][i] - b[0][i]));
        CHECK (worst < 1e-4, "#185: Left + Right = the whole axis: " + juce::String (worst));
    }

    // Overlapping directions are allowed: both get the overlap.
    {
        sc::dir::Params ov;
        ov.ranges = { { "A", -1.0, -1.0, 0.1, 0.3 }, { "B", -0.3, -0.1, 1.0, 1.0 } };
        ov.fftSize = 2048;
        std::vector<std::vector<float>> o;
        CHECK (sc::dir::extract (in, kRate, ov, o) && o.size() == 2
                   && std::abs (levelAt (o[0], 1000.0) - 0.3) < 0.02 && std::abs (levelAt (o[1], 1000.0) - 0.3) < 0.02,
               "#185: the centre tone is in both overlapping directions");
    }

    // Errors and cancel.
    {
        std::vector<std::vector<float>> o;
        std::string e;
        CHECK (! sc::dir::extract ({ in[0] }, kRate, p, o, &e) && e.find ("stereo") != std::string::npos, "#185: mono is refused");
        sc::dir::Params none;
        CHECK (! sc::dir::extract (in, kRate, none, o, &e), "#185: no direction is refused");
        sc::dir::Params bad = p;
        bad.fftSize = 1000;
        CHECK (! sc::dir::extract (in, kRate, bad, o, &e), "#185: an FFT size that is not a power of two is refused");
        int calls = 0;
        CHECK (! sc::dir::extract (in, kRate, p, o, &e, [&calls] (double) { return ++calls < 3; }) && e == "cancelled" && o.empty(),
               "#185: cancelled from the progress");
    }

    // Saved and read back.
    const auto list = sc::dir::preset (sc::dir::Preset::leftCentreRight);
    CHECK (sc::dir::parse (sc::dir::serialise (list)) == list && sc::dir::parse ("nope").empty(),
           "#185: directions saved and read back");

    // The fields' percent text.
    double pan = 0.0;
    CHECK (sc::dir::percentText (-0.45) == "-45" && sc::dir::parsePercent ("L40", pan) && std::abs (pan + 0.4) < 1e-12
               && sc::dir::parsePercent ("r25", pan) && std::abs (pan - 0.25) < 1e-12 && sc::dir::parsePercent ("C", pan) && pan == 0.0
               && sc::dir::parsePercent ("150", pan) && pan == 1.0 && ! sc::dir::parsePercent ("abc", pan),
           "#185: percent text of the fields");
}

static void testDirectionalityWindow185()
{
    using namespace dir185;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("dir185.recent");
    store.deleteFile();
    const juce::File stereo = makeTempFile ("dir185_stereo.wav");
    const juce::File mono = makeTempFile ("dir185_mono.wav");
    writeWav (stereo, 2, kRate, (int64_t) kRate * 2, [] (int ch, int64_t n, double)
    {
        return ch == 0 ? leftSample (n) : rightSample (n);
    });
    writeWav (mono, 1, kRate, (int64_t) kRate, [] (int, int64_t n, double) { return tone (440.0, n); });
    {
        Application app (store);
        CHECK (app.openFile (mono), "#185: mono open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "dir185"));
        win->setSize (1200, 800);
        auto itemOf = [&win] () -> const juce::PopupMenu::Item*
        {
            static juce::PopupMenu m;
            m = win->getMenuForIndex (win->getMenuBarNames().indexOf ("Effects"), "Effects");
            for (juce::PopupMenu::MenuItemIterator it (m, true); it.next();)
                if (it.getItem().itemID == MainWindow::ToolsDirectionality) return &it.getItem();
            return nullptr;
        };
        {
            const auto* item = itemOf();
            CHECK (item != nullptr && item->text == "Directionality Extractor..." && ! item->isEnabled,
                   "#185: Effects > Directionality Extractor..., off for a mono file");
        }
        // Placed at the end of the stem separation group (before the generators).
        {
            const auto m = win->getMenuForIndex (win->getMenuBarNames().indexOf ("Effects"), "Effects");
            juce::StringArray texts;
            for (juce::PopupMenu::MenuItemIterator it (m, false); it.next();)
                texts.add (it.getItem().isSeparator ? juce::String ("---") : it.getItem().text.upToFirstOccurrenceOf ("\t", false, false));
            const int at = texts.indexOf ("Directionality Extractor...");
            // Issue #236: Coherence Extractor... comes just under it, in the same group,
            // then Stereo Pan Control... (issue #247).
            int end = at;
            while (texts[end + 1] == "Coherence Extractor..." || texts[end + 1] == "Stereo Pan Control...")
                ++end;
            CHECK (at > texts.indexOf ("Stem Separation...") && texts[end + 1] == "---"
                       && texts.indexOf ("Generate Silence...") > at,
                   "#185: at the end of the stem separation group: " + texts.joinIntoString (" | "));
        }
        win->showDirectionalityWindow();
        CHECK (win->directionalityWindow() == nullptr, "#185: no window for a mono file");

        CHECK (app.openFile (stereo), "#185: stereo open");
        {
            const auto* item = itemOf();
            CHECK (item != nullptr && item->isEnabled, "#185: on for a stereo file");
        }
        win->showDirectionalityWindow();
        auto* w = win->directionalityWindow();
        CHECK (w != nullptr, "#185: the window opens");
        if (w == nullptr) { win.reset(); return; }
        auto& v = w->view();
        auto& ed = v.editor();
        v.setSize (640, 560);

        // Defaults: Left / Center / Right, a new file, the whole file.
        CHECK (ed.ranges() == sc::dir::preset (sc::dir::Preset::leftCentreRight) && v.outputMode() == 1
                   && v.rangeText().contains ("Whole file") && v.extractButton().isEnabled(),
               "#185: the defaults: Left / Center / Right into a new file: " + v.rangeText());

        // Presets.
        v.applyPreset (sc::dir::Preset::leftOnly);
        CHECK (ed.ranges().size() == 1 && ed.ranges()[0].name == "Left", "#185: preset Left only");
        v.applyPreset (sc::dir::Preset::leftRight);
        CHECK (ed.ranges().size() == 2, "#185: preset Left / Right");

        // Add a direction, set its points in the fields, name it, remove it.
        v.addDirection();
        CHECK (ed.ranges().size() == 3 && ed.selected() == 2, "#185: Add Direction");
        v.setFieldText (0, "L60");
        v.setFieldText (1, "-30");
        v.setFieldText (2, "r10");
        v.setFieldText (3, "35");
        v.setSelectedName ("Mine");
        {
            const auto& r = ed.ranges()[2];
            CHECK (std::abs (r.zeroStart + 0.6) < 1e-9 && std::abs (r.fullStart + 0.3) < 1e-9
                       && std::abs (r.fullEnd - 0.1) < 1e-9 && std::abs (r.zeroEnd - 0.35) < 1e-9 && r.name == "Mine",
                   "#185: the fields set the four points and the name");
        }
        v.setFieldText (1, "50");   // past 100% End and 0% End: they are pushed along
        {
            const auto& r = ed.ranges()[2];
            CHECK (r.fullStart == 0.5 && r.fullEnd == 0.5 && r.zeroEnd == 0.5 && std::abs (r.zeroStart + 0.6) < 1e-9
                       && v.fieldText (2) == "50",
                   "#185: a point moved past its neighbours pushes them along");
        }
        v.setFieldText (0, "xyz");
        CHECK (v.fieldText (0) == "-60", "#185: a bad entry goes back to the value");

        // The mouse: drag the selected direction's 100% End handle, then its body.
        {
            ed.setSize (600, sc::dir::PanRangesEditor::heightFor (3));
            ed.setPoint (2, 0, -0.6);
            ed.setPoint (2, 1, -0.3);
            ed.setPoint (2, 2, 0.1);
            ed.setPoint (2, 3, 0.35);
            const auto lane = ed.laneBounds (2);
            const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
            const int yTop = lane.getY() + 5, yMid = lane.getCentreY();
            const int x = (int) std::lround (ed.xOfPan (0.1));
            const auto hit = ed.hitTest ({ x, yTop });
            CHECK (hit.first == 2 && hit.second == 2, "#185: the 100% End handle is under the mouse");
            ed.mouseDown (mkMouse (ed, x, yTop, lmb));
            ed.mouseDrag (mkMouse (ed, (int) std::lround (ed.xOfPan (0.25)), yTop, lmb));
            ed.mouseUp (mkMouse (ed, (int) std::lround (ed.xOfPan (0.25)), yTop, lmb));
            CHECK (std::abs (ed.ranges()[2].fullEnd - 0.25) < 0.01 && std::abs (ed.ranges()[2].zeroEnd - 0.35) < 1e-9
                       && v.fieldText (2) == "25",
                   "#185: dragging 100% End moves it (and the field): " + v.fieldText (2));
            const auto before = ed.ranges()[2];
            const int xb = (int) std::lround (ed.xOfPan (0.0));
            CHECK (ed.hitTest ({ xb, yMid }).second == -1, "#185: the band's body is under the mouse");
            ed.mouseDown (mkMouse (ed, xb, yMid, lmb));
            ed.mouseDrag (mkMouse (ed, (int) std::lround (ed.xOfPan (-0.2)), yMid, lmb));
            ed.mouseUp (mkMouse (ed, (int) std::lround (ed.xOfPan (-0.2)), yMid, lmb));
            const auto& after = ed.ranges()[2];
            const double d = after.zeroStart - before.zeroStart;
            CHECK (d < -0.15 && std::abs ((after.zeroEnd - after.zeroStart) - (before.zeroEnd - before.zeroStart)) < 1e-9,
                   "#185: dragging the body moves the whole direction: " + juce::String (d, 3));
        }
        v.removeDirection();
        CHECK (ed.ranges().size() == 2, "#185: Remove");

        // SC_DIR185_SNAPSHOT=<folder>: a picture of the window's content.
        if (const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_DIR185_SNAPSHOT", {}); dir.isNotEmpty())
        {
            v.applyPreset (sc::dir::Preset::leftCentreRight);
            v.setSize (640, 560);
            const auto img = v.createComponentSnapshot (v.getLocalBounds());
            juce::File (dir).createDirectory();
            juce::File f (juce::File (dir).getChildFile ("dir185_window.png"));
            f.deleteFile();
            juce::FileOutputStream out (f);
            juce::PNGImageFormat().writeImageToStream (img, out);
        }

        // Extract Left / Center / Right into a new file.
        v.applyPreset (sc::dir::Preset::leftCentreRight);
        v.setOutputMode (1);
        const int docs = app.numDocs();
        FileDoc* src = app.doc();
        w->start();
        CHECK (scPumpUntil ([w] { return ! w->isRunning(); }, 60000), "#185: the extraction ends");
        CHECK (app.numDocs() == docs + 1 && app.doc() != nullptr && app.doc() != src && app.doc()->engine.numChannels() == 3,
               "#185: a new file with one track per direction: " + v.statusText());
        CHECK (v.statusText().contains ("channel 1 = Left") && v.statusText().contains ("channel 3 = Right"),
               "#185: the status says which track is which: " + v.statusText());
        if (app.doc() != nullptr && app.doc()->engine.numChannels() == 3)
        {
            std::vector<std::vector<float>> got;
            app.doc()->engine.readRange (0, app.doc()->engine.numSamples(), got);
            CHECK (got.size() == 3 && std::abs (levelAt (got[0], 440.0) - 0.3) < 0.03 && std::abs (levelAt (got[1], 1000.0) - 0.3) < 0.03
                       && std::abs (levelAt (got[2], 2500.0) - 0.3) < 0.03 && levelAt (got[0], 2500.0) < 0.01,
                   "#185: and the tracks hold their directions");
        }
        CHECK (app.recentStore->getValue ("directionality_params").contains ("\"ranges\""), "#185: the settings are remembered");

        // Add as new tracks to the stereo file itself.
        win->openFile (stereo);   // already open: it becomes the active file again
        scDeliverPostedMessages();
        CHECK (app.doc() == src, "#185: back on the stereo file");
        v.applyPreset (sc::dir::Preset::leftRight);
        v.setOutputMode (3);
        w->start();
        CHECK (scPumpUntil ([w] { return ! w->isRunning(); }, 60000), "#185: the second extraction ends");
        CHECK (app.doc() == src && src->engine.numChannels() == 4 && v.statusText().contains ("channel 3 = Left")
                   && v.statusText().contains ("channel 4 = Right"),
               "#185: two new tracks after L and R: " + v.statusText());
        CHECK (app.undo().canUndo(), "#185: one undoable step");
        win.reset();
    }
    store.deleteFile();
    stereo.deleteFile();
    mono.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#185: no JUCE assertion");
}
