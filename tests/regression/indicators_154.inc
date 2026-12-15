// Issue #154: the transcription segments are drawn over the data tracks like
// the markers (green instead of yellow); overlapping ranges get their bracket
// lifted a little (a lane each); View > Marker Indicators / Transcription
// Indicators turn each kind on or off (on for a new user, remembered); a
// double-click in the title band over overlapping ranges picks the one whose
// title is the closest. Included by tests/UnitTests.cpp after fixes_124_129.inc
// (uses f124Wav and its helpers: CHECK, mkMouse, makeTempFile...).
//
// SC_IND154_SNAPSHOT=<folder> writes the waveform and the spectrogram as PNG
// pictures for a look.

static ScttSegment ind154Seg (double a, double b, const char* text)
{
    ScttSegment s;
    s.startSec = a;
    s.endSec = b;
    s.text = text;
    return s;
}

static void testIndicatorsModel154()
{
    progress ("regression #154: markers and transcription, one list, lanes, closest title");
    using sc::ind::Kind;
    auto toX = [] (double t) { return 100.0 * t; };   // 100 px per second

    // One list sorted by start, the transcription in green, the markers in
    // their own colour.
    {
        MarkerManager mm;
        mm.addRegionMarker (1.0, 4.0, "Alpha");
        mm.addPointMarker (6.0, "P");
        const std::vector<ScttSegment> segs { ind154Seg (0.0, 2.0, "hello"), ind154Seg (2.0, 3.0, "world"),
                                              ind154Seg (3.0, 3.0, "x") };
        const auto items = sc::ind::collect (&mm.markers(), &segs);
        CHECK (items.size () == 5, "#154: two markers and three segments");
        if (items.size () == 5)
        {
            CHECK (items[0].kind == Kind::transcription && items[0].index == 0
                   && items[1].kind == Kind::marker && items[1].index == 0
                   && items[2].kind == Kind::transcription && items[2].index == 1
                   && items[3].kind == Kind::transcription && items[3].index == 2
                   && items[4].kind == Kind::marker && items[4].index == 1,
                   "#154: sorted by start time");
            const auto green = sc::ind::transcriptionColour ();
            CHECK (green.getGreen () > 200 && green.getRed () < 120 && green.getBlue () < 120, "#154: the transcription colour is green");
            CHECK (items[0].colour == green && items[1].colour == juce::Colours::yellow, "#154: green segments, yellow markers");
            CHECK (items[0].text () == "hello" && items[1].text () == "Alpha", "#154: titles");
            CHECK (! items[3].isRegion () && ! items[4].isRegion () && items[0].isRegion (),
                   "#154: an empty segment and a point marker are points");
            // Lanes: "hello" 0-2 on lane 0, "Alpha" 1-4 overlaps it (lane 1),
            // "world" 2-3 only touches "hello" (lane 0 again).
            CHECK (items[0].lane == 0 && items[1].lane == 1 && items[2].lane == 0,
                   "#154: an overlapping range takes the next lane, a touching one does not ("
                   + juce::String (items[0].lane) + ", " + juce::String (items[1].lane) + ", " + juce::String (items[2].lane) + ")");
        }
        // A null list adds nothing.
        CHECK (sc::ind::collect (&mm.markers(), nullptr).size () == 2 && sc::ind::collect (nullptr, &segs).size () == 3
               && sc::ind::collect (nullptr, nullptr).empty (), "#154: a kind turned off adds nothing");
    }

    // Brackets: lane 0 where the markers always were (6 px down), each lane
    // 2 px higher, the last lane shared.
    {
        const juce::Rectangle<int> plot (10, 40, 300, 100);
        CHECK (sc::ind::bracketY (plot, 0) == 46.0f && sc::ind::bracketY (plot, 1) == 44.0f
               && sc::ind::bracketY (plot, 2) == 42.0f && sc::ind::bracketY (plot, 7) == 42.0f,
               "#154: lanes at 6, 4 and 2 px below the plot's top");
    }

    // At a shared start the segment comes first, so the marker's title gets
    // the room; the same range twice takes two lanes.
    {
        MarkerManager mm;
        mm.addRegionMarker (5.0, 6.0, "Mine");
        const std::vector<ScttSegment> segs { ind154Seg (5.0, 6.0, "spoken") };
        const auto items = sc::ind::collect (&mm.markers(), &segs);
        CHECK (items.size () == 2 && items[0].kind == Kind::transcription && items[1].kind == Kind::marker,
               "#154: at a shared start, the segment first");
        if (items.size () == 2)
        {
            CHECK (items[0].lane != items[1].lane, "#154: the same range twice: two lanes");
            const auto span = sc::ind::titleSpan (items, 1, toX);
            CHECK (span.second > span.first, "#154: the marker's title has room");
            const auto hidden = sc::ind::titleSpan (items, 0, toX);
            CHECK (hidden.second <= hidden.first, "#154: the segment's title gives way");
        }
    }

    // A double-click over overlapping ranges picks the one whose title is the
    // closest to the mouse, not the first one to start.
    {
        MarkerManager mm;
        mm.addRegionMarker (1.0, 5.0, "Alpha");   // title from x = 104
        mm.addRegionMarker (2.0, 3.0, "Beta");    // title from x = 204
        auto pickAt = [&] (double x) -> juce::String
        {
            const auto items = sc::ind::collect (&mm.markers(), nullptr);
            const auto* it = sc::ind::pickInTitleBand (items, x, toX);
            return it == nullptr ? juce::String ("none") : it->text ();
        };
        CHECK (pickAt (290.0) == "Beta", "#154: inside both ranges, nearer Beta's title: Beta (got " + pickAt (290.0) + ")");
        CHECK (pickAt (110.0) == "Alpha", "#154: on Alpha's title: Alpha");
        CHECK (pickAt (170.0) == "Alpha", "#154: inside Alpha only: Alpha");
        CHECK (pickAt (450.0) == "Alpha", "#154: past Beta's range: Alpha");
        CHECK (pickAt (206.0) == "Beta", "#154: on Beta's title: Beta");
        CHECK (pickAt (600.0) == "none", "#154: past every range and title: none");

        // A transcription segment in the same place competes the same way.
        const std::vector<ScttSegment> segs { ind154Seg (3.5, 4.5, "words") };   // title from x = 354
        const auto items = sc::ind::collect (&mm.markers(), &segs);
        const auto* it = sc::ind::pickInTitleBand (items, 440.0, toX);
        CHECK (it != nullptr && it->kind == Kind::transcription && it->index == 0,
               "#154: inside Alpha and a segment, nearer the segment's text: the segment");
    }

    // forView: the active document's markers and transcription, as the View
    // menu allows.
    {
        const juce::File wav = f124Wav ("ind154_model.wav", 1, 8000.0, 32000);
        const juce::File store = makeTempFile ("ind154_model.recent");
        store.deleteFile ();
        {
            Application app (store);
            CHECK (app.settings.showMarkerIndicators && app.settings.showTranscriptIndicators,
                   "#154: both kinds on for a new user");
            CHECK (app.openFile (wav), "#154: wav opened");
            if (FileDoc* d = app.doc ())
            {
                app.markers ().addRegionMarker (1.0, 2.0, "M");
                d->setTranscription ({ ind154Seg (0.5, 1.5, "a"), ind154Seg (1.5, 3.0, "b") });
                const auto* ms = &app.markers ().markers ();
                CHECK (sc::ind::forView (app, ms).size () == 3, "#154: markers and segments shown");
                app.settings.showTranscriptIndicators = false;
                CHECK (sc::ind::forView (app, ms).size () == 1, "#154: Transcription Indicators off: the marker only");
                app.settings.showMarkerIndicators = false;
                CHECK (sc::ind::forView (app, ms).empty (), "#154: both off: none");
                app.settings.showTranscriptIndicators = true;
                const auto only = sc::ind::forView (app, ms);
                CHECK (only.size () == 2 && only[0].kind == Kind::transcription, "#154: Marker Indicators off: the segments only");
            }
        }
        store.deleteFile ();
        wav.deleteFile ();
    }
}

static int ind154Count (const juce::Image& img, juce::Rectangle<int> area, bool green)
{
    int n = 0;
    area = area.getIntersection (img.getBounds ());
    for (int y = area.getY (); y < area.getBottom (); ++y)
        for (int x = area.getX (); x < area.getRight (); ++x)
        {
            const auto c = img.getPixelAt (x, y);
            const bool hit = green ? (c.getGreen () > 150 && c.getRed () < 140 && c.getBlue () < 150)
                                   : (c.getRed () > 150 && c.getGreen () > 150 && c.getBlue () < 120);
            if (hit) ++n;
        }
    return n;
}

static juce::Image ind154Paint (juce::Component& v)
{
    juce::Image img (juce::Image::ARGB, std::max (1, v.getWidth ()), std::max (1, v.getHeight ()), true);
    juce::Graphics g (img);
    v.paintEntireComponent (g, true);
    return img;
}

static void testIndicatorsInViews154()
{
    progress ("regression #154: indicators in the tracks, View toggles, double-click");
    const juce::File wav = f124Wav ("ind154_views.wav", 1, 8000.0, 32000);   // 4 s
    const juce::File store = makeTempFile ("ind154_views.recent");
    store.deleteFile ();
    const juce::String snapDir = juce::SystemStats::getEnvironmentVariable ("SC_IND154_SNAPSHOT", {});
    {
        Application app (store);
        CHECK (app.openFile (wav), "#154: wav opened");
        FileDoc* d = app.doc ();
        if (d == nullptr) { wav.deleteFile (); return; }
        app.markers ().addRegionMarker (1.0, 2.0, "Mark");
        d->setTranscription ({ ind154Seg (0.5, 1.5, "first words"), ind154Seg (1.5, 3.0, "second part") });
        std::unique_ptr<MainWindow> win (new MainWindow (app, "ind154"));
        win->setSize (1200, 800);
        auto* wave = win->waveformViewComp ();
        auto* spec = win->spectralViewComp ();
        CHECK (wave != nullptr && spec != nullptr, "#154: both views");
        if (wave == nullptr || spec == nullptr) { win.reset (); wav.deleteFile (); return; }
        win->syncSharedState ();
        wave->setViewRange (0.0, 4.0);
        const auto pr = wave->plotRect ();
        const juce::Rectangle<int> band (pr.getX (), pr.getY (), pr.getWidth (), kMarkerTitleBandH);
        auto colAt = [&] (double t) { return (int) std::lround (wave->timeToX (t)); };

        // Green and yellow in the band; the marker overlapping the first
        // segment is lifted to lane 1 (rows 3-4), the segments stay on lane 0
        // (rows 5-6).
        juce::Image img = ind154Paint (*wave);
        CHECK (ind154Count (img, band, true) > 20, "#154: green transcription indicators in the waveform");
        CHECK (ind154Count (img, band, false) > 20, "#154: the yellow marker too");
        for (double t : { 1.25, 1.75 })
        {
            const int x = colAt (t);
            CHECK (ind154Count (img, { x, pr.getY () + 3, 1, 2 }, false) == 2,
                   "#154: the marker's bracket is lifted 2 px at " + juce::String (t) + " s");
            CHECK (ind154Count (img, { x, pr.getY () + 5, 1, 2 }, true) == 2,
                   "#154: the segment's bracket at the usual height at " + juce::String (t) + " s");
        }
        CHECK (ind154Count (img, { colAt (2.5), pr.getY () + 3, 1, 2 }, false) == 0,
               "#154: past the marker, nothing lifted");
        if (snapDir.isNotEmpty ())
        {
            const juce::File dir (snapDir);
            dir.createDirectory ();
            juce::FileOutputStream out (dir.getChildFile ("ind154_waveform.png"));
            out.setPosition (0); out.truncate ();
            juce::PNGImageFormat ().writeImageToStream (img, out);
        }

        // (The spectrogram under the waveform draws the delimiter lines only:
        // its showsMarkerTitles() is false, see the #124 test.)
        CHECK (! spec->showsMarkerTitles (), "#154: the stacked spectrogram has no band");

        // A double-click over the marker and the first segment, nearer the
        // marker's title: the marker. Over the marker and the second segment,
        // nearer the segment's title: the segment (the first to start used to win).
        const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);
        const double dur = app.audioEngine ().duration ();
        auto selIs = [&app] (double a, double b)
        { return std::abs (app.selection.getStart () - a) < 1e-6 && std::abs (app.selection.getEnd () - b) < 1e-6; };
        auto selText = [&app] { return juce::String (app.selection.getStart ()) + "-" + juce::String (app.selection.getEnd ()); };
        auto dbl = [&] (double x)
        {
            wave->setViewRange (0.0, 4.0);
            app.setSelection ({ 0.0, 0.0 });
            wave->mouseDoubleClick (mkMouse (*wave, (int) std::lround (x), pr.getY () + 12, lmb, 2));
        };
        dbl (wave->timeToX (1.4));
        CHECK (selIs (1.0, 2.0), "#154: nearer the marker's title: the marker, got " + selText ());
        dbl (wave->timeToX (1.9));
        CHECK (selIs (1.5, 3.0), "#154: nearer the second segment's title: the segment, got " + selText ());
        dbl (wave->timeToX (0.5) + 8.0);
        CHECK (selIs (0.5, 1.5), "#154: on the first segment's title: its range, got " + selText ());

        // View > Transcription Indicators off: no green, and the segment's
        // title is no longer a target.
        const juce::StringArray names = win->getMenuBarNames ();
        const int iView = names.indexOf ("View");
        CHECK (iView >= 0, "#154: the View menu");
        // The check box's (command id, ticked), or id 0 when it is not there:
        // Window > Configuration > View since issue #260 (was the View menu).
        auto menuItem = [&] (const juce::String& text) -> std::pair<int, bool>
        {
            auto* cfg = win->configurationPanel ();
            const juce::String id = text == "Marker Indicators" ? "markerIndicators" : "transcriptIndicators";
            auto* box = cfg != nullptr ? cfg->viewToggleFor (id) : nullptr;
            if (box == nullptr || ! box->isEnabled () || box->getButtonText () != text) return { 0, false };
            cfg->refreshView ();
            return { text == "Marker Indicators" ? (int) MainWindow::ViewMarkerIndicators
                                                 : (int) MainWindow::ViewTranscriptIndicators, box->getToggleState () };
        };
        CHECK (menuItem ("Marker Indicators") == std::make_pair ((int) MainWindow::ViewMarkerIndicators, true),
               "#154: View > Marker Indicators, ticked");
        CHECK (menuItem ("Transcription Indicators") == std::make_pair ((int) MainWindow::ViewTranscriptIndicators, true),
               "#154: View > Transcription Indicators, ticked");
        win->menuItemSelected (MainWindow::ViewTranscriptIndicators, iView);
        CHECK (! app.settings.showTranscriptIndicators, "#154: Transcription Indicators toggled off");
        CHECK (! menuItem ("Transcription Indicators").second, "#154: the item is unticked");
        wave->setViewRange (0.0, 4.0);
        img = ind154Paint (*wave);
        CHECK (ind154Count (img, band, true) == 0, "#154: no green once off");
        CHECK (ind154Count (img, band, false) > 20, "#154: the marker stays");
        CHECK (ind154Count (img, { colAt (1.5), pr.getY () + 5, 1, 2 }, false) == 2,
               "#154: alone, the marker's bracket goes back to the usual height");
        dbl (wave->timeToX (0.5) + 8.0);
        CHECK (selIs (0.0, dur), "#154: the hidden segment's title selects the whole file, got " + selText ());

        // View > Marker Indicators off: no yellow either.
        win->menuItemSelected (MainWindow::ViewMarkerIndicators, iView);
        CHECK (! app.settings.showMarkerIndicators, "#154: Marker Indicators toggled off");
        wave->setViewRange (0.0, 4.0);
        img = ind154Paint (*wave);
        CHECK (ind154Count (img, band, false) == 0 && ind154Count (img, band, true) == 0, "#154: nothing once both are off");
        dbl (wave->timeToX (1.5));
        CHECK (selIs (0.0, dur), "#154: no marker to double-click: the whole file, got " + selText ());

        // The lone spectrogram (waveform shut) shows the brackets and titles.
        win->menuItemSelected (MainWindow::ViewMarkerIndicators, iView);
        win->menuItemSelected (MainWindow::ViewTranscriptIndicators, iView);
        CHECK (app.settings.showMarkerIndicators && app.settings.showTranscriptIndicators, "#154: both back on");
        win->applySplitterRatio (0.02);
        win->resized ();
        spec->setViewRange (0.0, 4.0);
        {
            const juce::Image si = ind154Paint (*spec);
            const auto sr = spec->plotRect ();
            CHECK (ind154Count (si, { sr.getX (), sr.getY (), sr.getWidth (), kMarkerTitleBandH }, true) > 20,
                   "#154: the lone spectrogram shows the transcription");
            if (snapDir.isNotEmpty ())
            {
                juce::FileOutputStream out (juce::File (snapDir).getChildFile ("ind154_spectrogram.png"));
                out.setPosition (0); out.truncate ();
                juce::PNGImageFormat ().writeImageToStream (si, out);
            }
        }
        // Leave them off for the restart check below.
        win->menuItemSelected (MainWindow::ViewTranscriptIndicators, iView);
        win->menuItemSelected (MainWindow::ViewMarkerIndicators, iView);
        win.reset ();
    }
    {
        Application app (store);   // the next start remembers the choice
        CHECK (! app.settings.showMarkerIndicators && ! app.settings.showTranscriptIndicators,
               "#154: the choices are remembered");
    }
    store.deleteFile ();
    wav.deleteFile ();
}
