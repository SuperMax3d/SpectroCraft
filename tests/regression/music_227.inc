// The #227 review of the Music Sheet panel (issue #225): settings remembered,
// Export (Print / PNG / MIDI), the View menu (Dedicated Track, Spectrogram,
// dark or light themes, Reset Settings), Multi Track, Title / Artist / Text and
// the tracks' names and instruments, the notes edited on the spectrogram with
// the Move tool, wider choice boxes, and the Autotune (include/PitchCorrect.h).
// Included by tests/UnitTests.cpp after music_225.inc (uses its helpers).
// SC_MUSIC227_SNAPSHOT=<folder> writes pictures.

namespace music227
{
    using music225::kRate;
    using music225::Tone;

    static juce::File snapshotDir()
    {
        const auto s = juce::SystemStats::getEnvironmentVariable ("SC_MUSIC227_SNAPSHOT", {});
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

    /** A tone at any frequency (five harmonics, 5 ms fades), optionally with vibrato. */
    static std::vector<float> toneAt (double hz, double t0, double t1, double seconds, double vibratoCents = 0.0,
                                      double vibratoHz = 5.5)
    {
        std::vector<float> s ((size_t) (seconds * kRate), 0.0f);
        double phase = 0.0;
        for (size_t i = 0; i < s.size(); ++i)
        {
            const double t = (double) i / kRate;
            if (t < t0 || t >= t1) continue;
            const double f = hz * std::pow (2.0, vibratoCents / 1200.0 * std::sin (2.0 * juce::MathConstants<double>::pi * vibratoHz * t));
            phase += 2.0 * juce::MathConstants<double>::pi * f / kRate;
            const double env = std::min ({ 1.0, (t - t0) / 0.005, (t1 - t) / 0.005 });
            double v = 0.0;
            for (int h = 1; h <= 5; ++h) v += 0.3 / h * std::sin (phase * h);
            s[i] = (float) (env * v);
        }
        return s;
    }

    static double rms (const std::vector<float>& s, double t0, double t1)
    {
        double e = 0.0;
        int n = 0;
        for (int64_t i = (int64_t) (t0 * kRate); i < (int64_t) (t1 * kRate) && i < (int64_t) s.size(); ++i, ++n)
            e += (double) s[(size_t) i] * s[(size_t) i];
        return n > 0 ? std::sqrt (e / n) : 0.0;
    }

    /** The spread of a curve's pitched points (90th minus 10th percentile, Hz). */
    static double spread (const sc::pitchfix::Curve& c, double t0, double t1)
    {
        std::vector<float> v;
        for (size_t i = 0; i < c.hz.size(); ++i)
            if (c.hz[i] > 0.0f && c.timeOf (i) >= t0 && c.timeOf (i) <= t1) v.push_back (c.hz[i]);
        if (v.size() < 10) return 0.0;
        std::sort (v.begin(), v.end());
        return v[v.size() * 9 / 10] - v[v.size() / 10];
    }

    static juce::MouseEvent at (juce::Component& c, juce::Point<int> p, juce::Point<int> down, bool dragged,
                                juce::ModifierKeys extra = {})
    {
        const auto mods = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier | extra.getRawFlags());
        return music225::mouseAt (c, p.toFloat(), down.toFloat(), dragged, mods);
    }

    static void drag (juce::Component& c, juce::Point<int> from, juce::Point<int> to, juce::ModifierKeys extra = {})
    {
        c.mouseDown (at (c, from, from, false, extra));
        c.mouseDrag (at (c, { (from.x + to.x) / 2, (from.y + to.y) / 2 }, from, true, extra));
        c.mouseDrag (at (c, to, from, true, extra));
        c.mouseUp (at (c, to, from, true, extra));
    }

    static bool hasItem (const juce::PopupMenu& m, const juce::String& text, bool* ticked = nullptr)
    {
        for (juce::PopupMenu::MenuItemIterator it (m, true); it.next();)
            if (it.getItem().text == text)
            {
                if (ticked != nullptr) *ticked = it.getItem().isTicked;
                return true;
            }
        return false;
    }
}

static void testMusicModel227()
{
    using namespace sc::music;
    // Tracks, texts and Multi Track in the JSON; older sheets read as one track.
    Sheet s;
    s.add ({ 0, 0.0, 1.0, 60, 0.0, -10.0f, 0 });
    s.add ({ 0, 0.0, 2.0, 43, 0.0, -10.0f, 1 });
    s.analysis.multiTrack = true;
    s.info = { "Song", "Someone", "Line one\nLine two" };
    s.ensureParts (2);
    s.parts[0] = { "Flute", 73, 0 };
    s.parts[1] = { {}, 32, 1 };
    Sheet back;
    const auto json = juce::JSON::toString (s.toVar());
    CHECK (Sheet::fromVar (juce::JSON::parse (json), back) && back == s, "#227: tracks, texts, Multi Track in the JSON: " + json);
    CHECK (s.partsInUse() == std::vector<int> ({ 0, 1 }) && s.partLabel (0) == "Flute" && s.partLabel (1) == "Track 2",
           "#227: the tracks' labels");
    {
        Sheet old;
        const auto v = juce::JSON::parse (R"({"version":1,"notes":[[1,0.0,1.0,60,0,-20]],"nextId":2,
                                              "display":{"transpose":0,"clef":"auto","spelling":"sharps","showTrack":true}})");
        CHECK (Sheet::fromVar (v, old) && old.parts.size() == 1 && old.notes[0].part == 0 && old.partLabel (0).isEmpty(),
               "#227: a sheet saved before the tracks: one track, no label");
    }
    // Only content is saved: settings alone are remembered app-wide instead.
    {
        Sheet t;
        t.analysis.roundTo = 8;
        t.display.transpose = 2;
        CHECK (t.isDefault(), "#227: settings alone do not make a sheet worth saving");
        t.info.title = "x";
        CHECK (! t.isDefault(), "#227: a title does");
        Analysis a;
        Display d;
        settingsFromVar (settingsToVar (s.analysis, Display { 3, Clef::bass, Spelling::flats }), a, d);
        CHECK (a == s.analysis && d == (Display { 3, Clef::bass, Spelling::flats }), "#227: the remembered settings' JSON");
    }

    // One score per track over the same bars.
    {
        const auto parts = buildParts (s);
        CHECK (parts.size() == 2 && parts[0].bars.size() == parts[1].bars.size() && parts[0].label == "Flute"
                   && parts[1].part == 1 && parts[1].clef == Clef::bass && parts[0].clef == Clef::treble,
               "#227: a score per track, same bars, own clef");
        Sheet one;
        one.add ({ 0, 0.0, 1.0, 60, 0.0, -10.0f });
        CHECK (buildParts (one).size() == 1 && buildParts (one)[0].label.isEmpty(), "#227: one track: no label");
        // The page: two staves a line, their names before the first line.
        namespace md = sc::music::draw;
        const auto L = md::layoutPage (parts, 800.0f, 7.0f, 0.0f, 14.0f, md::labelWidth (parts, 7.0f));
        CHECK (! L.systems.empty() && L.systems[0].parts.size() == 2 && L.systems[0].labels
                   && L.systems[0].parts[1].top0 > L.systems[0].parts[0].top0 && md::labelWidth (parts, 7.0f) > 0.0f,
               "#227: two staves a line, the names before the first one");
        md::Header h { "Song", "Tempo 120 bpm, 4/4", "Someone", "Line one\nLine two" };
        const auto img = md::renderImage (parts, 1200, h);
        const auto plain = md::renderImage (parts, 1200, md::Header { "Song", {}, {}, {} });
        CHECK (img.getHeight() > plain.getHeight() && img.getPixelAt (2, 2) == juce::Colours::white,
               "#227: the artist and the text take room above the music; the picture is white");
        music227::writePng (img, "two-tracks");
        const auto pages = md::renderPages (parts, 1240, 1754, h);
        CHECK (pages.size() == 1 && pages[0].getPixelAt (5, 5) == juce::Colours::white, "#227: the printed page");
        // Themes: dark like the tracks, light like paper.
        CHECK (md::Style::theme (true).background == juce::Colour::fromRGB (30, 30, 30)
                   && md::Style::theme (false).background == juce::Colours::white
                   && md::Style::theme (true).ink != md::Style::theme (false).ink,
               "#227: the dark and light themes");
        // The track: both tracks stacked, their notes found.
        juce::Image none (juce::Image::ARGB, 400, 200, true);
        juce::Graphics g (none);
        md::Hits hits;
        const BarMap map (s.tempo);
        md::drawTracks (g, parts, map, { 0.0f, 0.0f, 400.0f, 200.0f }, [] (double t) { return (float) (t * 100.0); },
                        0.0, 4.0, md::Style::track(), &hits);
        std::set<int> ids;
        for (const auto& n : hits.notes) ids.insert (n.noteId);
        CHECK (ids.size() == 2 && hits.systems.size() == 2, "#227: the dedicated track stacks the tracks");
    }

    // MIDI: a conductor track, then one per track with its name, instrument and notes.
    {
        Sheet m;
        m.tempo.bpm = 60.0;          // a quarter = 1 s, 4/4
        m.tempo.firstBar = 0.0;
        m.info.title = "Song";
        m.info.artist = "Someone";
        m.add ({ 0, 0.0, 1.0, 60, 0.0, 0.0f, 0 });
        m.add ({ 0, 1.0, 1.5, 62, 250.0, -10.0f, 0 });
        m.add ({ 0, 0.0, 4.0, 40, 0.0, 0.0f, 1 });
        m.ensureParts (2);
        m.parts[0] = { "Lead", 73, 0 };
        m.parts[1] = { "Bass", 32, 1 };
        m.add ({ 0, 9.5, 10.0, 64, 0.0, 0.0f, 0 });
        moveBarLine (m.tempo, 2, 8.0);    // bars 1-2: 4 s each (1 s a quarter)
        moveBarLine (m.tempo, 3, 14.0);   // bar 3 on: 6 s each (1.5 s a quarter): a tempo change
        const auto file = toMidi (m);
        CHECK (file.getNumTracks() == 3 && file.getTimeFormat() == 480, "#227: MIDI: three tracks, 480 ticks a quarter");
        if (file.getNumTracks() == 3)
        {
            juce::StringArray texts;
            int tempos = 0;
            double firstTempo = 0.0;
            for (int i = 0; i < file.getTrack (0)->getNumEvents(); ++i)
            {
                const auto& msg = file.getTrack (0)->getEventPointer (i)->message;
                if (msg.isTextMetaEvent()) texts.add (msg.getTextFromTextMetaEvent());
                if (msg.isTempoMetaEvent())
                {
                    if (tempos == 0) firstTempo = msg.getTempoSecondsPerQuarterNote();
                    ++tempos;
                }
            }
            CHECK (texts.contains ("Song") && texts.contains ("Someone") && tempos >= 2 && std::abs (firstTempo - 1.0) < 1e-6,
                   "#227: MIDI conductor: title, artist, tempo changes (" + juce::String (tempos) + ")");
            auto describe = [&file] (int t)
            {
                juce::StringArray a;
                for (int i = 0; i < file.getTrack (t)->getNumEvents(); ++i)
                {
                    const auto& msg = file.getTrack (t)->getEventPointer (i)->message;
                    if (msg.isNoteOn()) a.add ("on" + juce::String (msg.getNoteNumber()) + "@" + juce::String (msg.getTimeStamp())
                                               + "/ch" + juce::String (msg.getChannel()));
                    if (msg.isProgramChange()) a.add ("prog" + juce::String (msg.getProgramChangeNumber()));
                    if (msg.isTrackNameEvent()) a.add ("name:" + msg.getTextFromTextMetaEvent());
                }
                return a.joinIntoString (" ");
            };
            CHECK (describe (1) == "name:Lead prog73 on60@0/ch1 on62@480/ch1 on64@4320/ch1", "#227: MIDI track 1: " + describe (1));
            CHECK (describe (2) == "name:Bass prog32 on40@0/ch2", "#227: MIDI track 2: " + describe (2));
        }
        const auto f = makeTempFile ("music227.mid");
        juce::String err;
        CHECK (writeMidi (m, f, &err), "#227: Save as MIDI: " + err);
        juce::MidiFile read;
        juce::FileInputStream in (f);
        CHECK (in.openedOk() && read.readFrom (in) && read.getNumTracks() == 3, "#227: the MIDI file reads back");
        CHECK (instrumentName (0) == "Acoustic Grand Piano" && instrumentName (73) == "Flute", "#227: General MIDI names");
    }
}

static void testMusicAutotune227()
{
    using namespace music227;
    // A note sung a bit sharp: A4 at 452 Hz from 0.2 to 1.2 s.
    auto audio = toneAt (452.0, 0.2, 1.2, 1.5);
    const auto src = music225::source (audio);
    const auto measured = sc::pitchfix::measure (src, 0.2, 1.2, 452.0);
    const double m0 = sc::pitchfix::median (measured);
    CHECK (std::abs (m0 - 452.0) < 0.5, "#227: Autotune measures 452 Hz: " + juce::String (m0, 2));
    {
        int pitched = 0;
        for (float f : measured.hz) if (f > 0.0f) ++pitched;
        CHECK (pitched > (int) measured.hz.size() * 9 / 10, "#227: pitched almost all along");
        const auto silent = sc::pitchfix::measure (src, 1.25, 1.45, 452.0);
        CHECK (sc::pitchfix::median (silent) == 0.0, "#227: no pitch in silence");
    }
    const auto target = sc::pitchfix::flatTarget (measured, 440.0, false);
    CHECK (std::abs (target.at (0.7) - 440.0) < 1e-6 && target.hz.size() == measured.hz.size(), "#227: the green line: flat at A4");

    std::vector<std::vector<float>> chans { std::vector<float> (audio.begin() + (long) (0.17 * kRate),
                                                                audio.begin() + (long) (1.23 * kRate)) };
    sc::pitchfix::correct (chans, kRate, 0.17, measured, target);
    auto out = audio;
    std::copy (chans[0].begin(), chans[0].end(), out.begin() + (long) (0.17 * kRate));
    const auto after = sc::pitchfix::measure (music225::source (out), 0.25, 1.15, 440.0);
    const double m1 = sc::pitchfix::median (after);
    CHECK (std::abs (m1 - 440.0) < 1.5, "#227: Autotune moves it to 440 Hz: " + juce::String (m1, 2));
    const double lv = 20.0 * std::log10 (rms (out, 0.3, 1.1) / std::max (1e-12, rms (audio, 0.3, 1.1)));
    CHECK (std::abs (lv) < 1.0, "#227: the level stays (" + juce::String (lv, 2) + " dB)");
    bool outsideSame = true;
    for (size_t i = 0; i < (size_t) (0.17 * kRate); ++i) outsideSame = outsideSame && out[i] == audio[i];
    for (size_t i = (size_t) (1.23 * kRate) + 1; i < out.size(); ++i) outsideSame = outsideSame && out[i] == audio[i];
    CHECK (outsideSame, "#227: nothing changes outside the note");

    // Vibrato: flat removes it, Keep Vibrato keeps it around the right pitch.
    auto vib = toneAt (452.0, 0.2, 1.4, 1.6, 30.0);
    const auto vm = sc::pitchfix::measure (music225::source (vib), 0.2, 1.4, 452.0);
    const double vs = spread (vm, 0.3, 1.3);
    CHECK (vs > 10.0, "#227: the vibrato is measured (spread " + juce::String (vs, 1) + " Hz)");
    for (bool keep : { false, true })
    {
        std::vector<std::vector<float>> c { std::vector<float> (vib.begin() + (long) (0.17 * kRate),
                                                                vib.begin() + (long) (1.43 * kRate)) };
        sc::pitchfix::correct (c, kRate, 0.17, vm, sc::pitchfix::flatTarget (vm, 440.0, keep));
        auto o = vib;
        std::copy (c[0].begin(), c[0].end(), o.begin() + (long) (0.17 * kRate));
        const auto om = sc::pitchfix::measure (music225::source (o), 0.3, 1.3, 440.0);
        const double med = sc::pitchfix::median (om), sp = spread (om, 0.3, 1.3);
        CHECK (std::abs (med - 440.0) < 2.0 && (keep ? sp > 0.6 * vs : sp < 0.35 * vs),
               juce::String ("#227: vibrato ") + (keep ? "kept" : "flattened") + ": median " + juce::String (med, 2)
                   + " Hz, spread " + juce::String (sp, 1) + " Hz");
    }
}

static void testMusicPanel227()
{
    using namespace music227;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("music227.recent");
    store.deleteFile();
    // Stereo: a melody on the left, a bass line on the right.
    static const std::vector<Tone> left { { 0.20, 0.70, 72, 0.3 }, { 0.70, 1.20, 76, 0.3 }, { 1.20, 1.70, 79, 0.3 } };
    static const std::vector<Tone> right { { 0.20, 1.20, 48, 0.3 }, { 1.20, 2.20, 43, 0.3 } };
    const juce::File wav = makeTempFile ("music227.wav");
    writeWav (wav, 2, kRate, (int64_t) (kRate * 2.5),
              [] (int ch, int64_t n, double) { return music225::sampleAt (ch == 0 ? left : right, n); });
    const juce::File mono = makeTempFile ("music227_mono.wav");
    const auto sharp = toneAt (452.0, 0.3, 1.3, 1.8);
    writeWav (mono, 1, kRate, (int64_t) sharp.size(), [&sharp] (int, int64_t n, double) { return sharp[(size_t) n]; });
    const juce::File third = makeTempFile ("music227_third.wav");
    writeWav (third, 1, kRate, (int64_t) kRate, [] (int, int64_t, double) { return 0.0f; });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#227: open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "music227"));
        win->setSize (1300, 900);
        win->setPanelVisible ("musicsheet", true);
        auto* panel = dynamic_cast<MusicSheetPanel*> (win->panelForId ("musicsheet"));
        CHECK (panel != nullptr, "#227: the panel");
        if (panel == nullptr) { win.reset(); return; }
        panel->setSize (900, 760);

        // The buttons: View just before Export; Print / PNG / MIDI in Export.
        CHECK (panel->viewButton().getRight() <= panel->exportButton().getX()
                   && panel->viewButton().getY() == panel->exportButton().getY()
                   && panel->viewButton().getY() == panel->detectButton().getY(),
               "#227: View, then Export, on the top row");
        {
            const auto em = panel->exportMenu();
            CHECK (music227::hasItem (em, "Print...") && music227::hasItem (em, "Save as PNG...")
                       && music227::hasItem (em, "Save as MIDI..."),
                   "#227: Export: Print..., Save as PNG..., Save as MIDI...");
            bool track = true, spectro = false, dark = false;
            const auto vm = panel->viewMenu();
            CHECK (music227::hasItem (vm, "Dedicated Track", &track) && ! track && music227::hasItem (vm, "Spectrogram", &spectro)
                       && spectro && music227::hasItem (vm, "Dark", &dark) && dark && music227::hasItem (vm, "Reset Settings"),
                   "#227: View: Dedicated Track (off), Spectrogram (on), themes (dark), Reset Settings");
        }
        // Item 8: the choice boxes show their whole text.
        {
            bool fits = true;
            juce::String which;
            // Accidentals, Clef and Transpose are in the Configure Sheet window
            // since Max's third round on PR #227.
            MusicSheetConfigView cfg (app);
            for (auto* c : { &panel->roundCombo(), &cfg.spellingCombo(), &panel->fftCombo(), &panel->notesCombo(),
                             &cfg.clefCombo(), &cfg.transposeCombo(), &panel->unitCombo() })
            {
                const auto f = c->getLookAndFeel().getComboBoxFont (*c);
                for (int i = 0; i < c->getNumItems(); ++i)
                    if (juce::GlyphArrangement::getStringWidth (f, c->getItemText (i)) > (float) (c->getWidth() - 40))
                    {
                        fits = false;
                        which << c->getComponentID() << " (" << c->getItemText (i) << ", " << c->getWidth() << " px) ";
                    }
            }
            CHECK (fits, "#227: Round to, Accidentals and the other boxes are wide enough: " + which);
        }

        // Multi Track: each channel its own track.
        panel->multiTrackToggle().setToggleState (true, juce::sendNotificationSync);
        auto* sheet = app.musicSheet();
        CHECK (sheet != nullptr && sheet->analysis.multiTrack, "#227: Multi Track on");
        CHECK (panel->detectNow(), "#227: Detect per channel: " + panel->statusText());
        int p0 = 0, p1 = 0;
        for (const auto& n : sheet->notes) (n.part == 0 ? p0 : p1)++;
        CHECK (p0 == 3 && p1 == 2 && sheet->parts.size() == 2 && sheet->parts[0].channel == 0 && sheet->parts[1].channel == 1,
               "#227: the left channel's three notes on track 1, the right's two on track 2: "
                   + music225::describe (sheet->notes));
        CHECK (panel->sheetView().parts().size() == 2 && panel->sheetView().parts()[1].clef == sc::music::Clef::bass,
               "#227: two staves on the page, the bass one in the bass clef");
        // Names, instruments, texts (the Configure Sheet window since Max's third round on PR #227).
        {
            MusicSheetConfigView cfg (app);
            cfg.partCombo().setSelectedId (2, juce::sendNotificationSync);
            cfg.instrumentCombo().setSelectedId (33 + 1, juce::sendNotificationSync);
            cfg.partNameEditor().setText ("Bass", false);
            cfg.titleEditor().setText ("My Song", false);
            cfg.artistEditor().setText ("Someone", false);
            cfg.textEditor().setText ("First line\nSecond line", false);
            CHECK (cfg.accept(), "#227: Configure Sheet: OK");
            panel->refresh();
        }
        CHECK (sheet->parts[1].name == "Bass" && sheet->parts[1].program == 33 && sheet->info.title == "My Song"
                   && sheet->info.artist == "Someone" && sheet->info.text == "First line\nSecond line",
               "#227: the track's name and instrument, the title, the artist, the text");
        CHECK (panel->pageTitle() == "My Song" && panel->pageHeader().artist == "Someone"
                   && panel->sheetView().parts()[1].label == "Bass",
               "#227: on the sheet");
        {
            const auto png = makeTempFile ("music227.png");
            juce::String err;
            CHECK (panel->savePng (png, &err), "#227: Save as PNG: " + err);
            const auto img = juce::ImageFileFormat::loadFrom (png);
            CHECK (img.isValid() && img.getPixelAt (3, 3) == juce::Colours::white, "#227: the PNG stays white");
            const auto mid = makeTempFile ("music227.mid");
            CHECK (panel->saveMidi (mid, &err), "#227: Save as MIDI: " + err);
            juce::MidiFile read;
            juce::FileInputStream in (mid);
            CHECK (in.openedOk() && read.readFrom (in) && read.getNumTracks() == 3, "#227: a MIDI track per track");
            if (snapshotDir() != juce::File()) png.copyFileTo (snapshotDir().getChildFile ("panel-page.png"));
        }

        // The spectrogram's rows: each track's notes in its channel's row.
        auto* sv = win->spectralViewComp();
        CHECK (sv != nullptr && app.musicOverlayShown(), "#227: the notes over the spectrogram");
        if (sv != nullptr)
        {
            win->applyTimeWindow (0.0, 2.5);
            const int leftNote = sheet->notes[0].part == 0 ? sheet->notes[0].id : sheet->notes[1].id;
            CHECK (sv->rowRects().size() == 2 && ! sv->musicNoteBox (leftNote, 0).isEmpty()
                       && sv->musicNoteBox (leftNote, 1).isEmpty(),
                   "#227: a left-channel note only in the left channel's row");
        }

        // The themes: the panel's sheet and the dedicated track, dark by default.
        auto pixel = [] (juce::Component& c, int x, int y)
        {
            const auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f);
            return img.getPixelAt (x, y);
        };
        CHECK (pixel (panel->sheetView(), 1, 1) == juce::Colour::fromRGB (30, 30, 30), "#227: the panel's sheet is dark by default");
        panel->runMenuItem (MusicSheetPanel::ViewPanelLight);
        CHECK (! app.musicView.panelDark && pixel (panel->sheetView(), 1, 1) == juce::Colours::white, "#227: Panel Theme > Light");
        music227::writePng (panel->sheetView().createComponentSnapshot (panel->sheetView().getLocalBounds()), "sheet-light");
        panel->runMenuItem (MusicSheetPanel::ViewPanelDark);
        music227::writePng (panel->sheetView().createComponentSnapshot (panel->sheetView().getLocalBounds()), "sheet-dark");
        panel->runMenuItem (MusicSheetPanel::ViewTrack);
        auto* track = win->musicTrackView();
        CHECK (app.musicView.track && track != nullptr && track->isVisible() && track->parts().size() == 2,
               "#227: View > Dedicated Track: both tracks");
        if (track != nullptr && track->isVisible())
        {
            const auto pr = track->plotRect();
            CHECK (pixel (*track, pr.getRight() - 2, 1) == juce::Colour::fromRGB (30, 30, 30), "#227: the track is dark by default");
            music227::writePng (track->createComponentSnapshot (track->getLocalBounds()), "track-dark");
            panel->runMenuItem (MusicSheetPanel::ViewTrackLight);
            CHECK (! app.musicView.trackDark && pixel (*track, pr.getRight() - 2, 1) == juce::Colours::white,
                   "#227: Dedicated Track Theme > Light");
            music227::writePng (track->createComponentSnapshot (track->getLocalBounds()), "track-light");
        }
        panel->runMenuItem (MusicSheetPanel::ViewOverlay);
        CHECK (! app.musicView.overlay && ! app.musicOverlayShown(), "#227: View > Spectrogram off");
        panel->runMenuItem (MusicSheetPanel::ViewOverlay);

        // Item 1: the settings are remembered for the next files, and the View choices for every file.
        panel->roundCombo().setSelectedId (4, juce::sendNotificationSync);   // 1/8
        {
            MusicSheetConfigView cfg (app);
            cfg.spellingCombo().setSelectedId (2, juce::dontSendNotification);
            cfg.accept();
        }
        CHECK (app.openFile (mono), "#227: another file");
        CHECK (app.musicSheet() != nullptr && app.musicSheet()->analysis.roundTo == 8 && app.musicSheet()->analysis.multiTrack
                   && app.musicSheet()->display.spelling == sc::music::Spelling::flats && app.musicView.track,
               "#227: a new file starts with the settings used last");

        // Item 7: the notes edited on the spectrogram with the Move tool.
        sheet = app.musicSheet();
        sheet->notes.clear();
        sheet->tempo.bpm = 120.0;   // a quarter = 0.5 s, the grid (1/8) = 0.25 s
        sheet->tempo.firstBar = 0.0;
        const int id = sheet->add ({ 0, 0.3, 1.3, 69, 452.0, -10.0f });
        app.musicSheetChanged();
        app.setMoveTool (true);
        if (sv != nullptr)
        {
            win->applyTimeWindow (0.0, 1.8);
            if (app.onSetSpectralFreqRange) app.onSetSpectralFreqRange (300.0, 600.0);
            sv->setSize (sv->getWidth(), sv->getHeight());
            const auto row = sv->rowRects()[0];
            auto box = sv->musicNoteBox (id, 0);
            CHECK (! box.isEmpty() && box.getWidth() > 40.0f, "#227: the note on the spectrogram");
            const juce::Point<int> c ((int) box.getCentreX(), (int) box.getCentreY());
            CHECK (sv->musicEditAt (c, {}) == SpectralView::MusicEdit::move
                       && sv->musicEditAt ({ (int) box.getX() + 1, c.y }, {}) == SpectralView::MusicEdit::start
                       && sv->musicEditAt ({ (int) box.getRight() - 1, c.y }, {}) == SpectralView::MusicEdit::end
                       && sv->musicEditAt (c, juce::ModifierKeys::altModifier) == SpectralView::MusicEdit::pitch,
                   "#227: Move over a note: the middle moves it, the edges its start / end, Alt its pitch");
            app.setMoveTool (false);
            CHECK (sv->musicEditAt (c, {}) == SpectralView::MusicEdit::none, "#227: only with the Move tool");
            app.setMoveTool (true);
            // A click picks it (the playhead goes to it).
            app.setPlayhead (0.0);
            sv->mouseDown (at (*sv, c, c, false));
            sv->mouseUp (at (*sv, c, c, false));
            CHECK (app.musicSelectedNote == id && std::abs (app.playhead - 0.3) < 1e-9, "#227: a click on the note picks it");
            // Dragged sideways with Shift: rounded to the 1/8 grid; without, free
            // (Max's third round on PR #227 reversed Shift).
            const sc::music::BarMap map (sheet->tempo);
            auto snapped = [&map] (double t) { return map.timeOfQuarter (std::round (map.quarterAt (t) / 0.5) * 0.5); };
            const juce::Point<int> to (c.x + 37, c.y);
            const double dt = sv->xToTime (to.x) - sv->xToTime (c.x);
            drag (*sv, c, to, juce::ModifierKeys::shiftModifier);
            auto* n = sheet->find (id);
            CHECK (n != nullptr && std::abs (n->start - snapped (0.3 + dt)) < 1e-9 && std::abs (n->length() - 1.0) < 1e-9,
                   "#227: moved on the grid: " + juce::String (n != nullptr ? n->start : -1.0, 4) + " s");
            const double s1 = n->start;
            box = sv->musicNoteBox (id, 0);
            const juce::Point<int> c2 ((int) box.getCentreX(), c.y);
            const double dt2 = sv->xToTime (c2.x + 23) - sv->xToTime (c2.x);
            drag (*sv, c2, { c2.x + 23, c2.y });
            n = sheet->find (id);
            CHECK (std::abs (n->start - (s1 + dt2)) < 1e-9, "#227: without Shift, anywhere");
            // The end edge, on the grid.
            box = sv->musicNoteBox (id, 0);
            const juce::Point<int> e0 ((int) box.getRight() - 1, c.y);
            const int ex = (int) std::lround (sv->timeToX (n->end + 0.2));
            const double tEnd = sv->xToTime (ex);
            const double startBefore = n->start;
            drag (*sv, e0, { ex, c.y }, juce::ModifierKeys::shiftModifier);
            n = sheet->find (id);
            CHECK (std::abs (n->end - snapped (tEnd)) < 1e-9 && n->start == startBefore, "#227: the end on the grid (Shift)");
            // Alt + Shift: the pitch, by semitones.
            box = sv->musicNoteBox (id, 0);
            const juce::Point<int> pc ((int) box.getCentreX(), (int) std::lround (box.getCentreY()));
            const double fPress = sv->yToFreq ((float) (pc.y - row.getY()), row.getHeight());
            const int yUp = row.getY() + (int) std::lround (sv->freqToY (fPress * std::pow (2.0, 2.0 / 12.0), row.getHeight()));
            drag (*sv, pc, { pc.x, yUp }, juce::ModifierKeys (juce::ModifierKeys::altModifier | juce::ModifierKeys::shiftModifier));
            n = sheet->find (id);
            CHECK (n->midi == 71 && n->hz == 0.0, "#227: Alt+Shift+drag up two semitones: " + juce::String (n->midi));
            // Back down with Alt alone: still by semitones (Max's fourth round on
            // PR #227: the pitch is always locked to semitones).
            box = sv->musicNoteBox (id, 0);
            const juce::Point<int> pd ((int) box.getCentreX(), (int) std::lround (box.getCentreY()));
            const double fPress2 = sv->yToFreq ((float) (pd.y - row.getY()), row.getHeight());
            const int yDown = row.getY() + (int) std::lround (sv->freqToY (fPress2 * std::pow (2.0, -1.3 / 12.0), row.getHeight()));
            drag (*sv, pd, { pd.x, yDown }, juce::ModifierKeys::altModifier);
            n = sheet->find (id);
            CHECK (n->midi == 70 && n->hz == 0.0, "#227: Alt alone: down 1.3 semitones gives one semitone: "
                                                      + juce::String (n->midi) + ", " + juce::String (n->hz, 1) + " Hz");
            // Less than half a semitone: the note keeps its pitch and frequency.
            n->hz = 466.0;   // A#4 measured a little sharp
            app.musicSheetChanged();
            box = sv->musicNoteBox (id, 0);
            const juce::Point<int> pe ((int) box.getCentreX(), (int) std::lround (box.getCentreY()));
            const double fPress3 = sv->yToFreq ((float) (pe.y - row.getY()), row.getHeight());
            const int ySmall = row.getY() + (int) std::lround (sv->freqToY (fPress3 * std::pow (2.0, 0.3 / 12.0), row.getHeight()));
            drag (*sv, pe, { pe.x, ySmall }, juce::ModifierKeys::altModifier);
            n = sheet->find (id);
            CHECK (n->midi == 70 && n->hz == 466.0, "#227: Alt: a third of a semitone leaves the note as it was: "
                                                        + juce::String (n->midi) + ", " + juce::String (n->hz, 1) + " Hz");

            // Item 9: the Autotune. The note back where the sound is.
            n->start = 0.3;
            n->end = 1.3;
            n->midi = 69;
            n->hz = 452.0;
            app.musicSheetChanged();
            CHECK (panel->startAutotune() && app.autotuneShown() && app.autotune.lines.size() == 1,
                   "#227: Autotune: the lines: " + panel->statusText());
            auto* line = app.autotuneLine (id);
            CHECK (line != nullptr && std::abs (sc::pitchfix::median (line->measured) - 452.0) < 1.0
                       && std::abs (line->target.at (0.8) - 440.0) < 1e-6,
                   "#227: yellow at 452 Hz, green at 440 Hz");
            CHECK (panel->autotuneRowShown(), "#227: the Autotune row shows");
            // The green line redrawn by hand at 445 Hz around 0.8 s.
            const int x08 = (int) std::lround (sv->timeToX (0.8));
            const float gy = sv->autotuneTargetY (id, sv->xToTime (x08), 0);
            CHECK (gy > 0.0f && sv->musicEditAt ({ x08, (int) std::lround (gy) }, {}) == SpectralView::MusicEdit::tune,
                   "#227: a press on the green line redraws it");
            const int y445 = row.getY() + (int) std::lround (sv->freqToY (445.0, row.getHeight()));
            drag (*sv, { x08 - 10, (int) std::lround (gy) }, { x08 + 10, y445 });
            line = app.autotuneLine (id);
            CHECK (line != nullptr && line->custom && std::abs (line->target.at (sv->xToTime (x08 + 10)) - 445.0) < 2.0,
                   "#227: the green line follows the mouse: " + juce::String (line != nullptr ? line->target.at (sv->xToTime (x08 + 10)) : 0.0, 1)
                       + " (green y " + juce::String (gy) + ", 445 Hz at y " + juce::String (y445) + ", axis "
                       + juce::String (sv->getFreqMin()) + " - " + juce::String (sv->getFreqMax()) + " Hz, row "
                       + row.toString() + ")");
            app.resetAutotuneTargets();
            CHECK (! app.autotuneLine (id)->custom && std::abs (app.autotuneLine (id)->target.at (0.8) - 440.0) < 1e-6,
                   "#227: Reset Lines");
            if (const auto dir = snapshotDir(); dir != juce::File())
                writePng (sv->createComponentSnapshot (sv->getLocalBounds()), "autotune");
            // Apply: the sound moves to 440 Hz, one undo step.
            const auto before = app.audioEngine().numSamples();
            app.onApplyAutotune = nullptr;   // straight through (no edit runner)
            panel->applyAutotune();
            CHECK (! app.autotuneShown() && app.audioEngine().numSamples() == before, "#227: applied, the lines go");
            const auto srcAfter = app.musicChannelSource (*app.doc(), 0);
            const double fixedHz = sc::pitchfix::median (sc::pitchfix::measure (srcAfter, 0.4, 1.2, 440.0));
            CHECK (std::abs (fixedHz - 440.0) < 1.5, "#227: the note now sounds at " + juce::String (fixedHz, 2) + " Hz");
            CHECK (sheet->find (id) != nullptr && sheet->find (id)->hz == 0.0, "#227: the note's pitch is its written one");
            app.undoSteps (1);
            const double undone = sc::pitchfix::median (sc::pitchfix::measure (app.musicChannelSource (*app.doc(), 0), 0.4, 1.2, 452.0));
            CHECK (std::abs (undone - 452.0) < 1.0, "#227: undo puts the sound back: " + juce::String (undone, 2) + " Hz");
            app.setMoveTool (false);
        }

        // Item 10: Reset Settings.
        panel->runMenuItem (MusicSheetPanel::ViewReset);
        CHECK (app.musicSheet()->analysis == sc::music::Analysis() && app.musicSheet()->display == sc::music::Display()
                   && app.musicView == Application::MusicView() && app.recentStore->getValue ("music_settings").isEmpty(),
               "#227: Reset Settings");
        panel->roundCombo().setSelectedId (5, juce::sendNotificationSync);   // 1/16, the default
        panel->notesCombo().setSelectedId (3, juce::sendNotificationSync);
        panel->runMenuItem (MusicSheetPanel::ViewTrack);
        panel->runMenuItem (MusicSheetPanel::ViewPanelLight);
        win->setPanelVisible ("musicsheet", false);
        win.reset();
    }
    {
        // A new session: the View choices and the settings are still there.
        Application app2 (store);
        CHECK (app2.musicView.track && ! app2.musicView.panelDark, "#227: the View choices are remembered");
        CHECK (app2.openFile (third) && app2.musicSheet()->analysis.maxNotes == 3, "#227: the settings too");
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#227: no JUCE assertion");
}
