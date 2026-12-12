// Issue #219: Select Harmonics / Store Harmonics as Group. sc::harmonics::find
// (include/HarmonicSelect.h) follows the partial a spectral selection holds,
// works out which harmonic of its sound it is (not necessarily the
// fundamental), finds the sound's other harmonics in the spectrum and leaves
// out lines of another sound that cross a harmonic's place. The spectrogram's
// right-click menu and the Selection panel's offer it (Application::
// selectHarmonics / storeHarmonicsAsGroup). Included by tests/UnitTests.cpp;
// uses its helpers (CHECK, writeWav, makeTempFile, scAssertCounter...).

namespace harm219
{
    constexpr double kRate = 48000.0;

    using FreqFn = std::function<double (double)>;
    struct Part { FreqFn freq; double amp; };

    // seconds of audio: each partial a sine whose phase follows its frequency,
    // plus a little white noise (none when noise = 0).
    static std::vector<float> render (double seconds, const std::vector<Part>& parts, double noise = 0.002)
    {
        const auto n = (size_t) (seconds * kRate);
        std::vector<float> out (n, 0.0f);
        for (const auto& p : parts)
        {
            double phase = 0.0;
            for (size_t i = 0; i < n; ++i)
            {
                out[i] += (float) (p.amp * std::sin (phase));
                phase += 2.0 * juce::MathConstants<double>::pi * p.freq ((double) i / kRate) / kRate;
            }
        }
        juce::Random rng (219);
        if (noise > 0.0)
            for (auto& v : out)
                v += (float) (noise * (2.0 * rng.nextDouble() - 1.0));
        return out;
    }

    static sc::harmonics::ReadFn reader (const std::vector<float>& s)
    {
        return [&s] (int64_t start, int count, float* dest)
        {
            if (start < 0 || count < 0 || start + count > (int64_t) s.size()) return false;
            std::copy (s.begin() + start, s.begin() + start + count, dest);
            return true;
        };
    }

    static const sc::harmonics::Harmonic* orderOf (const sc::harmonics::Result& r, int k)
    {
        for (const auto& h : r.harmonics)
            if (h.order == k) return &h;
        return nullptr;
    }

    static juce::String orders (const sc::harmonics::Result& r)
    {
        juce::StringArray o;
        for (const auto& h : r.harmonics)
            o.add (juce::String (h.order) + (h.selected ? "*" : ""));
        return o.joinIntoString (" ") + " (n " + juce::String (r.selectedOrder) + ", f0 "
               + juce::String (r.fundamentalHz, 2) + ", " + r.error + ")";
    }

    // SC_HARM219_VERBOSE=1 prints each result (orders, coverage, height).
    static void show (const juce::String& what, const sc::harmonics::Result& r)
    {
        if (juce::SystemStats::getEnvironmentVariable ("SC_HARM219_VERBOSE", {}).isEmpty()) return;
        std::cerr << "[#219] " << what << ": " << sc::harmonics::summaryOf (r) << " fft " << r.fftSize
                  << ", " << r.frames << " frames\n";
        for (const auto& h : r.harmonics)
            std::cerr << "    H" << h.order << (h.selected ? "*" : "") << " " << juce::String (h.meanHz, 2)
                      << " Hz, " << juce::String (h.coverage, 2) << ", " << juce::String (h.contrastDb, 1)
                      << " dB, " << h.shapes.count() << " shapes\n";
    }

    static std::vector<Part> series (double f0, std::initializer_list<int> ks, double amp = 0.3)
    {
        std::vector<Part> p;
        for (int k : ks)
            p.push_back ({ [f0, k] (double) { return f0 * k; }, amp / k });
        return p;
    }
}

// A steady tone, its third harmonic selected with the Rectangle tool.
static void testHarmonicsSteady219()
{
    using namespace harm219;
    for (const double noise : { 0.002, 0.0 })   // noiseless too: the window's side lobes are no peaks
    {
        const juce::String tag = noise > 0.0 ? "#219 steady: " : "#219 steady, no noise: ";
        const auto s = render (1.5, series (220.0, { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 }), noise);
        SpectralSelection sel;
        sel.addRect (0.3, 1.2, 640.0, 680.0, false);
        const auto r = sc::harmonics::find (sel, kRate, (int64_t) s.size(), reader (s));
        show (tag.dropLastCharacters (2), r);
        CHECK (r.ok() && r.selectedOrder == 3 && std::abs (r.fundamentalHz - 220.0) < 1.0,
               tag + "the selection is harmonic 3 of 220 Hz: " + orders (r));
        bool all = true;
        juce::String bad;
        for (int k : { 1, 2, 4, 5, 6, 7, 8, 9, 10 })
        {
            const auto* h = orderOf (r, k);
            const double f = 220.0 * k;
            const bool good = h != nullptr && ! h->selected && h->coverage > 0.8
                              && h->shapes.contains (0.75, f) && h->shapes.contains (0.35, f)
                              && h->shapes.contains (1.15, f)
                              && ! h->shapes.contains (0.75, f + 110.0) && ! h->shapes.contains (0.75, f - 110.0)
                              && ! h->shapes.contains (0.2, f) && ! h->shapes.contains (1.3, f)
                              && std::abs (h->meanHz - f) < 2.0;
            if (! good) { all = false; bad << " " << k; }
        }
        CHECK (all, tag + "harmonics 1, 2, 4-10 found, along their lines, inside the selection's time:" + bad
                    + " / " + orders (r));
        CHECK (orderOf (r, 11) == nullptr && orderOf (r, 12) == nullptr && orderOf (r, 20) == nullptr,
               tag + "nothing above the last harmonic: " + orders (r));
        const auto* own = r.selectedHarmonic();
        CHECK (own != nullptr && own->order == 3 && own->shapes.empty() && std::abs (own->meanHz - 660.0) < 1.0,
               tag + "the selected partial is harmonic 3, its shapes are the caller's");
        CHECK (r.foundCount() == 9, tag + "nine others: " + orders (r));

        // Up to the top of the view only (Application passes it): the order
        // still comes from the whole spectrum.
        sc::harmonics::Options toView;
        toView.maxFreqHz = 1000.0;
        const auto rv = sc::harmonics::find (sel, kRate, (int64_t) s.size(), reader (s), toView);
        juce::String below;
        for (const auto& h : rv.harmonics)
            if (! h.selected) below << h.order << " ";
        CHECK (rv.ok() && rv.selectedOrder == 3 && below == "1 2 4 ",
               tag + "up to 1000 Hz: harmonics 1, 2, 4: " + orders (rv));

        // The bands: the selection's +-20 Hz times k / 3, never narrower than
        // the selection (+-20 Hz) or one bin.
        const auto* h6 = orderOf (r, 6);
        const auto* h1 = orderOf (r, 1);
        CHECK (h6 != nullptr && h6->shapes.contains (0.75, 1320.0 + 32.0) && ! h6->shapes.contains (0.75, 1320.0 + 55.0),
               tag + "harmonic 6's band is twice the selection's");
        CHECK (h1 != nullptr && h1->shapes.contains (0.75, 220.0 + 15.0) && ! h1->shapes.contains (0.75, 220.0 + 32.0),
               tag + "harmonic 1's band is no narrower than the selection's");
        const auto summary = sc::harmonics::summaryOf (r);
        CHECK (summary.startsWith ("The selection is harmonic 3 of 2")
                   && summary.endsWith (" Hz; 9 other harmonics found: 1, 2, 4-10."),
               tag + "summary: " + summary);
    }

    {
        // Names and comments for the Selection panel.
        sc::harmonics::Result r;
        r.selectedOrder = 3;
        r.fundamentalHz = 220.04;
        sc::harmonics::Harmonic h;
        h.order = 5; h.meanHz = 1100.2; h.coverage = 0.954; h.contrastDb = 31.6;
        sc::harmonics::Harmonic own;
        own.order = 3; own.selected = true; own.meanHz = 660.1;
        sc::harmonics::Harmonic low;
        low.order = 1; low.meanHz = 55.04;
        CHECK (sc::harmonics::nameOf (h) == "H5 1100 Hz" && sc::harmonics::nameOf (low) == "H1 55.0 Hz",
               "#219: names: " + sc::harmonics::nameOf (h) + " / " + sc::harmonics::nameOf (low));
        CHECK (sc::harmonics::commentOf (h, r) == "Harmonic 5 of 220.0 Hz, found in 95% of the time, 32 dB above the floor."
                   && sc::harmonics::commentOf (own, r) == "The selected partial: harmonic 3 of 220.0 Hz.",
               "#219: comments: " + sc::harmonics::commentOf (h, r) + " / " + sc::harmonics::commentOf (own, r));
    }

    {
        // Nothing to follow: an empty selection, or one over silence.
        const std::vector<float> quiet ((size_t) kRate, 0.0f);
        SpectralSelection none;
        const auto r0 = sc::harmonics::find (none, kRate, (int64_t) quiet.size(), harm219::reader (quiet));
        SpectralSelection sel;
        sel.addRect (0.2, 0.8, 400.0, 500.0, false);
        const auto r1 = sc::harmonics::find (sel, kRate, (int64_t) quiet.size(), harm219::reader (quiet));
        CHECK (! r0.ok() && ! r1.ok() && r1.error == "No partial stands out of the noise inside the selection."
                   && r1.harmonics.empty(),
               "#219: nothing found in silence: " + r0.error + " / " + r1.error);
        // A lone sine: no other harmonic.
        const auto sine = harm219::render (1.0, harm219::series (450.0, { 1 }));
        const auto r2 = sc::harmonics::find (sel, kRate, (int64_t) sine.size(), harm219::reader (sine));
        CHECK (! r2.ok() && r2.selectedOrder == 1 && r2.foundCount() == 0
                   && r2.error == "No other harmonic of the selected partial (450 Hz) was found.",
               "#219: a lone sine has no other harmonic: " + harm219::orders (r2));
    }
}

// A gliding tone, its second harmonic selected with a Line along it.
static void testHarmonicsGlide219()
{
    using namespace harm219;
    const auto f0 = [] (double t) { return 180.0 + 60.0 * t; };
    std::vector<Part> parts;
    for (int k = 1; k <= 8; ++k)
        parts.push_back ({ [f0, k] (double t) { return f0 (t) * k; }, 0.3 / k });
    const auto s = render (1.5, parts);
    std::vector<SpectralShape::LineBar> bars;
    for (const double t : { 0.2, 0.6, 1.0, 1.3 })
        bars.push_back ({ t, 2.0 * f0 (t), 2.0 * f0 (t) - 12.0, 2.0 * f0 (t) + 12.0, 0.0 });
    SpectralSelection sel;
    sel.addLine (bars, false);
    const auto r = sc::harmonics::find (sel, kRate, (int64_t) s.size(), reader (s));
    show ("glide", r);
    CHECK (r.ok() && r.selectedOrder == 2 && std::abs (r.fundamentalHz - f0 (0.75)) < 3.0,
           "#219 glide: the Line is harmonic 2: " + orders (r));
    bool all = true;
    juce::String bad;
    for (int k : { 1, 3, 4, 5, 6, 7, 8 })
    {
        const auto* h = orderOf (r, k);
        bool good = h != nullptr && h->coverage > 0.7;
        for (const double t : { 0.3, 0.75, 1.2 })
            good = good && h->shapes.contains (t, k * f0 (t))
                   && ! h->shapes.contains (t, k * f0 (t) + 0.5 * f0 (t))
                   && ! h->shapes.contains (t, (k - 0.5) * f0 (t));
        if (! good) { all = false; bad << " " << k; }
    }
    CHECK (all, "#219 glide: each harmonic follows the glide:" + bad + " / " + orders (r));
    CHECK (orderOf (r, 9) == nullptr && orderOf (r, 10) == nullptr, "#219 glide: none above 8: " + orders (r));
}

// Odd harmonics only (a square-like wave): the third selected.
static void testHarmonicsOdd219()
{
    using namespace harm219;
    const auto s = render (1.2, series (150.0, { 1, 3, 5, 7, 9, 11 }));
    SpectralSelection sel;
    sel.addRect (0.2, 1.0, 430.0, 470.0, false);
    const auto r = sc::harmonics::find (sel, kRate, (int64_t) s.size(), reader (s));
    show ("odd", r);
    juce::String got;
    for (const auto& h : r.harmonics)
        if (! h.selected) got << h.order << " ";
    CHECK (r.ok() && r.selectedOrder == 3 && std::abs (r.fundamentalHz - 150.0) < 1.0 && got == "1 5 7 9 11 ",
           "#219 odd: 450 Hz is harmonic 3 of 150 Hz, the odd ones found, no even one: " + orders (r));

    // Louder noise (the 8th harmonic about 20 dB over it in a frame), the
    // 5th of 97 Hz selected: harmonics 1-8 found, nothing above.
    const auto noisy = render (2.0, series (97.0, { 1, 2, 3, 4, 5, 6, 7, 8 }, 0.2), 0.1);
    SpectralSelection fifth;
    fifth.addRect (0.2, 1.8, 470.0, 500.0, false);
    const auto rn = sc::harmonics::find (fifth, kRate, (int64_t) noisy.size(), reader (noisy));
    show ("noisy", rn);
    juce::String gotN;
    for (const auto& h : rn.harmonics)
        if (! h.selected) gotN << h.order << " ";
    CHECK (rn.ok() && rn.selectedOrder == 5 && std::abs (rn.fundamentalHz - 97.0) < 1.0 && gotN == "1 2 3 4 6 7 8 ",
           "#219 noisy: 485 Hz is harmonic 5 of 97 Hz, the others found: " + orders (rn));
}

// Another sound's line crossing a harmonic's place: left out.
static void testHarmonicsOtherPattern219()
{
    using namespace harm219;
    // A steady sound at 200 Hz without its 4th harmonic, and a louder sine
    // gliding from 650 to 950 Hz: it crosses 800 Hz (the 4th's place) at 1 s.
    auto parts = series (200.0, { 1, 2, 3, 5, 6 }, 0.25);
    parts.push_back ({ [] (double t) { return 650.0 + 150.0 * t; }, 0.1 });
    const auto s = render (2.0, parts);
    SpectralSelection sel;
    sel.addRect (0.1, 1.9, 380.0, 420.0, false);

    sc::harmonics::Options keepAll;
    keepAll.minCoverage = 0.05;
    keepAll.excludeOtherPatterns = false;
    const auto loose = sc::harmonics::find (sel, kRate, (int64_t) s.size(), reader (s), keepAll);
    show ("crossing line, no check", loose);
    const auto* crossing = orderOf (loose, 4);
    CHECK (loose.ok() && loose.selectedOrder == 2 && crossing != nullptr && crossing->shapes.contains (1.0, 800.0),
           "#219 other pattern: without the check, the crossing line is taken for harmonic 4: " + orders (loose));

    sc::harmonics::Options strict;
    strict.minCoverage = 0.05;
    const auto r = sc::harmonics::find (sel, kRate, (int64_t) s.size(), reader (s), strict);
    show ("crossing line", r);
    const auto* h4 = orderOf (r, 4);
    CHECK (r.ok() && r.selectedOrder == 2 && (h4 == nullptr || ! h4->shapes.contains (1.0, 800.0)),
           "#219 other pattern: the line following its own pattern is left out: " + orders (r));
    bool own = true;
    for (int k : { 1, 3, 5, 6 })
        own = own && orderOf (r, k) != nullptr && orderOf (r, k)->shapes.contains (1.0, 200.0 * k);
    CHECK (own, "#219 other pattern: the sound's own harmonics stay: " + orders (r));
}

// The menus: the spectrogram's and the Selection panel's.
static void testHarmonicsMenus219()
{
    using namespace harm219;
    const juce::File wav = makeTempFile ("harmonics_219.wav");
    const auto s = render (1.5, series (220.0, { 1, 2, 3, 4, 5, 6 }));
    writeWav (wav, 1, kRate, (int64_t) s.size(), [&s] (int, int64_t f, double) { return s[(size_t) f]; });
    const juce::File store = makeTempFile ("harmonics219.recent");
    store.deleteFile ();
    const int assertsBefore = scAssertCounter ().count;
    {
        Application app (store);
        CHECK (app.openFile (wav), "#219: open wav");
        auto* d = app.doc ();
        CHECK (d != nullptr, "#219: a document");
        if (d == nullptr) return;

        auto menuIds = [] (const juce::PopupMenu& m)
        {
            std::map<int, bool> ids;   // id -> enabled
            for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
                ids[it.getItem().itemID] = it.getItem().isEnabled;
            return ids;
        };
        const std::array<int, 3> mr { 1024, 4096, 16384 };
        CHECK (menuIds (SpectralView::contextMenuFor (app, 0.5, 440.0, false, 4096, mr, -1, -1)).count (CtxSelectHarmonics) == 0,
               "#219: no Select Harmonics without a spectral selection");

        // The spectrogram: harmonic 2 selected, Select Harmonics.
        d->spectralSel.addRect (0.3, 1.2, 420.0, 460.0, false);
        const auto ids = menuIds (SpectralView::contextMenuFor (app, 0.5, 440.0, false, 4096, mr, -1, -1));
        CHECK (ids.count (CtxSelectHarmonics) && ids.at (CtxSelectHarmonics) && ids.count (CtxStoreHarmonicsGroup)
                   && ids.at (CtxStoreHarmonicsGroup),
               "#219: the spectrogram's menu offers Select Harmonics and Store Harmonics as Group");
        const SpectralSelection before = d->spectralSel;
        std::string err;
        juce::String summary;
        CHECK (app.selectHarmonics (before, &err, &summary) && err.empty (), "#219: Select Harmonics: " + juce::String (err));
        bool sel = d->spectralSel.count () > before.count () && d->spectralSel.contains (0.75, 440.0);
        for (int k : { 1, 3, 4, 5, 6 })
            sel = sel && d->spectralSel.contains (0.75, 220.0 * k) && ! d->spectralSel.contains (0.75, 220.0 * k + 110.0);
        CHECK (sel, "#219: the live selection is the partial plus harmonics 1, 3-6: " + summary);
        CHECK (summary.startsWith ("The selection is harmonic 2 of 2")
                   && summary.endsWith (" Hz; 5 other harmonics found: 1, 3-6."),
               "#219: summary: " + summary);

        // Store Harmonics as Group from the live selection: a group named
        // after the fundamental, one stored selection per harmonic.
        const int gid = app.storeHarmonicsAsGroup (before, {}, &err);
        CHECK (gid > 0 && d->savedSelections.size () == 6 && d->selectionGroups.nameOf (gid).startsWith ("Harmonics of 2")
                   && d->selectionGroups.nameOf (gid).endsWith (" Hz"),
               "#219: Store Harmonics as Group: " + juce::String ((int) d->savedSelections.size ()) + " / "
               + d->selectionGroups.nameOf (gid));
        juce::StringArray names;
        bool grouped = true;
        for (const auto& st : d->savedSelections)
        {
            names.add (st.name);
            grouped = grouped && st.group == gid;
        }
        CHECK (grouped && names.joinIntoString (",") == "H1 220 Hz,H2 440 Hz,H3 660 Hz,H4 880 Hz,H5 1100 Hz,H6 1320 Hz",
               "#219: one stored selection per harmonic, in order: " + names.joinIntoString (","));
        CHECK (d->savedSelections[1].comment.startsWith ("The selected partial: harmonic 2 of 2")
                   && d->savedSelections[1].data.count () == before.count ()
                   && d->savedSelections[1].data.contains (0.75, 440.0)
                   && d->savedSelections[4].data.contains (0.75, 1100.0)
                   && ! d->savedSelections[4].data.contains (0.75, 880.0)
                   && d->savedSelections[4].comment.startsWith ("Harmonic 5 of 2")
                   && d->savedSelections[4].comment.contains (" Hz, found in "),
               "#219: the selected partial stored as itself, each harmonic alone: " + d->savedSelections[4].comment);

        // The Selection panel: a stored selection of harmonic 3, right-click.
        d->savedSelections.clear ();
        d->selectionGroups = {};
        SavedSpectralSelection third;
        third.name = "Third";
        third.data.addRect (0.3, 1.2, 640.0, 680.0, false);
        d->addSavedSelection (third);
        d->spectralSel.clear ();
        SelectionPanel panel (app);
        panel.setSize (360, 380);
        panel.refresh ();
        juce::SparseSet<int> rows;
        rows.addRange ({ 0, 1 });
        panel.listTable ().setSelectedRows (rows, juce::dontSendNotification);
        const auto pm = menuIds (panel.buildContextMenu ());
        CHECK (pm.count (22) && pm.at (22) && pm.count (23) && pm.at (23),
               "#219: the Selection panel's menu offers Select Harmonics and Store Harmonics as Group");
        panel.runContextMenuItem (22);
        bool live = d->spectralSel.contains (0.75, 660.0);
        for (int k : { 1, 2, 4, 5, 6 })
            live = live && d->spectralSel.contains (0.75, 220.0 * k);
        CHECK (live, "#219: Select Harmonics on a stored selection: it and its harmonics are the live selection");
        panel.runContextMenuItem (23);
        const int g2 = d->savedSelections.size () == 7 ? d->savedSelections.back ().group : 0;
        CHECK (g2 > 0 && d->savedSelections.front ().group == 0 && d->selectionGroups.nameOf (g2) == "Harmonics of Third"
                   && d->savedSelections[3].name == "H3 660 Hz" && d->savedSelections[3].group == g2
                   && panel.numListRows () == 8,
               "#219: Store Harmonics as Group on a stored selection: a new group named after it, the original "
               "left as it was: " + juce::String ((int) d->savedSelections.size ()) + " / "
               + d->selectionGroups.nameOf (g2) + " / rows " + juce::String (panel.numListRows ()));

        // None found: a message, nothing stored.
        sc::alert::clearSuppressedMessages ();
        d->savedSelections.clear ();
        d->selectionGroups = {};
        SavedSpectralSelection quiet;
        quiet.name = "Quiet";
        quiet.data.addRect (0.3, 1.2, 3000.0, 3200.0, false);
        d->addSavedSelection (quiet);
        panel.refresh ();
        panel.listTable ().setSelectedRows (rows, juce::dontSendNotification);
        CHECK (! panel.harmonicsOfSelected (true) && d->savedSelections.size () == 1
                   && sc::alert::suppressedMessages ().joinIntoString ("|").contains ("No partial stands out"),
               "#219: nothing found: a message, nothing stored: "
               + sc::alert::suppressedMessages ().joinIntoString ("|"));
    }
    CHECK (scAssertCounter ().count == assertsBefore,
           "#219: no JUCE assertion: " + juce::String (scAssertCounter ().count - assertsBefore));
    store.deleteFile ();
    wav.deleteFile ();
}
