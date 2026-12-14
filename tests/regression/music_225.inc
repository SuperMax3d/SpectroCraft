// Issue #225: the Music Sheet panel. Notes found in the audio (or added by
// hand) are written on a staff: sc::music (include/MusicSheet.h: the model,
// the tempo map, the detection, the score) and sc::music::draw
// (include/MusicNotation.h: the page, the track, the spectrogram's overlay);
// the panel is include/MusicSheetPanel.h, the dedicated track
// include/MusicTrack.h. Included by tests/UnitTests.cpp; uses its helpers
// (CHECK, writeWav, makeTempFile, scAssertCounter...).
// SC_MUSIC225_SNAPSHOT=<folder> writes pictures of the page, the track and
// the spectrogram.

namespace music225
{
    constexpr double kRate = 44100.0;

    struct Tone { double t0, t1; int midi; double amp; };

    // A note: five harmonics (1/h), 5 ms fades.
    static float sampleAt (const std::vector<Tone>& tones, int64_t n)
    {
        const double t = (double) n / kRate;
        double v = 0.0;
        for (const auto& tn : tones)
        {
            if (t < tn.t0 || t >= tn.t1) continue;
            const double f0 = sc::music::midiToHz (tn.midi);
            const double env = std::min ({ 1.0, (t - tn.t0) / 0.005, (tn.t1 - t) / 0.005 });
            for (int h = 1; h <= 5; ++h)
                v += tn.amp * env / h * std::sin (2.0 * juce::MathConstants<double>::pi * f0 * h * (t - tn.t0));
        }
        return (float) v;
    }

    static std::vector<float> render (const std::vector<Tone>& tones, double seconds)
    {
        std::vector<float> s ((size_t) (seconds * kRate));
        for (size_t i = 0; i < s.size(); ++i) s[i] = sampleAt (tones, (int64_t) i);
        return s;
    }

    static sc::music::Source source (const std::vector<float>& s)
    {
        sc::music::Source src;
        src.sampleRate = kRate;
        src.numSamples = (int64_t) s.size();
        src.read = [&s] (int64_t start, int n, float* out)
        {
            for (int i = 0; i < n; ++i)
            {
                const int64_t k = start + i;
                out[i] = (k >= 0 && k < (int64_t) s.size()) ? s[(size_t) k] : 0.0f;
            }
        };
        return src;
    }

    static const std::vector<Tone>& melody()
    {
        static const std::vector<Tone> m { { 0.20, 0.70, 60, 0.3 }, { 0.70, 1.20, 64, 0.3 },
                                           { 1.20, 1.70, 67, 0.3 }, { 1.90, 2.40, 72, 0.3 } };
        return m;
    }

    static juce::String describe (const std::vector<sc::music::Note>& notes)
    {
        juce::StringArray a;
        for (const auto& n : notes)
            a.add (sc::music::noteName (n.midi) + " " + juce::String (n.start, 3) + "-" + juce::String (n.end, 3));
        return a.joinIntoString (", ");
    }

    static juce::MouseEvent mouseAt (juce::Component& on, juce::Point<float> p, juce::Point<float> down, bool dragged,
                                     juce::ModifierKeys mods = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                     int clicks = 1)
    {
        const auto now = juce::Time::getCurrentTime();
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                 &on, &on, now, down, now, clicks, dragged);
    }

    static void click (juce::Component& c, juce::Point<float> p)
    {
        c.mouseDown (mouseAt (c, p, p, false));
        c.mouseUp (mouseAt (c, p, p, false));
    }

    // Equal but for the metadata's rounding (times kept to the nanosecond).
    static bool nearlySame (const sc::music::Sheet& a, const sc::music::Sheet& b)
    {
        auto close = [] (double x, double y, double tol) { return std::abs (x - y) <= tol; };
        if (a.notes.size() != b.notes.size() || a.nextId != b.nextId || ! (a.analysis == b.analysis)
            || ! (a.display == b.display) || a.tempo.beatsPerBar != b.tempo.beatsPerBar || a.tempo.beatUnit != b.tempo.beatUnit
            || ! close (a.tempo.bpm, b.tempo.bpm, 1e-6) || ! close (a.tempo.firstBar, b.tempo.firstBar, 1e-6)
            || a.tempo.anchors.size() != b.tempo.anchors.size())
            return false;
        for (size_t i = 0; i < a.tempo.anchors.size(); ++i)
            if (a.tempo.anchors[i].first != b.tempo.anchors[i].first
                || ! close (a.tempo.anchors[i].second, b.tempo.anchors[i].second, 1e-6))
                return false;
        for (size_t i = 0; i < a.notes.size(); ++i)
        {
            const auto& x = a.notes[i];
            const auto& y = b.notes[i];
            if (x.id != y.id || x.midi != y.midi || ! close (x.start, y.start, 1e-6) || ! close (x.end, y.end, 1e-6)
                || ! close (x.hz, y.hz, 1e-3) || ! close (x.levelDb, y.levelDb, 1e-3))
                return false;
        }
        return true;
    }

    static juce::File snapshotDir()
    {
        const auto s = juce::SystemStats::getEnvironmentVariable ("SC_MUSIC225_SNAPSHOT", {});
        if (s.isEmpty()) return {};
        juce::File d (s);
        d.createDirectory();
        return d;
    }

    static void snapshot (juce::Component& c, const juce::String& name)
    {
        const auto dir = snapshotDir();
        if (dir == juce::File() || c.getWidth() <= 0 || c.getHeight() <= 0) return;
        const auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f);
        juce::FileOutputStream os (dir.getChildFile (name + ".png"));
        os.setPosition (0);
        os.truncate();
        juce::PNGImageFormat().writeImageToStream (img, os);
    }
}

static void testMusicModel225()
{
    using namespace sc::music;
    // Names.
    CHECK (noteName (60) == "C4" && noteName (61) == "C#4" && noteName (61, Spelling::flats) == "Db4"
               && noteName (69) == "A4" && noteName (21) == "A0" && noteName (11) == "B-1",
           "#225: note names, sharps and flats");
    int m = 0;
    CHECK (parseNoteName ("Bb3", m) && m == 58 && parseNoteName ("c#4", m) && m == 61 && parseNoteName ("60", m) && m == 60
               && parseNoteName (" G-1 ", m) && m == 7 && ! parseNoteName ("H2", m) && ! parseNoteName ("C", m)
               && ! parseNoteName ("C99", m),
           "#225: typed note names");
    CHECK (spell (64, Spelling::sharps).step == 30 && naturalMidi (30) == 64 && spell (61, Spelling::sharps).alter == 1
               && spell (61, Spelling::flats).step == 29 && spell (61, Spelling::flats).alter == -1 && naturalMidi (28) == 60,
           "#225: diatonic steps (E4 = 30) and alterations");
    CHECK (std::abs (midiToHz (69) - 440.0) < 1e-9 && std::abs (hzToMidi (261.6256) - 60.0) < 1e-3, "#225: pitch <-> Hz");

    // The tempo map: 120 bpm, 4/4, bar 1 at 1 s.
    Tempo t;
    t.bpm = 120.0;
    t.firstBar = 1.0;
    {
        const BarMap map (t);
        CHECK (std::abs (map.timeOfBar (0) - 1.0) < 1e-9 && std::abs (map.timeOfBar (2) - 5.0) < 1e-9
                   && std::abs (map.barAt (3.0) - 1.0) < 1e-9 && std::abs (map.quarterAt (1.5) - 1.0) < 1e-9
                   && std::abs (map.timeOfBar (-1) + 1.0) < 1e-9,
               "#225: bars from the tempo");
    }
    // Bar 5 (index 4) moved to 10 s: bars 1-5 share 9 s, later bars keep that length.
    moveBarLine (t, 4, 10.0);
    {
        const BarMap map (t);
        CHECK (t.anchors.size() == 1 && std::abs (map.timeOfBar (4) - 10.0) < 1e-9
                   && std::abs (map.timeOfBar (2) - 5.5) < 1e-9 && std::abs (map.timeOfBar (5) - 12.25) < 1e-9
                   && std::abs (map.barAt (12.25) - 5.0) < 1e-9,
               "#225: a bar line moved by hand remaps the bars around it");
    }
    moveBarLine (t, 2, 4.0);   // a second anchor between
    {
        const BarMap map (t);
        CHECK (t.anchors.size() == 2 && std::abs (map.timeOfBar (2) - 4.0) < 1e-9 && std::abs (map.timeOfBar (3) - 7.0) < 1e-9,
               "#225: two anchors");
    }
    moveBarLine (t, 2, 11.0);   // past bar 5's anchor: that one goes
    CHECK (t.anchors.size() == 1 && t.anchors[0].first == 2, "#225: an anchor that no longer increases is dropped");
    CHECK (removeBarAnchor (t, 2) && t.anchors.empty() && ! removeBarAnchor (t, 2), "#225: anchors removed");
    moveBarLine (t, 0, 0.5);
    CHECK (std::abs (t.firstBar - 0.5) < 1e-12, "#225: bar 1's line is the first bar's start");

    // The sheet as JSON.
    Sheet s;
    s.add ({ 0, 0.5, 1.0, 60, 261.0, -12.0f });
    s.add ({ 0, 0.1, 0.4, 67, 0.0, -20.0f });
    s.analysis.fMin = 80.0;
    s.analysis.autoRange = false;
    s.analysis.roundTo = 8;
    s.analysis.maxNotes = 3;
    s.tempo.bpm = 96.5;
    s.tempo.beatsPerBar = 3;
    s.tempo.anchors = { { 4, 12.0 } };
    s.display.transpose = -3;
    s.display.clef = Clef::bass;
    s.display.spelling = Spelling::flats;
    s.info.artist = "Someone";
    s.parts[0].program = 73;
    CHECK (s.notes.size() == 2 && s.notes[0].midi == 67 && s.notes[1].id == 1 && s.notes[0].id == 2, "#225: notes kept in order, ids");
    Sheet back;
    const auto json = juce::JSON::toString (s.toVar());
    CHECK (Sheet::fromVar (juce::JSON::parse (json), back) && back == s, "#225: JSON round trip: " + json);
    CHECK (! Sheet::fromVar (juce::var ("x"), back) && back == s, "#225: not a sheet: unchanged");
    CHECK (Sheet().isDefault() && ! s.isDefault(), "#225: a default sheet is not saved");
    {
        Sheet r = s;
        r.replaceRange (0.0, 0.45, { Note { 0, 0.2, 0.3, 50, 0.0, 0.0f } });
        CHECK (r.notes.size() == 2 && r.notes[0].midi == 50 && r.notes[1].midi == 60 && r.notes[0].id == 3,
               "#225: Detect replaces the notes that start in its range");
    }

    // Note values.
    auto vals = [] (double q, double g)
    {
        juce::StringArray a;
        for (const auto& [v, d] : splitValues (q, g)) a.add (juce::String (v) + (d ? "." : ""));
        return a.joinIntoString (" ");
    };
    CHECK (vals (3.0, 0.25) == "2." && vals (1.25, 0.25) == "4 16" && vals (0.75, 0.25) == "8." && vals (4.0, 0.25) == "1"
               && vals (0.375, 0.125) == "16." && vals (0.625, 0.125) == "8 32" && vals (3.5, 0.5) == "2. 8",
           "#225: durations in standard values: " + vals (3.0, 0.25) + " | " + vals (1.25, 0.25) + " | " + vals (0.625, 0.125)
               + " | " + vals (3.5, 0.5));
    CHECK (autoClef ({ 40, 43, 45 }) == Clef::bass && autoClef ({ 60, 64, 67 }) == Clef::treble
               && autoClef ({ 36, 40, 43, 72, 76, 79 }) == Clef::grand && autoClef ({}) == Clef::treble,
           "#225: Auto clef");

    // The score: 60 bpm in 4/4, a quarter note = 1 s.
    Sheet sc;
    sc.tempo.bpm = 60.0;
    sc.add ({ 0, 0.0, 1.0, 60, 0.0, 0.0f });    // C4 quarter
    sc.add ({ 0, 1.0, 2.5, 66, 0.0, 0.0f });    // F#4 dotted quarter
    sc.add ({ 0, 2.5, 3.0, 66, 0.0, 0.0f });    // F#4 eighth: no new sharp
    sc.add ({ 0, 3.0, 3.5, 65, 0.0, 0.0f });    // F4 eighth: a natural
    sc.add ({ 0, 4.0, 9.0, 72, 0.0, 0.0f });    // C5: a whole tied to a quarter
    sc.add ({ 0, 9.02, 9.97, 73, 0.0, 0.0f });  // C#5: rounds to beat 2 of bar 3
    {
        const auto score = buildScore (sc);
        CHECK (score.bars.size() == 3 && ! score.grand && score.clef == Clef::treble && score.quartersPerBar == 4.0,
               "#225: three bars, treble clef");
        juce::StringArray b0;
        for (const auto& e : score.bars[0].events)
        {
            juce::String x = e.rest ? "r" : noteName (e.notes.front().midi);
            x << e.value << (e.dotted ? "." : "");
            if (! e.rest && e.notes.front().accidental != 0) x << "(" << e.notes.front().accidental << ")";
            b0.add (x);
        }
        CHECK (b0.joinIntoString (" ") == "C44 F#44.(1) F#48 F48(2) r8", "#225: bar 1: " + b0.joinIntoString (" "));
        const auto& b1 = score.bars[1].events;
        const auto& b2 = score.bars[2].events;
        CHECK (b1.size() == 1 && b1[0].value == 1 && ! b1[0].rest && b1[0].notes[0].tieToNext && b1[0].notes[0].midi == 72,
               "#225: bar 2: a whole note tied over");
        CHECK (b2.size() >= 3 && b2[0].value == 4 && ! b2[0].notes[0].tieToNext && b2[0].notes[0].accidental == 0
                   && b2[1].notes.size() == 1 && b2[1].notes[0].midi == 73 && b2[1].notes[0].accidental == 1 && b2[2].rest,
               "#225: bar 3: the tied quarter, C#5 on beat 2, then rests");
    }
    // Transposed two semitones up: written a tone higher; Off rounds to 32nds.
    sc.display.transpose = 2;
    {
        const auto score = buildScore (sc);
        CHECK (score.bars[0].events[0].notes[0].midi == 62, "#225: the transpose changes the written notes only");
        CHECK (sc.notes[0].midi == 60, "#225: ...not the notes");
    }
    // A chord and a grand staff.
    Sheet ch;
    ch.tempo.bpm = 60.0;
    ch.display.clef = Clef::grand;
    for (int p : { 48, 55, 64, 67 }) ch.add ({ 0, 0.0, 2.0, p, 0.0, 0.0f });
    {
        const auto score = buildScore (ch);
        int top = 0, bottom = 0;
        for (const auto& e : score.bars[0].events)
            if (! e.rest) (e.staff == 0 ? top : bottom) += (int) e.notes.size();
        CHECK (score.grand && top == 2 && bottom == 2, "#225: a grand staff splits a chord at middle C");
    }
    // A whole empty bar is one whole rest; a pickup before bar 1 makes bar 0.
    Sheet pk;
    pk.tempo.bpm = 60.0;
    pk.tempo.firstBar = 1.0;
    pk.add ({ 0, 0.0, 1.0, 60, 0.0, 0.0f });
    pk.add ({ 0, 9.0, 10.0, 60, 0.0, 0.0f });
    {
        const auto score = buildScore (pk);
        CHECK (score.bars.size() == 4 && score.bars[0].bar == -1 && score.bars[2].events.size() == 1
                   && score.bars[2].events[0].wholeBarRest,
               "#225: a pickup bar, an empty bar's whole rest (" + juce::String ((int) score.bars.size()) + " bars)");
    }

    // The tempo from the notes: one every 0.5 s from 0.3 s (120 bpm).
    std::vector<Note> beats;
    for (int i = 0; i < 16; ++i) beats.push_back ({ i + 1, 0.3 + 0.5 * i, 0.3 + 0.5 * i + 0.25, 60, 0.0, 0.0f });
    double bpm = 0.0, first = 0.0;
    CHECK (estimateTempo (beats, 4, 4, bpm, first) && std::abs (bpm - 120.0) < 1.0 && std::abs (first - 0.3) < 0.02,
           "#225: tempo estimate " + juce::String (bpm) + " bpm, bar 1 at " + juce::String (first));
    CHECK (! estimateTempo ({ beats[0], beats[1] }, 4, 4, bpm, first), "#225: too few notes for a tempo");

    // Pictures of a busier sheet (SC_MUSIC225_SNAPSHOT): values, rests, ties,
    // chords, accidentals, ledger lines, a grand staff, flats, 3/4.
    if (const auto dir = music225::snapshotDir(); dir != juce::File())
    {
        Sheet b;
        b.tempo.bpm = 60.0;
        int t = 0;
        auto add = [&b] (double a, double e, int p) { b.add ({ 0, a, e, p, 0.0, 0.0f }); };
        add (0.0, 0.5, 60); add (0.5, 0.75, 62); add (0.75, 1.0, 63); add (1.0, 2.5, 65); add (2.5, 3.0, 67);
        add (3.0, 6.0, 70); add (6.0, 6.25, 81); add (6.25, 6.5, 84); add (6.5, 7.0, 86);
        add (8.0, 10.0, 60); add (8.0, 10.0, 64); add (8.0, 10.0, 67); add (10.0, 11.0, 71); add (10.0, 11.0, 72);
        add (11.5, 11.75, 57); add (11.75, 12.0, 55); add (12.0, 16.0, 76);
        juce::ignoreUnused (t);
        auto write = [&dir] (const juce::Image& img, const juce::String& name)
        {
            juce::FileOutputStream os (dir.getChildFile (name));
            os.setPosition (0);
            os.truncate();
            juce::PNGImageFormat().writeImageToStream (img, os);
        };
        write (draw::renderImage (buildScore (b), 1200, "Treble", "60 bpm, 4/4"), "busy-treble.png");
        Sheet gs = b;
        gs.display.clef = Clef::grand;
        gs.display.spelling = Spelling::flats;
        for (int p : { 36, 43, 48 }) gs.add ({ 0, 0.0, 4.0, p, 0.0, 0.0f });
        gs.add ({ 0, 4.0, 5.0, 41, 0.0, 0.0f });
        gs.add ({ 0, 5.0, 7.0, 38, 0.0, 0.0f });
        write (draw::renderImage (buildScore (gs), 1200, "Grand staff", "flats"), "busy-grand.png");
        Sheet w = b;
        w.tempo.beatsPerBar = 3;
        w.display.clef = Clef::bass;
        w.display.transpose = -24;
        write (draw::renderImage (buildScore (w), 900, "Bass, 3/4", "transposed -24"), "busy-bass.png");
    }
}

static void testMusicDetect225()
{
    using namespace music225;
    using namespace sc::music;
    const auto audio = render (melody(), 2.8);
    const auto src = source (audio);
    Analysis a;
    std::vector<Note> notes;
    juce::String err;
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    CHECK (detect (src, 0.0, 2.8, 100.0, 1500.0, a, notes, &err), "#225: detect runs: " + err);
    const auto ms = juce::Time::getMillisecondCounterHiRes() - t0;
    std::cout << "  #225 melody: " << describe (notes) << " (" << juce::String (ms, 0) << " ms)\n";
    bool ok = notes.size() == melody().size();
    for (size_t i = 0; ok && i < notes.size(); ++i)
    {
        const auto& want = melody()[i];
        ok = notes[i].midi == want.midi && std::abs (notes[i].start - want.t0) < 0.04 && std::abs (notes[i].end - want.t1) < 0.07
             && std::abs (hzToMidi (notes[i].hz) - want.midi) < 0.3;
    }
    CHECK (ok, "#225: the melody's four notes, their times within 40 / 70 ms: " + describe (notes));

    // The same melody quieter than the threshold: nothing.
    std::vector<Tone> quiet = melody();
    for (auto& tn : quiet) tn.amp = 0.0003;   // about -70 dBFS
    const auto qa = render (quiet, 2.8);
    CHECK (detect (source (qa), 0.0, 2.8, 100.0, 1500.0, a, notes, &err) && notes.empty(),
           "#225: below the threshold: no note (" + describe (notes) + ")");

    // A chord, three notes at once.
    const std::vector<Tone> chord { { 0.3, 1.3, 60, 0.2 }, { 0.3, 1.3, 64, 0.2 }, { 0.3, 1.3, 67, 0.2 } };
    const auto ca = render (chord, 1.6);
    a.maxNotes = 3;
    CHECK (detect (source (ca), 0.0, 1.6, 100.0, 1500.0, a, notes, &err), "#225: chord detect runs");
    std::vector<int> pitches;
    for (const auto& n : notes)
        if (n.end - n.start > 0.5) pitches.push_back (n.midi);
    std::sort (pitches.begin(), pitches.end());
    CHECK (pitches == std::vector<int> ({ 60, 64, 67 }), "#225: a chord's three notes: " + describe (notes));
    // With one note at once, only one of them.
    a.maxNotes = 1;
    CHECK (detect (source (ca), 0.0, 1.6, 100.0, 1500.0, a, notes, &err) && notes.size() == 1,
           "#225: a melody keeps the strongest note: " + describe (notes));

    // A range: only the notes inside it; a range outside the band: nothing.
    CHECK (detect (src, 1.0, 2.8, 100.0, 1500.0, a, notes, &err) && ! notes.empty() && notes.front().midi == 64
               && notes.back().midi == 72,
           "#225: a time range: " + describe (notes));
    CHECK (detect (src, 0.0, 2.8, 6000.0, 8000.0, a, notes, &err) && notes.empty(), "#225: a band with nothing in it: no note");

    // Errors and cancel.
    CHECK (! detect (src, 1.0, 1.01, 100.0, 1500.0, a, notes, &err) && err.isNotEmpty(), "#225: too short a range");
    CHECK (! detect (src, 0.0, 2.8, 100.0, 1500.0, a, notes, &err, [] (double) { return false; }) && err == "cancelled",
           "#225: cancelled");
    CHECK (autoFftSize (48000.0, 50.0) == 16384 && autoFftSize (48000.0, 200.0) == 4096 && autoFftSize (8000.0, 400.0) == 2048,
           "#225: Auto FFT size");
}

static void testMusicPanel225()
{
    using namespace music225;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("music225.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("music225.wav");
    writeWav (wav, 1, kRate, (int64_t) (kRate * 2.8), [] (int, int64_t n, double) { return sampleAt (melody(), n); });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#225: open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "music225"));
        win->setSize (1300, 860);

        // Off by default, in the Window menu.
        CHECK (! win->isPanelOpen ("musicsheet"), "#225: the Music Sheet panel is closed by default");
        {
            const int wIdx = win->getMenuBarNames().indexOf ("Window");
            const auto wm = win->getMenuForIndex (wIdx, "Window");
            bool listed = false;
            for (juce::PopupMenu::MenuItemIterator it (wm, true); it.next();)
                listed = listed || (it.getItem().text == "Music Sheet" && ! it.getItem().isTicked);
            CHECK (listed, "#225: Window > Music Sheet");
            for (const char* ws : { "default", "editing", "analysis", "video" })
            {
                const auto layout = win->builtInWorkspaceLayout (ws);
                bool closed = false;
                if (const auto* c = layout["closed"].getArray())
                    for (const auto& id : *c) closed = closed || id.toString() == "musicsheet";
                CHECK (closed, juce::String ("#225: closed in the built-in workspace ") + ws);
            }
        }
        CHECK (! app.musicOverlayShown(), "#225: no overlay while the panel is closed");
        win->setPanelVisible ("musicsheet", true);
        CHECK (win->isPanelOpen ("musicsheet"), "#225: opened");
        auto* panel = dynamic_cast<MusicSheetPanel*> (win->panelForId ("musicsheet"));
        CHECK (panel != nullptr, "#225: the panel");
        if (panel == nullptr) { win.reset(); return; }
        panel->setSize (760, 620);

        // Detect: the whole file (no selection), the default band 50 - 2000 Hz.
        CHECK (app.musicDetectionSpan().getEnd() > 2.7 && app.musicDetectionBand() == std::make_pair (50.0, 2000.0),
               "#225: the whole file, the default band");
        CHECK (panel->detectNow(), "#225: Detect: " + panel->statusText());
        auto* sheet = app.musicSheet();
        CHECK (sheet != nullptr && sheet->notes.size() == 4 && panel->statusText().startsWith ("4 notes"),
               "#225: four notes found: " + (sheet != nullptr ? describe (sheet->notes) : juce::String()) + " / "
                   + panel->statusText());
        if (sheet == nullptr || sheet->notes.size() != 4) { win.reset(); return; }
        CHECK (app.doc()->metaDirty, "#225: the notes make the file's metadata dirty");
        CHECK (app.musicOverlayShown(), "#225: the notes over the spectrogram while the panel is open");

        // The page: one head per note; a click picks it, the playhead goes there.
        auto& view = panel->sheetView();
        {
            std::set<int> ids;
            for (const auto& h : view.hits().notes) ids.insert (h.noteId);
            CHECK (ids.size() == 4 && view.getHeight() > 60,
                   "#225: four notes on the page (" + juce::String ((int) view.hits().notes.size()) + " heads, height "
                       + juce::String (view.getHeight()) + ")");
        }
        const int second = sheet->notes[1].id;
        const auto head = view.headCentre (second);
        click (view, head);
        CHECK (app.musicSelectedNote == second && std::abs (app.playhead - sheet->notes[1].start) < 1e-9,
               "#225: a click on a note picks it and puts the playhead on it");
        CHECK (panel->noteEditor().getText() == "E4" && panel->startEditor().getText() == juce::String (sheet->notes[1].start, 3),
               "#225: its fields: " + panel->noteEditor().getText());
        // A click in a bar, away from the notes, picks the bar.
        {
            const auto* bh = view.hits().bars.empty() ? nullptr : &view.hits().bars.front();
            if (bh != nullptr)
            {
                click (view, { bh->box.getRight() - 3.0f, bh->box.getY() + 4.0f });
                CHECK (app.musicSelectedBar == bh->bar && app.musicSelectedNote == 0
                           && std::abs (app.playhead - std::max (0.0, bh->t0)) < 1e-9,
                       "#225: a click in a bar picks it (playhead at its start)");
            }
        }
        click (view, view.headCentre (second));

        // Corrections: typed pitch, keys, drag, length, delete, add.
        panel->noteEditor().setText ("F4", false);
        panel->commitEdits();
        CHECK (sheet->find (second) != nullptr && sheet->find (second)->midi == 65, "#225: a typed pitch");
        view.keyPressed (juce::KeyPress (juce::KeyPress::upKey));
        CHECK (sheet->find (second)->midi == 66, "#225: Up: a semitone up");
        view.keyPressed (juce::KeyPress (juce::KeyPress::downKey, juce::ModifierKeys::shiftModifier, 0));
        CHECK (sheet->find (second)->midi == 54, "#225: Shift+Down: an octave down");
        panel->changeSelectedPitch (10);
        CHECK (sheet->find (second)->midi == 64, "#225: back to E4");
        {
            const auto before = *sheet->find (second);
            view.keyPressed (juce::KeyPress (juce::KeyPress::rightKey, juce::ModifierKeys::shiftModifier, 0));
            const auto after = *sheet->find (second);
            CHECK (after.start == before.start && after.end > before.end, "#225: Shift+Right: longer by the grid");
            panel->lengthEditor().setText ("0.5", false);
            panel->commitEdits();
            CHECK (std::abs (sheet->find (second)->length() - 0.5) < 1e-9, "#225: a typed length");
        }
        {
            // Dragging the head two staff steps up: E4 -> G4.
            const auto p = view.headCentre (second);
            const float sp = view.staffGap();
            view.mouseDown (mouseAt (view, p, p, false));
            view.mouseDrag (mouseAt (view, { p.x, p.y - sp }, p, true));
            view.mouseUp (mouseAt (view, { p.x, p.y - sp }, p, true));
            CHECK (sheet->find (second)->midi == 67, "#225: a head dragged up the staff: " + juce::String (sheet->find (second)->midi));
            panel->changeSelectedPitch (-3);
        }
        app.setPlayhead (2.5);
        panel->noteEditor().setText ("A4", false);
        panel->addNoteAtPlayhead();
        CHECK (sheet->notes.size() == 5 && sheet->find (app.musicSelectedNote) != nullptr
                   && sheet->find (app.musicSelectedNote)->midi == 69,
               "#225: Add Note adds the typed pitch at the playhead");
        view.keyPressed (juce::KeyPress (juce::KeyPress::deleteKey));
        CHECK (sheet->notes.size() == 4 && app.musicSelectedNote == 0, "#225: Del removes the picked note");
        {
            // A double-click on the staff adds a note there.
            double t = 0.0;
            int written = 0;
            const auto& bars = view.hits().bars;
            const auto& lastBar = bars.back();
            const auto& geo = view.hits().systems[(size_t) lastBar.system];
            const juce::Point<float> p (lastBar.box.getRight() - 6.0f, geo.yOfStep (0, 31));   // F4's line, near the end
            CHECK (view.placeAt (p, t, written) && written == 65 && t > lastBar.t0 - 1e-9 && t < lastBar.t1,
                   "#225: a place on the staff: F4 in the last bar");
            view.mouseDoubleClick (mouseAt (view, p, p, false, {}, 2));
            CHECK (sheet->notes.size() == 5 && sheet->find (app.musicSelectedNote) != nullptr
                       && sheet->find (app.musicSelectedNote)->midi == 65,
                   "#225: a double-click adds it");
            panel->deleteSelectedNote();
        }

        // Settings: transpose and the clef change the page only (in the
        // Configure Sheet window since Max's third round on PR #227).
        auto configure = [&] (const std::function<void (MusicSheetConfigView&)>& set)
        {
            MusicSheetConfigView v (app);
            set (v);
            v.accept();
            panel->refresh();
        };
        configure ([] (MusicSheetConfigView& v) { v.transposeCombo().setSelectedId (2 + 25, juce::dontSendNotification); });
        CHECK (sheet->display.transpose == 2 && sheet->notes[0].midi == 60
                   && view.score().bars[0].events.size() > 0,
               "#225: Transpose: display only");
        int writtenFirst = -1;
        for (const auto& b : view.score().bars)
            for (const auto& e : b.events)
                if (! e.rest && writtenFirst < 0) writtenFirst = e.notes[0].midi;
        CHECK (writtenFirst == 62, "#225: the first note is written D4");
        configure ([] (MusicSheetConfigView& v) { v.clefCombo().setSelectedId (3, juce::dontSendNotification); });
        CHECK (sheet->display.clef == sc::music::Clef::bass && view.score().clef == sc::music::Clef::bass, "#225: Clef: Bass");
        configure ([] (MusicSheetConfigView& v) { v.clefCombo().setSelectedId (1, juce::dontSendNotification); });
        panel->roundCombo().setSelectedId (4, juce::sendNotificationSync);   // 1/8
        CHECK (sheet->analysis.roundTo == 8, "#225: Round to 1/8");
        panel->bpmEditor().setText ("90", false);
        panel->commitEdits();
        CHECK (sheet->tempo.bpm == 90.0, "#225: a typed tempo");
        panel->estimateTempo();
        CHECK (sheet->tempo.bpm >= 40.0 && sheet->tempo.bpm <= 240.0, "#225: Estimate: " + panel->statusText());
        const double bpmEst = sheet->tempo.bpm;
        panel->scaleTempo (2.0);
        CHECK (std::abs (sheet->tempo.bpm - std::min (1000.0, bpmEst * 2.0)) < 1e-9, "#225: x2");
        panel->scaleTempo (0.5);
        app.setPlayhead (1.95);
        panel->barLineAtPlayhead();
        {
            const sc::music::BarMap map (sheet->tempo);
            const int b = (int) std::lround (map.barAt (1.95));
            CHECK (std::abs (map.timeOfBar (b) - 1.95) < 1e-9, "#225: Bar Line at Playhead: " + panel->statusText());
        }
        panel->clearBarMap();
        CHECK (sheet->tempo.anchors.empty(), "#225: Clear Bar Map");

        // PNG and print pages.
        {
            const juce::File png = makeTempFile ("music225.png");
            juce::String err;
            CHECK (panel->savePng (png, &err), "#225: Save PNG: " + err);
            const auto img = juce::ImageFileFormat::loadFrom (png);
            CHECK (img.isValid() && img.getWidth() == 1600 && img.getHeight() > 200, "#225: the PNG");
            const auto pages = panel->printPages();
            CHECK (pages.size() >= 1 && pages[0].getWidth() == 1240 && pages[0].getHeight() == 1754, "#225: print pages, A4 at 150 dpi");
            CHECK (panel->pageTitle().endsWith ("music225"), "#225: the title: " + panel->pageTitle());
            CHECK (panel->pageSubtitle().contains ("bpm") && panel->pageSubtitle().contains ("transposed +2"),
                   "#225: the subtitle: " + panel->pageSubtitle());
            const auto raw = sc::print::toRawPages (pages);
            CHECK (raw.size() == pages.size() && raw[0].bgra.size() == (size_t) 1240 * 1754 * 4 && raw[0].bgra[0] == 255,
                   "#225: the pages for the printer");
            if (const auto dir = snapshotDir(); dir != juce::File())
            {
                png.copyFileTo (dir.getChildFile ("page.png"));
                juce::FileOutputStream os (dir.getChildFile ("print-1.png"));
                juce::PNGImageFormat().writeImageToStream (pages[0], os);
            }
        }

        // The dedicated track: shown above the views, picks notes, bar lines dragged.
        auto* track = win->musicTrackView();
        CHECK (track != nullptr && ! track->isVisible(), "#225: no track by default");
        panel->runMenuItem (MusicSheetPanel::ViewTrack);
        CHECK (app.musicView.track && track->isVisible() && track->getHeight() >= 50, "#225: the track appears");
        if (auto* wv = win->waveformViewComp())
        {
            const auto trackInEd = track->getBounds();
            const auto waveInEd = wv->getBounds();
            CHECK (trackInEd.getY() >= waveInEd.getY() && trackInEd.getBottom() <= waveInEd.getY() + wv->plotRect().getY(),
                   "#225: the track sits above the waveform's data");
        }
        track->setTimeRange (0.0, 2.8);
        track->layoutHits();
        {
            std::set<int> ids;
            for (const auto& h : track->hits().notes) ids.insert (h.noteId);
            CHECK (ids.size() == 4, "#225: four notes on the track");
        }
        {
            const int id = sheet->notes[2].id;
            juce::Point<float> c { -1.0f, -1.0f };
            for (const auto& h : track->hits().notes)
                if (h.noteId == id) c = h.box.getCentre();
            app.clearMusicSelection();
            click (*track, c);
            CHECK (app.musicSelectedNote == id && std::abs (app.playhead - sheet->notes[2].start) < 1e-9,
                   "#225: a click on a note in the track picks it");
            // The head sits at the note's (rounded) time.
            const sc::music::BarMap map (sheet->tempo);
            const double g = sc::music::gridQuarters (sheet->analysis.roundTo);
            const double tq = map.timeOfQuarter (std::round (map.quarterAt (sheet->notes[2].start) / g) * g);
            CHECK (std::abs (c.x - (track->xOfTime (tq) + 0.6f * sc::music::draw::trackGeom (track->score(), track->plotRect().toFloat()).sp)) < 3.0f,
                   "#225: the track's notes are in time with the views");
        }
        {
            const sc::music::BarMap map (sheet->tempo);
            const int bar = (int) std::ceil (map.barAt (0.5));
            const float x = track->xOfTime (map.timeOfBar (bar));
            const float y = 4.0f;
            CHECK (track->barLineNear (x) == bar, "#225: a bar line under the mouse");
            track->mouseDown (mouseAt (*track, { x, y }, { x, y }, false));
            track->mouseDrag (mouseAt (*track, { x + 30.0f, y }, { x, y }, true));
            track->mouseUp (mouseAt (*track, { x + 30.0f, y }, { x, y }, true));
            const sc::music::BarMap moved (sheet->tempo);
            CHECK (! sheet->tempo.anchors.empty() || bar == 0, "#225: a dragged bar line makes an anchor");
            CHECK (std::abs (track->xOfTime (moved.timeOfBar (bar)) - (x + 30.0f)) < 1.0f, "#225: the bar line follows the mouse");
        }
        snapshot (*track, "track");
        if (auto* sv = win->spectralViewComp()) snapshot (*sv, "spectrogram");
        snapshot (*panel, "panel");

        // Saved in the WAV, read back.
        const auto saved = *sheet;
        std::string err;
        CHECK (app.saveActiveDocMeta (&err), "#225: Save Metadata: " + juce::String (err));
        {
            Application app2 (store);
            const bool opened = app2.openFile (wav) && app2.musicSheet() != nullptr;
            CHECK (opened && nearlySame (*app2.musicSheet(), saved),
                   "#225: the sheet is saved in the WAV and read back: "
                       + juce::JSON::toString (saved.toVar(), true) + " / "
                       + (opened ? juce::JSON::toString (app2.musicSheet()->toVar(), true) : juce::String ("not opened")));
        }

        // Cutting time moves the notes; undo puts them back.
        {
            const auto before = sheet->notes;
            app.setSelection ({ 0.0, 0.5 });
            CHECK (app.del(), "#225: cut the first half second");
            CHECK (sheet->notes.size() == 4 && std::abs (sheet->notes[1].start - (before[1].start - 0.5)) < 1e-9,
                   "#225: the notes follow the cut: " + describe (sheet->notes));
            app.undoSteps (1);
            CHECK (sheet->notes == before, "#225: undo puts them back");
        }

        // Another file: nothing picked, its own (empty) sheet; the overlay goes.
        app.selectMusicNote (sheet->notes[0].id);
        const juce::File other = makeTempFile ("music225_b.wav");
        writeWav (other, 1, kRate, (int64_t) kRate, [] (int, int64_t, double) { return 0.0f; });
        CHECK (app.openFile (other) && app.musicSheet()->notes.empty() && app.musicSelectedNote == 0
                   && ! app.musicOverlayShown(),
               "#225: another file, another sheet");
        // The #227 review: the dedicated track is the user's choice for every file;
        // issue #233: a file without notes does not show it.
        CHECK (app.musicView.track && ! track->isVisible(), "#227 / #233: the choice stays, hidden while the file has no notes");
        win->setPanelVisible ("musicsheet", false);
        win.reset();
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#225: no JUCE assertion");
}
