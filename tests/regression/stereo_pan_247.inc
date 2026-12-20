// Issue #247 (Max): Stereo Pan Control (a window under Effects, a panel in
// the Window menu since issue #285) - a map of where the selected sound is
// (angle from the channels' phase and level differences, distance from the
// extra level of the nearer side; cardioid microphones since #285), its
// moments coloured blue (start) -> green (middle) -> red (end), and keyframes
// that move it (the spectral selection's frequencies only when there is one).
// The DSP: include/PanControl.h (sc::panctl), the panel include/PanControlWindow.h,
// Application::applyStereoPanControl. Included by tests/UnitTests.cpp (uses
// CHECK, makeTempFile, writeWav, mkMouse).

namespace
{
std::vector<float> sp247Noise (int64_t n, uint32_t seed, float amp = 0.3f)
{
    std::vector<float> v ((size_t) n);
    uint32_t x = seed;
    for (auto& s : v)
    {
        x = x * 1664525u + 1013904223u;
        s = amp * ((float) ((x >> 9) & 0x7fff) / 16384.0f - 1.0f);
    }
    return v;
}

// The median place of the located frames with u in [u0, u1].
sc::panctl::Point sp247Median (const std::vector<sc::panctl::Frame>& frames, double u0 = 0.0, double u1 = 1.0)
{
    std::vector<double> xs, ys;
    for (const auto& f : frames)
        if (f.valid && f.u >= u0 && f.u <= u1) { xs.push_back (f.p.x); ys.push_back (f.p.y); }
    if (xs.empty()) return { 99.0, 99.0 };
    std::sort (xs.begin(), xs.end());
    std::sort (ys.begin(), ys.end());
    return { xs[xs.size() / 2], ys[ys.size() / 2] };
}

juce::String sp247Text (sc::panctl::Point p)
{
    return juce::String (sc::panctl::angleOf (p), 1) + " deg, " + juce::String (sc::panctl::distanceOf (p), 2) + " m";
}

bool sp247Near (sc::panctl::Point a, sc::panctl::Point b, double degrees, double metres)
{
    return std::abs (sc::panctl::angleOf (a) - sc::panctl::angleOf (b)) <= degrees
           && std::abs (sc::panctl::distanceOf (a) - sc::panctl::distanceOf (b)) <= metres;
}
} // namespace

static void testStereoPanModel247()
{
    namespace pc = sc::panctl;
    progress ("regression #247: the stereo pan model, locating, moving");
    const pc::Geometry g;

    // The model: a source on the left reaches the left channel first and louder.
    {
        const pc::Point left { -0.8, 0.4 }, right { 0.8, 0.4 }, ahead { 0.0, 1.0 };
        CHECK (pc::itdOf (left, g) > 1e-4 && pc::ildOf (left, g) > 1.0 && std::abs (pc::itdOf (ahead, g)) < 1e-12
                   && std::abs (pc::ildOf (ahead, g)) < 1e-9 && std::abs (pc::itdOf (left, g) + pc::itdOf (right, g)) < 1e-12,
               "#247: the model's time and level differences");
        const auto p = pc::fromPolar (-30.0, 1.2);
        CHECK (std::abs (pc::angleOf (p) + 30.0) < 1e-9 && std::abs (pc::distanceOf (p) - 1.2) < 1e-9 && p.x < 0.0,
               "#247: angle and distance, left is negative");
        const auto c = pc::clampToMap ({ 5.0, -1.0 }, g);
        CHECK (c.y >= 0.0 && pc::distanceOf (c) <= g.maxDistance + 1e-9, "#247: kept on the map");
    }
    // The time colours: blue, green, red.
    {
        const auto b = pc::timeColour (0.0), m = pc::timeColour (0.5), r = pc::timeColour (1.0);
        CHECK (b.getBlue() > 200 && b.getRed() < 80 && m.getGreen() > 200 && m.getRed() < 80 && m.getBlue() < 80
                   && r.getRed() > 200 && r.getBlue() < 80,
               "#247: blue at the start, green in the middle, red at the end");
    }
    // Keyframes: held before the first and after the last, a straight line between.
    {
        const pc::Point a { -1.0, 0.5 }, b { 1.0, 1.5 };
        std::vector<pc::Keyframe> one { { 0.0, a } };
        CHECK (std::abs (pc::targetAt (one, 0.7).x - a.x) < 1e-12, "#247: one keyframe holds for the whole range");
        const auto keys = pc::normalised ({ { 0.5, b }, { -0.2, a } });
        CHECK (keys.size() == 2 && keys[0].u == 0.0 && keys[1].u == 0.5, "#247: keyframes sorted and kept in 0..1");
        const auto mid = pc::targetAt (keys, 0.25), after = pc::targetAt (keys, 0.9);
        CHECK (std::abs (mid.x) < 1e-12 && std::abs (mid.y - 1.0) < 1e-12 && std::abs (after.x - b.x) < 1e-12,
               "#247: halfway between two keyframes, then held at the last one");
        const auto back = pc::parse (pc::serialise (keys));
        CHECK (back.size() == 2 && std::abs (back[1].p.y - 1.5) < 1e-12 && pc::parse ("broken").empty(),
               "#247: keyframes saved and read back");
    }
    // Locating a model point gives it back.
    for (const auto& p : { pc::fromPolar (-60.0, 0.5), pc::fromPolar (20.0, 0.3), pc::fromPolar (45.0, 1.0) })
    {
        const auto q = pc::locate (pc::itdOf (p, g), pc::ildOf (p, g), 1.0, g);
        CHECK (std::hypot (q.x - p.x, q.y - p.y) < 0.12, "#247: locate " + sp247Text (p) + " -> " + sp247Text (q));
    }
    {
        // Straight ahead nothing tells the distance: the far edge.
        const auto q = pc::locate (0.0, 0.0, 1.0, g);
        CHECK (std::abs (q.x) < 1e-9 && std::abs (q.y - g.maxDistance) < 0.06, "#247: a centred sound at the far edge: " + sp247Text (q));
    }

    const double rate = 16000.0;
    const auto noise = sp247Noise ((int64_t) (rate * 1.5), 7u);
    const pc::Range whole { 0.0, 1.5 };
    pc::AnalyseParams ap;
    ap.fftSize = 1024;
    ap.maxFrames = 120;

    // A source placed by the model (a delay and a level per channel) is found.
    for (const auto& p0 : { pc::fromPolar (-40.0, 0.5), pc::fromPolar (30.0, 0.35) })
    {
        const auto lr = pc::placeSource (noise, rate, p0, g);
        std::vector<pc::Frame> frames;
        CHECK (pc::analyse (lr, rate, 0.0, whole, nullptr, ap, frames), "#247: analysed");
        const auto m = sp247Median (frames);
        CHECK (sp247Near (m, p0, 8.0, 0.2), "#247: a source at " + sp247Text (p0) + " is located at " + sp247Text (m));
    }
    // Sound in the left channel only: hard left (issue #285: the cardioids'
    // level difference says the angle; it used to land near the left microphone).
    {
        std::vector<std::vector<float>> lr { noise, std::vector<float> (noise.size(), 0.0f) };
        std::vector<pc::Frame> frames;
        pc::analyse (lr, rate, 0.0, whole, nullptr, ap, frames);
        const auto m = sp247Median (frames);
        CHECK (m.x < -1.0 && pc::angleOf (m) < -60.0, "#247: the left channel only: hard left, " + sp247Text (m));
    }

    // Moving: a centred sound (the same in both channels) to one keyframe.
    const std::vector<std::vector<float>> centred { noise, noise };
    {
        const auto target = pc::fromPolar (50.0, 0.5);
        pc::ProcessParams pp;
        pp.fftSize = 1024;
        pp.keys = { { 0.0, target } };
        std::vector<std::vector<float>> out;
        CHECK (pc::process (centred, rate, 0.0, whole, nullptr, pp, out) && out.size() == 2 && out[0].size() == noise.size(),
               "#247: processed");
        std::vector<pc::Frame> frames;
        pc::analyse (out, rate, 0.0, { 0.1, 1.4 }, nullptr, ap, frames);
        const auto m = sp247Median (frames);
        CHECK (sp247Near (m, target, 5.0, 0.12), "#247: moved to " + sp247Text (target) + ", located at " + sp247Text (m));
        double eIn = 0.0, eOut = 0.0;
        for (size_t i = 2000; i < noise.size() - 2000; ++i)
        {
            eIn += 2.0 * noise[i] * noise[i];
            eOut += (double) out[0][i] * out[0][i] + (double) out[1][i] * out[1][i];
        }
        CHECK (eOut > 0.8 * eIn && eOut < 1.2 * eIn, "#247: the energy is kept (" + juce::String (eOut / eIn, 3) + ")");
    }
    // Two keyframes: from the left at the start to the right at the end.
    {
        pc::ProcessParams pp;
        pp.fftSize = 1024;
        pp.keys = { { 0.0, pc::fromPolar (-60.0, 0.4) }, { 1.0, pc::fromPolar (60.0, 0.4) } };
        std::vector<std::vector<float>> out;
        pc::process (centred, rate, 0.0, whole, nullptr, pp, out);
        std::vector<pc::Frame> frames;
        pc::analyse (out, rate, 0.0, whole, nullptr, ap, frames);
        const auto early = sp247Median (frames, 0.05, 0.2), late = sp247Median (frames, 0.8, 0.95);
        CHECK (pc::angleOf (early) < -35.0 && pc::angleOf (late) > 35.0,
               "#247: left at the start (" + sp247Text (early) + "), right at the end (" + sp247Text (late) + ")");
    }
    // A time range and a spectral selection: only those cells move.
    {
        const int64_t n = (int64_t) noise.size();
        std::vector<float> tones ((size_t) n);
        for (int64_t i = 0; i < n; ++i)
            tones[(size_t) i] = 0.3f * (float) (std::sin (2.0 * juce::MathConstants<double>::pi * 500.0 * (double) i / rate)
                                                + std::sin (2.0 * juce::MathConstants<double>::pi * 2000.0 * (double) i / rate));
        const std::vector<std::vector<float>> in { tones, tones };
        SpectralSelection band;
        band.addRect (0.0, 1.5, 1500.0, 2500.0, false, true);
        pc::ProcessParams pp;
        pp.fftSize = 1024;
        pp.keys = { { 0.0, pc::fromPolar (-70.0, 0.3) } };
        std::vector<std::vector<float>> out;
        CHECK (pc::process (in, rate, 0.0, { 0.5, 1.5 }, &band, pp, out), "#247: processed with a mask");
        bool before = true;
        for (int64_t i = 0; i < (int64_t) (0.5 * rate) - 1024; ++i)
            before = before && out[0][(size_t) i] == in[0][(size_t) i] && out[1][(size_t) i] == in[1][(size_t) i];
        CHECK (before, "#247: nothing changes before the range");
        SpectralSelection low, high;
        low.addRect (0.0, 1.5, 300.0, 700.0, false, true);
        high.addRect (0.0, 1.5, 1500.0, 2500.0, false, true);
        std::vector<pc::Frame> fl, fh;
        pc::analyse (out, rate, 0.0, { 0.7, 1.4 }, &low, ap, fl);
        pc::analyse (out, rate, 0.0, { 0.7, 1.4 }, &high, ap, fh);
        double ildLow = 0.0, ildHigh = 0.0;
        int nl = 0, nh = 0;
        for (const auto& f : fl) if (f.valid) { ildLow += f.ildDb; ++nl; }
        for (const auto& f : fh) if (f.valid) { ildHigh += f.ildDb; ++nh; }
        ildLow /= std::max (1, nl);
        ildHigh /= std::max (1, nh);
        CHECK (nl > 0 && nh > 0 && std::abs (ildLow) < 0.5 && ildHigh > 3.0,
               "#247: the 2 kHz tone moved left (" + juce::String (ildHigh, 1) + " dB), the 500 Hz one stayed ("
                   + juce::String (ildLow, 2) + " dB)");
    }
    // Bad input.
    {
        std::vector<std::vector<float>> out;
        std::string err;
        CHECK (! pc::process ({ noise }, rate, 0.0, whole, nullptr, {}, out, &err) && ! err.empty(), "#247: a mono input is refused");
        CHECK (! pc::process (centred, rate, 0.0, whole, nullptr, {}, out, &err) && ! err.empty(), "#247: no keyframe, nothing to do");
    }
}

static void testStereoPanWindow247()
{
    namespace pc = sc::panctl;
    progress ("regression #247: the Stereo Pan Control panel");
    const int assertsBefore = scAssertCounter().count.load();
    const double rate = 16000.0;
    const pc::Geometry g;
    const auto p0 = pc::fromPolar (-35.0, 0.45);
    const auto lr = pc::placeSource (sp247Noise ((int64_t) (rate * 2.0), 11u), rate, p0, g);
    const juce::File wav = makeTempFile ("pan247.wav");
    writeWav (wav, 2, rate, (int64_t) lr[0].size(), [&] (int ch, int64_t n, double) { return lr[(size_t) ch][(size_t) n]; });
    const juce::File mono = makeTempFile ("pan247_mono.wav");
    writeWav (mono, 1, rate, 8000, [] (int, int64_t n, double) { return 0.1f * (float) std::sin ((double) n * 0.1); });
    const juce::File store = makeTempFile ("pan247.recent");
    store.deleteFile();
    {
        Application app (store);
        CHECK (app.openFile (mono), "#247: mono open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "pan247"));
        win->setSize (1200, 800);
        // Issue #285: a panel in the Window menu, no longer under Effects.
        auto menuTexts = [&] (const juce::String& name)
        {
            juce::StringArray items;
            const auto m = win->getMenuForIndex (win->getMenuBarNames().indexOf (name), name);
            for (juce::PopupMenu::MenuItemIterator it (m, true); it.next();)
                items.add (it.getItem().text.upToFirstOccurrenceOf ("\t", false, false));
            return items;
        };
        CHECK (! menuTexts ("Effects").contains ("Stereo Pan Control...") && menuTexts ("Window").contains ("Stereo Pan Control"),
               "#285: Window > Stereo Pan Control, not under Effects");
        CHECK (! win->isPanelOpen ("stereopan"), "#285: closed by default");
        win->showStereoPanControlPanel();
        auto* w = win->stereoPanControlPanel();
        CHECK (w != nullptr && win->isPanelOpen ("stereopan") && w->map().warning().startsWith ("Needs a stereo file"),
               "#285: the panel opens; a mono file: it says it needs a stereo file");
        if (w == nullptr) { win.reset(); wav.deleteFile(); mono.deleteFile(); store.deleteFile(); return; }

        CHECK (app.openFile (wav), "#247: stereo open");
        auto& v = *w;
        v.setSize (640, 600);
        v.analyseNow();
        CHECK (v.range().start == 0.0 && std::abs (v.range().end - app.audioEngine().duration()) < 1e-9,
               "#247: the whole file without a selection: " + juce::String (v.range().start, 3) + " - " + juce::String (v.range().end, 3));
        const auto m0 = sp247Median (v.frames());
        CHECK (sp247Near (m0, p0, 8.0, 0.2), "#247: the map shows the sound at " + sp247Text (m0) + " (placed at " + sp247Text (p0) + ")");
        CHECK (! v.applyButton().isEnabled(), "#247: Apply waits for a keyframe");

        // A selection: the range follows (the window looks again by itself too).
        app.setSelection ({ 0.5, 1.5 });
        v.analyseNow();
        CHECK (std::abs (v.range().start - 0.5) < 1e-3 && std::abs (v.range().end - 1.5) < 1e-3,
               "#247: the selection's range: " + juce::String (v.range().start, 3) + " - " + juce::String (v.range().end, 3));
        const auto& fr = v.frames();
        CHECK (! fr.empty() && std::abs (fr.front().t - app.selection.getStart()) < 1e-9
                   && std::abs (fr.back().t - app.selection.getEnd()) < 1e-9 && std::abs (app.selection.getStart() - 0.5) < 1e-3,
               "#247: the moments span the selection: " + (fr.empty() ? juce::String ("none")
                                                                     : juce::String (fr.front().t, 4) + " - " + juce::String (fr.back().t, 4)));

        // The colour bar picks a moment; the map's click puts a keyframe there.
        auto& bar = v.timeBar();
        auto& map = v.map();
        const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
        {
            const int x = (int) std::lround (bar.xOf (0.0)), y = (int) bar.barBounds().getCentreY();
            bar.mouseDown (mkMouse (bar, x, y, lmb));
            bar.mouseUp (mkMouse (bar, x, y, lmb));
        }
        CHECK (std::abs (v.moment()) < 1e-6, "#247: the start (blue) picked");
        const auto pStart = pc::fromPolar (60.0, 0.5);
        {
            const auto s = map.toScreen (pStart);
            map.mouseDown (mkMouse (map, (int) std::lround (s.x), (int) std::lround (s.y), lmb));
            map.mouseUp (mkMouse (map, (int) std::lround (s.x), (int) std::lround (s.y), lmb));
        }
        CHECK (v.keyframes().size() == 1 && std::abs (v.keyframes()[0].u) < 1e-9 && sp247Near (v.keyframes()[0].p, pStart, 3.0, 0.05),
               "#247: a keyframe at the start, where the map was clicked");
        CHECK (v.applyButton().isEnabled(), "#247: Apply is on");
        // The middle (green), then the end (red) through the view.
        v.setMoment (0.5);
        v.placeAt (pc::fromPolar (0.0, 0.6));
        v.setMoment (1.0);
        v.placeAt (pc::fromPolar (-60.0, 0.5));
        CHECK (v.keyframes().size() == 3 && v.selectedKeyframe() == 2 && std::abs (v.keyframes()[1].u - 0.5) < 1e-9,
               "#247: three keyframes, the last one chosen");
        // A click on the map at the chosen moment moves its keyframe.
        v.placeAt (pc::fromPolar (-50.0, 0.5));
        CHECK (v.keyframes().size() == 3 && pc::angleOf (v.keyframes()[2].p) > -51.0 && pc::angleOf (v.keyframes()[2].p) < -49.0,
               "#247: the same moment's keyframe moved");
        // Dragging a mark on the colour bar changes its time; removing one.
        v.retimeKeyframe (2, 0.9);
        CHECK (std::abs (v.keyframes()[2].u - 0.9) < 1e-9, "#247: a keyframe's time changed");
        v.retimeKeyframe (2, 1.0);
        v.setMoment (0.25);
        v.placeAt (pc::fromPolar (10.0, 1.0));
        CHECK (v.keyframes().size() == 4, "#247: a fourth keyframe");
        v.removeKeyframe (1);
        CHECK (v.keyframes().size() == 3 && std::abs (v.keyframes()[1].u - 0.5) < 1e-9, "#247: removed");
        CHECK (app.recentStore->getValue ("pan_control_keys").contains ("\"u\""), "#247: the keyframes are remembered");

        if (const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_PAN247_SNAPSHOT", {}); dir.isNotEmpty())
        {
            v.resized();
            const auto img = v.createComponentSnapshot (v.getLocalBounds());
            juce::File (dir).createDirectory();
            juce::File f (juce::File (dir).getChildFile ("pan247_window.png"));
            f.deleteFile();
            juce::FileOutputStream os (f);
            juce::PNGImageFormat().writeImageToStream (img, os);
        }

        // Apply: one undo step; the sound now follows the keyframes.
        const auto stepsBefore = app.undo().undoSize();
        v.apply();
        CHECK (app.undo().undoSize() == stepsBefore + 1 && app.undo().undoAt (app.undo().undoSize() - 1).description == "Stereo Pan Control",
               "#247: Apply is one undo step \"Stereo Pan Control\"");
        v.analyseNow();
        // Measured clear of the range's ends, where the output blends with the
        // sound as it was over half a window (64 ms here): since issue #285 the
        // level differences are large, so that blend shows. Each part is
        // compared with where the keyframes put it at its middle.
        const auto& keysNow = v.keyframes();
        const auto start = sp247Median (v.frames(), 0.13, 0.2), middle = sp247Median (v.frames(), 0.46, 0.54),
                   end = sp247Median (v.frames(), 0.8, 0.87);
        const auto wantStart = pc::targetAt (keysNow, 0.165), wantEnd = pc::targetAt (keysNow, 0.835);
        CHECK (std::abs (pc::angleOf (start) - pc::angleOf (wantStart)) < 10.0 && pc::angleOf (start) > 20.0
                   && std::abs (pc::angleOf (middle)) < 12.0
                   && std::abs (pc::angleOf (end) - pc::angleOf (wantEnd)) < 10.0 && pc::angleOf (end) < -15.0,
               "#247: after Apply: start " + sp247Text (start) + " (" + sp247Text (wantStart) + "), middle " + sp247Text (middle)
                   + ", end " + sp247Text (end) + " (" + sp247Text (wantEnd) + ")");
        // Outside the selection the sound has not moved.
        app.setSelection ({ 1.7, 1.95 });
        v.analyseNow();
        const auto outside = sp247Median (v.frames());
        CHECK (sp247Near (outside, p0, 8.0, 0.2), "#247: after the range it is still at " + sp247Text (outside));
        app.undoStep();
        app.setSelection ({ 0.5, 1.5 });
        v.analyseNow();
        const auto undone = sp247Median (v.frames());
        CHECK (sp247Near (undone, p0, 8.0, 0.2), "#247: undo puts it back at " + sp247Text (undone));

        v.clearKeyframes();
        CHECK (v.keyframes().empty() && ! v.applyButton().isEnabled(), "#247: Clear Keyframes");
        win->setPanelVisible ("stereopan", false);
        CHECK (! win->isPanelOpen ("stereopan"), "#285: the panel closes like the others");
        win.reset();
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#247: no JUCE assertion");
    wav.deleteFile();
    mono.deleteFile();
    store.deleteFile();
}
