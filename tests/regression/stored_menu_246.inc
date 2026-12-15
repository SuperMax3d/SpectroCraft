// Issue #246 (Max): the Frequency Analysis panel's stored curve buttons lose
// their modifier shortcuts (Ctrl+click re-stored, Shift+click cleared); those
// actions, Convert to Marker and a new "Select Data" (the selection the curve
// was stored from, again) are in the button's right-click menu. Window >
// Configuration gets a Stored Analysis Range Opacity slider; every
// transparency slider became an opacity slider, and the sliders come first.
// Included by tests/UnitTests.cpp after analysis_171.inc and config_234.inc
// (uses an171Wav, an171Store, CHECK, makeTempFile, writeWav, scRecomputeUntil).

static juce::StringArray sm246Items (const juce::PopupMenu& m, bool enabledOnly = false)
{
    juce::StringArray out;
    for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
    {
        const auto& item = it.getItem();
        if (item.isSeparator || item.text.isEmpty()) continue;
        if (enabledOnly && ! item.isEnabled) continue;
        out.add (item.text);
    }
    return out;
}

static void testStoredCurveMenu246()
{
    progress ("regression #246: the stored curves' right-click menu");
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File wavA = an171Wav ("sm246_a.wav", 4.0);
    const juce::File wavB = an171Wav ("sm246_b.wav", 4.0);
    {
        Application app;
        CHECK (app.openFile (wavA), "#246: wav opened");
        FileDoc* a = app.doc();
        if (a == nullptr) { wavA.deleteFile(); wavB.deleteFile(); return; }
        FFTAnalysisView view (app);
        view.setSize (320, 200);
        view.setAxisMode (1);   // FFT Log

        // An empty slot's menu: store, nothing else to do.
        app.setSelection ({ 0.5, 1.0 });
        CHECK (scRecomputeUntil (view, [&] { return view.getSpectrum().size() > 0; }), "#246: analysed");
        auto items = sm246Items (view.snapshotMenuFor (0));
        CHECK (items.joinIntoString ("|") == "Store Current Analysis|Select Data|Convert to Marker|Clear|Clear All",
               "#246: an empty slot's menu: " + items.joinIntoString ("|"));
        CHECK (sm246Items (view.snapshotMenuFor (0), true).joinIntoString ("|") == "Store Current Analysis",
               "#246: only Store is possible on an empty slot: " + sm246Items (view.snapshotMenuFor (0), true).joinIntoString ("|"));

        // A click stores an empty slot, then only shows / hides it.
        CHECK (an171Store (view, app, 0, 0.5, 1.0) && view.snapshotShown (0), "#246: curve 1 stored from 0.5-1.0 s");
        items = sm246Items (view.snapshotMenuFor (0), true);
        CHECK (items.joinIntoString ("|") == "Re-store from Current Analysis|Select Data|Convert to Marker|Clear|Clear All",
               "#246: a stored slot's menu: " + items.joinIntoString ("|"));
        app.setSelection ({ 2.0, 3.0 });
        CHECK (scRecomputeUntil (view, [&] { return true; }), "#246: analysing another range");
        view.handleSnapshotClick (0);
        CHECK (! view.snapshotShown (0) && std::abs (view.snapshotT0 (0) - 0.5) < 1e-9,
               "#246: a click hides a stored curve and keeps its range");
        view.handleSnapshotClick (0);
        CHECK (view.snapshotShown (0) && std::abs (view.snapshotT1 (0) - 1.0) < 1e-9, "#246: a second click shows it again");

        // Re-store (Ctrl+click before #246) from the current analysis.
        CHECK (scRecomputeUntil (view, [&]
               {
                   view.runSnapshotMenuItem (0, FFTAnalysisView::SnapMenuRestore);
                   return std::abs (view.snapshotT0 (0) - 2.0) < 1e-9;
               }),
               "#246: Re-store takes the current selection's curve");
        CHECK (view.snapshotShown (0) && std::abs (view.snapshotT1 (0) - 3.0) < 1e-9, "#246: re-stored and shown");

        // Select Data: from another file, the source becomes active and the
        // selection is the stored one again.
        CHECK (an171Store (view, app, 1, 0.25, 0.75), "#246: curve 2 stored from 0.25-0.75 s");
        CHECK (app.openFile (wavB) && app.doc() != a, "#246: second file active");
        app.setSelection ({ 1.0, 1.5 });
        view.runSnapshotMenuItem (1, FFTAnalysisView::SnapMenuSelectData);
        CHECK (app.doc() == a, "#246: Select Data makes the curve's file active");
        CHECK (std::abs (app.selection.getStart() - 0.25) < 1e-9 && std::abs (app.selection.getEnd() - 0.75) < 1e-9,
               "#246: Select Data selects 0.25-0.75 s again, got " + juce::String (app.selection.getStart(), 3) + "-"
                   + juce::String (app.selection.getEnd(), 3));

        // A curve stored from the cursor (no selection): the playhead goes back.
        app.setSelection ({});
        app.setPlayhead (1.7);
        CHECK (scRecomputeUntil (view, [&]
               {
                   view.runSnapshotMenuItem (3, FFTAnalysisView::SnapMenuRestore);
                   return std::abs (view.snapshotT0 (3) - 1.7) < 1e-6;
               }),
               "#246: curve 4 stored from the cursor at 1.7 s");
        app.setSelection ({ 3.0, 3.5 });
        app.setPlayhead (0.2);
        CHECK (view.selectSnapshotData (3) && app.selection.isEmpty() && std::abs (app.playhead - 1.7) < 1e-3,
               "#246: Select Data of a cursor curve: no selection, the playhead at 1.7 s (got "
                   + juce::String (app.playhead, 3) + ")");

        // Convert to Marker, Clear (Shift+click before #246), Clear All.
        const int markersBefore = (int) a->markers.markers().size();
        view.runSnapshotMenuItem (1, FFTAnalysisView::SnapMenuMarker);
        CHECK ((int) a->markers.markers().size() == markersBefore + 1, "#246: Convert to Marker");
        view.runSnapshotMenuItem (1, FFTAnalysisView::SnapMenuClear);
        CHECK (view.snapshotN (1) == 0 && ! view.snapshotShown (1), "#246: Clear empties the slot");
        CHECK (! view.selectSnapshotData (1), "#246: nothing to select in an empty slot");
        view.runSnapshotMenuItem (0, FFTAnalysisView::SnapMenuClearAll);
        CHECK (view.snapshotN (0) == 0 && view.snapshotN (3) == 0, "#246: Clear All");

        // A curve mode: Select Data also puts back the spectral selection
        // that masked the curve.
        view.setAxisMode (3);   // Freq vs Time
        a->spectralSel.addRect (0.5, 2.5, 300.0, 600.0, false, true);
        app.setSelection ({ 0.5, 2.5 });
        CHECK (scRecomputeUntil (view, [&]
               {
                   view.storeSnapshot (2);
                   return std::abs (view.curveSnapshotT0 (2) - 0.5) < 1e-9 && std::abs (view.curveSnapshotT1 (2) - 2.5) < 1e-9;
               }),
               "#246: a Freq vs Time curve stored from a spectral selection");
        a->spectralSel.clear();
        app.setSelection ({ 3.0, 3.9 });
        CHECK (view.selectSnapshotData (2), "#246: Select Data in a curve mode");
        CHECK (a->spectralSel.count() == 1 && std::abs (a->spectralSel.shapes()[0].f0 - 300.0) < 1.0
                   && std::abs (app.selection.getStart() - 0.5) < 1e-9 && std::abs (app.selection.getEnd() - 2.5) < 1e-9,
               "#246: the spectral selection and the time range are back");
        // A curve stored without a spectral selection takes the current one away.
        a->spectralSel.clear();
        app.setSelection ({ 1.0, 2.0 });
        CHECK (scRecomputeUntil (view, [&]
               {
                   view.storeSnapshot (4);
                   return std::abs (view.curveSnapshotT0 (4) - 1.0) < 1e-9;
               }),
               "#246: a curve stored without a spectral selection");
        a->spectralSel.addRect (0.0, 1.0, 100.0, 200.0, false, true);
        CHECK (view.selectSnapshotData (4) && a->spectralSel.empty(), "#246: its Select Data leaves no spectral selection");
        view.runSnapshotMenuItem (2, FFTAnalysisView::SnapMenuClear);
        CHECK (! view.slotHasData (2), "#246: Clear in a curve mode");
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#246: no JUCE assertion");
    wavA.deleteFile();
    wavB.deleteFile();
}

static void testOpacitySliders246()
{
    progress ("regression #246: opacity sliders, stored range opacity");
    const int assertsBefore = scAssertCounter().count.load();
    // The model: opacities, the sliders first, the #234 transparencies read back.
    {
        const sc::look::Appearance d;
        CHECK (std::abs (d.selectionOpacity - 80.0f / 255.0f) < 1e-6f && std::abs (d.spectralBandOpacity - 40.0f / 255.0f) < 1e-6f
                   && std::abs (d.storedRangeOpacity - sc::ind::kStoredFillAlpha) < 1e-6f
                   && std::abs (d.storedRangeEdgeAlpha() - sc::ind::kStoredEdgeAlpha) < 1e-4f,
               "#246: the defaults look as before");
        bool colourSeen = false, sliderAfterColour = false;
        int sliders = 0;
        for (const auto& o : sc::look::options())
        {
            if (o.opacity) { ++sliders; sliderAfterColour = sliderAfterColour || colourSeen; }
            else colourSeen = true;
        }
        CHECK (sliders == 3 && ! sliderAfterColour, "#246: three opacity sliders, all before the colours");
        const auto old = sc::look::fromJson ("{\"selectionTransparency\": 0.25, \"spectralBandTransparency\": 1.0}");
        CHECK (std::abs (old.selectionOpacity - 0.75f) < 1e-6f && old.spectralBandOpacity < 1e-6f,
               "#246: a #234 transparency is read as an opacity");
        const auto both = sc::look::fromJson ("{\"selectionTransparency\": 0.25, \"selectionOpacity\": 0.4}");
        CHECK (std::abs (both.selectionOpacity - 0.4f) < 1e-6f, "#246: the opacity wins over an older transparency");
        sc::look::Appearance c;
        c.storedRangeOpacity = 0.5f;
        CHECK (sc::look::fromJson (sc::look::toJson (c)) == c && sc::look::toJson (c).contains ("storedRangeOpacity")
                   && ! sc::look::toJson (c).contains ("Transparency"),
               "#246: saved as opacities");
    }

    const juce::File wav = an171Wav ("sm246_tracks.wav", 4.0);
    const juce::File store = makeTempFile ("sm246.recent");
    store.deleteFile();
    {
        Application app (store);
        CHECK (app.openFile (wav), "#246: wav opened");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "sm246"));
        win->setSize (1200, 800);
        auto* wave = win->waveformViewComp();
        auto* fft = dynamic_cast<FFTAnalysisView*> (win->panelForId ("fft"));
        win->setPanelVisible ("config", true);
        auto* panel = dynamic_cast<ConfigurationPanel*> (win->panelForId ("config"));
        CHECK (wave != nullptr && fft != nullptr && panel != nullptr, "#246: views and panels");
        if (wave == nullptr || fft == nullptr || panel == nullptr) { win.reset(); wav.deleteFile(); store.deleteFile(); return; }

        // The sliders are at the top of the panel and show opacities.
        panel->setSize (440, 420);
        auto* first = panel->rowFor ("selectionOpacity");
        auto* stored = panel->rowFor ("storedRangeOpacity");
        auto* colour = panel->rowFor ("waveform");
        CHECK (first != nullptr && stored != nullptr && colour != nullptr
                   && first->getY() < stored->getY() && stored->getY() < colour->getY(),
               "#246: the sliders above the colours");
        auto sliderOf = [] (juce::Component* row) -> juce::Slider*
        {
            if (row != nullptr)
                for (auto* c : row->getChildren())
                    if (auto* s = dynamic_cast<juce::Slider*> (c); s != nullptr && s->isVisible()) return s;
            return nullptr;
        };
        auto* slider = sliderOf (first);
        CHECK (slider != nullptr && std::abs (slider->getValue() - std::round (80.0 / 255.0 * 100.0)) < 0.5,
               "#246: Selection Opacity shows " + juce::String (slider != nullptr ? slider->getValue() : -1.0) + " %");
        if (slider != nullptr)
        {
            slider->setValue (90.0, juce::sendNotificationSync);
            CHECK (std::abs (sc::look::get().selectionOpacity - 0.9f) < 1e-4f && sc::look::get().selectionFill().getAlpha() > 220,
                   "#246: moving the slider right makes the selection more opaque");
        }
        if (const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_SM246_SNAPSHOT", {}); dir.isNotEmpty())
        {
            const auto img = panel->createComponentSnapshot (panel->getLocalBounds());
            juce::File (dir).createDirectory();
            juce::File f (juce::File (dir).getChildFile ("sm246_config.png"));
            f.deleteFile();
            juce::FileOutputStream os (f);
            juce::PNGImageFormat().writeImageToStream (img, os);
        }

        // A stored curve's range over the waveform follows its opacity.
        win->setPanelVisible ("fft", true);
        fft->setAxisMode (1);
        CHECK (an171Store (*fft, app, 0, 1.0, 2.0) && fft->snapshotShown (0), "#246: curve 1 stored");
        app.setSelection ({ 0.0, 0.0 });
        win->syncSharedState();
        wave->setViewRange (0.0, 4.0);
        auto paintOf = [] (juce::Component& v)
        {
            juce::Image img (juce::Image::ARGB, std::max (1, v.getWidth()), std::max (1, v.getHeight()), true);
            juce::Graphics g (img);
            v.paintEntireComponent (g, true);
            return img;
        };
        auto redGain = [&]
        {
            const auto img = paintOf (*wave);
            const auto pr = wave->plotRect();
            const int y = pr.getY() + pr.getHeight() / 4;
            return (int) img.getPixelAt ((int) std::lround (wave->timeToX (1.5)), y).getRed()
                   - (int) img.getPixelAt ((int) std::lround (wave->timeToX (3.0)), y).getRed();
        };
        const int atDefault = redGain();
        CHECK (panel->setOpacity ("storedRangeOpacity", 0.0f), "#246: Stored Analysis Range Opacity 0 %");
        const int atZero = redGain();
        CHECK (panel->setOpacity ("storedRangeOpacity", 0.8f), "#246: Stored Analysis Range Opacity 80 %");
        const int atHigh = redGain();
        CHECK (std::abs (atZero) <= 4 && atDefault > 15 && atHigh > atDefault + 60,
               "#246: the stored range's red: 0 % " + juce::String (atZero) + ", default " + juce::String (atDefault)
                   + ", 80 % " + juce::String (atHigh));
        CHECK (app.recentStore->getValue ("appearance").contains ("storedRangeOpacity"), "#246: saved at once");
        panel->resetAll();
        CHECK (sc::look::get() == sc::look::Appearance(), "#246: Reset All");
        win.reset();
    }
    sc::look::set ({});
    CHECK (scAssertCounter().count.load() == assertsBefore, "#246: no JUCE assertion");
    wav.deleteFile();
    store.deleteFile();
}
