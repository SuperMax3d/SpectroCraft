// Issue #296 (Max): the last file of a session could not be repeated - its
// right edge is the end of the tracks, and the drag stopped there (the views'
// xToTime stops at the plot). The edge now follows the mouse past the plot
// (and, with the unbounded mouse, past the screen's edge), the window widens
// to show where it ended. File > Transform to Session makes the open file,
// alone, a session: its border shows and its edges trim or repeat it.
// Included by tests/UnitTests.cpp after sessions_273.inc (scsessiontest).

namespace s296
{
    // A view's geometry: 1 s = 800 px from x = 40, xToTime stopping at the
    // plot like the views' (WaveformView::xToTime, SpectralView::xToTime).
    static sc::session::ViewGeometry viewLike (int rows)
    {
        sc::session::ViewGeometry g;
        for (int i = 0; i < rows; ++i)
        {
            g.rowChannel.push_back (i);
            g.rows.push_back ({ 0, i * 105, 840, 100 });
        }
        g.plot = { 40, 0, 800, rows * 105 - 5 };
        g.rate = 8000.0;
        g.timeToX = [] (double t) { return 40.0 + t * 800.0; };   // 10 samples / px
        g.xToTime = [] (int x) { return (std::clamp (x, 40, 840) - 40) / 800.0; };
        return g;
    }

    static bool anyPixelIn (const juce::Image& img, juce::Rectangle<int> r)
    {
        for (int y = r.getY(); y < r.getBottom(); ++y)
            for (int x = r.getX(); x < r.getRight(); ++x)
                if (img.getPixelAt (x, y).getAlpha() > 0) return true;
        return false;
    }

    /** Left drag of the view's file edge at (x, y) to x + dx, with Shift (repeat) or not. */
    template <typename View>
    static void dragEdge (View& v, int x, int y, int dx, bool shift)
    {
        const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier
                                      | (shift ? juce::ModifierKeys::shiftModifier : 0));
        v.mouseDown (mkMouse (v, x, y, lmb));
        v.mouseDrag (mkMouse (v, x + dx / 2, y, lmb));
        v.mouseDrag (mkMouse (v, x + dx, y, lmb));
        v.mouseUp (mkMouse (v, x + dx, y, lmb));
    }
}

static void testSessions296Gestures()
{
    using namespace s296;
    using namespace sc::session;
    const int assertsBefore = scAssertCounter().count.load();
    Session s;
    s.laneChannels = { 1 };
    // b is the last file: it ends the tracks at 1 s (8000), the plot's right edge.
    s.clips = { { juce::File ("/tmp/m.wav"), 0, 0, 4000 }, { juce::File ("/tmp/b.wav"), 0, 4000, 4000 } };
    const auto g = viewLike (1);

    CHECK (std::abs (timeAtX (g, 440) - 0.5) < 1e-12 && std::abs (timeAtX (g, 1040) - 1.25) < 1e-12
               && std::abs (timeAtX (g, 0) + 0.05) < 1e-12 && std::abs (g.xToTime (1040) - 1.0) < 1e-12,
           "#296: past the plot, the time goes on at the plot's scale (the view's own stops at the end)");
    CHECK (pastPlot (g, 840) == 0 && pastPlot (g, 841) == 1 && pastPlot (g, 39) == -1, "#296: past the plot's edges");

    TrimGesture t;
    bool left = true;
    CHECK (TrimGesture::edgeAt (s, g, { 840, 50 }, &left) == 1 && ! left, "#296: b's right edge, at the end of the tracks");
    CHECK (t.begin (s, g, { 840, 50 }), "#296: the drag starts on it");
    t.drag (s, g, { 1040, 50 }, false, 0.0, true);
    CHECK (t.target().clip == 1 && t.target().repeat && t.target().length == 6000 && t.target().past == 1,
           "#296: Shift + drag 200 px past the end repeats b by 200 px (2000 samples), not 0: "
               + juce::String (t.target().length));
    {
        juce::Image img (juce::Image::ARGB, 900, 100, true);
        juce::Graphics gr (img);
        t.paint (gr, s, g);
        CHECK (anyPixelIn (img, { 700, 40, 130, 20 }), "#296: the preview says where the edge is, out of sight");
    }
    t.drag (s, g, { 3040, 50 }, false, 0.0, true);   // the unbounded mouse, far past the screen
    CHECK (t.target().length == 26000, "#296: as far as the mouse goes: " + juce::String (t.target().length));
    t.drag (s, g, { 700, 50 }, false, 0.0, true);
    CHECK (t.target().length == 4000 && t.target().past == 0, "#296: back inside, one whole copy stays");
    t.end();

    CHECK (t.begin (s, g, { 840, 50 }), "#296: again");
    t.drag (s, g, { 1040, 50 }, false, 0.0, false);
    CHECK (! t.target().repeat && t.target().length == 4000, "#296: without Shift, the edge stops at the file's end");
    t.end();

    MoveGesture m;
    CHECK (m.begin (s, g, { 640, 50 }), "#296: b grabbed in its middle");
    m.drag (s, g, { 1140, 50 }, false, 0.0);
    CHECK (m.target().clip == 1 && m.target().valid && m.target().offset == 9000 && m.target().past == 1,
           "#296: moved past the end of the tracks by the mouse's movement: " + juce::String (m.target().offset));
    m.end();

    // The window after a drop past the plot shows where the file ended up.
    auto after = s;
    after.clips[1].length = 6000;
    const auto w = revealedWindow (after, 1, 1, 8000.0, { 0.2, 1.0 });
    CHECK (std::abs (w.getStart() - 0.2) < 1e-12 && std::abs (w.getEnd() - 1.25) < 1e-12,
           "#296: dropped past the right edge, the window widens to its end");
    after.clips[1].offset = 500;
    const auto wl = revealedWindow (after, 1, -1, 8000.0, { 0.2, 1.0 });
    CHECK (std::abs (wl.getStart() - 0.0625) < 1e-12 && std::abs (wl.getEnd() - 1.0) < 1e-12,
           "#296: past the left edge, to its start");
    CHECK (revealedWindow (after, 1, 0, 8000.0, { 0.2, 1.0 }) == juce::Range<double> (0.2, 1.0),
           "#296: released inside, the window stays");

    // The flag of File > Transform to Session.
    Session one;
    one.laneChannels = { 1 };
    one.clips = { { juce::File ("/tmp/m.wav"), 0, 0, 4000 } };
    CHECK (! one.active(), "#296: a plain file is no session");
    one.transformed = true;
    const auto v = toVar (one, juce::File ("/tmp"));
    const auto back = fromVar (v, juce::File ("/tmp"), juce::File ("/tmp/m.wav"), 1, 4000);
    CHECK (one.active() && (bool) v.getProperty ("transformed", false) && back.transformed && back.active()
               && back.clips.size() == 1 && back.clips[0].length == 4000,
           "#296: transformed, the file alone is a session, and it is saved so");
    CHECK (scAssertCounter().count.load() == assertsBefore, "#296: no JUCE assertion (gestures)");
}

static void testSessions296Views()
{
    using namespace scsessiontest;
    using namespace s296;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File dir = makeTempFile ("sc_sessions_296v");
    dir.deleteRecursively();
    dir.createDirectory();
    const juce::File fm = dir.getChildFile ("main.wav"), fb = dir.getChildFile ("b.wav");
    writeWav (fm, 1, 8000.0, 8000, [] (int ch, int64_t f, double) { return sig (1, ch, f); });
    writeWav (fb, 1, 8000.0, 4000, [] (int ch, int64_t f, double) { return sig (2, ch, f); });
    const juce::File store = dir.getChildFile ("store.recent");
    {
        Application app (store);
        CHECK (app.openFile (fm), "#296: main opens");
        FileDoc* d = app.doc();
        if (d == nullptr) return;
        std::string err;
        CHECK (app.addSessionFilesAt ({ fb }, 0, 8000, &err) && d->engine.numSamples() == 12000,
               "#296: b is the last file, 1 s .. 1.5 s: " + juce::String (err));
        std::unique_ptr<MainWindow> win (new MainWindow (app, "sessions296"));
        win->setSize (1200, 800);
        win->resized();
        app.moveTool = true;

        // In each view: Shift + drag of b's right edge 150 px past the end of the tracks.
        for (int pass = 0; pass < 2; ++pass)
        {
            win->applyTimeWindow (0.0, 1.5);   // the whole session
            win->syncSharedState();
            const char* name = pass == 0 ? "waveform" : "spectrogram";
            sc::session::ViewGeometry geo;
            juce::Component* view = nullptr;
            if (pass == 0 && win->waveformViewComp() != nullptr) { geo = win->waveformViewComp()->sessionGeometry(); view = win->waveformViewComp(); }
            if (pass == 1 && win->spectralViewComp() != nullptr) { geo = win->spectralViewComp()->sessionGeometry(); view = win->spectralViewComp(); }
            CHECK (view != nullptr && ! geo.rows.empty(), juce::String ("#296: the ") + name + " view");
            if (view == nullptr || geo.rows.empty()) continue;
            const int x = (int) std::lround (geo.timeToX (1.5)), y = geo.rows[0].getCentreY();
            const double perPx = 1.5 / (double) geo.plot.getWidth();
            CHECK (std::abs (x - geo.plot.getRight()) <= 1, juce::String ("#296: b's end is the plot's right edge (") + name + ")");
            if (pass == 0) dragEdge (*win->waveformViewComp(), x, y, 150, true);
            else           dragEdge (*win->spectralViewComp(), x, y, 150, true);
            const auto& b = d->session.clips[1];
            const double want = 150.0 * perPx * 8000.0;
            CHECK (b.repeats() && b.offset == 8000 && std::abs ((double) (b.length - 4000) - want) < 2.0 * perPx * 8000.0 + 1.0,
                   juce::String ("#296: b repeats past the end of the tracks by the mouse's movement (") + name + "): "
                       + juce::String (b.length - 4000) + " samples, about " + juce::String (want, 0) + " wanted");
            CHECK (sampleIs (d->engine, 0, 12000 + 123, sig (2, 0, 123)), juce::String ("#296: its copy plays after it (") + name + ")");
            const double dur = d->engine.duration();
            CHECK (std::abs (app.viewEnd - dur) < 1e-9 && std::abs (app.viewStart) < 1e-9
                       && std::abs (win->waveformViewComp()->getViewEnd() - dur) < 1e-9
                       && std::abs (win->spectralViewComp()->getViewEnd() - dur) < 1e-9,
                   juce::String ("#296: the window widens to the new end (") + name + "): " + juce::String (app.viewEnd)
                       + " of " + juce::String (dur));
            app.undoStep();
            CHECK (! d->session.clips[1].repeats() && d->engine.numSamples() == 12000, juce::String ("#296: undo (") + name + ")");
        }
        win.reset();
    }
    dir.deleteRecursively();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#296: no JUCE assertion (views)");
}

static void testSessions296Transform()
{
    using namespace scsessiontest;
    using namespace s296;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File dir = makeTempFile ("sc_sessions_296t");
    dir.deleteRecursively();
    dir.createDirectory();
    const juce::File fm = dir.getChildFile ("main.wav");
    writeWav (fm, 1, 8000.0, 8000, [] (int ch, int64_t f, double) { return sig (1, ch, f); });
    const juce::File store = dir.getChildFile ("store.recent");
    auto menuItem = [] (MainWindow& w, bool& enabled)
    {
        const int fIdx = w.getMenuBarNames().indexOf ("File");
        const auto fileMenu = w.getMenuForIndex (fIdx, "File");
        bool listed = false;
        for (juce::PopupMenu::MenuItemIterator it (fileMenu); it.next();)
            if (it.getItem().itemID == MainWindow::FileTransformToSession)
            {
                listed = it.getItem().text == "Transform to Session";
                enabled = it.getItem().isEnabled;
            }
        return listed;
    };
    {
        Application app (store);
        CHECK (app.openFile (fm), "#296: main opens");
        FileDoc* d = app.doc();
        if (d == nullptr) return;
        auto& eng = d->engine;
        std::unique_ptr<MainWindow> win (new MainWindow (app, "sessions296t"));
        win->setSize (1200, 800);
        win->resized();
        bool enabled = false;
        CHECK (! d->session.active() && ! app.sessionBordersShown() && menuItem (*win, enabled) && enabled,
               "#296: a plain file; File > Transform to Session is there");
        win->menuItemSelected (MainWindow::FileTransformToSession, win->getMenuBarNames().indexOf ("File"));
        CHECK (d->session.active() && d->session.transformed && d->session.clips.size() == 1
                   && d->session.clips[0].length == 8000 && eng.numSamples() == 8000 && sampleIs (eng, 0, 4321, sig (1, 0, 4321))
                   && app.sessionBordersShown() && menuItem (*win, enabled) && ! enabled && ! app.canTransformToSession(),
               "#296: the file alone is a session now (its border shows), its audio unchanged; the item is greyed");
        std::string err;
        CHECK (! app.transformToSession (&err) && ! err.empty(), "#296: not twice");
        app.undoStep();
        CHECK (! d->session.active() && eng.numSamples() == 8000 && app.canTransformToSession(), "#296: one undo makes it a plain file");
        app.redoStep();
        CHECK (d->session.active() && d->session.transformed, "#296: redo");

        // Its edges are handles: trimmed, then (Shift) repeated past the end of the tracks.
        CHECK (app.trimSessionFile (0, 1000, 7000, &err) && d->session.clips[0].headLength == 1000, "#296: its start trimmed: " + juce::String (err));
        app.undoStep();
        auto* wv = win->waveformViewComp();
        CHECK (wv != nullptr, "#296: the waveform view");
        if (wv != nullptr)
        {
            win->applyTimeWindow (0.0, 1.0);
            win->syncSharedState();
            app.moveTool = true;
            const auto geo = wv->sessionGeometry();
            CHECK (! geo.rows.empty() && sc::session::TrimGesture::edgeAt (d->session, geo, { geo.plot.getRight(), geo.rows[0].getCentreY() }) == 0,
                   "#296: the main file's right edge is a handle");
            if (! geo.rows.empty())
                dragEdge (*wv, geo.plot.getRight(), geo.rows[0].getCentreY(), 200, true);
            const auto& m = d->session.clips[0];
            CHECK (m.repeats() && m.loopLength == 8000 && m.length > 9000 && sampleIs (eng, 0, 8000 + 77, sig (1, 0, 77))
                       && std::abs (app.viewEnd - eng.duration()) < 1e-9,
                   "#296: the main file repeats past its end, the window shows it all: " + juce::String (m.length));
        }
        CHECK (app.saveDocument (*d, fm, false, &err), "#296: save: " + juce::String (err));
        AudioEngine back;
        CHECK (back.loadFile (fm) && back.numSamples() == 8000 && sampleIs (back, 0, 7999, sig (1, 0, 7999)),
               "#296: the file on disk is itself, once");
        win.reset();
    }
    {
        Application app (store);
        CHECK (app.openFile (fm), "#296: reopen");
        FileDoc* d = app.doc();
        if (d == nullptr) return;
        const auto& m = d->session.clips.empty() ? sc::session::Clip {} : d->session.clips[0];
        CHECK (d->session.active() && d->session.transformed && m.repeats() && m.length > 9000
                   && d->engine.numSamples() == m.length && sampleIs (d->engine, 0, 8000 + 77, sig (1, 0, 77)),
               "#296: the session and its repeat come back");
        // Back to one copy: it stays a session (it was transformed), saved and reopened so.
        std::string err;
        CHECK (app.repeatSessionFile (0, 0, 8000, &err) && ! d->session.clips[0].repeats() && d->session.active(),
               "#296: one copy again, still a session: " + juce::String (err));
        CHECK (app.saveDocument (*d, fm, false, &err), "#296: save again");
    }
    {
        Application app (store);
        CHECK (app.openFile (fm), "#296: reopen again");
        const FileDoc* d = app.doc();
        CHECK (d != nullptr && d->session.active() && d->session.transformed && d->session.clips.size() == 1
                   && d->engine.numSamples() == 8000,
               "#296: a transformed file opens as a session");
    }
    dir.deleteRecursively();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#296: no JUCE assertion (transform)");
}
