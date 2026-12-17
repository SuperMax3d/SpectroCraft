// Issue #295 (Max): with the waveform hidden, the Music Sheet's dedicated track
// shown and the time ruler moved back to the top, the ruler's band at the top of
// the spectrogram was black. A view that draws the top ruler keeps the dedicated
// tracks' strip (Music Sheet, Tables) under it (setTablesTopInset), but it drew
// the ruler stack just above its plot: under the tracks, where nobody sees it,
// and its own band at the top stayed unpainted. The waveform had the same fault
// (an empty band, the tracks' background). The stack now hangs from
// rulerAnchorTop(), the top of that strip.
// Included by tests/UnitTests.cpp (uses CHECK, progress, makeTempFile) after
// fixes_124_129.inc (f124Wav) and axes.inc (regrAxes_axis).
// SC_RULER295_SNAPSHOT=<folder> writes pictures of the window.

namespace ruler295
{
    static void writePng (const juce::Image& img, const juce::String& name)
    {
        const auto s = juce::SystemStats::getEnvironmentVariable ("SC_RULER295_SNAPSHOT", {});
        if (s.isEmpty() || ! img.isValid()) return;
        juce::File dir (s);
        dir.createDirectory();
        juce::FileOutputStream os (dir.getChildFile (name + ".png"));
        os.setPosition (0);
        os.truncate();
        juce::PNGImageFormat().writeImageToStream (img, os);
    }

    /** In `r` of `img`: the pixels left black, and the light grey ones of the
        axis labels (the red playhead is not counted). */
    struct Band { int total = 0, black = 0, labels = 0; };
    static Band bandOf (const juce::Image& img, juce::Rectangle<int> r)
    {
        Band b;
        r = r.getIntersection (img.getBounds());
        for (int y = r.getY(); y < r.getBottom(); ++y)
            for (int x = r.getX(); x < r.getRight(); ++x)
            {
                const auto p = img.getPixelAt (x, y);
                ++b.total;
                if (p.getRed() < 8 && p.getGreen() < 8 && p.getBlue() < 8) ++b.black;
                if (p.getRed() > 120 && p.getGreen() > 120 && p.getBlue() > 120) ++b.labels;
            }
        return b;
    }

    static juce::String describe (const Band& b)
    {
        return juce::String (b.black) + " black, " + juce::String (b.labels) + " label pixels of "
               + juce::String (b.total);
    }

    /** The ruler band is painted: next to no black pixel and some labels. */
    static bool painted (const Band& b)
    {
        return b.total > 0 && b.black * 50 < b.total && b.labels >= 20;
    }

    template <typename View>
    static juce::Image paintOf (View& v)
    {
        juce::Image img (juce::Image::ARGB, v.getWidth(), v.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (img);
        g.fillAll (juce::Colours::black);
        v.paint (g);
        return img;
    }
}

// The two views on their own: the strip under the top ruler, an extra time axis.
static void testRuler295Views()
{
    using namespace ruler295;
    progress ("regression #295: the top ruler above the dedicated tracks' strip");
    const juce::File store = makeTempFile ("ruler295_views.recent");
    store.deleteFile();
    const juce::File wav = f124Wav ("ruler295_views.wav", 1, 8000.0, 16000);   // 2 s
    {
        Application app (store);
        CHECK (app.openFile (wav), "#295: file opened");
        app.settings.trackRulerAtBottom = false;
        const int inset = 100;

        SpectralView sv (app);
        sv.setSize (400, 300);
        sv.setViewRange (0.0, 2.0);
        sv.setVisibleChannels ({ 0 });
        sv.setSettings (app.settings);
        WaveformView wv (app);
        wv.setSize (400, 300);
        wv.setViewRange (0.0, 2.0);
        wv.setVisibleChannels ({ 0 });

        auto check = [&] (const juce::String& what)
        {
            const int stack = app.rulerStackHeight();
            const auto sp = sv.plotRect(), wp = wv.plotRect();
            CHECK (sp.getY() == stack + inset && wp.getY() == stack + inset,
                   "#295 " + what + ": the plot under the ruler and the tracks' strip: "
                       + juce::String (sp.getY()) + ", " + juce::String (wp.getY()));
            CHECK (sv.rulerAnchorTop() == stack && wv.rulerAnchorTop() == stack,
                   "#295 " + what + ": the ruler stack hangs from the strip's top: "
                       + juce::String (sv.rulerAnchorTop()) + ", " + juce::String (wv.rulerAnchorTop()));
            // The main ruler hugs the stack's lower edge (the extra axes above it).
            const juce::Rectangle<int> main (sp.getX(), stack - 24, sp.getWidth(), 24);
            CHECK (sv.sectionStrip() == main && wv.sectionStrip() == main,
                   "#295 " + what + ": the main ruler (and the sections' icons) at the top: "
                       + sv.sectionStrip().toString() + ", " + wv.sectionStrip().toString());

            const juce::Rectangle<int> band (sp.getX(), 1, sp.getWidth(), stack - 2);
            const auto s = bandOf (paintOf (sv), band);
            const auto w = bandOf (paintOf (wv), band);
            CHECK (painted (s), "#295 " + what + ": the spectrogram paints its ruler band: " + describe (s));
            CHECK (w.labels >= 20, "#295 " + what + ": the waveform labels its ruler band: " + describe (w));
        };

        sv.setTablesTopInset (inset);
        wv.setTablesTopInset (inset);
        check ("one time axis");

        // A second time axis: the whole stack sits above the strip.
        auto entries = app.axisEntries;
        entries.push_back (regrAxes_axis (sc::axes::Kind::Time, "Time ss.xxxx", 1, 1.0, sc::axes::Type::AddAxis));
        CHECK (app.setAxisEntries (entries, "Scale"), "#295: a second time axis added");
        CHECK (app.rulerStackHeight() == 24 + sc::axes::extraRulerHeight(), "#295: the stack grew");
        check ("two time axes");
        app.undoStep();
        CHECK (app.rulerStackHeight() == 24, "#295: back to one time axis");

        // No strip: the ruler stays right above the plot, as before.
        sv.setTablesTopInset (0);
        wv.setTablesTopInset (0);
        CHECK (sv.rulerAnchorTop() == sv.plotRect().getY() && sv.plotRect().getY() == 24
                   && wv.rulerAnchorTop() == 24 && sv.sectionStrip().getY() == 0,
               "#295: without the tracks the ruler is right above the plot");

        // At the bottom the strip is not under the ruler: nothing moves.
        sv.setTablesTopInset (inset);
        wv.setTablesTopInset (inset);
        app.settings.trackRulerAtBottom = true;
        CHECK (sv.topTracksInset() == 0 && wv.topTracksInset() == 0
                   && sv.sectionStrip().getY() == sv.plotRect().getBottom()
                   && wv.sectionStrip().getY() == wv.plotRect().getBottom()
                   && sv.plotRect().getY() == 0,
               "#295: a ruler at the bottom keeps its place under the plot");
        app.settings.trackRulerAtBottom = false;
    }
    wav.deleteFile();
    store.deleteFile();
}

// Max's steps in the window: Music Sheet track, waveform hidden, ruler at the
// bottom, then moved to the top.
static void testRuler295Window()
{
    using namespace ruler295;
    progress ("regression #295: the window's top ruler with the Music Sheet track");
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("ruler295_win.recent");
    store.deleteFile();
    const juce::File wav = f124Wav ("ruler295_win.wav", 1, 8000.0, 32000);   // 4 s
    {
        Application app (store);
        CHECK (app.openFile (wav), "#295: file opened");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "ruler295"));
        win->setSize (1200, 800);
        app.settings.trackRulerAtBottom = true;
        win->resized();

        // A note on the sheet and View > Dedicated Track: the track shows.
        auto* sheet = app.musicSheet();
        auto* track = win->musicTrackView();
        CHECK (sheet != nullptr && track != nullptr, "#295: the sheet and its track");
        if (sheet == nullptr || track == nullptr) { win.reset(); return; }
        sheet->tempo.bpm = 120.0;
        sheet->tempo.firstBar = 0.0;
        sheet->add ({ 0, 0.5, 1.5, 69, 440.0, -10.0f });
        auto view = app.musicView;
        view.track = true;
        app.setMusicView (view);
        app.musicSheetChanged();
        win->resized();
        CHECK (track->isVisible(), "#295: the Music Sheet track is shown");

        // The spectrogram alone (F9 goes both -> waveform -> spectrogram).
        for (int i = 0; i < 3 && (win->waveformVisible() || ! win->spectrogramVisible()); ++i)
            win->cycleViewVisibility (true);
        CHECK (! win->waveformVisible() && win->spectrogramVisible(), "#295: the spectrogram alone");

        // The ruler moved back to the top through the menu, as Max did.
        win->menuItemSelected (MainWindow::MenuIDs::ViewRulerAtBottom, 3);
        CHECK (! app.settings.trackRulerAtBottom, "#295: the ruler at the top");

        auto* sv = win->spectralViewComp();
        CHECK (sv != nullptr && sv->showsOwnTimeRuler(), "#295: the spectrogram draws the ruler");
        if (sv != nullptr)
        {
            const int stack = app.rulerStackHeight();
            const int svTop = win->getLocalPoint (sv, juce::Point<int> (0, 0)).y;
            const int trackTop = win->getLocalPoint (track, juce::Point<int> (0, 0)).y;
            CHECK (trackTop == svTop + stack && sv->topTracksInset() >= track->getHeight(),
                   "#295: the track just under the ruler, inside the spectrogram's strip");
            CHECK (sv->sectionStrip().getY() == 0, "#295: the ruler at the top of the spectrogram");
            const auto img = sv->createComponentSnapshot (juce::Rectangle<int> (0, 0, sv->getWidth(), stack), true, 1.0f);
            const auto b = bandOf (img, juce::Rectangle<int> (sv->plotRect().getX(), 1, sv->plotRect().getWidth(), stack - 2));
            CHECK (painted (b), "#295: the ruler band is painted, not black: " + describe (b));
            if (auto* editor = sv->getParentComponent())
                writePng (editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f), "spectrogram-top-ruler");
        }

        // Both views: the waveform draws the ruler above the track.
        win->cycleViewVisibility (true);
        CHECK (win->waveformVisible() && win->spectrogramVisible(), "#295: both views");
        if (auto* wv = win->waveformViewComp())
        {
            const int stack = app.rulerStackHeight();
            CHECK (wv->showsTimeRuler() && wv->sectionStrip().getY() == 0
                       && win->getLocalPoint (track, juce::Point<int> (0, 0)).y
                              == win->getLocalPoint (wv, juce::Point<int> (0, 0)).y + stack,
                   "#295: the waveform's ruler at its top, the track under it");
            const auto img = wv->createComponentSnapshot (juce::Rectangle<int> (0, 0, wv->getWidth(), stack), true, 1.0f);
            const auto b = bandOf (img, juce::Rectangle<int> (wv->plotRect().getX(), 1, wv->plotRect().getWidth(), stack - 2));
            CHECK (b.labels >= 20, "#295: the waveform's ruler band has its labels: " + describe (b));
            if (auto* editor = wv->getParentComponent())
                writePng (editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f), "both-views-top-ruler");
        }

        app.settings.trackRulerAtBottom = false;
        win.reset();
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#295: no assertion");
    wav.deleteFile();
    store.deleteFile();
}
