// Issue #233 (Max): Music Sheet improvements.
//  - the dedicated track is hidden while the file has no notes, even with
//    View > Dedicated Track checked (MainWindow::musicTrackWanted);
//  - its play button is always at the top left, even with the vertical axis
//    on the right (MusicTrackView::playButtonBox);
//  - on the spectrogram (Move tool), a drag in a note moves it in time and in
//    pitch, Alt + drag only in pitch (SpectralView::musicMouseDrag).
// Included by tests/UnitTests.cpp, after music_227.inc (music227::drag).

static void testMusicSheet233()
{
    using namespace music227;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("music233.recent");
    store.deleteFile();
    const double rate = music225::kRate;   // toneAt writes at this rate
    const juce::File wav = makeTempFile ("music233.wav");
    const auto tone = toneAt (440.0, 0.3, 1.3, 1.8);
    writeWav (wav, 1, rate, (int64_t) tone.size(), [&tone] (int, int64_t n, double) { return tone[(size_t) n]; });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#233: open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "music233"));
        win->setSize (1300, 900);
        win->setPanelVisible ("musicsheet", true);
        auto* panel = dynamic_cast<MusicSheetPanel*> (win->panelForId ("musicsheet"));
        auto* track = win->musicTrackView();
        auto* sheet = app.musicSheet();
        CHECK (panel != nullptr && track != nullptr && sheet != nullptr, "#233: the panel, the track, the sheet");
        if (panel == nullptr || track == nullptr || sheet == nullptr) { win.reset(); return; }

        // 1. No notes: no track, even when it is checked.
        sheet->notes.clear();
        app.musicSheetChanged();
        if (! app.musicView.track) panel->runMenuItem (MusicSheetPanel::ViewTrack);
        CHECK (app.musicView.track && ! track->isVisible(), "#233: Dedicated Track checked, no notes: hidden");
        sheet->tempo.bpm = 120.0;
        sheet->tempo.firstBar = 0.0;
        const int id = sheet->add ({ 0, 0.3, 1.3, 69, 440.0, -10.0f });
        app.musicSheetChanged();
        CHECK (track->isVisible() && track->getHeight() >= 50, "#233: the first note shows it");
        if (auto* wv = win->waveformViewComp())
            CHECK (track->getBottom() <= wv->getY() + wv->plotRect().getY(), "#233: above the waveform");
        sheet->notes.clear();
        app.musicSheetChanged();
        CHECK (! track->isVisible() && app.musicView.track, "#233: no notes left: hidden again, still checked");
        const int id2 = sheet->add ({ 0, 0.3, 1.3, 69, 440.0, -10.0f });
        app.musicSheetChanged();
        CHECK (track->isVisible(), "#233: back with a note");

        // 2. The play button: top left, the vertical axis on either side.
        for (const bool onRight : { false, true })
        {
            app.settings.trackAxisOnRight = onRight;
            win->resized();
            const auto box = track->playButtonBox();
            CHECK (box.getX() < 8.0f && box.getY() < 8.0f && box.getWidth() >= 12.0f,
                   juce::String ("#233: the play button at the top left, axis on the ") + (onRight ? "right" : "left"));
            CHECK (onRight ? track->plotRect().contains (box.getCentre().toInt()) : ! track->plotRect().contains (box.getCentre().toInt()),
                   "#233: in the axis strip when it is on the left, over the plot's start when it is on the right");
            // The button is drawn there: its outline differs from the plot's background.
            const auto img = track->createComponentSnapshot (track->getLocalBounds(), true, 1.0f);
            const auto bg = img.getPixelAt (track->getWidth() / 2, 2);
            bool drawn = false;
            for (int x = (int) box.getX(); x < (int) box.getRight() && ! drawn; ++x)
                drawn = img.getPixelAt (x, (int) box.getCentreY()) != bg;
            CHECK (drawn, "#233: the button is drawn at that place");
            if (onRight)
                music227::writePng (img, "track233-axis-right");
        }
        app.settings.trackAxisOnRight = false;
        win->resized();

        // 3. The spectrogram: the middle drag moves time and pitch; Alt only the pitch.
        auto* sv = win->spectralViewComp();
        app.setMoveTool (true);
        CHECK (sv != nullptr && app.musicOverlayShown(), "#233: the notes over the spectrogram");
        if (sv != nullptr)
        {
            win->applyTimeWindow (0.0, 1.8);
            if (app.onSetSpectralFreqRange) app.onSetSpectralFreqRange (300.0, 700.0);
            sv->setSize (sv->getWidth(), sv->getHeight());
            const auto row = sv->rowRects()[0];
            auto pointUp = [&] (juce::Point<int> from, double semis)
            {
                const double f = sv->yToFreq ((float) (from.y - row.getY()), row.getHeight());
                return row.getY() + (int) std::lround (sv->freqToY (f * std::pow (2.0, semis / 12.0), row.getHeight()));
            };
            auto box = sv->musicNoteBox (id2, 0);
            CHECK (! box.isEmpty(), "#233: the note on the spectrogram");
            juce::Point<int> c ((int) box.getCentreX(), (int) std::lround (box.getCentreY()));
            CHECK (sv->musicEditAt (c, {}) == SpectralView::MusicEdit::move
                       && sv->musicEditAt (c, juce::ModifierKeys::altModifier) == SpectralView::MusicEdit::pitch,
                   "#233: the middle moves, Alt changes the pitch");
            // Diagonal drag without Alt: later and two semitones up.
            const juce::Point<int> to (c.x + 40, pointUp (c, 2.0));
            const double dt = sv->xToTime (to.x) - sv->xToTime (c.x);
            drag (*sv, c, to);
            auto* n = sheet->find (id2);
            CHECK (n != nullptr && std::abs (n->start - (0.3 + dt)) < 1e-9 && std::abs (n->length() - 1.0) < 1e-9
                       && n->midi == 71 && n->hz == 0.0,
                   "#233: a drag moves the note in time and pitch: " + juce::String (n != nullptr ? n->start : -1.0, 3)
                       + " s, midi " + juce::String (n != nullptr ? n->midi : -1));
            // Shift: the time on the grid, the pitch still follows.
            box = sv->musicNoteBox (id2, 0);
            c = { (int) box.getCentreX(), (int) std::lround (box.getCentreY()) };
            const sc::music::BarMap map (sheet->tempo);
            const double g = sc::music::gridQuarters (sheet->analysis.roundTo);
            const double startBefore = n->start;
            const juce::Point<int> to2 (c.x + 31, pointUp (c, -1.0));
            const double dt2 = sv->xToTime (to2.x) - sv->xToTime (c.x);
            drag (*sv, c, to2, juce::ModifierKeys::shiftModifier);
            n = sheet->find (id2);
            const double want = map.timeOfQuarter (std::round (map.quarterAt (startBefore + dt2) / g) * g);
            CHECK (std::abs (n->start - want) < 1e-9 && n->midi == 70, "#233: Shift: the time on the grid, down one semitone");
            // Alt: only the pitch, whatever the horizontal move.
            box = sv->musicNoteBox (id2, 0);
            c = { (int) box.getCentreX(), (int) std::lround (box.getCentreY()) };
            const double s0 = n->start, e0 = n->end;
            drag (*sv, c, { c.x + 60, pointUp (c, 3.0) }, juce::ModifierKeys::altModifier);
            n = sheet->find (id2);
            CHECK (n->start == s0 && n->end == e0 && n->midi == 73, "#233: Alt + drag: the pitch alone, three semitones up: "
                                                                        + juce::String (n->midi));
            // A sideways drag keeps the pitch and the measured frequency.
            n->hz = 553.0;
            app.musicSheetChanged();
            box = sv->musicNoteBox (id2, 0);
            c = { (int) box.getCentreX(), (int) std::lround (box.getCentreY()) };
            drag (*sv, c, { c.x - 25, c.y });
            n = sheet->find (id2);
            CHECK (n->midi == 73 && n->hz == 553.0 && n->start < s0, "#233: sideways only: same pitch, same frequency");
        }
        juce::ignoreUnused (id);
        app.setMoveTool (false);
        win->setPanelVisible ("musicsheet", false);
        win.reset();
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#233: no JUCE assertion");
    wav.deleteFile();
    store.deleteFile();
}
