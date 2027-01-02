// Issue #328 (Max): the 1/3 octaves are a unit of the frequency axis in the
// Scale form ("Hz (1/3 Octave)"), not a grid of its own, and "Musical Notes"
// another one; each grid is drawn in dark gray lines or light gray dashes
// (lists beside the check boxes of Window > Configuration > View); the
// vertical axes' right-click menus have Show Grid. The marks come from the
// screen positions, so they follow any frequency scale: the Mel one of PR #327
// is tested when the app has it.
// SC_GRID328_SNAPSHOT=<folder> writes pictures. Included by
// tests/UnitTests.cpp (uses CHECK, makeTempFile, writeWav, ctlOk, ctlResult).

namespace grid328
{
    using sc::axes::Kind;
    using sc::axes::FreqMark;

    static void snapshot (juce::Component& c, const juce::String& name)
    {
        const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_GRID328_SNAPSHOT", {});
        if (dir.isEmpty()) return;
        juce::File (dir).createDirectory();
        const juce::File f (juce::File (dir).getChildFile (name + ".png"));
        f.deleteFile();
        juce::FileOutputStream os (f);
        juce::PNGImageFormat().writeImageToStream (c.createComponentSnapshot (c.getLocalBounds(), false, 2.0f), os);
    }

    /** The file's axes with the main frequency axis in `units` x scale. */
    static sc::axes::List withFrequency (const Application& app, int units, double scale = 1.0)
    {
        auto list = app.axisEntries;
        for (auto& e : list)
            if (e.kind == Kind::Frequency) { e.units = units; e.scale = scale; break; }
        return list;
    }

    static juce::StringArray labelsOf (const std::vector<FreqMark>& marks)
    {
        juce::StringArray out;
        for (const auto& m : marks) if (m.label.isNotEmpty()) out.add (m.label);
        return out;
    }
    static std::vector<double> linesOf (const std::vector<FreqMark>& marks)
    {
        std::vector<double> out;
        for (const auto& m : marks) if (m.line) out.push_back (m.hz);
        std::sort (out.begin(), out.end());
        return out;
    }
    static std::vector<double> sorted (std::vector<double> v) { std::sort (v.begin(), v.end()); return v; }
    static bool has (const std::vector<double>& v, double f)
    {
        return std::any_of (v.begin(), v.end(), [f] (double x) { return std::abs (x - f) <= 1e-6 * f; });
    }

    /** A frequency's place (pixels from the bottom) on an axis lo..hi of h pixels. */
    enum class Scale { linear, log, mel };
    static std::function<float (double)> axis (Scale s, double lo, double hi, double h)
    {
        auto u = [s] (double f) { return s == Scale::linear ? f : s == Scale::log ? std::log10 (f) : 2595.0 * std::log10 (1.0 + f / 700.0); };
        return [=] (double f) { return (float) (h * (u (f) - u (lo)) / (u (hi) - u (lo))); };
    }

    static int differing (const juce::Image& a, const juce::Image& b, juce::Rectangle<int> area)
    {
        int n = 0;
        for (int y = area.getY(); y < area.getBottom(); ++y)
            for (int x = area.getX(); x < area.getRight(); ++x)
                if (a.getPixelAt (x, y) != b.getPixelAt (x, y)) ++n;
        return n;
    }

    static std::map<int, bool> ticksOf (const juce::PopupMenu& m)   // item id -> ticked
    {
        std::map<int, bool> out;
        for (juce::PopupMenu::MenuItemIterator it (m, true); it.next();) out[it.getItem().itemID] = it.getItem().isTicked;
        return out;
    }
}

static void testFrequencyUnits328()
{
    using namespace grid328;
    using namespace sc::axes;
    const int assertsBefore = scAssertCounter().count.load();

    // ---- The units: the saved index stays what it was, the list has its own order.
    const auto& names = unitNames (Kind::Frequency);
    CHECK (names[0] == "Hz" && names[1] == "%" && names[2] == "None" && names[kFreqThirdOctave] == "Hz (1/3 Octave)"
               && names[kFreqNotes] == "Musical Notes" && names.size() == 5, "#328: the units, the new ones last: " + names.joinIntoString (", "));
    juce::StringArray listed;
    for (const int i : unitOrder (Kind::Frequency)) listed.add (names[i]);
    CHECK (listed == juce::StringArray ({ "Hz", "Hz (1/3 Octave)", "Musical Notes", "%", "None" }), "#328: as listed: " + listed.joinIntoString (", "));
    for (const auto k : { Kind::Time, Kind::Amplitude })
    {
        const auto order = unitOrder (k);
        bool plain = (int) order.size() == unitNames (k).size();
        for (size_t i = 0; i < order.size(); ++i) plain = plain && order[i] == (int) i;
        CHECK (plain, "#328: the other kinds' order has not changed");
    }

    // ---- A frequency as a note.
    CHECK (noteText (440.0) == "A4" && noteText (261.6255653) == "C4" && noteText (442.0).startsWith ("A4 +7.") && noteText (442.0).endsWith ("c")
               && noteText (430.0).startsWith ("A4 -39.") && noteText (27.5) == "A0" && noteText (0.0).isEmpty() && noteText (-3.0).isEmpty(),
           "#328: notes: " + noteText (442.0) + ", " + noteText (430.0));
    Entry e;
    e.kind = Kind::Frequency;
    e.name = "Notes";
    e.units = kFreqNotes;
    CHECK (formatFrequency (e, 880.0, 4000.0) == "A5" && formatFrequencyAxis (e, 880.0, 4000.0) == "A5" && formatFrequencyTick (e, 880.0) == "A5", "#328: in the readouts");
    CHECK (frequencyColumnName (e) == "Notes (MIDI)" && frequencyColumnValue (e, 440.0, 4000.0) == "69.000" && frequencyColumnValue (e, 0.0, 4000.0).isEmpty(),
           "#328: a column of numbers: " + frequencyColumnValue (e, 440.0, 4000.0));
    e.units = kFreqThirdOctave;
    CHECK (formatFrequencyTick (e, 1250.0) == "1.25 kHz" && frequencyColumnName (e) == "Notes" && frequencyColumnValue (e, 1250.0, 4000.0) == "1250.000",
           "#328: 1/3 octaves are Hz");

    // ---- 1/3 octaves: the preferred centres, the borders between them.
    const double centres[] = { 100, 125, 160, 200, 250, 315, 400, 500, 630, 800, 1000, 1250, 1600, 2000 };
    bool ok = true;
    for (int i = 0; i < 14; ++i) ok = ok && std::abs (thirdOctaveCentre (20 + i) - centres[i]) < 1e-9;
    CHECK (ok && std::abs (thirdOctaveCentre (0) - 1.0) < 1e-12 && std::abs (thirdOctaveCentre (14) - 25.0) < 1e-9
               && std::abs (thirdOctaveCentre (-1) - 0.8) < 1e-12 && std::abs (thirdOctaveCentre (-10) - 0.1) < 1e-12, "#328: the IEC preferred centres");
    CHECK (! hasMarks (kFreqHz) && ! hasMarks (kFreqPercent) && ! hasMarks (kFreqNone) && hasMarks (kFreqThirdOctave) && hasMarks (kFreqNotes), "#328: who has marks");
    CHECK (frequencyMarks (kFreqHz, 1.0, 20.0, 4000.0, axis (Scale::log, 20.0, 4000.0, 400.0), 12.0f).empty()
               && frequencyMarks (kFreqNotes, 1.0, 500.0, 500.0, axis (Scale::log, 20.0, 4000.0, 400.0), 12.0f).empty()
               && frequencyMarks (kFreqNotes, 0.0, 20.0, 4000.0, axis (Scale::log, 20.0, 4000.0, 400.0), 12.0f).empty(), "#328: none for the other units or an empty range");

    for (const auto s : { Scale::linear, Scale::log, Scale::mel })
    {
        const juce::String where = s == Scale::linear ? " (linear)" : s == Scale::log ? " (log)" : " (Mel)";
        // Four octaves over 400 px: every band in log, those with room elsewhere.
        for (const int units : { kFreqThirdOctave, kFreqNotes })
            for (const auto& range : { std::pair<double, double> { 100.0, 2000.0 }, { 0.0, 22050.0 }, { 20.0, 22050.0 }, { 900.0, 1700.0 }, { 435.0, 445.0 } })
            {
                const double lo = range.first <= 0.0 && s == Scale::log ? 1.0 : range.first, hi = range.second;
                const auto pos = axis (s, lo, hi, 400.0);
                const auto marks = frequencyMarks (units, 1.0, lo, hi, pos, 12.0f);
                const auto what = juce::String (units == kFreqNotes ? "#328: notes " : "#328: 1/3 octaves ") + juce::String (lo) + ".." + juce::String (hi) + " Hz" + where;
                std::vector<float> at;
                bool inside = true;
                for (const auto& m : marks)
                {
                    inside = inside && m.hz >= lo && m.hz <= hi && m.strength > 0.0f && m.strength <= 1.0f;
                    if (m.label.isNotEmpty()) at.push_back (pos (m.hz));
                }
                std::sort (at.begin(), at.end());
                bool apart = true;
                for (size_t i = 1; i < at.size(); ++i) apart = apart && at[i] - at[i - 1] >= 11.9f;
                CHECK (inside && apart, what + ": inside, the labels apart");
                CHECK (marks.size() < 200, what + ": not too many lines: " + juce::String ((int) marks.size()));
                if (units == kFreqNotes || hi > 445.0)
                    CHECK ((int) at.size() >= 2, what + ": labelled: " + labelsOf (marks).joinIntoString (", "));
            }
    }
    {
        const auto marks = frequencyMarks (kFreqThirdOctave, 1.0, 100.0, 2000.0, axis (Scale::log, 100.0, 2000.0, 400.0), 12.0f);
        auto labels = labelsOf (marks);
        labels.sortNatural();
        CHECK (labels.size() == 14 && labels.contains ("1.25 kHz") && labels.contains ("315 Hz") && labels.contains ("2 kHz"), "#328: every band: " + labels.joinIntoString (", "));
        const auto lines = linesOf (marks);
        CHECK (lines.size() == 13 && has (lines, std::sqrt (1000.0 * 1250.0)) && has (lines, std::sqrt (100.0 * 125.0)) && ! has (lines, 1000.0), "#328: its borders are the lines");
    }
    {
        // Bands of 3 px: the octaves stay, their lines too.
        const auto marks = frequencyMarks (kFreqThirdOctave, 1.0, 20.0, 20480.0, axis (Scale::log, 20.0, 20480.0, 90.0), 12.0f);
        const auto labels = labelsOf (marks);
        CHECK (labels.contains ("1 kHz") == ! labels.contains ("500 Hz") && ! labels.contains ("800 Hz"), "#328: crowded: one octave in two: " + labels.joinIntoString (", "));
        const auto lines = linesOf (marks);
        CHECK (! lines.empty() && lines.size() <= 11 && has (lines, std::sqrt (1250.0 * 1600.0)) && ! has (lines, std::sqrt (1000.0 * 1250.0)),
               "#328: crowded: the octaves' borders: " + juce::String ((int) lines.size()));
        CHECK (linesOf (frequencyMarks (kFreqThirdOctave, 1.0, 20.0, 20480.0, axis (Scale::log, 20.0, 20480.0, 40.0), 12.0f)).empty(), "#328: under 5 px, no line");
    }
    {
        // The low bands too (the old grid stopped at 40 Hz).
        const auto labels = labelsOf (frequencyMarks (kFreqThirdOctave, 1.0, 10.0, 60.0, axis (Scale::log, 10.0, 60.0, 400.0), 12.0f));
        CHECK (labels.contains ("12.5 Hz") && labels.contains ("31.5 Hz") && labels.contains ("50 Hz"), "#328: under 40 Hz: " + labels.joinIntoString (", "));
    }
    {
        const auto marks = frequencyMarks (kFreqNotes, 1.0, 430.0, 900.0, axis (Scale::log, 430.0, 900.0, 400.0), 12.0f);
        const auto labels = labelsOf (marks);
        CHECK (labels.contains ("A4") && labels.contains ("C#5") && labels.contains ("A5") && labels.size() == 13, "#328: an octave: every note: " + labels.joinIntoString (", "));
        CHECK (has (linesOf (marks), 440.0) && has (linesOf (marks), 523.2511306), "#328: a line at each");
        const auto wide = labelsOf (frequencyMarks (kFreqNotes, 1.0, 20.0, 20000.0, axis (Scale::log, 20.0, 20000.0, 300.0), 12.0f));
        CHECK (wide.contains ("C4") && wide.contains ("G4") && ! wide.contains ("D4") && ! wide.contains ("C#4"), "#328: ten octaves: C and G: " + wide.joinIntoString (", "));
        const auto close = labelsOf (frequencyMarks (kFreqNotes, 1.0, 438.0, 443.0, axis (Scale::log, 438.0, 443.0, 400.0), 12.0f));
        CHECK (close.contains ("A4") && close.contains ("A4 +4c") && close.size() >= 4, "#328: close in, the cents: " + close.joinIntoString (", "));
        // The axis' Scale tunes the notes: 440/442 puts A4 at 442 Hz.
        const auto tuned = frequencyMarks (kFreqNotes, 440.0 / 442.0, 430.0, 900.0, axis (Scale::log, 430.0, 900.0, 400.0), 12.0f);
        bool a442 = false;
        for (const auto& m : tuned) a442 = a442 || (m.label == "A4" && std::abs (m.hz - 442.0) < 1e-6);
        CHECK (a442, "#328: tuned to 442 Hz by the Scale field");
    }

    // ---- Kept with the file; an older file's unit keeps its meaning.
    const juce::File store = makeTempFile ("grid328.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("grid328_units.wav");
    CHECK (writeWav (wav, 1, 8000.0, 8000, [] (int, int64_t n, double) { return (float) (0.5 * std::sin ((double) n * 0.3)); }), "#328: a WAV");
    for (const int units : { kFreqPercent, kFreqNone, kFreqThirdOctave, kFreqNotes })
    {
        {
            Application app (store);
            CHECK (app.openFile (wav) && app.setAxisEntries (withFrequency (app, units), "Scale") && app.saveActiveDocMeta(), "#328: " + names[units] + " chosen and saved");
            CHECK (app.specFreqUnits == units && app.specFreqFactor == 1.0 && app.specFreqScaleMode == ((units == kFreqPercent || units == kFreqNone) ? 1 : 0), "#328: applied");
        }
        Application app (store);
        CHECK (app.openFile (wav) && app.specFreqUnits == units && primary (app.axisEntries, Kind::Frequency)->units == units, "#328: " + names[units] + " read back");
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#328: no assertion");
}

static void testFrequencyGridView328()
{
    using namespace grid328;
    using namespace sc::axes;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("grid328v.recent");
    store.deleteFile();
    const juce::File mono = makeTempFile ("grid328_mono.wav"), stereo = makeTempFile ("grid328_stereo.wav");
    auto chirp = [] (int ch, int64_t n, double rate)
    {
        const double t = (double) n / rate;
        return (float) (0.3 * std::sin (2.0 * juce::MathConstants<double>::pi * (100.0 * t + 1200.0 * t * t * (ch == 0 ? 1.0 : 0.5))));
    };
    CHECK (writeWav (mono, 1, 16000.0, 32000, chirp) && writeWav (stereo, 2, 16000.0, 32000, chirp), "#328: the WAVs");

    for (const auto& wav : { mono, stereo })
    {
        const bool two = wav == stereo;
        Application app (store);
        app.settings.ampGridDashed = app.settings.freqGridDashed = false;
        app.settings.showFreqGrid = app.settings.showAmpGrid = true;
        CHECK (app.openFile (wav), "#328: open");
        SpectralView view (app);
        view.setSize (640, two ? 560 : 420);
        view.setViewRange (0.0, 2.0);
        view.setVisibleChannels (two ? std::vector<int> { 0, 1 } : std::vector<int> { 0 });
        auto render = [&]
        {
            view.setSettings (app.settings);
            juce::Image img (juce::Image::ARGB, view.getWidth(), view.getHeight(), true);
            { juce::Graphics g (img); view.paint (g); }
            return img;
        };
        auto texts = [&] { juce::StringArray t; for (const auto& l : view.freqAxisLabels()) t.add (l.first); return t; };
        auto use = [&] (int units, double scale = 1.0) { return app.setAxisEntries (withFrequency (app, units, scale), "Scale"); };

        for (const bool log : { true, false })
        {
            app.settings.logFrequency = log;
            const juce::String where = juce::String (log ? " log" : " linear") + (two ? ", stereo" : "");
            view.setFrequencyRange (100.0, 8000.0);

            CHECK (use (kFreqHz), "#328: Hz");
            render();
            const auto hzLabels = texts();
            CHECK (hzLabels.contains ("1 kHz") || hzLabels.contains ("2 kHz") || hzLabels.contains ("1.0 kHz"), "#328: Hz as before" + where + ": " + hzLabels.joinIntoString (", "));
            CHECK (! view.freqGridLines().empty() && ! has (view.freqGridLines(), std::sqrt (1000.0 * 1250.0)), "#328: with its lines" + where);

            // (In stereo too, the channel's name being in a gutter of its own: 4 kHz and C8 are at a row's centre.)
            CHECK (use (kFreqThirdOctave), "#328: 1/3 octaves");
            const auto solid = render();
            CHECK (texts() != hzLabels && texts().contains ("4 kHz") && texts().contains ("5 kHz") && texts().contains ("6.3 kHz"), "#328: the bands' centres" + where + ": " + texts().joinIntoString (", "));
            CHECK (has (view.freqGridLines(), std::sqrt (4000.0 * 5000.0)) && ! has (view.freqGridLines(), 4000.0), "#328: lines at their borders" + where);
            snapshot (view, "grid328_third_" + juce::String (log ? "log" : "linear") + (two ? "_stereo" : ""));

            // Show Grid off: the lines go, the labels stay.
            const auto shownLabels = texts();
            app.settings.showFreqGrid = false;
            const auto off = render();
            CHECK (view.freqGridLines().empty() && texts() == shownLabels, "#328: Show Grid off keeps the labels" + where);
            app.settings.showFreqGrid = true;

            // Dashes: the same lines, other pixels over the plot only.
            app.settings.freqGridDashed = true;
            const auto dashed = render();
            const auto rows = view.rowRects();
            const auto plot = rows[0].withLeft (120).withRight (view.getWidth() - 20);
            CHECK (texts() == shownLabels && differing (solid, off, plot) > 0 && differing (dashed, off, plot) > 0 && differing (dashed, solid, plot) > 0,
                   "#328: light gray dashes" + where);
            {
                // Along one line: gaps show the picture, dashes are lighter than it.
                double f = std::sqrt (4000.0 * 5000.0);
                const int y = rows[0].getY() + (int) std::lround (view.freqToY (f, rows[0].getHeight()) - 0.5f);
                int same = 0, lighter = 0, darker = 0;
                for (int x = plot.getX(); x < plot.getRight(); ++x)
                    for (int dy : { 0, 1 })
                    {
                        const auto a = off.getPixelAt (x, y + dy), b = dashed.getPixelAt (x, y + dy);
                        if (a == b) ++same;
                        else if (b.getPerceivedBrightness() >= a.getPerceivedBrightness()) ++lighter;
                        else ++darker;
                    }
                CHECK (same > plot.getWidth() / 4 && lighter > plot.getWidth() / 4 && darker == 0,
                       "#328: dashes and gaps" + where + ": " + juce::String (same) + " / " + juce::String (lighter) + " / " + juce::String (darker));
            }
            snapshot (view, "grid328_third_dashed_" + juce::String (log ? "log" : "linear") + (two ? "_stereo" : ""));
            app.settings.freqGridDashed = false;

            CHECK (use (kFreqNotes), "#328: notes");
            render();
            CHECK (texts().contains ("C8") && texts().contains ("C7") && ! texts().joinIntoString (" ").contains ("Hz"), "#328: notes" + where + ": " + texts().joinIntoString (", "));
            CHECK (has (view.freqGridLines(), sc::music::midiToHz (96.0)), "#328: a line at C7" + where);
            snapshot (view, "grid328_notes_" + juce::String (log ? "log" : "linear") + (two ? "_stereo" : ""));

            // Zoomed in on two semitones, then on none.
            view.setFrequencyRange (430.0, 480.0);
            render();
            CHECK (texts().contains ("A4") && texts().contains ("A#4"), "#328: two notes" + where + ": " + texts().joinIntoString (", "));
            view.setFrequencyRange (445.0, 455.0);
            render();
            CHECK (texts().size() >= 2 && texts()[0].endsWith ("c"), "#328: between two notes, the cents" + where + ": " + texts().joinIntoString (", "));
            CHECK (use (kFreqThirdOctave), "#328: 1/3 octaves again");
            render();
            CHECK (texts().size() >= 2 && texts()[0].endsWith ("Hz"), "#328: inside one band, Hz" + where + ": " + texts().joinIntoString (", "));

            // % and None say what they are.
            view.setFrequencyRange (100.0, 8000.0);
            CHECK (use (kFreqPercent), "#328: %");
            render();
            CHECK (texts().size() >= 2 && texts()[0].endsWith ("%") && texts().contains (log ? "50 %" : "40 %"), "#328: percent of Nyquist" + where + ": " + texts().joinIntoString (", "));
            CHECK (use (kFreqNone), "#328: None");
            render();
            CHECK (texts().size() >= 2 && ! texts().joinIntoString (" ").containsIgnoreCase ("hz"), "#328: no unit" + where + ": " + texts().joinIntoString (", "));
        }

        // The notes as a second axis, and over the whole range, on the right too.
        app.settings.logFrequency = true;
        view.setFrequencyRange (20.0, 8000.0);
        CHECK (use (kFreqHz), "#328: Hz");
        {
            auto list = app.axisEntries;
            Entry extra;
            extra.kind = Kind::Frequency;
            extra.name = "Notes";
            extra.units = kFreqNotes;
            extra.visible = true;
            list.push_back (extra);
            const auto before = render();
            CHECK (app.setAxisEntries (list, "Scale") && extras (app.axisEntries, Kind::Frequency).size() == 1, "#328: a second axis in notes");
            const auto after = render();
            CHECK (differing (before, after, before.getBounds()) > 200 && texts().contains ("1 kHz"), "#328: drawn beside the Hz one: " + texts().joinIntoString (", "));
            snapshot (view, juce::String ("grid328_two_axes") + (two ? "_stereo" : ""));
            app.settings.trackAxisOnRight = true;
            render();
            snapshot (view, juce::String ("grid328_two_axes_right") + (two ? "_stereo" : ""));
            app.settings.trackAxisOnRight = false;
        }

        // The Mel scale (PR #327), when the app has it.
        sc::control::InvokeOptions io;
        io.source = "test";
        if (ctlOk (sc::control::CommandRegistry::instance().invoke (app, "settings.set", juce::JSON::parse (R"({"values":{"freq_scale":"mel"}})"), {}, io)))
        {
            view.setFrequencyRange (0.0, 8000.0);
            CHECK (use (kFreqThirdOctave), "#328: 1/3 octaves, Mel");
            render();
            CHECK (texts().contains ("4 kHz") && texts().contains ("1 kHz") && has (view.freqGridLines(), std::sqrt (4000.0 * 5000.0)), "#328: 1/3 octaves, Mel: " + texts().joinIntoString (", "));
            snapshot (view, juce::String ("grid328_third_mel") + (two ? "_stereo" : ""));
            CHECK (use (kFreqNotes), "#328: notes, Mel");
            render();
            CHECK (texts().contains ("C8") && texts().contains ("C7") && has (view.freqGridLines(), sc::music::midiToHz (96.0)), "#328: notes, Mel: " + texts().joinIntoString (", "));
            snapshot (view, juce::String ("grid328_notes_mel") + (two ? "_stereo" : ""));
            CHECK (use (kFreqHz), "#328: Hz, Mel");
            render();
            CHECK (texts().size() >= 2 && ! view.freqGridLines().empty(), "#328: Hz, Mel: " + texts().joinIntoString (", "));
            snapshot (view, juce::String ("grid328_hz_mel") + (two ? "_stereo" : ""));
            CHECK (ctlOk (sc::control::CommandRegistry::instance().invoke (app, "settings.set", juce::JSON::parse (R"({"values":{"freq_scale":"log"}})"), {}, io)),
                   "#328: log again (the scale is remembered)");
        }
    }
    for (const auto& f : { store, mono, stereo }) f.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#328: no assertion");
}

static void testShowGrid328()
{
    using namespace grid328;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("grid328g.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("grid328g.wav");
    CHECK (writeWav (wav, 1, 8000.0, 16000, [] (int, int64_t n, double) { return (float) (0.5 * std::sin ((double) n * 0.3)); }), "#328: a WAV");
    {
        Application app (store);
        CHECK (app.openFile (wav), "#328: open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "grid328"));
        win->setSize (1200, 800);
        win->resized();
        auto* cfg = win->configurationPanel();
        auto* wv = win->waveformViewComp();
        auto* sv = win->spectralViewComp();
        CHECK (cfg != nullptr && wv != nullptr && sv != nullptr, "#328: the panel and the views");
        if (cfg == nullptr || wv == nullptr || sv == nullptr) { win.reset(); return; }
        CHECK (app.settings.showAmpGrid && app.settings.showFreqGrid && ! app.settings.ampGridDashed && ! app.settings.freqGridDashed, "#328: dark gray lines by default");

        // ---- The vertical axes' right-click menus.
        const std::array<int, 3> mr { 1024, 4096, 16384 };
        auto freqMenu = [&] (bool onAxis) { return ticksOf (SpectralView::contextMenuFor (app, 0.5, 440.0, onAxis, 4096, mr, -1, -1)); };
        auto ampMenu = [&] (bool onAxis) { return ticksOf (WaveformView::contextMenuFor (app, onAxis)); };
        CHECK (freqMenu (true).count (CtxShowGrid) == 1 && freqMenu (true)[CtxShowGrid] && freqMenu (false).count (CtxShowGrid) == 0, "#328: Show Grid on the frequency axis, ticked");
        CHECK (ampMenu (true).count (CtxShowGrid) == 1 && ampMenu (true)[CtxShowGrid] && ampMenu (false).count (CtxShowGrid) == 0, "#328: Show Grid on the amplitude axis, ticked");
        sv->onContextAction (CtxShowGrid);
        CHECK (! app.settings.showFreqGrid && app.settings.showAmpGrid && ! freqMenu (true)[CtxShowGrid] && ! cfg->viewToggleFor ("freqGrid")->getToggleState()
                   && cfg->viewToggleFor ("ampGrid")->getToggleState() && app.recentStore->getIntValue ("show_freq_grid", -1) == 0,
               "#328: the frequency grid off, its box too, saved");
        wv->onContextAction (CtxShowGrid);
        CHECK (! app.settings.showAmpGrid && ! app.settings.showFreqGrid && ! ampMenu (true)[CtxShowGrid] && ! cfg->viewToggleFor ("ampGrid")->getToggleState(), "#328: then the amplitude grid");
        sv->onContextAction (CtxShowGrid);
        wv->onContextAction (CtxShowGrid);
        CHECK (app.settings.showAmpGrid && app.settings.showFreqGrid && cfg->viewToggleFor ("freqGrid")->getToggleState(), "#328: both back");

        // ---- Configuration: a list beside each grid's check box.
        CHECK (cfg->viewToggleFor ("thirdOctGrid") == nullptr && ! cfg->viewToggleLabels().joinIntoString (",").contains ("Octave"), "#328: no Show 1/3 Octave Grid");
        CHECK (cfg->viewToggleStyleFor ("toolbar") == nullptr && ! cfg->setViewToggleStyle ("toolbar", 0), "#328: no list beside the others");
        auto* amp = cfg->viewToggleStyleFor ("ampGrid");
        auto* freq = cfg->viewToggleStyleFor ("freqGrid");
        CHECK (amp != nullptr && freq != nullptr, "#328: the two lists");
        if (amp == nullptr || freq == nullptr) { win.reset(); return; }
        for (auto* c : { amp, freq })
            CHECK (c->getNumItems() == 2 && c->getItemText (0) == "Dark Gray Lines" && c->getItemText (1) == "Light Gray Dashes" && c->getSelectedItemIndex() == 0, "#328: dark gray lines, light gray dashes");
        cfg->showTab (1);
        for (const int w : { 420, 280 })
        {
            cfg->setSize (w, 560);
            auto* box = cfg->viewToggleFor ("ampGrid");
            auto* row = amp->getParentComponent();
            CHECK (amp->getX() >= box->getRight() && amp->getRight() <= row->getWidth() && row->getRight() <= w && amp->getX() == freq->getX()
                       && amp->getWidth() >= 70 && amp->getHeight() >= 20,
                   "#328: at the right of the text, aligned, in a panel of " + juce::String (w) + ": " + amp->getBounds().toString());
            snapshot (*cfg, "grid328_config_" + juce::String (w));
        }

        auto picture = [&] (juce::Component& c)
        {
            juce::Image img (juce::Image::ARGB, c.getWidth(), c.getHeight(), true);
            { juce::Graphics g (img); c.paint (g); }
            return img;
        };
        const auto waveSolid = picture (*wv);
        freq->setSelectedItemIndex (1, juce::sendNotificationSync);
        CHECK (app.settings.freqGridDashed && ! app.settings.ampGridDashed && app.recentStore->getIntValue ("freq_grid_dashed", -1) == 1
                   && app.recentStore->getIntValue ("amp_grid_dashed", -1) == 0, "#328: the frequency grid in dashes, saved");
        CHECK (differing (waveSolid, picture (*wv), wv->getLocalBounds()) == 0, "#328: the amplitude grid has not changed");
        CHECK (cfg->setViewToggleStyle ("ampGrid", 1) && app.settings.ampGridDashed && app.recentStore->getIntValue ("amp_grid_dashed", -1) == 1, "#328: then the amplitude grid");
        const auto waveDashed = picture (*wv);
        CHECK (differing (waveSolid, waveDashed, wv->getLocalBounds()) > 200, "#328: drawn in dashes");
        snapshot (*wv, "grid328_wave_dashed");
        {
            Application again (store);
            CHECK (again.settings.ampGridDashed && again.settings.freqGridDashed, "#328: remembered");
        }
        CHECK (cfg->setViewToggleStyle ("ampGrid", 0) && differing (waveSolid, picture (*wv), wv->getLocalBounds()) == 0, "#328: dark gray lines again");

        // ---- AI control.
        auto call = [&app] (const char* cmd, const char* json)
        {
            sc::control::InvokeOptions io;
            io.source = "test";
            return sc::control::CommandRegistry::instance().invoke (app, cmd, juce::JSON::parse (juce::String (json)), {}, io);
        };
        CHECK (ctlOk (call ("settings.set", R"({"values":{"amp_grid_dashed":true,"freq_grid_dashed":false}})")) && app.settings.ampGridDashed
                   && ! app.settings.freqGridDashed && amp->getSelectedItemIndex() == 1 && freq->getSelectedItemIndex() == 0, "#328: settings.set: the lists follow");
        const auto r = call ("settings.get", R"({"keys":["amp_grid_dashed","freq_grid_dashed"]})");
        CHECK (ctlOk (r) && (bool) ctlResult (r)["values"]["amp_grid_dashed"] && ! (bool) ctlResult (r)["values"]["freq_grid_dashed"], "#328: settings.get");

        // ---- The Scale form's list, and its choice applied.
        win->openScaleForm ((int) sc::axes::Kind::Frequency);
        auto* form = win->scaleFormPanel();
        juce::ComboBox* units = nullptr;
        std::function<void (juce::Component&)> find = [&] (juce::Component& c)
        {
            for (auto* ch : c.getChildren())
            {
                if (auto* box = dynamic_cast<juce::ComboBox*> (ch))
                    for (int i = 0; i < box->getNumItems(); ++i)
                        if (box->getItemText (i) == "Musical Notes") units = box;
                find (*ch);
            }
        };
        if (form != nullptr) find (*form);
        CHECK (units != nullptr && units->getNumItems() == 5 && units->getItemText (0) == "Hz" && units->getItemText (1) == "Hz (1/3 Octave)"
                   && units->getItemText (2) == "Musical Notes" && units->getText() == "Hz", "#328: the Scale form's units");
        if (units != nullptr)
        {
            units->setSelectedItemIndex (2, juce::sendNotificationSync);
            CHECK (app.specFreqUnits == sc::axes::kFreqNotes, "#328: Musical Notes picked: applied");
            snapshot (*form, "grid328_scale_form");
            picture (*sv);
            bool notes = ! sv->freqAxisLabels().empty();
            for (const auto& l : sv->freqAxisLabels()) notes = notes && ! l.first.contains ("Hz");
            CHECK (notes, "#328: the spectrogram's axis in notes");
        }
        win.reset();
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#328: no assertion");
}

static void testFrequencyUnitsAnalysis328()
{
    using namespace grid328;
    using namespace sc::axes;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("grid328a.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("grid328a.wav");
    CHECK (writeWav (wav, 1, 16000.0, 32000, [] (int, int64_t n, double rate)
                     { return (float) (0.5 * std::sin (2.0 * juce::MathConstants<double>::pi * 880.0 * (double) n / rate)); }), "#328: a tone of 880 Hz");
    {
        Application app (store);
        CHECK (app.openFile (wav), "#328: open");
        auto list = app.axisEntries;
        for (const auto& [name, units] : { std::pair<const char*, int> { "Notes", kFreqNotes }, { "Thirds", kFreqThirdOctave } })
        {
            Entry e;
            e.kind = Kind::Frequency;
            e.name = name;
            e.units = units;
            e.visible = true;
            list.push_back (e);
        }
        CHECK (app.setAxisEntries (list, "Scale"), "#328: two more axes");
        int notes = -1, thirds = -1;
        for (int i = 0; i < (int) app.axisEntries.size(); ++i)
        {
            if (app.axisEntries[(size_t) i].name == "Notes") notes = i;
            if (app.axisEntries[(size_t) i].name == "Thirds") thirds = i;
        }
        CHECK (notes >= 0 && thirds >= 0, "#328: found");

        FFTAnalysisView view (app);
        view.setSize (560, 340);
        for (const int mode : { 0, 1, 3, 5 })   // linear, log, Freq vs Time, Amp vs Freq
        {
            view.setAxisMode (mode);
            for (const int unit : { -1, notes, thirds })
            {
                view.setFrequencyUnitEntry (unit);
                CHECK (view.freqTickLabel (1250.0) == (unit == notes ? noteText (1250.0) : juce::String ("1.25k")) && view.freqTickLabel (880.0) == (unit == notes ? "A5" : "880"),
                       "#328: the panel's labels: " + view.freqTickLabel (1250.0));
                juce::Image img (juce::Image::RGB, 560, 340, true);
                { juce::Graphics g (img); view.paint (g); }
                snapshot (view, "grid328_fft_mode" + juce::String (mode) + (unit == notes ? "_notes" : unit == thirds ? "_thirds" : "_hz"));
            }
        }

        // The columns of a table made from the spectral selection.
        app.doc()->spectralSel.addRect (0.4, 1.4, 700.0, 1100.0, false);
        std::string err;
        const auto csv = juce::StringArray::fromLines (app.freqVsTimeCsv (&err));
        CHECK (csv.size() > 2, "#328: the table: " + juce::String (err));
        if (csv.size() > 2)
        {
            const auto head = juce::StringArray::fromTokens (csv[0], "\t", ""), row = juce::StringArray::fromTokens (csv[2], "\t", "");
            const int hz = head.indexOf ("ch1_Hz"), midi = head.indexOf ("ch1_Notes (MIDI)"), third = head.indexOf ("ch1_Thirds");
            CHECK (hz >= 0 && midi > hz && third > midi, "#328: a column for each: " + csv[0]);
            if (hz >= 0 && midi > hz && third > midi)
                CHECK (std::abs (row[midi].getDoubleValue() - 81.0) < 0.5 && std::abs (row[midi].getDoubleValue() - sc::music::hzToMidi (row[hz].getDoubleValue())) < 0.01
                           && std::abs (row[third].getDoubleValue() - row[hz].getDoubleValue()) < 0.01, "#328: A5 is 81: " + csv[2]);
        }
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#328: no assertion");
}
