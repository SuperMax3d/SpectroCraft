// Max's third round on PR #227 (the Music Sheet, issue #225): Configure Sheet...
// (the texts, Transpose, Clef, Accidentals and instruments in a window opened
// from the sheet's right-click menu), the sheet's texts edited in place by a
// slow second click, the Autotune's Vibrato strength and its engines
// (SoundTouch, Audacity's, or PSOLA; the sound outside the corrected stretches
// left as it was), Add Note from a spectral selection (also the spectrogram's
// right-click menu), the red playhead on the page, Shift reversed for the Move
// tool (tested in music_227.inc), and the notes played by a small synthesizer
// (include/NoteSynth.h). Included by tests/UnitTests.cpp after music_227b.inc
// (uses music225 / music227's helpers). SC_MUSIC227C_SNAPSHOT=<folder> writes
// pictures, SC_MUSIC227C_VERBOSE=1 prints the engines' measures.

namespace music227c
{
    static bool verbose() { return juce::SystemStats::getEnvironmentVariable ("SC_MUSIC227C_VERBOSE", {}).isNotEmpty(); }

    static void writePng (const juce::Image& img, const juce::String& name)
    {
        const auto s = juce::SystemStats::getEnvironmentVariable ("SC_MUSIC227C_SNAPSHOT", {});
        if (s.isEmpty() || ! img.isValid()) return;
        juce::File dir (s);
        dir.createDirectory();
        juce::FileOutputStream os (dir.getChildFile (name + ".png"));
        os.setPosition (0);
        os.truncate();
        juce::PNGImageFormat().writeImageToStream (img, os);
    }

    /** The roughest 2 ms of a stretch: the largest RMS of the second difference
        over 2 ms frames, relative to the stretch's RMS. A click or a seam shows
        up as a frame much rougher than a smooth tone's. */
    static double roughness (const std::vector<float>& s, double t0, double t1)
    {
        const double sr = music225::kRate;
        const int64_t a = std::max<int64_t> (1, (int64_t) (t0 * sr)), b = std::min<int64_t> ((int64_t) s.size() - 1, (int64_t) (t1 * sr));
        double all = 0.0;
        for (int64_t i = a; i < b; ++i) all += (double) s[(size_t) i] * s[(size_t) i];
        const double ref = std::sqrt (all / std::max<int64_t> (1, b - a));
        if (ref <= 0.0) return 0.0;
        const int64_t frame = (int64_t) (0.002 * sr);
        double worst = 0.0;
        for (int64_t f = a; f + frame <= b; f += frame / 2)
        {
            double e = 0.0;
            for (int64_t i = f; i < f + frame; ++i)
            {
                const double d2 = (double) s[(size_t) (i + 1)] - 2.0 * s[(size_t) i] + s[(size_t) (i - 1)];
                e += d2 * d2;
            }
            worst = std::max (worst, std::sqrt (e / (double) frame) / ref);
        }
        return worst;
    }

    /** Two notes sung legato (the phase goes on): f1 from t0 to tm, f2 from tm
        to t1, five harmonics, 5 ms fades at the ends. */
    static std::vector<float> legato (double f1, double f2, double t0, double tm, double t1, double seconds)
    {
        const double sr = music225::kRate;
        std::vector<float> s ((size_t) (seconds * sr), 0.0f);
        double phase = 0.0;
        for (size_t i = 0; i < s.size(); ++i)
        {
            const double t = (double) i / sr;
            if (t < t0 || t >= t1) continue;
            phase += 2.0 * juce::MathConstants<double>::pi * (t < tm ? f1 : f2) / sr;
            const double env = std::min ({ 1.0, (t - t0) / 0.005, (t1 - t) / 0.005 });
            double v = 0.0;
            for (int h = 1; h <= 5; ++h) v += 0.3 / h * std::sin (phase * h);
            s[i] = (float) (env * v);
        }
        return s;
    }

    /** The level of a frequency in a stretch (Goertzel), relative. */
    static double levelAt (const std::vector<float>& s, double rate, double hz, int64_t a, int64_t b)
    {
        const double w = 2.0 * juce::MathConstants<double>::pi * hz / rate, c = 2.0 * std::cos (w);
        double s1 = 0.0, s2 = 0.0;
        for (int64_t i = a; i < b && i < (int64_t) s.size(); ++i)
        {
            const double s0 = (double) s[(size_t) i] + c * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        return std::sqrt (std::max (0.0, s1 * s1 + s2 * s2 - c * s1 * s2)) / std::max<int64_t> (1, b - a);
    }
}

static void testMusicEnginesSynth227c()
{
    using namespace music227;
    using sc::pitchfix::Method;

    // ---- The vibrato's strength: 0..1 of the measured wobble kept ----
    auto vib = toneAt (452.0, 0.2, 1.4, 1.6, 30.0);
    const auto vm = sc::pitchfix::measure (music225::source (vib), 0.2, 1.4, 452.0);
    {
        auto cents = [] (const sc::pitchfix::Curve& c)
        {
            std::vector<double> v;
            for (float f : c.hz) if (f > 0.0f) v.push_back (1200.0 * std::log2 (f / 440.0));
            std::sort (v.begin(), v.end());
            return v.empty() ? 0.0 : v[v.size() * 9 / 10] - v[v.size() / 10];
        };
        const auto t0 = sc::pitchfix::flatTarget (vm, 440.0, 0.0), t5 = sc::pitchfix::flatTarget (vm, 440.0, 0.5),
                   t1 = sc::pitchfix::flatTarget (vm, 440.0, 1.0);
        const double c0 = cents (t0), c5 = cents (t5), c1 = cents (t1);
        CHECK (c0 < 1e-6 && c1 > 30.0 && std::abs (c5 - 0.5 * c1) < 0.05 * c1
                   && std::abs (sc::pitchfix::median (t5) - 440.0) < 0.5,
               "#227c: Vibrato 0 % flat, 50 % half the wobble, 100 % all of it (" + juce::String (c0, 1) + ", "
                   + juce::String (c5, 1) + ", " + juce::String (c1, 1) + " cents)");
    }

    // ---- The engines: the pitch moved, the rest of the sound left as it was ----
    // A tone before (left alone), a silence, then the note sung sharp.
    std::vector<float> audio ((size_t) (2.2 * music225::kRate), 0.0f);
    {
        const auto before = toneAt (330.0, 0.05, 0.45, 2.2);
        const auto sharp = toneAt (452.0, 0.7, 1.7, 2.2);
        for (size_t i = 0; i < audio.size(); ++i) audio[i] = before[i] + sharp[i];
    }
    const auto measured = sc::pitchfix::measure (music225::source (audio), 0.7, 1.7, 452.0);
    const auto target = sc::pitchfix::flatTarget (measured, 440.0, 0.0);
    const double regionStart = 0.4;   // the region holds the end of the first tone
    const auto stretches = sc::pitchfix::correctedStretches ((int64_t) ((2.0 - regionStart) * music225::kRate), music225::kRate,
                                                             regionStart, measured, target);
    CHECK (stretches.size() == 1 && stretches[0].first > (int64_t) (0.25 * music225::kRate)
               && stretches[0].second < (int64_t) (1.35 * music225::kRate),
           "#227c: one corrected stretch, within the note");
    for (const auto method : { Method::soundTouch, Method::psola })
    {
        const char* name = method == Method::psola ? "PSOLA" : "SoundTouch";
        std::vector<std::vector<float>> region { std::vector<float> (audio.begin() + (long) (regionStart * music225::kRate),
                                                                     audio.begin() + (long) (2.0 * music225::kRate)) };
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        sc::pitchfix::correct (region, music225::kRate, regionStart, measured, target, 0.015, method);
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        auto out = audio;
        std::copy (region[0].begin(), region[0].end(), out.begin() + (long) (regionStart * music225::kRate));
        const double m1 = sc::pitchfix::median (sc::pitchfix::measure (music225::source (out), 0.8, 1.6, 440.0));
        CHECK (std::abs (m1 - 440.0) < 1.5, juce::String ("#227c: ") + name + " moves the note to 440 Hz: " + juce::String (m1, 2));
        const double lv = 20.0 * std::log10 (rms (out, 0.8, 1.6) / std::max (1e-12, rms (audio, 0.8, 1.6)));
        CHECK (std::abs (lv) < 1.0, juce::String ("#227c: ") + name + ": the level stays (" + juce::String (lv, 2) + " dB)");
        // Outside the stretch and the 0.1 s it may fade in over, the samples are the same.
        const int64_t pad = (int64_t) (0.1 * music225::kRate);
        const int64_t a = (int64_t) (regionStart * music225::kRate) + stretches[0].first - pad;
        const int64_t b = (int64_t) (regionStart * music225::kRate) + stretches[0].second + pad;
        bool same = true;
        for (int64_t i = 0; i < (int64_t) out.size(); ++i)
            if ((i < a || i >= b) && out[(size_t) i] != audio[(size_t) i]) same = false;
        CHECK (same, juce::String ("#227c: ") + name + ": the sound outside the corrected stretch is untouched");
        // No click: the roughest 2 ms stay near a clean tone's (a clean 440 Hz tone of the same make).
        const auto clean = toneAt (440.0, 0.7, 1.7, 2.2);
        const double rOut = music227c::roughness (out, 0.72, 1.68), rClean = music227c::roughness (clean, 0.72, 1.68);
        if (music227c::verbose())
            std::cout << "    " << name << ": " << juce::String (ms, 1) << " ms, median " << m1 << " Hz, roughness "
                      << rOut << " (clean tone " << rClean << ")" << std::endl;
        CHECK (rOut < 1.6 * rClean, juce::String ("#227c: ") + name + ": no click (roughness " + juce::String (rOut, 4)
                                        + ", a clean tone " + juce::String (rClean, 4) + ")");
    }
    // Two legato notes corrected one after the other, as Apply does (each note's
    // region 0.15 s wider than it): no click where they meet.
    {
        const double b4 = sc::music::midiToHz (71);
        const auto sung = music227c::legato (452.0, b4 * std::pow (2.0, 40.0 / 1200.0), 0.3, 1.0, 1.7, 2.0);
        const auto clean = music227c::legato (440.0, b4, 0.3, 1.0, 1.7, 2.0);
        const double rClean = music227c::roughness (clean, 0.4, 1.6);
        for (const auto method : { Method::soundTouch, Method::psola })
        {
            auto out = sung;
            const struct { double t0, t1, ref, want; } notes[] = { { 0.3, 1.0, 452.0, 440.0 },
                                                                   { 1.0, 1.7, b4 * std::pow (2.0, 40.0 / 1200.0), b4 } };
            for (const auto& n : notes)
            {
                const auto m = sc::pitchfix::measure (music225::source (out), n.t0, n.t1, n.ref);
                const int64_t a0 = (int64_t) std::floor ((n.t0 - 0.15) * music225::kRate);
                const int64_t a1 = std::min<int64_t> ((int64_t) out.size(), (int64_t) std::ceil ((n.t1 + 0.15) * music225::kRate));
                std::vector<std::vector<float>> region { std::vector<float> (out.begin() + (long) a0, out.begin() + (long) a1) };
                sc::pitchfix::correct (region, music225::kRate, (double) a0 / music225::kRate, m,
                                       sc::pitchfix::flatTarget (m, n.want, 0.0), 0.015, method);
                std::copy (region[0].begin(), region[0].end(), out.begin() + (long) a0);
            }
            const double m1 = sc::pitchfix::median (sc::pitchfix::measure (music225::source (out), 0.4, 0.9, 440.0));
            const double m2 = sc::pitchfix::median (sc::pitchfix::measure (music225::source (out), 1.1, 1.6, b4));
            const double r = music227c::roughness (out, 0.4, 1.6);
            const char* name = method == Method::psola ? "PSOLA" : "SoundTouch";
            if (music227c::verbose())
                std::cout << "    legato " << name << ": " << m1 << " Hz, " << m2 << " Hz, roughness " << r << " (clean " << rClean
                          << ")" << std::endl;
            CHECK (std::abs (m1 - 440.0) < 2.0 && std::abs (m2 - b4) < 2.5 && r < 1.6 * rClean,
                   juce::String ("#227c: ") + name + ": two legato notes corrected, no click between them ("
                       + juce::String (m1, 1) + " Hz, " + juce::String (m2, 1) + " Hz, roughness " + juce::String (r, 4) + " / "
                       + juce::String (rClean, 4) + ")");
        }
    }

    // The vibrato flattened by either engine, at the right time.
    for (const auto method : { Method::soundTouch, Method::psola })
    {
        std::vector<std::vector<float>> c { std::vector<float> (vib.begin() + (long) (0.05 * music225::kRate),
                                                                vib.begin() + (long) (1.55 * music225::kRate)) };
        sc::pitchfix::correct (c, music225::kRate, 0.05, vm, sc::pitchfix::flatTarget (vm, 440.0, 0.0), 0.015, method);
        auto o = vib;
        std::copy (c[0].begin(), c[0].end(), o.begin() + (long) (0.05 * music225::kRate));
        const auto om = sc::pitchfix::measure (music225::source (o), 0.3, 1.3, 440.0);
        const double med = sc::pitchfix::median (om), sp = spread (om, 0.35, 1.25), vs = spread (vm, 0.35, 1.25);
        CHECK (std::abs (med - 440.0) < 2.0 && sp < 0.35 * vs,
               juce::String ("#227c: ") + (method == Method::psola ? "PSOLA" : "SoundTouch") + " flattens the vibrato: median "
                   + juce::String (med, 2) + " Hz, spread " + juce::String (sp, 1) + " of " + juce::String (vs, 1) + " Hz");
    }

    // ---- The synthesizer ----
    {
        using namespace sc::music;
        namespace syn = sc::music::synth;
        CHECK (syn::voiceFor (0) == syn::Voice::piano && syn::voiceFor (19) == syn::Voice::organ
                   && syn::voiceFor (33) == syn::Voice::bass && syn::voiceFor (40) == syn::Voice::strings
                   && syn::voiceFor (56) == syn::Voice::brass && syn::voiceFor (73) == syn::Voice::flute,
               "#227c: General MIDI families to voices");
        Sheet s;
        s.tempo.bpm = 120.0;   // a quarter = 0.5 s
        s.tempo.firstBar = 0.0;
        s.analysis.roundTo = 16;   // a 16th = 0.125 s
        s.add ({ 0, 0.13, 0.99, 60, 0.0, 0.0f, 0 });
        auto played = syn::playedNotes (s);
        CHECK (played.size() == 1 && std::abs (played[0].start - 0.125) < 1e-9 && std::abs (played[0].end - 1.0) < 1e-9
                   && std::abs (played[0].hz - midiToHz (60)) < 1e-6,
               "#227c: notes played as written: rounded to Round to");
        std::vector<float> pcm;
        syn::render (s, 0.0, 2.0, 32000.0, pcm);
        const double c4 = music227c::levelAt (pcm, 32000.0, midiToHz (60), 4800, 28000);
        const double cs4 = music227c::levelAt (pcm, 32000.0, midiToHz (61), 4800, 28000);
        float peak = 0.0f;
        for (float v : pcm) peak = std::max (peak, std::abs (v));
        bool silentBefore = true;
        for (int i = 0; i < 3900; ++i) silentBefore = silentBefore && pcm[(size_t) i] == 0.0f;
        CHECK (pcm.size() == 64000 && c4 > 10.0 * cs4 && peak > 0.05f && peak <= 0.9f && silentBefore,
               "#227c: a piano C4 from 0.125 s (" + juce::String (c4 / std::max (1e-12, cs4), 1) + "x its neighbour, peak "
                   + juce::String (peak, 3) + ")");
        s.display.transpose = 2;
        s.ensureParts (1);
        s.parts[0].program = 40;   // violin: strings
        played = syn::playedNotes (s);
        syn::render (s, 0.0, 2.0, 32000.0, pcm);
        CHECK (played[0].voice == syn::Voice::strings && music227c::levelAt (pcm, 32000.0, midiToHz (62), 8000, 28000)
                   > 10.0 * music227c::levelAt (pcm, 32000.0, midiToHz (60), 8000, 28000),
               "#227c: the written pitch (Transpose +2: D4), the track's instrument");
        // Loud chords are scaled down, nothing clips.
        Sheet chord;
        for (int m = 48; m < 72; ++m) chord.add ({ 0, 0.0, 1.0, m, 0.0, 0.0f, 0 });
        syn::render (chord, 0.0, 1.5, 32000.0, pcm);
        peak = 0.0f;
        for (float v : pcm) peak = std::max (peak, std::abs (v));
        CHECK (peak <= 0.9f + 1e-6f && peak > 0.5f, "#227c: 24 notes at once peak at " + juce::String (peak, 3));
    }

    // ---- The page's hits: its texts, and where the playhead goes ----
    {
        using namespace sc::music;
        namespace md = sc::music::draw;
        Sheet s;
        s.tempo.bpm = 60.0;
        s.tempo.firstBar = 0.0;
        const int a = s.add ({ 0, 0.0, 1.0, 60, 0.0, 0.0f, 0 });
        s.add ({ 0, 4.0, 5.0, 64, 0.0, 0.0f, 0 });
        s.find (a)->text = "Hey";
        s.ensureParts (1);
        s.parts[0].name = "Voice";
        auto parts = buildParts (s);
        md::Header h;
        h.title = "Song";
        h.artist = "Someone";
        h.text = "Line one\nLine two";
        h.subtitle = "Tempo 60 bpm";
        juce::Image img (juce::Image::RGB, 900, 400, true);
        juce::Graphics g (img);
        md::Hits hits;
        md::drawPage (g, parts, 900.0f, 8.0f, h, md::Style::page(), &hits);
        juce::StringArray kinds;
        for (const auto& t : hits.texts) kinds.add (juce::String ((int) t.kind) + ":" + juce::String (t.id));
        const auto* title = hits.textAt (hits.texts.empty() ? juce::Point<float>() : hits.texts.front().box.getCentre());
        CHECK (kinds.contains ("0:0") && kinds.contains ("1:0") && kinds.contains ("2:0") && kinds.contains ("4:" + juce::String (a))
                   && title != nullptr && title->kind == md::TextHit::Kind::title,
               "#227c: the page's texts are where they are drawn: " + kinds.joinIntoString (" "));
        const BarMap map (s.tempo);
        const auto in = hits.timeLines (4.5, map), out = hits.timeLines (100.0, map);
        bool inBar = false;
        for (const auto& b : hits.bars)
            if (b.bar == 1 && ! in.empty()) inBar = in.front().getStartX() > b.box.getX() && in.front().getStartX() < b.box.getRight();
        CHECK (in.size() == 1 && out.empty() && inBar, "#227c: the playhead's line in bar 2 at 4.5 s, none past the music");
    }
}

static void testMusicPanel227c()
{
    using namespace music227;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("music227c.recent");
    store.deleteFile();
    // An older Keep Vibrato setting reads as a 100 % Vibrato.
    {
        juce::PropertiesFile::Options o;
        juce::PropertiesFile pf (store, o);
        pf.setValue ("music_autotune", "{\"keepVibrato\": true, \"strength\": 1.0}");
        pf.saveIfNeeded();
    }
    const juce::File mono = makeTempFile ("music227c.wav");
    const auto tone = toneAt (440.0, 0.3, 1.3, 1.8);
    writeWav (mono, 1, kRate, (int64_t) tone.size(), [&tone] (int, int64_t n, double) { return tone[(size_t) n]; });
    {
        Application app (store);
        CHECK (std::abs (app.autotune.vibrato - 1.0) < 1e-9, "#227c: an older Keep Vibrato is a 100 % Vibrato");
        CHECK (app.openFile (mono), "#227c: open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "music227c"));
        win->setSize (1300, 900);
        win->setPanelVisible ("musicsheet", true);
        auto* panel = dynamic_cast<MusicSheetPanel*> (win->panelForId ("musicsheet"));
        CHECK (panel != nullptr, "#227c: the panel");
        if (panel == nullptr) { win.reset(); return; }
        panel->setSize (900, 760);
        auto* sheet = app.musicSheet();
        sheet->notes.clear();
        sheet->tempo.bpm = 120.0;
        sheet->tempo.firstBar = 0.0;
        const int n1 = sheet->add ({ 0, 0.25, 0.5, 69, 0.0, 0.0f });
        const int n2 = sheet->add ({ 0, 0.5, 1.0, 72, 0.0, 0.0f });
        sheet->find (n1)->text = "la";
        app.musicSheetChanged();
        panel->resized();
        auto& view = panel->sheetView();

        // The buttons: Add Note, no Delete; the play button over the page.
        CHECK (panel->addButton().getButtonText() == "Add Note" && panel->findChildWithID ("music-delete") == nullptr
                   && panel->playButton().isVisible() && panel->playButton().isEnabled(),
               "#227c: Add Note, no Delete button, the play button");

        // ---- Configure Sheet... from the sheet's right-click menu ----
        CHECK (hasItem (view.menuAt ({ 5.0f, 5.0f }), "Configure Sheet..."), "#227c: the sheet's menu: Configure Sheet...");
        MusicSheetConfigView::answerForTests = [] (MusicSheetConfigView& v)
        {
            v.titleEditor().setText ("Little Song", false);
            v.artistEditor().setText ("Someone", false);
            v.textEditor().setText ("Verse", false);
            v.transposeCombo().setSelectedId (2 + 25, juce::dontSendNotification);
            v.spellingCombo().setSelectedId (2, juce::dontSendNotification);
            v.partNameEditor().setText ("Voice", false);
            v.instrumentCombo().setSelectedId (41, juce::dontSendNotification);   // 41 Violin
            music227c::writePng (v.createComponentSnapshot (v.getLocalBounds()), "configure-sheet");
            v.accept();
        };
        panel->showConfigureSheet();
        MusicSheetConfigView::answerForTests = nullptr;
        CHECK (sheet->info.title == "Little Song" && sheet->info.artist == "Someone" && sheet->info.text == "Verse"
                   && sheet->display.transpose == 2 && sheet->display.spelling == sc::music::Spelling::flats
                   && sheet->parts[0].name == "Voice" && sheet->parts[0].program == 40,
               "#227c: Configure Sheet writes the texts, Transpose, Accidentals, the track's name and instrument");
        CHECK (panel->pageTitle() == "Little Song" && panel->pageHeader().artist == "Someone",
               "#227c: the texts on the sheet");
        MusicSheetConfigView::answerForTests = [] (MusicSheetConfigView& v) { v.titleEditor().setText ("Other", false); v.cancel(); };
        panel->showConfigureSheet();
        MusicSheetConfigView::answerForTests = nullptr;
        CHECK (sheet->info.title == "Little Song", "#227c: Cancel changes nothing");
        CHECK (app.recentStore->getValue ("music_settings").contains ("transpose"), "#227c: the display settings remembered");
        // Back to sounding = written, for the checks below.
        {
            MusicSheetConfigView v (app);
            v.transposeCombo().setSelectedId (25, juce::dontSendNotification);
            v.accept();
        }
        panel->refresh();

        // ---- A text edited in place: click it, then click it again slowly ----
        const auto& texts = view.hits().texts;
        auto find = [&texts] (sc::music::draw::TextHit::Kind k) -> std::optional<sc::music::draw::TextHit>
        {
            for (const auto& t : texts) if (t.kind == k) return t;
            return std::nullopt;
        };
        const auto titleHit = find (sc::music::draw::TextHit::Kind::title);
        CHECK (titleHit.has_value(), "#227c: the title on the page");
        if (titleHit)
        {
            const auto p = titleHit->box.getCentre();
            music225::click (view, p);
            CHECK (view.pickedText() != nullptr && ! view.isEditPending() && ! view.isEditingText(), "#227c: a first click picks it");
            view.mouseDoubleClick (music225::mouseAt (view, p, p, false, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 2));
            CHECK (! view.isEditPending() && ! view.isEditingText(), "#227c: a double-click does not edit");
            music225::click (view, p);
            CHECK (view.isEditPending() && ! view.isEditingText(), "#227c: a second slow click waits for the double-click delay");
            view.firePendingEdit();
            CHECK (view.isEditingText() && view.textEditor() != nullptr && view.textEditor()->getText() == "Little Song",
                   "#227c: then the title opens for editing");
            music227c::writePng (view.createComponentSnapshot (view.getLocalBounds()), "title-editing");
            if (auto* ed = view.textEditor())
            {
                ed->setText ("New Title", false);
                view.commitTextEdit();
            }
            CHECK (sheet->info.title == "New Title" && ! view.isEditingText(), "#227c: Enter keeps the new title");
        }
        // The lyric and the track's name; Esc cancels.
        if (const auto lyricHit = find (sc::music::draw::TextHit::Kind::lyric))
        {
            CHECK (lyricHit->id == n1 && view.beginTextEdit (*lyricHit) && view.textEditor()->getText() == "la", "#227c: the lyric in place");
            view.textEditor()->setText ("lo", false);
            view.commitTextEdit();
            CHECK (sheet->find (n1)->text == "lo", "#227c: the lyric edited on the sheet");
        }
        else
            CHECK (false, "#227c: the lyric on the page");
        if (const auto nameHit = find (sc::music::draw::TextHit::Kind::artist))
        {
            view.beginTextEdit (*nameHit);
            view.textEditor()->setText ("Nobody", false);
            view.cancelTextEdit();
            CHECK (sheet->info.artist == "Someone", "#227c: Esc leaves the artist as it was");
        }

        // ---- The red playhead on the page ----
        app.setPlayhead (0.7);
        CHECK (std::abs (panel->playheadTime() - 0.7) < 1e-9 && view.playheadLines().size() == 1,
               "#227c: the playhead on the page follows the app's");
        music227c::writePng (view.createComponentSnapshot (view.getLocalBounds()), "playhead");
        music227c::writePng (panel->createComponentSnapshot (panel->getLocalBounds()), "panel");
        if (auto* track = win->musicTrackView(); track != nullptr && ! app.musicView.track)
        {
            panel->runMenuItem (MusicSheetPanel::ViewTrack);
            win->applyTimeWindow (0.0, 1.8);
            music227c::writePng (track->createComponentSnapshot (track->getLocalBounds()), "track");
            panel->runMenuItem (MusicSheetPanel::ViewTrack);
        }

        // ---- Add Note from a spectral selection ----
        app.doc()->spectralSel.addRect (0.6, 1.1, 400.0, 480.0, false, true);
        const size_t before = sheet->notes.size();
        panel->addNote();
        const auto* added = sheet->find (app.musicSelectedNote);
        CHECK (sheet->notes.size() == before + 1 && added != nullptr && added->midi == 69
                   && std::abs (added->start - 0.6) < 0.02 && std::abs (added->end - 1.1) < 0.02,
               "#227c: Add Note from the spectral selection: " + panel->statusText());
        // The spectrogram's right-click menu: Add Note from Selection / Delete Note.
        CHECK (app.musicOverlayShown(), "#227c: the notes over the spectrogram");
        {
            const auto m = SpectralView::contextMenuFor (app, 0.8, 440.0, false, 2048, { 1024, 2048, 4096 }, -1, -1);
            bool del = false;
            for (juce::PopupMenu::MenuItemIterator it (m, true); it.next();)
                if (it.getItem().text == "Delete Note") del = it.getItem().isEnabled;
            CHECK (hasItem (m, "Add Note from Selection") && del, "#227c: the spectrogram's menu: Add Note from Selection, Delete Note");
        }
        app.doc()->spectralSel.clear();
        {
            const auto m = SpectralView::contextMenuFor (app, 0.8, 440.0, false, 2048, { 1024, 2048, 4096 }, -1, -1);
            CHECK (hasItem (m, "Add Note Here"), "#227c: without a spectral selection: Add Note Here");
        }
        const int here = app.addMusicNoteAt (1.4, 523.0);
        CHECK (sheet->find (here) != nullptr && sheet->find (here)->midi == 72 && std::abs (sheet->find (here)->start - 1.375) < 1e-9
                   && std::abs (sheet->find (here)->length() - 0.5) < 1e-9,
               "#227c: Add Note Here: C5, its start on the grid, one beat long");
        app.deleteMusicNotes();
        CHECK (sheet->find (here) == nullptr, "#227c: Delete Note");

        // ---- The Autotune's Vibrato and engine, in its row and remembered ----
        sheet->find (n2)->midi = 69;
        app.musicSheetChanged();
        CHECK (panel->startAutotune() && panel->vibratoEditor().isVisible() && panel->engineCombo().isVisible()
                   && panel->vibratoEditor().getText() == "100" && panel->engineCombo().getSelectedId() == 1,
               "#227c: Vibrato (100 % from the older setting) and the engine (SoundTouch) in the Autotune row");
        panel->vibratoEditor().setText ("40", false);
        panel->commitEdits();
        panel->engineCombo().setSelectedId (2, juce::sendNotificationSync);
        CHECK (std::abs (app.autotune.vibrato - 0.4) < 1e-9 && app.autotune.method == sc::pitchfix::Method::psola
                   && app.recentStore->getValue ("music_autotune").contains ("\"vibrato\""),
               "#227c: Vibrato 40 %, PSOLA, remembered");
        panel->cancelAutotune();

        // ---- The notes played ----
        const bool started = app.startMusicPlayback();
        CHECK (started && app.musicPlaybackActive() && app.audioEngine().hasSoloAudio() && app.audioEngine().isPlaying()
                   && panel->playButton().getToggleState(),
               "#227c: Play Notes: the synthesizer through the engine, the button lit");
        app.audioEngine().pause();   // Space
        app.updateMusicPlayback();
        CHECK (! app.musicPlaybackActive() && ! app.audioEngine().hasSoloAudio() && ! panel->playButton().getToggleState(),
               "#227c: the transport stopped: the playback ends, the file plays again");
        panel->togglePlayNotes();
        CHECK (app.musicPlaybackActive(), "#227c: the play button starts it");
        panel->togglePlayNotes();
        CHECK (! app.musicPlaybackActive() && ! app.audioEngine().isPlaying(), "#227c: and stops it");
        sheet->notes.clear();
        app.musicSheetChanged();
        juce::String err;
        CHECK (! app.startMusicPlayback (&err) && err.isNotEmpty() && ! panel->playButton().isEnabled(),
               "#227c: no notes, nothing to play: " + err);

        win->setPanelVisible ("musicsheet", false);
        win.reset();
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#227c: no JUCE assertion");
    mono.deleteFile();
    store.deleteFile();
}
