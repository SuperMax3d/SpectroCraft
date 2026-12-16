// Issue #273 (Max): sessions with several files. The waveform follows a
// trimmed file moved in the session; the main file can be trimmed too; Shift
// + drag of a file's edge repeats it (its visible part), with indicators where
// it repeats - moving the first one changes the repeated length, the total
// stays. Included by tests/UnitTests.cpp after sessions.inc (scsessiontest).

namespace s273
{
    template <typename View>
    static juce::Image render (View& v)
    {
        juce::Image img (juce::Image::ARGB, v.getWidth(), v.getHeight(), true);
        juce::Graphics g (img);
        v.paint (g);
        return img;
    }

    static int differingPixels (const juce::Image& a, const juce::Image& b)
    {
        int n = 0;
        for (int y = 0; y < a.getHeight(); ++y)
            for (int x = 0; x < a.getWidth(); ++x)
                if (a.getPixelAt (x, y) != b.getPixelAt (x, y)) ++n;
        return n;
    }

    /** The mipmap levels agree with the samples (min / max of each block). */
    static bool mipmapsMatch (const AudioEngine& e, juce::String& why)
    {
        const int64_t n = e.numSamples();
        for (const auto& lv : e.mipmaps())
            for (int ch = 0; ch < e.numChannels(); ++ch)
                for (int64_t i = 0; i * lv.factor < n; i += 7)
                {
                    const int64_t s = i * lv.factor, cnt = std::min<int64_t> (lv.factor, n - s);
                    std::vector<float> buf ((size_t) cnt);
                    e.readSamples (ch, s, cnt, buf.data());
                    const auto mm = std::minmax_element (buf.begin(), buf.end());
                    if (std::abs (*mm.first - lv.min[(size_t) ch][(size_t) i]) > 1e-6f
                        || std::abs (*mm.second - lv.max[(size_t) ch][(size_t) i]) > 1e-6f)
                    {
                        why = "level " + juce::String (lv.factor) + " block " + juce::String (i);
                        return false;
                    }
                }
        return true;
    }
}

static void testSessionsWaveformAfterMove273()
{
    using namespace scsessiontest;
    using namespace s273;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File dir = makeTempFile ("sc_sessions_273w");
    dir.deleteRecursively();
    dir.createDirectory();
    const juce::File fm = dir.getChildFile ("main.wav"), fb = dir.getChildFile ("b.wav");
    writeWav (fm, 1, 8000.0, 16000, [] (int, int64_t f, double) { return (float) (0.2 * std::sin ((double) f * 0.01)); });
    writeWav (fb, 1, 8000.0, 32000, [] (int, int64_t f, double) { return f < 24000 ? 0.05f : (float) (0.9 * std::sin ((double) f * 0.03)); });
    const juce::File store = dir.getChildFile ("store.recent");
    {
        Application app (store);
        CHECK (app.openFile (fm), "#273: main opens");
        FileDoc* d = app.doc();
        if (d == nullptr) return;
        std::string err;
        // b right after the main file, its first 3 s hidden (its loud last second stays).
        CHECK (app.addSessionFilesAt ({ fb }, 0, 16000, &err) && app.trimSessionFile (1, 40000, 8000, &err),
               "#273: b after main, trimmed from its left: " + juce::String (err));
        std::unique_ptr<MainWindow> win (new MainWindow (app, "sessions273"));
        win->setSize (1200, 800);
        win->resized();
        auto* wave = win->waveformViewComp();
        CHECK (wave != nullptr, "#273: the waveform view");
        if (wave == nullptr) return;
        win->applyTimeWindow (0.0, 6.0);   // the whole session (6 s)
        CHECK (std::abs (wave->getViewEnd() - 6.0) < 1e-9, "#273: the views show the whole session");
        // Moved left, next to the main file: the session is 3 s long now.
        CHECK (app.moveSessionFile (1, 0, 16000, &err) && d->session.clips[1].offset == 16000,
               "#273: b moved next to main: " + juce::String (err));
        const double dur = d->engine.duration();
        CHECK (std::abs (dur - 3.0) < 1e-9 && wave->getViewEnd() <= dur + 1e-9 && app.viewEnd <= dur + 1e-9
                   && win->spectralViewComp() != nullptr && std::abs (win->spectralViewComp()->getViewEnd() - wave->getViewEnd()) < 1e-9,
               "#273: both views follow the shorter session (the waveform kept the old length): "
                   + juce::String (wave->getViewEnd()) + " s of " + juce::String (dur) + " s");
        juce::String why;
        CHECK (mipmapsMatch (d->engine, why), "#273: the waveform's levels follow the move: " + why);
        const auto shown = render (*wave);
        WaveformView fresh (app);
        fresh.setSize (wave->getWidth(), wave->getHeight());
        fresh.setVisibleChannels (app.visibleChannels);
        fresh.setViewRange (wave->getViewStart(), wave->getViewEnd());
        fresh.setSelection (app.selection);
        fresh.setPlayhead (app.playhead);
        CHECK (differingPixels (shown, render (fresh)) == 0,
               "#273: the waveform after the move draws what a new view draws: " + juce::String (differingPixels (shown, render (fresh))));
        win.reset();
    }
    dir.deleteRecursively();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#273: no JUCE assertion (waveform)");
}

static void testSessionsMainTrim273()
{
    using namespace scsessiontest;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File dir = makeTempFile ("sc_sessions_273m");
    dir.deleteRecursively();
    dir.createDirectory();
    const juce::File fm = dir.getChildFile ("main.wav"), fb = dir.getChildFile ("b.wav");
    writeWav (fm, 1, 8000.0, 8000, [] (int ch, int64_t f, double) { return sig (1, ch, f); });
    writeWav (fb, 1, 8000.0, 4000, [] (int ch, int64_t f, double) { return sig (2, ch, f); });
    const juce::File store = dir.getChildFile ("store.recent");
    {
        Application app (store);
        CHECK (app.openFile (fm), "#273: main opens");
        FileDoc* d = app.doc();
        if (d == nullptr) return;
        auto& eng = d->engine;
        std::string err;
        CHECK (app.addSessionTrack (1, &err) && app.addSessionFilesAt ({ fb }, 1, 2000, &err), "#273: b on track 2");
        // The main file's first 1000 and last 500 samples hidden.
        CHECK (app.trimSessionFile (0, 1000, 6500, &err) && d->session.clips[0].headLength == 1000
                   && d->session.clips[0].tailLength == 500 && sampleIs (eng, 0, 999, 0.0f)
                   && sampleIs (eng, 0, 1000, sig (1, 0, 1000)) && sampleIs (eng, 0, 7499, sig (1, 0, 7499))
                   && eng.numSamples() == 7500,
               "#273: the main file trimmed at both ends: " + juce::String (err));
        CHECK (! app.trimSessionFile (0, 500, 7000, &err) || d->session.clips[0].offset == 500,
               "#273: its start can come back out");
        app.undoStep();
        CHECK (d->session.clips[0].offset == 1000 && d->session.clips[0].length == 6500, "#273: undo");
        // An edit in its visible part, saved: the main file is whole on disk.
        app.setSelection ({ 0.25, 0.3 });   // 2000..2400
        app.changeGain (6.0f);
        CHECK (app.saveDocument (*d, fm, false, &err), "#273: save: " + juce::String (err));
        AudioEngine back;
        CHECK (back.loadFile (fm) && back.numSamples() == 8000 && sampleIs (back, 0, 0, sig (1, 0, 0))
                   && sampleIs (back, 0, 7999, sig (1, 0, 7999))
                   && sampleIs (back, 0, 2100, sig (1, 0, 2100) * std::pow (10.0f, 0.3f)),
               "#273: the main file on disk is whole, hidden parts included, with the edit");
    }
    {
        Application app (store);
        CHECK (app.openFile (fm), "#273: reopen");
        FileDoc* d = app.doc();
        if (d == nullptr) return;
        CHECK (d->session.clips.size() == 2 && d->session.clips[0].headLength == 1000 && d->session.clips[0].tailLength == 500
                   && d->session.clips[0].offset == 1000 && d->session.clips[0].length == 6500
                   && sampleIs (d->engine, 0, 1000, sig (1, 0, 1000)) && sampleIs (d->engine, 0, 999, 0.0f),
               "#273: the main file's trims come back with the session");
    }
    // The gesture: the main file's edges are handles too.
    {
        sc::session::Session s;
        s.laneChannels = { 1 };
        s.clips = { { juce::File ("/tmp/m.wav"), 0, 0, 8000 }, { juce::File ("/tmp/b.wav"), 0, 9000, 1000 } };
        sc::session::ViewGeometry g;
        g.rowChannel = { 0 };
        g.rows = { { 0, 0, 840, 100 } };
        g.plot = { 40, 0, 800, 100 };
        g.rate = 8000.0;
        g.timeToX = [] (double t) { return 40.0 + t * 400.0; };   // 1 s = 400 px, 20 samples/px
        g.xToTime = [] (int x) { return (x - 40) / 400.0; };
        bool left = true;
        CHECK (sc::session::TrimGesture::edgeAt (s, g, { 440, 50 }, &left) == 0 && ! left,
               "#273: the main file's right edge is a handle");
        sc::session::TrimGesture t;
        CHECK (t.begin (s, g, { 440, 50 }), "#273: a drag on it starts");
        t.drag (s, g, { 340, 50 }, false, 0.0);
        CHECK (t.target().clip == 0 && t.target().length == 6000 && ! t.target().repeat, "#273: the main file trimmed by the drag");
    }
    dir.deleteRecursively();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#273: no JUCE assertion (main trim)");
}

static void testSessionsRepeat273()
{
    using namespace scsessiontest;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File dir = makeTempFile ("sc_sessions_273r");
    dir.deleteRecursively();
    dir.createDirectory();
    const juce::File fm = dir.getChildFile ("main.wav"), fb = dir.getChildFile ("b.wav");
    writeWav (fm, 1, 8000.0, 4000, [] (int ch, int64_t f, double) { return sig (1, ch, f); });
    writeWav (fb, 1, 8000.0, 3000, [] (int ch, int64_t f, double) { return sig (2, ch, f); });
    const juce::File store = dir.getChildFile ("store.recent");
    {
        Application app (store);
        CHECK (app.openFile (fm), "#273: main opens");
        FileDoc* d = app.doc();
        if (d == nullptr) return;
        auto& eng = d->engine;
        std::string err;
        CHECK (app.addSessionTrack (1, &err) && app.addSessionFilesAt ({ fb }, 1, 1000, &err)
                   && app.trimSessionFile (1, 1500, 1000, &err),
               "#273: b on track 2, its samples 500..1500 shown at 1500: " + juce::String (err));
        const uint64_t savedBefore = d->session.clips[1].savedHash;

        // Repeated to the right: 1500..5500, four copies of the 1000 samples.
        CHECK (app.repeatSessionFile (1, 1500, 4000, &err) && d->session.clips[1].repeats()
                   && d->session.clips[1].loopLength == 1000 && d->session.clips[1].loopPhase == 0,
               "#273: Shift + drag of the right edge repeats b: " + juce::String (err));
        bool tiled = true;
        for (int64_t t = 1500; t < 5500; t += 97)
            tiled = tiled && sampleIs (eng, 1, t, sig (2, 0, 500 + (t - 1500) % 1000));
        CHECK (tiled && eng.numSamples() == 5500 && d->session.clips[1].savedHash == savedBefore,
               "#273: the visible part repeats; the file itself is unchanged");
        // And to the left: 700..5500, the copy in place stays where it was.
        CHECK (app.repeatSessionFile (1, 700, 4800, &err) && d->session.clips[1].loopPhase == 800
                   && sampleIs (eng, 1, 700, sig (2, 0, 500 + 200)) && sampleIs (eng, 1, 1500, sig (2, 0, 500)),
               "#273: repeated to the left too: " + juce::String (err));
        CHECK (! app.repeatSessionFile (1, 1600, 500, &err), "#273: at least one whole copy stays");
        CHECK (! app.trimSessionFile (1, 1500, 900, &err), "#273: a repeated file is not trimmed");

        // An edit in a later copy goes to every copy (one chained step).
        app.setSelection ({ 3600.0 / 8000.0, 3700.0 / 8000.0 });   // copy 3, unit samples 100..200
        app.selectionRow = -1;
        app.changeGain (6.0f);
        CHECK (app.syncLinkedSessionFiles(), "#273: the copies follow the edit");
        const float k = std::pow (10.0f, 0.3f);
        CHECK (sampleIs (eng, 1, 1650, sig (2, 0, 650) * k) && sampleIs (eng, 1, 2650, sig (2, 0, 650) * k)
                   && sampleIs (eng, 1, 750, sig (2, 0, 750)) && sampleIs (eng, 1, 1750, sig (2, 0, 750)),
               "#273: the edited samples in every copy, the others unchanged");
        app.undoStep();
        CHECK (sampleIs (eng, 1, 1650, sig (2, 0, 650)) && sampleIs (eng, 1, 3650, sig (2, 0, 650)),
               "#273: one undo takes the edit and its copies back");
        app.redoStep();

        // The indicator: 600 samples repeat now (more of the file hidden), same range.
        CHECK (app.setSessionLoopLength (1, 600, &err) && d->session.clips[1].loopLength == 600
                   && d->session.clips[1].offset == 700 && d->session.clips[1].length == 4800
                   && d->session.clips[1].tailLength == 1900 && sampleIs (eng, 1, 2100, sig (2, 0, 500))
                   && sampleIs (eng, 1, 2099, sig (2, 0, 1099)),
               "#273: the indicator moved: the repeated part is 600 samples, the total stays: " + juce::String (err));
        CHECK (app.setSessionLoopLength (1, 1200, &err) && d->session.clips[1].loopLength == 1200
                   && sampleIs (eng, 1, 2600, sig (2, 0, 1000)),
               "#273: and longer: more of the file repeats");

        // Saved: b on disk is whole (3000 samples) with the edit, not repeated.
        CHECK (app.saveDocument (*d, fm, false, &err), "#273: save: " + juce::String (err));
        AudioEngine back;
        CHECK (back.loadFile (fb) && back.numSamples() == 3000 && sampleIs (back, 0, 650, sig (2, 0, 650) * k)
                   && sampleIs (back, 0, 2999, sig (2, 0, 2999)),
               "#273: the file is written once, with the edit");
    }
    {
        Application app (store);
        CHECK (app.openFile (fm), "#273: reopen");
        FileDoc* d = app.doc();
        if (d == nullptr) return;
        const auto& c = d->session.clips.size() > 1 ? d->session.clips[1] : d->session.clips[0];
        CHECK (d->session.clips.size() == 2 && c.repeats() && c.loopLength == 1200 && c.offset == 700 && c.length == 4800
                   && sampleIs (d->engine, 1, 900, sig (2, 0, 500)) && sampleIs (d->engine, 1, 1500, sig (2, 0, 1100)),
               "#273: the repeat comes back with the session");
        // The main file repeats too.
        std::string err;
        CHECK (app.repeatSessionFile (0, 0, 10000, &err) && d->session.clips[0].repeats()
                   && sampleIs (d->engine, 0, 4000 + 123, sig (1, 0, 123)) && sampleIs (d->engine, 0, 8123, sig (1, 0, 123)),
               "#273: the main file repeated: " + juce::String (err));
        CHECK (app.saveDocument (*d, fm, false, &err), "#273: save with the main file repeated");
        AudioEngine back;
        CHECK (back.loadFile (fm) && back.numSamples() == 4000, "#273: the main file on disk is itself, once");
    }

    // The gestures: Shift past the end repeats; the indicator.
    {
        sc::session::Session s;
        s.laneChannels = { 1, 1 };
        s.clips = { { juce::File ("/tmp/m.wav"), 0, 0, 4000 }, { juce::File ("/tmp/b.wav"), 1, 1000, 1000 } };
        sc::session::ViewGeometry g;
        g.rowChannel = { 0, 1 };
        g.rows = { { 0, 0, 840, 100 }, { 0, 105, 840, 100 } };
        g.plot = { 40, 0, 800, 205 };
        g.rate = 8000.0;
        g.timeToX = [] (double t) { return 40.0 + t * 800.0; };   // 10 samples/px
        g.xToTime = [] (int x) { return (x - 40) / 800.0; };
        sc::session::TrimGesture t;
        CHECK (t.begin (s, g, { 240, 150 }), "#273: b's right edge");
        t.drag (s, g, { 540, 150 }, false, 0.0, false);
        CHECK (t.target().length == 1000 && ! t.target().repeat, "#273: without Shift, not past the file's end");
        t.drag (s, g, { 540, 150 }, false, 0.0, true);
        CHECK (t.target().length == 4000 && t.target().repeat, "#273: with Shift, it repeats past its end");
        t.drag (s, g, { 160, 150 }, false, 0.0, true);
        CHECK (t.target().length == 1000, "#273: repeating keeps one whole copy");
        t.end();

        s.clips[1].loopLength = 1000;
        s.clips[1].length = 3500;
        CHECK (sc::session::LoopGesture::indicatorAt (s, g, { 240, 150 }) == 1
                   && sc::session::LoopGesture::indicatorAt (s, g, { 300, 150 }) == -1,
               "#273: the indicator at the end of the copy in place");
        sc::session::LoopGesture lg;
        CHECK (lg.begin (s, g, { 240, 150 }), "#273: the indicator is dragged");
        lg.drag (s, g, { 200, 150 });
        CHECK (lg.end().loopLength == 600, "#273: 40 px to the left: 600 samples repeat");
        juce::Image img (juce::Image::ARGB, 840, 205, true);
        juce::Graphics gr (img);
        sc::session::paintRepeats (gr, s, g);
        CHECK (img.getPixelAt (240, 118).getAlpha() > 0 && img.getPixelAt (340, 118).getAlpha() > 0,
               "#273: the indicator and the next copy's start are drawn");
    }
    dir.deleteRecursively();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#273: no JUCE assertion (repeat)");
}
