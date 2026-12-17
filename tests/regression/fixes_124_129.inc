// Issues #124 (a marker's range is selected by a double-click in the titles'
// band only), #127 (Resample is undoable), #128 (Stereo Pan only for files of
// 2 channels) and #129 (Ctrl+N, Y / N in the "Save changes?" question).
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, writeWav,
// makeTempFile, mkMouse, ScModalDriver...).

static juce::File f124Wav (const juce::String& name, int chans, double rate, int64_t frames)
{
    const juce::File wav = makeTempFile (name);
    writeWav (wav, chans, rate, frames, [] (int ch, int64_t f, double r)
             { return (0.3f + 0.1f * (float) ch) * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 300.0 * (double) f / r); });
    return wav;
}

// #124: in the band at the top of the plot, a double-click selects the
// marker's range (a region's range, a point marker's line or a title);
// lower down it selects the whole file, inside a marker's range too.
static void testMarkerTitleBandDoubleClick()
{
    progress ("regression #124: marker double-click in the titles' band only");
    const juce::File wav = f124Wav ("f124_markers.wav", 1, 8000.0, 32000);   // 4 s
    Application app;
    CHECK (app.openFile (wav), "#124: wav opened");
    app.markers ().addRegionMarker (1.0, 2.0, "Region");
    app.markers ().addPointMarker (3.0, "Point");
    std::unique_ptr<MainWindow> win (new MainWindow (app, "f124 markers"));
    win->setSize (1200, 800);
    auto* wave = win->waveformViewComp ();
    auto* spec = win->spectralViewComp ();
    CHECK (wave != nullptr && spec != nullptr, "#124: both views");
    if (wave == nullptr || spec == nullptr) { win.reset (); wav.deleteFile (); return; }
    win->syncSharedState ();
    wave->setViewRange (0.0, 4.0);
    const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
    const double dur = app.audioEngine ().duration ();
    auto selIs = [&app] (double a, double b)
    { return std::abs (app.selection.getStart () - a) < 1e-6 && std::abs (app.selection.getEnd () - b) < 1e-6; };
    auto dbl = [&] (juce::Component& v, double x, int y)
    { v.mouseDoubleClick (mkMouse (v, (int) std::lround (x), y, lmb, 2)); };

    const auto pr = wave->plotRect ();
    const int band = pr.getY () + 12, below = pr.getCentreY ();
    CHECK (kMarkerTitleBandH == 22, "#124: the band is a title line high (8 px down, 14 px tall)");

    // In the band, over the region's range: its range.
    app.setSelection ({ 0.0, 0.0 });
    dbl (*wave, wave->timeToX (1.5), band);
    CHECK (selIs (1.0, 2.0), "#124: band over the region selects 1-2 s, got "
           + juce::String (app.selection.getStart ()) + "-" + juce::String (app.selection.getEnd ()));

    // Lower down, still inside the region: the whole file.
    wave->setViewRange (0.0, 4.0);
    dbl (*wave, wave->timeToX (1.5), below);
    CHECK (selIs (0.0, dur), "#124: below the band, inside the region, selects the whole file");

    // On the last row of the band (21 px down) it still counts; just below it not.
    wave->setViewRange (0.0, 4.0);
    app.setSelection ({ 0.0, 0.0 });
    dbl (*wave, wave->timeToX (1.5), pr.getY () + kMarkerTitleBandH - 1);
    CHECK (selIs (1.0, 2.0), "#124: the band's last row selects the region");
    wave->setViewRange (0.0, 4.0);
    dbl (*wave, wave->timeToX (1.5), pr.getY () + kMarkerTitleBandH + 2);
    CHECK (selIs (0.0, dur), "#124: just below the band: the whole file");

    // A point marker: on its title (right of its line) in the band.
    wave->setViewRange (0.0, 4.0);
    app.setSelection ({ 0.0, 0.0 });
    dbl (*wave, wave->timeToX (3.0) + 10.0, band);
    CHECK (selIs (3.0, 3.0), "#124: the point marker's title selects its position");
    // The band between markers, over no title: the whole file.
    wave->setViewRange (0.0, 4.0);
    app.setSelection ({ 0.0, 0.0 });
    dbl (*wave, wave->timeToX (0.5), band);
    CHECK (selIs (0.0, dur), "#124: the band with no marker under it selects the whole file");

    // The picking rule on its own: a title stops before the next marker.
    {
        std::vector<Marker> ms (2);
        ms[0].start = 0.0; ms[0].end = -1.0; ms[0].name = "A very long title that runs on";
        ms[1].start = 1.0; ms[1].end = -1.0; ms[1].name = "B";
        auto toX = [] (double t) { return 100.0 * t; };   // 100 px per second
        auto pickAt = [&] (double x) -> int
        {
            const auto items = sc::ind::collect (&ms, nullptr);
            const auto* it = sc::ind::pickInTitleBand (items, x, toX);
            return it == nullptr ? -1 : it->index;
        };
        CHECK (pickAt (50.0) == 0, "#124: a long title is picked before the next marker");
        CHECK (pickAt (99.0) == 1, "#124: within 3 px of a line, that marker");
        CHECK (pickAt (250.0) == -1, "#124: past every title, none");
        ms[1].name.clear ();
        CHECK (pickAt (110.0) == -1, "#124: a marker with no title has only its line");
    }

    // The spectrogram under the waveform shows no titles: no band, the whole file.
    CHECK (! spec->showsMarkerTitles (), "#124: under the waveform the spectrogram has no titles");
    const auto sr = spec->plotRect ();
    wave->setViewRange (0.0, 4.0);
    app.setSelection ({ 0.0, 0.0 });
    dbl (*spec, spec->timeToX (1.5), sr.getY () + 12);
    CHECK (selIs (0.0, dur), "#124: the spectrogram's top selects the whole file while the waveform shows the titles");

    // The waveform shut: the spectrogram shows the titles and has the band.
    win->applySplitterRatio (0.02);
    win->resized ();
    CHECK (! win->waveformVisible () && spec->showsMarkerTitles (), "#124: alone, the spectrogram shows the titles");
    const auto sr2 = spec->plotRect ();
    spec->setViewRange (0.0, 4.0);
    app.setSelection ({ 0.0, 0.0 });
    dbl (*spec, spec->timeToX (1.5), sr2.getY () + 12);
    CHECK (selIs (1.0, 2.0), "#124: then its band selects the region");
    spec->setViewRange (0.0, 4.0);
    dbl (*spec, spec->timeToX (1.5), sr2.getCentreY ());
    CHECK (selIs (0.0, dur), "#124: and lower down the whole file");

    win.reset ();
    wav.deleteFile ();
}

static sc::ActionStep f127ResampleStep (double rate, const std::vector<std::vector<double>>& weights)
{
    sc::ActionStep st;
    st.type = sc::actionTypes::kResample;
    auto* o = new juce::DynamicObject ();
    o->setProperty ("rate", rate);
    if (! weights.empty ())
    {
        juce::Array<juce::var> rows;
        for (const auto& r : weights)
        {
            juce::Array<juce::var> row;
            for (double v : r) row.add (v);
            rows.add (row);
        }
        o->setProperty ("weights", rows);
    }
    st.params = juce::var (o);
    return st;
}

// #127: Resample (rate and channels) is one undo step of the document, with
// the steps before it kept; a session's tracks go back with it.
static void testResampleUndoInApp()
{
    progress ("regression #127: Resample is undoable in the app, sessions included");
    const juce::File a = f124Wav ("f127_a.wav", 2, 8000.0, 8000);
    const juce::File b = f124Wav ("f127_b.wav", 2, 8000.0, 4000);
    std::string err;
    {
        Application app;
        CHECK (app.openFile (a), "#127: stereo 8 kHz opened");
        FileDoc* d = app.doc ();
        if (d == nullptr) return;
        auto& eng = d->engine;
        app.setSelection ({ 0.1, 0.2 });
        CHECK (app.silence (&err), "#127: an edit first (" + juce::String (err) + ")");
        const size_t before = d->undo.undoSize ();
        CHECK (sc::applyActionStep (app, f127ResampleStep (16000.0, { { 1.0, 1.0 } }), &err, nullptr),
               "#127: resampled to 16 kHz mono (" + juce::String (err) + ")");
        CHECK (eng.numChannels () == 1 && eng.sampleRate () == 16000.0 && d->undo.undoSize () == before + 1,
               "#127: one more step, the edit kept");
        app.undoStep ();
        CHECK (eng.numChannels () == 2 && eng.sampleRate () == 8000.0 && eng.numSamples () == 8000,
               "#127: Undo brings back 8 kHz stereo");
        CHECK (app.visibleChannels.size () == 2, "#127: both channels shown again");
        app.undoStep ();
        float v = 0.0f;
        eng.readSamples (0, 1200, 1, &v);
        CHECK (v != 0.0f, "#127: the edit before it undoes too");
        app.redoStep ();
        app.redoStep ();
        CHECK (eng.numChannels () == 1 && eng.sampleRate () == 16000.0 && eng.numSamples () == 16000,
               "#127: Redo twice: 16 kHz mono again");
    }
    {
        Application app;
        CHECK (app.openFile (a) && app.addSessionFile (b, true, &err), "#127 session: two stereo tracks");
        FileDoc* d = app.doc ();
        if (d == nullptr) return;
        using V = std::vector<int>;
        CHECK (d->session.laneChannels == V ({ 2, 2 }) && d->engine.numChannels () == 4, "#127 session: 2 + 2 channels");
        CHECK (sc::applyActionStep (app, f127ResampleStep (16000.0, { { 1.0, 1.0 } }), &err, nullptr),
               "#127 session: to 16 kHz, mono tracks (" + juce::String (err) + ")");
        CHECK (d->session.laneChannels == V ({ 1, 1 }) && d->engine.numChannels () == 2, "#127 session: two mono tracks");
        app.undoStep ();
        CHECK (d->session.laneChannels == V ({ 2, 2 }) && d->engine.numChannels () == 4 && d->engine.sampleRate () == 8000.0,
               "#127 session: Undo brings back the two stereo tracks at 8 kHz");
        CHECK (d->session.totalChannels () == d->engine.numChannels (), "#127 session: tracks and audio agree");
        app.redoStep ();
        CHECK (d->session.laneChannels == V ({ 1, 1 }) && d->engine.numChannels () == 2 && d->engine.sampleRate () == 16000.0,
               "#127 session: Redo: mono tracks at 16 kHz");
    }
    a.deleteFile ();
    b.deleteFile ();
}

// #128: the Stereo Pan maps are greyed out for a file without 2 channels.
static void testStereoPanOnlyForStereo()
{
    progress ("regression #128: Stereo Pan only for files of 2 channels");
    const juce::File mono = f124Wav ("f128_mono.wav", 1, 8000.0, 4000);
    const juce::File stereo = f124Wav ("f128_stereo.wav", 2, 8000.0, 4000);
    const juce::File four = f124Wav ("f128_four.wav", 4, 8000.0, 4000);
    Application app;
    SpectralControlsPanel panel (app);
    panel.setSize (300, 600);
    auto& box = panel.colourMapComboRef ();
    const int pal = (int) ColourMap::PanPalette + 1, rgb = (int) ColourMap::PanRGB + 1, classic = (int) ColourMap::Classic + 1;
    auto panEnabled = [&] { panel.refresh (); return box.isItemEnabled (pal) && box.isItemEnabled (rgb); };

    CHECK (! panEnabled (), "#128: no file: no Stereo Pan");
    CHECK (app.openFile (mono) && ! panEnabled (), "#128: mono: greyed out");
    CHECK (box.isItemEnabled (classic), "#128: the other maps stay");
    CHECK (app.openFile (four) && ! panEnabled (), "#128: 4 channels: greyed out");
    CHECK (app.openFile (stereo) && panEnabled (), "#128: stereo: offered");

    // Chosen on the stereo file, kept for the stereo files; another file shows
    // the map chosen for every file, Classic here (issue #293).
    box.setSelectedId (rgb, juce::sendNotificationSync);
    CHECK (app.colourMap == ColourMap::PanRGB, "#128: Stereo Pan chosen on the stereo file");
    CHECK (app.openFile (mono), "#128: back to a mono file");
    panel.refresh ();
    CHECK (box.getSelectedId () == classic && app.colourMap == ColourMap::Classic
               && app.stereoPanMap == ColourMap::PanRGB,
           "#128: the mono file shows Classic (what it is drawn with); the choice is kept");
    CHECK (app.openFile (stereo), "#128: the stereo file again");
    panel.refresh ();
    CHECK (box.getSelectedId () == rgb, "#128: the stereo file shows Stereo Pan again");
    app.resetColourMapChoice ();

    mono.deleteFile ();
    stereo.deleteFile ();
    four.deleteFile ();
}

// #129: Ctrl+N opens File > New...; the "Save changes?" question answers to
// Y (or Return), N and Esc.
static void testShortcuts129()
{
    progress ("regression #129: Ctrl+N, Y / N in the Save changes? question");
    Application app;
    std::unique_ptr<MainWindow> win (new MainWindow (app, "f129"));
    win->setSize (1000, 700);

    bool listed = false;
    const int idx = win->getMenuBarNames ().indexOf ("File");
    const auto m = win->getMenuForIndex (idx, "File");
    for (juce::PopupMenu::MenuItemIterator it (m, true); it.next ();)
        if (it.getItem ().itemID == MainWindow::FileNew)
            listed = it.getItem ().text.contains ("Ctrl+N");
    CHECK (listed, "#129: File > New... shows Ctrl+N");

    std::atomic<bool> shown { false };
    {
        ScModalDriver driver ([&shown] (juce::Component& modal)
        {
            if (auto* aw = dynamic_cast<juce::AlertWindow*> (&modal))
                if (aw->getTitle () == "New File")
                {
                    shown.store (true);
                    aw->exitModalState (2);   // Cancel
                }
            return shown.load ();
        });
        CHECK (win->keyPressed (juce::KeyPress ('n', juce::ModifierKeys::commandModifier, 0), nullptr),
               "#129: Ctrl+N is handled");
        driver.waitUntilDone ();
    }
    CHECK (shown.load (), "#129: Ctrl+N opens the New File window");
    CHECK (app.numDocs () == 0, "#129: cancelled: no new file");

    auto dlg = win->createSaveChangesDialog ("Close File", "take.wav");
    auto* yes = dlg->getButton ("Yes");
    auto* no = dlg->getButton ("No");
    auto* cancel = dlg->getButton ("Cancel");
    CHECK (yes != nullptr && no != nullptr && cancel != nullptr, "#129: Yes, No, Cancel");
    if (yes != nullptr && no != nullptr && cancel != nullptr)
    {
        CHECK (yes->isRegisteredForShortcut (juce::KeyPress ('y')) && yes->isRegisteredForShortcut (juce::KeyPress ('Y'))
                   && yes->isRegisteredForShortcut (juce::KeyPress (juce::KeyPress::returnKey)),
               "#129: Y (and Return) answer Yes");
        CHECK (no->isRegisteredForShortcut (juce::KeyPress ('n')) && no->isRegisteredForShortcut (juce::KeyPress ('N')),
               "#129: N answers No");
        CHECK (cancel->isRegisteredForShortcut (juce::KeyPress (juce::KeyPress::escapeKey)), "#129: Esc cancels");
        CHECK (! cancel->isRegisteredForShortcut (juce::KeyPress ('n')) && ! yes->isRegisteredForShortcut (juce::KeyPress ('n')),
               "#129: N is No's only");
    }
    dlg.reset ();
    win.reset ();
}
