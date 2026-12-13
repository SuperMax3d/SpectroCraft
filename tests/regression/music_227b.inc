// Max's second round on PR #227 (the Music Sheet, issue #225): a note's lyric
// written over the staff (and into the MIDI file), the MIDI file at the written
// pitch (the Transpose applied), the Autotune's Strength / Speed / Tolerance,
// several notes picked with Shift+click, and Del removing the picked notes from
// the dedicated track and from the spectrogram (a selection tool's click picks a
// note there). Included by tests/UnitTests.cpp after music_227.inc (uses its
// helpers). SC_MUSIC227B_SNAPSHOT=<folder> writes pictures.

namespace music227b
{
    static juce::File snapshotDir()
    {
        const auto s = juce::SystemStats::getEnvironmentVariable ("SC_MUSIC227B_SNAPSHOT", {});
        if (s.isEmpty()) return {};
        juce::File d (s);
        d.createDirectory();
        return d;
    }

    static void writePng (const juce::Image& img, const juce::String& name)
    {
        const auto dir = snapshotDir();
        if (dir == juce::File() || ! img.isValid()) return;
        juce::FileOutputStream os (dir.getChildFile (name + ".png"));
        os.setPosition (0);
        os.truncate();
        juce::PNGImageFormat().writeImageToStream (img, os);
    }

    /** Dark pixels (ink) in a rectangle of an image drawn black on white. */
    static int inkIn (const juce::Image& img, juce::Rectangle<int> r)
    {
        int n = 0;
        r = r.getIntersection (img.getBounds());
        for (int y = r.getY(); y < r.getBottom(); ++y)
            for (int x = r.getX(); x < r.getRight(); ++x)
                if (img.getPixelAt (x, y).getBrightness() < 0.5f) ++n;
        return n;
    }
}

static void testMusicLyricsMidiAutotune227b()
{
    using namespace sc::music;
    namespace md = sc::music::draw;

    // ---- A note's lyric: saved with it, written on its chord's first piece only ----
    Sheet s;
    s.tempo.bpm = 60.0;          // a quarter = 1 s, 4/4: bar 2 starts at 4 s
    s.tempo.firstBar = 0.0;
    const int a = s.add ({ 0, 0.0, 1.0, 60, 0.0, 0.0f, 0 });
    const int b = s.add ({ 0, 2.0, 6.0, 64, 0.0, 0.0f, 0 });   // crosses the bar line: tied into bar 2
    const int c = s.add ({ 0, 6.0, 7.0, 67, 0.0, 0.0f, 0 });
    s.find (a)->text = "Hel";
    s.find (b)->text = "lo";
    {
        const auto json = juce::JSON::toString (s.toVar());
        Sheet back;
        CHECK (Sheet::fromVar (juce::JSON::parse (json), back) && back.find (a) != nullptr && back.find (a)->text == "Hel"
                   && back.find (b)->text == "lo" && back.find (c)->text.isEmpty() && back.find (a)->part == 0,
               "#227b: lyrics saved with their notes: " + json.substring (0, 200));
        Sheet older;   // a sheet written before lyrics (six values a note) still reads
        CHECK (Sheet::fromVar (juce::JSON::parse (R"({"notes":[[1,0.0,1.0,60,0.0,-20.0]],"nextId":2})"), older)
                   && older.notes.size() == 1 && older.notes[0].text.isEmpty(),
               "#227b: older notes read without a lyric");
    }
    {
        const auto score = buildScore (s);
        juce::StringArray texts;
        int tiedPieces = 0, tiedWithText = 0;
        for (const auto& bar : score.bars)
            for (const auto& e : bar.events)
            {
                if (e.text.isNotEmpty()) texts.add (e.text);
                for (const auto& n : e.notes)
                    if (n.noteId == b && e.text.isEmpty()) ++tiedPieces;
                if (e.text == "lo" && ! e.notes.empty() && ! e.notes.front().tieToNext) ++tiedWithText;
            }
        CHECK (score.hasLyrics() && texts.joinIntoString ("|") == "Hel|lo" && tiedPieces >= 1 && tiedWithText == 0,
               "#227b: lyrics on the first piece of their notes, not on a tied continuation: " + texts.joinIntoString ("|"));
        Sheet chord;
        chord.add ({ 0, 0.0, 1.0, 60, 0.0, 0.0f, 0 });
        chord.add ({ 0, 0.0, 1.0, 64, 0.0, 0.0f, 0 });
        chord.notes[0].text = "one";
        chord.notes[1].text = "two";
        const auto cs = buildScore (chord);
        CHECK (! cs.bars.empty() && ! cs.bars[0].events.empty() && cs.bars[0].events[0].text == "one two",
               "#227b: a chord's lyrics are joined");

        // The page keeps a line for them above the staff, and writes them there.
        Sheet plain = s;
        for (auto& n : plain.notes) n.text = {};
        const auto Lp = md::layoutPage (buildScore (plain), 900.0f, 8.0f, 0.0f, 20.0f);
        const auto Ll = md::layoutPage (score, 900.0f, 8.0f, 0.0f, 20.0f);
        CHECK (! Lp.systems.empty() && ! Ll.systems.empty() && ! Lp.systems[0].geom.lyricY && Ll.systems[0].geom.lyricY
                   && Ll.systems[0].geom.top0 > Lp.systems[0].geom.top0 + 15.0f
                   && *Ll.systems[0].geom.lyricY < Ll.systems[0].geom.top0 - 4.0f * 8.0f
                   && *Ll.systems[0].geom.lyricY > Ll.systems[0].geom.blockTop(),
               "#227b: a lyric line above the staff");
        juce::Image img (juce::Image::RGB, 900, (int) Ll.height + 40, true);
        {
            juce::Graphics g (img);
            g.fillAll (juce::Colours::white);
            md::Hits hits;
            md::drawPage (g, std::vector<Score> { score }, 900.0f, 8.0f, {}, md::Style::page(), &hits);
            const auto& geo = hits.systems.front();
            juce::Point<float> headA, headB, headC;
            for (const auto& h : hits.notes)
            {
                if (h.noteId == a) headA = h.box.getCentre();
                if (h.noteId == b && headB.x == 0.0f) headB = h.box.getCentre();
                if (h.noteId == c) headC = h.box.getCentre();
            }
            const int ly = (int) std::lround (*geo.lyricY);
            const int inkA = music227b::inkIn (img, { (int) headA.x - 12, ly - 5, 24, 10 });
            const int inkB = music227b::inkIn (img, { (int) headB.x - 8, ly - 5, 16, 10 });
            const int inkC = music227b::inkIn (img, { (int) headC.x - 8, ly - 5, 16, 10 });   // no lyric
            const int inkAfter = music227b::inkIn (img, { (int) headC.x + 40, ly - 6, 300, 12 });
            CHECK (inkA > 6 && inkB > 3 && inkC == 0 && inkAfter == 0,
                   "#227b: the lyrics written over their notes (" + juce::String (inkA) + ", " + juce::String (inkB) + ", "
                       + juce::String (inkC) + ", " + juce::String (inkAfter) + " dark pixels)");
        }
        music227b::writePng (img, "lyrics-page");
    }

    // ---- MIDI: the written pitch (the Transpose applied) and the lyrics ----
    {
        Sheet m = s;
        m.display.transpose = 2;
        const auto file = toMidi (m);
        juce::StringArray events;
        if (file.getNumTracks() == 2)
            for (int i = 0; i < file.getTrack (1)->getNumEvents(); ++i)
            {
                const auto& msg = file.getTrack (1)->getEventPointer (i)->message;
                if (msg.isNoteOn()) events.add ("on" + juce::String (msg.getNoteNumber()) + "@" + juce::String (msg.getTimeStamp()));
                if (msg.isTextMetaEvent() && msg.getMetaEventType() == 5)
                    events.add ("lyric:" + msg.getTextFromTextMetaEvent() + "@" + juce::String (msg.getTimeStamp()));
            }
        CHECK (events.joinIntoString (" ") == "lyric:Hel@0 on62@0 lyric:lo@960 on66@960 on69@2880",
               "#227b: MIDI transposed (+2) with its lyrics: " + events.joinIntoString (" "));
    }

    // ---- The Autotune's Strength, Speed and Tolerance ----
    {
        using namespace sc::pitchfix;
        Curve measured;
        measured.t0 = 0.0;
        measured.step = 0.005;
        measured.hz.assign (200, 452.0f);
        measured.hz[150] = 0.0f;   // a frame without pitch
        const auto green = flatTarget (measured, 440.0, false);
        const double cents = 1200.0 * std::log2 (440.0 / 452.0);   // -46.6
        Shaping sh;
        CHECK (sh.identity() && std::abs (shapeTarget (measured, green, sh).hz[50] - 440.0f) < 1e-3f,
               "#227b: the defaults give the green line itself");
        sh.strength = 0.5;
        CHECK (std::abs (shapeTarget (measured, green, sh).hz[50] - std::sqrt (452.0 * 440.0)) < 0.01,
               "#227b: Strength 50 %: halfway, in cents");
        sh = {};
        sh.toleranceCents = 20.0;
        CHECK (std::abs (shapeTarget (measured, green, sh).hz[50] - 452.0 * std::pow (2.0, (cents + 20.0) / 1200.0)) < 0.01,
               "#227b: Tolerance 20 cents: only what is beyond it is corrected");
        sh.toleranceCents = 50.0;
        CHECK (std::abs (shapeTarget (measured, green, sh).hz[50] - 452.0f) < 1e-3f, "#227b: a deviation within the tolerance stays");
        sh = {};
        sh.speedMs = 50.0;
        const auto glide = shapeTarget (measured, green, sh);
        CHECK (glide.hz[0] > 450.0f && glide.hz[10] < glide.hz[0] && std::abs (glide.hz[100] - 440.0f) < 0.1f
                   && glide.hz[150] == 0.0f && std::abs (glide.hz[151] - 440.0f) < 0.1f,
               "#227b: Speed 50 ms: from the measured pitch to the green line ("
                   + juce::String (glide.hz[0], 1) + ", " + juce::String (glide.hz[10], 1) + ", " + juce::String (glide.hz[100], 2) + " Hz)");
    }
}

static void testMusicPanel227b()
{
    using namespace music227;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("music227b.recent");
    store.deleteFile();
    const juce::File mono = makeTempFile ("music227b.wav");
    const auto sharp = toneAt (452.0, 0.3, 1.3, 1.8);   // A4 sung 47 cents sharp
    writeWav (mono, 1, kRate, (int64_t) sharp.size(), [&sharp] (int, int64_t n, double) { return sharp[(size_t) n]; });
    {
        Application app (store);
        CHECK (app.openFile (mono), "#227b: open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "music227b"));
        win->setSize (1300, 900);
        win->setPanelVisible ("musicsheet", true);
        auto* panel = dynamic_cast<MusicSheetPanel*> (win->panelForId ("musicsheet"));
        CHECK (panel != nullptr, "#227b: the panel");
        if (panel == nullptr) { win.reset(); return; }
        panel->setSize (900, 760);
        auto* sheet = app.musicSheet();
        sheet->notes.clear();
        sheet->tempo.bpm = 120.0;
        sheet->tempo.firstBar = 0.0;
        const int n1 = sheet->add ({ 0, 0.25, 0.5, 69, 0.0, 0.0f });
        const int n2 = sheet->add ({ 0, 0.5, 0.75, 71, 0.0, 0.0f });
        const int n3 = sheet->add ({ 0, 0.75, 1.25, 72, 0.0, 0.0f });
        app.musicSheetChanged();

        // The Lyric field: Enter keeps the lyric and goes on to the next note.
        app.selectMusicNote (n1);
        CHECK (panel->lyricEditor().isEnabled() && panel->lyricEditor().getText().isEmpty(), "#227b: the Lyric field");
        panel->lyricEditor().setText ("la", false);
        panel->lyricEntered();
        CHECK (sheet->find (n1)->text == "la" && app.musicSelectedNote == n2 && panel->lyricEditor().getText().isEmpty(),
               "#227b: Enter: the lyric kept, the next note picked");
        panel->lyricEditor().setText ("di", false);
        panel->lyricEntered();
        panel->lyricEditor().setText ("da", false);
        panel->lyricEntered();
        CHECK (sheet->find (n2)->text == "di" && sheet->find (n3)->text == "da" && app.musicSelectedNote == n3
                   && panel->statusText().contains ("last note"),
               "#227b: a line of lyrics typed note after note: " + panel->statusText());
        app.selectMusicNote (n1);
        CHECK (panel->lyricEditor().getText() == "la", "#227b: the picked note's lyric in the field");
        panel->resized();
        CHECK (panel->sheetView().parts().front().hasLyrics() && ! panel->sheetView().hits().systems.empty()
                   && panel->sheetView().hits().systems.front().lyricY.has_value(),
               "#227b: the page writes the lyrics over the staff");
        music227b::writePng (panel->sheetView().createComponentSnapshot (panel->sheetView().getLocalBounds()), "lyrics-panel");

        // The dedicated track: a click on a note, then Del removes it.
        if (! app.musicView.track) panel->runMenuItem (MusicSheetPanel::ViewTrack);
        auto* track = win->musicTrackView();
        win->applyTimeWindow (0.0, 1.8);
        CHECK (track != nullptr && track->isVisible(), "#227b: the dedicated track");
        if (track != nullptr && track->isVisible())
        {
            track->layoutHits();
            juce::Point<float> head;
            for (const auto& h : track->hits().notes)
                if (h.noteId == n1) head = h.box.getCentre();
            CHECK (head.x > 0.0f, "#227b: the note in the track");
            music225::click (*track, head);
            CHECK (app.musicSelectedNote == n1, "#227b: a click in the track picks the note");
            CHECK (track->keyPressed (juce::KeyPress (juce::KeyPress::deleteKey)) && sheet->find (n1) == nullptr
                       && app.musicSelectedNote == 0 && sheet->notes.size() == 2,
                   "#227b: Del in the track removes the picked note");
            CHECK (! track->keyPressed (juce::KeyPress (juce::KeyPress::deleteKey)), "#227b: Del with nothing picked goes on");
            music227b::writePng (track->createComponentSnapshot (track->getLocalBounds()), "lyrics-track");
        }

        // The spectrogram: a selection tool's click picks a note, Shift+click picks
        // another, Del removes both (the audio stays).
        auto* sv = win->spectralViewComp();
        CHECK (sv != nullptr && app.musicOverlayShown(), "#227b: the notes over the spectrogram");
        if (sv != nullptr)
        {
            app.setMoveTool (false);
            app.setSelectionTool (SpectralSelMode::TimeRange);
            if (app.onSetSpectralFreqRange) app.onSetSpectralFreqRange (300.0, 700.0);
            const auto b2 = sv->musicNoteBox (n2, 0), b3 = sv->musicNoteBox (n3, 0);
            const juce::Point<int> c2 ((int) b2.getCentreX(), (int) b2.getCentreY()), c3 ((int) b3.getCentreX(), (int) b3.getCentreY());
            CHECK (! b2.isEmpty() && ! b3.isEmpty() && sv->musicNoteAt (c2) == n2 && sv->musicNoteAt (c3) == n3
                       && sv->musicNoteAt ({ c2.x, c2.y - 60 }) == 0,
                   "#227b: the notes under the mouse");
            music225::click (*sv, c2.toFloat());
            CHECK (app.musicSelectedNote == n2 && app.selection.getLength() <= 1e-9, "#227b: Time Range: a click on a note picks it");
            const auto shift = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::shiftModifier);
            sv->mouseDown (music225::mouseAt (*sv, c3.toFloat(), c3.toFloat(), false, shift));
            sv->mouseUp (music225::mouseAt (*sv, c3.toFloat(), c3.toFloat(), false, shift));
            const auto picked = app.musicPickedNotes();
            CHECK (picked.size() == 2 && std::find (picked.begin(), picked.end(), n2) != picked.end()
                       && std::find (picked.begin(), picked.end(), n3) != picked.end(),
                   "#227b: Shift+click picks another note (" + juce::String ((int) picked.size()) + ")");
            // A drag still makes a time selection, and does not pick.
            app.setSelectionTool (SpectralSelMode::Marquee);
            music227::drag (*sv, { c2.x - 30, c2.y - 30 }, { c2.x + 30, c2.y + 30 });
            CHECK (app.musicPickedNotes().size() == 2, "#227b: a drag does not change the pick");
            music225::click (*sv, { (float) c2.x, (float) c2.y - 60.0f });   // a click away from the notes: the selection goes
            app.toggleMusicNote (n3);   // out and in again
            app.toggleMusicNote (n3);
            CHECK (app.musicPickedNotes().size() == 2 && app.musicSelectedNote == n3, "#227b: toggling a note");
            const auto samples = app.audioEngine().numSamples();
            CHECK (app.doc()->spectralSel.empty() && app.selection.getLength() <= 1e-9, "#227b: nothing else selected");
            CHECK (win->keyPressed (juce::KeyPress (juce::KeyPress::deleteKey), nullptr) && sheet->notes.empty()
                       && app.audioEngine().numSamples() == samples,
                   "#227b: Del removes the picked notes, not the audio");
        }

        // The Autotune's settings: in its row, remembered, and Apply follows them.
        sheet->notes.clear();
        const int id = sheet->add ({ 0, 0.3, 1.3, 69, 452.0, -10.0f });
        app.musicSheetChanged();
        CHECK (panel->startAutotune() && panel->autotuneRowShown() && panel->strengthEditor().isVisible()
                   && panel->speedEditor().isVisible() && panel->toleranceEditor().isVisible()
                   && panel->strengthEditor().getText() == "100",
               "#227b: Strength, Speed and Tolerance in the Autotune row");
        panel->strengthEditor().setText ("50", false);
        panel->commitEdits();
        CHECK (std::abs (app.autotune.shaping.strength - 0.5) < 1e-9
                   && app.recentStore->getValue ("music_autotune").contains ("strength"),
               "#227b: Strength 50 %, remembered");
        const auto* line = app.autotuneLine (id);
        CHECK (line != nullptr && std::abs (sc::pitchfix::median (app.autotuneResult (*line)) - std::sqrt (452.0 * 440.0)) < 1.0,
               "#227b: the result halfway (dashed on the spectrogram)");
        if (sv != nullptr) music227b::writePng (sv->createComponentSnapshot (sv->getLocalBounds()), "autotune-strength");
        app.onApplyAutotune = nullptr;   // straight through (no edit runner)
        panel->applyAutotune();
        const double fixedHz = sc::pitchfix::median (sc::pitchfix::measure (app.musicChannelSource (*app.doc(), 0), 0.4, 1.2, 446.0));
        CHECK (! app.autotuneShown() && std::abs (fixedHz - std::sqrt (452.0 * 440.0)) < 1.5,
               "#227b: Apply at 50 %: the note now sounds at " + juce::String (fixedHz, 2) + " Hz");
        CHECK (sheet->find (id) != nullptr && std::abs (sheet->find (id)->hz - std::sqrt (452.0 * 440.0)) < 1.0,
               "#227b: the note keeps the pitch it now has");
        panel->runMenuItem (MusicSheetPanel::ViewReset);
        CHECK (app.autotune.shaping == sc::pitchfix::Shaping() && app.recentStore->getValue ("music_autotune").isEmpty(),
               "#227b: Reset Settings resets the Autotune's settings");
        app.setAutotuneShaping ({ 0.8, 30.0, 10.0 });
        win->setPanelVisible ("musicsheet", false);
        win.reset();
    }
    {
        Application app2 (store);
        CHECK (std::abs (app2.autotune.shaping.strength - 0.8) < 1e-9 && std::abs (app2.autotune.shaping.speedMs - 30.0) < 1e-9
                   && std::abs (app2.autotune.shaping.toleranceCents - 10.0) < 1e-9,
               "#227b: the Autotune's settings are remembered");
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#227b: no JUCE assertion");
}
