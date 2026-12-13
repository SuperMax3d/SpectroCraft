// Max's fourth round on PR #227 (the Music Sheet, issue #225): the Move tool's
// Alt drag always moves a note by semitones (tested in music_227.inc), the
// dedicated track zoomed out (a crowded bar spaced as on the page; the bars
// under a widened one left out behind a "...", md::trackLayout), and a click
// on a greyed field of the panel saying why it is greyed. Included by
// tests/UnitTests.cpp after music_227c.inc (uses music225 / music227's
// helpers). SC_MUSIC227D_SNAPSHOT=<folder> writes pictures.

namespace music227d
{
    namespace md = sc::music::draw;

    static void writePng (const juce::Image& img, const juce::String& name)
    {
        const auto s = juce::SystemStats::getEnvironmentVariable ("SC_MUSIC227D_SNAPSHOT", {});
        if (s.isEmpty() || ! img.isValid()) return;
        juce::File dir (s);
        dir.createDirectory();
        juce::FileOutputStream os (dir.getChildFile (name + ".png"));
        os.setPosition (0);
        os.truncate();
        juce::PNGImageFormat().writeImageToStream (img, os);
    }

    /** `bars` bars of eight eighth notes (white keys, a step at a time) at
        `bpm` in 4/4, on track `part`. */
    static void addMelody (sc::music::Sheet& s, int bars, double bpm, int part = 0)
    {
        static const int pitches[] = { 60, 62, 64, 65, 67, 65, 64, 62 };
        const double eighth = 30.0 / bpm;
        for (int b = 0; b < bars; ++b)
            for (int k = 0; k < 8; ++k)
            {
                const double t = (b * 8 + k) * eighth;
                s.add ({ 0, t, t + eighth, pitches[k] + (part == 1 ? -24 : 0), 0.0, 0.0f, part });
            }
    }

    static sc::music::Sheet melodySheet (int bars, double bpm)
    {
        sc::music::Sheet s;
        s.tempo.bpm = bpm;
        s.tempo.firstBar = 0.0;
        addMelody (s, bars, bpm);
        return s;
    }

    /** Whether no two heads of different events overlap (the heads of one
        chord share their x); `why` names the first pair that does. */
    static bool headsClear (const md::Hits& h, juce::String& why)
    {
        auto notes = h.notes;
        std::sort (notes.begin(), notes.end(), [] (const md::NoteHit& a, const md::NoteHit& b) { return a.box.getX() < b.box.getX(); });
        for (size_t i = 1; i < notes.size(); ++i)
        {
            const auto& a = notes[i - 1].box;
            const auto& b = notes[i].box;
            if (std::abs (a.getX() - b.getX()) < 0.5f) continue;   // a chord
            if (b.getX() < a.getRight() - 0.5f && b.getY() < a.getBottom() && a.getY() < b.getBottom())
            {
                why = a.toString() + " / " + b.toString();
                return false;
            }
        }
        return true;
    }

    static std::set<int> barsBetween (const md::TrackLayout& L, const sc::music::Score& score, double t0, double t1)
    {
        std::set<int> out;
        for (const auto& bp : L.bars)
        {
            const auto& b = score.bars[(size_t) bp.scoreBar];
            if (b.t0 >= t0 && b.t0 <= t1) out.insert (b.bar);
        }
        return out;
    }
}

static void testMusicTrackLayout227d()
{
    using namespace music227d;
    using sc::music::BarMap;
    const float sp = 9.0f;

    // 32 bars of eighth notes at 120 bpm: a bar is 2 s.
    const auto sheet = melodySheet (32, 120.0);
    const auto parts = sc::music::buildParts (sheet);
    CHECK (parts.size() == 1 && parts[0].bars.size() == 32, "#227d: 32 bars");
    if (parts.size() != 1 || parts[0].bars.size() != 32) return;
    const auto& score = parts[0];

    // Zoomed in (200 px a second, a bar 400 px wide): every bar at its times.
    {
        auto x = [] (double t) { return (float) (t * 200.0); };
        const auto L = md::trackLayout (parts, x, 0.0, 8.0, sp);
        bool linear = true;
        for (const auto& bp : L.bars)
            linear = linear && bp.posX.size() == 2 && std::abs (bp.x0 - x (score.bars[(size_t) bp.scoreBar].t0)) < 1e-3f
                     && std::abs (bp.x1 - x (score.bars[(size_t) bp.scoreBar].t1)) < 1e-3f;
        CHECK (L.bars.size() == 5 && L.gaps.empty() && L.skipped == 0 && linear,
               "#227d: zoomed in, each bar between its times: " + juce::String ((int) L.bars.size()) + " bars, "
                   + juce::String ((int) L.gaps.size()) + " gaps");
    }

    // Zoomed far out (5 px a second, a bar 10 px wide): bars left out behind gaps.
    {
        auto x = [] (double t) { return (float) (t * 5.0); };
        const auto L = md::trackLayout (parts, x, 0.0, 64.0, sp);
        CHECK (L.bars.size() >= 2 && ! L.gaps.empty() && L.skipped > 0 && (int) L.bars.size() + L.skipped == 32,
               "#227d: zoomed out, some bars are left out: " + juce::String ((int) L.bars.size()) + " drawn, "
                   + juce::String (L.skipped) + " left out");
        bool atTheirStart = true, wideEnough = true, gapsBetween = true;
        for (size_t i = 0; i < L.bars.size(); ++i)
        {
            const auto& bp = L.bars[i];
            atTheirStart = atTheirStart && std::abs (bp.x0 - x (score.bars[(size_t) bp.scoreBar].t0)) < 1e-3f;
            wideEnough = wideEnough && bp.x1 - bp.x0 >= 8.0f * 2.4f * sp;   // eight eighths, a head, a flag and a margin each
            if (i + 1 < L.bars.size())
            {
                const auto& next = L.bars[i + 1];
                const bool gapThere = i < L.gaps.size() && std::abs (L.gaps[i].getStart() - bp.x1) < 1e-3f
                                      && std::abs (L.gaps[i].getEnd() - next.x0) < 1e-3f;
                gapsBetween = gapsBetween && next.x0 >= bp.x1 + 4.0f * sp - 1e-3f && next.scoreBar > bp.scoreBar + 1 && gapThere;
            }
        }
        CHECK (atTheirStart, "#227d: each bar drawn starts at its own time");
        CHECK (wideEnough, "#227d: a bar drawn is wide enough for its notes");
        CHECK (gapsBetween, "#227d: a gap (at least 4 staff spaces) between two bars drawn, where bars were left out");

        // Drawn: no heads run into each other, the staff breaks in a gap and holds a "...".
        juce::Image img (juce::Image::ARGB, 330, 100, true);
        {
            juce::Graphics g (img);
            g.fillAll (juce::Colours::white);
            md::Hits hits;
            md::drawTracks (g, parts, BarMap (sheet.tempo), { 0.0f, 0.0f, 330.0f, 100.0f }, x, 0.0, 64.0, md::Style::page(), &hits);
            juce::String why;
            CHECK (! hits.notes.empty() && headsClear (hits, why), "#227d: zoomed out, the heads are clear of each other " + why);
            std::set<int> barsHit;
            for (const auto& b : hits.bars) barsHit.insert (b.bar);
            CHECK ((int) barsHit.size() == (int) L.bars.size(), "#227d: the bars left out are not clickable");
            if (! L.gaps.empty() && ! hits.systems.empty())
            {
                // The darkest of the three pixel rows around y (lines are anti-aliased).
                auto darkest = [&img] (float px, float py)
                {
                    float b = 1.0f;
                    for (int dy = -1; dy <= 1; ++dy)
                        b = std::min (b, img.getPixelAt ((int) std::floor (px), (int) std::floor (py) + dy).getBrightness());
                    return b;
                };
                const auto& geo = hits.systems[0];
                const auto gp = L.gaps[0];
                const float cx = gp.getStart() + 0.5f * gp.getLength();
                CHECK (darkest (cx, geo.top0 + 2.0f * geo.sp) < 0.5f, "#227d: a \"...\" in the gap");
                CHECK (darkest (gp.getStart() + 0.15f * gp.getLength(), geo.top0) > 0.9f, "#227d: the staff breaks in the gap");
                CHECK (darkest (L.bars[0].x0 + 0.5f * (L.bars[0].x1 - L.bars[0].x0), geo.top0) < 0.5f,
                       "#227d: the staff goes on in a bar drawn");
            }
        }
        writePng (img, "track-zoomed-out");

        // Panning keeps the same bars (worked out from the first bar).
        auto shifted = [] (double t) { return (float) ((t - 10.0) * 5.0); };
        const auto L2 = md::trackLayout (parts, shifted, 10.0, 74.0, sp);
        CHECK (barsBetween (L, score, 12.0, 60.0) == barsBetween (L2, score, 12.0, 60.0) && ! barsBetween (L, score, 12.0, 60.0).empty(),
               "#227d: panning keeps the same bars");
    }

    // A crowded bar that still fits in its time when spaced as on the page: no
    // bar left out, the notes spread over the bar.
    {
        sc::music::Sheet s;
        s.tempo.bpm = 120.0;   // a quarter = 0.5 s, a bar 2 s
        s.tempo.firstBar = 0.0;
        for (int b = 0; b < 4; ++b)
        {
            const double t = 2.0 * b;
            s.add ({ 0, t, t + 1.0, 67, 0.0, 0.0f, 0 });   // a half note
            for (int k = 0; k < 4; ++k)                     // four sixteenths
                s.add ({ 0, t + 1.0 + 0.125 * k, t + 1.125 + 0.125 * k, 60 + 2 * k, 0.0, 0.0f, 0 });
            s.add ({ 0, t + 1.5, t + 2.0, 72, 0.0, 0.0f, 0 });   // a quarter note
        }
        const auto ps = sc::music::buildParts (s);
        auto x = [] (double t) { return (float) (t * 100.0); };   // a bar 200 px wide: the sixteenths 12.5 px apart
        const auto L = md::trackLayout (ps, x, 0.0, 8.0, sp);
        bool spread = ! L.bars.empty();
        for (const auto& bp : L.bars)
            spread = spread && bp.posX.size() > 2 && std::abs (bp.x1 - x (ps[0].bars[(size_t) bp.scoreBar].t1)) < 1e-3f;
        CHECK (L.gaps.empty() && L.skipped == 0 && spread, "#227d: a crowded bar spaced over its own time, nothing left out");
        juce::Image img (juce::Image::ARGB, 820, 100, true);
        juce::Graphics g (img);
        md::Hits hits;
        md::drawTracks (g, ps, BarMap (s.tempo), { 0.0f, 0.0f, 820.0f, 100.0f }, x, 0.0, 8.0, md::Style::track(), &hits);
        juce::String why;
        CHECK (headsClear (hits, why), "#227d: the sixteenths are clear of each other " + why);
    }

    // Multi Track: one layout for both tracks, their bars line up.
    {
        auto s = melodySheet (16, 120.0);
        addMelody (s, 4, 30.0, 1);   // the bass: four times slower, the same 16 bars' span
        s.ensureParts (2);
        const auto ps = sc::music::buildParts (s);
        CHECK (ps.size() == 2, "#227d: two tracks");
        juce::Image none (juce::Image::ARGB, 200, 200, true);
        juce::Graphics g (none);
        md::Hits hits;
        auto x = [] (double t) { return (float) (t * 5.0); };
        md::drawTracks (g, ps, BarMap (s.tempo), { 0.0f, 0.0f, 200.0f, 200.0f }, x, 0.0, 32.0, md::Style::track(), &hits);
        std::map<int, std::vector<juce::Range<float>>> bySystem;
        for (const auto& b : hits.bars) bySystem[b.system].push_back ({ b.box.getX(), b.box.getRight() });
        CHECK (bySystem.size() == 2 && ! bySystem[0].empty() && bySystem[0] == bySystem[1] && bySystem[0].size() < 16,
               "#227d: the tracks share the bars drawn (and the bars left out)");
    }
}

static void testMusicTrackPanel227d()
{
    using namespace music227;
    using namespace music227d;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("music227d.recent");
    store.deleteFile();
    const juce::File mono = makeTempFile ("music227d.wav");
    const auto tone = toneAt (440.0, 0.3, 19.0, 20.0);
    writeWav (mono, 1, kRate, (int64_t) tone.size(), [&tone] (int, int64_t n, double) { return tone[(size_t) n]; });
    {
        Application app (store);
        CHECK (app.openFile (mono), "#227d: open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "music227d"));
        win->setSize (1300, 900);
        win->setPanelVisible ("musicsheet", true);
        auto* panel = dynamic_cast<MusicSheetPanel*> (win->panelForId ("musicsheet"));
        CHECK (panel != nullptr, "#227d: the panel");
        if (panel == nullptr) { win.reset(); return; }
        panel->setSize (900, 760);
        auto* sheet = app.musicSheet();
        sheet->notes.clear();
        sheet->tempo.bpm = 480.0;   // a bar = 0.5 s: 40 bars in the file
        sheet->tempo.firstBar = 0.0;
        addMelody (*sheet, 38, 480.0);
        app.clearMusicSelection();
        app.musicSheetChanged();
        panel->refresh();

        // ---- A greyed field says why when it is clicked ----
        auto press = [panel] (juce::Component& field)
        {
            // The press lands on the field's text area, a child of the editor.
            juce::Component* on = field.getNumChildComponents() > 0 ? field.getChildComponent (0) : &field;
            const auto now = juce::Time::getCurrentTime();
            const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), { 4.0f, 4.0f },
                                      juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 0.0f, 0.0f, 0.0f, 0.0f,
                                      0.0f, on, on, now, { 4.0f, 4.0f }, now, 1, false);
            panel->fieldHintListener().mouseDown (e);
        };
        CHECK (! panel->lyricEditor().isEnabled() && panel->fieldHint (panel->lyricEditor()) == "First select a note"
                   && panel->fieldHint (panel->startEditor()) == "First select a note"
                   && panel->fieldHint (panel->lengthEditor()) == "First select a note",
               "#227d: no note picked: Start, Length and Lyric say \"First select a note\"");
        CHECK (panel->lyricEditor().getTooltip().startsWith ("First select a note. The picked note's lyric"),
               "#227d: and their tooltips start with it: " + panel->lyricEditor().getTooltip());
        CHECK (panel->shownHint().isEmpty(), "#227d: no bubble yet");
        press (panel->noteEditor());
        CHECK (panel->shownHint().isEmpty(), "#227d: a field in use shows no bubble");
        press (panel->lyricEditor());
        CHECK (panel->shownHint() == "First select a note", "#227d: a click on the greyed Lyric field: \"" + panel->shownHint() + "\"");
        panel->autoRangeToggle().setToggleState (true, juce::sendNotificationSync);
        panel->refresh();
        CHECK (! panel->fMinEditor().isEnabled() && panel->fieldHint (panel->fMaxEditor()) == "Uncheck Auto to change the frequency range by hand",
               "#227d: Auto on: the range fields say how to type them");
        press (panel->fMinEditor());
        CHECK (panel->shownHint() == "Uncheck Auto to change the frequency range by hand", "#227d: a click on the greyed range: \"" + panel->shownHint() + "\"");
        panel->autoRangeToggle().setToggleState (false, juce::sendNotificationSync);
        panel->refresh();
        CHECK (panel->fMinEditor().isEnabled() && panel->fieldHint (panel->fMinEditor()).isEmpty()
                   && ! panel->fMinEditor().getTooltip().startsWith ("Uncheck"),
               "#227d: Auto off: the range can be typed, the tooltip as before");
        app.selectMusicNote (sheet->notes[3].id);
        panel->refresh();
        CHECK (panel->lyricEditor().isEnabled() && panel->fieldHint (panel->lyricEditor()).isEmpty()
                   && panel->lyricEditor().getTooltip().startsWith ("The picked note's lyric"),
               "#227d: a note picked: the Lyric field is usable, its tooltip as before");
        app.clearMusicSelection();

        // ---- The dedicated track zoomed out ----
        auto* track = win->musicTrackView();
        if (! app.musicView.track) panel->runMenuItem (MusicSheetPanel::ViewTrack);
        CHECK (track != nullptr && track->isVisible(), "#227d: the track");
        if (track != nullptr)
        {
            track->refresh();
            track->setTimeRange (0.0, 20.0);   // ~60 px a second: a bar ~30 px wide, too narrow for eight eighths
            track->layoutHits();
            std::set<int> drawn;
            for (const auto& h : track->hits().bars) drawn.insert (h.bar);
            CHECK (! drawn.empty() && (int) drawn.size() < 38, "#227d: zoomed out, the track leaves bars out: "
                                                                    + juce::String ((int) drawn.size()) + " bars drawn");
            juce::String why;
            CHECK (headsClear (track->hits(), why), "#227d: the track's heads are clear of each other " + why);
            const sc::music::BarMap map (sheet->tempo);
            int leftOut = -1, kept = -1;
            for (int b = 1; b < 30 && (leftOut < 0 || kept < 0); ++b)
            {
                if (drawn.count (b) == 0 && drawn.count (b - 1) == 0 && leftOut < 0) leftOut = b;
                if (drawn.count (b) != 0 && b > 1 && kept < 0) kept = b;
            }
            CHECK (leftOut > 0 && track->barLineNear (track->xOfTime (map.timeOfBar (leftOut))) == INT_MIN,
                   "#227d: a bar line left out cannot be dragged (bar " + juce::String (leftOut + 1) + ")");
            CHECK (kept > 0 && track->barLineNear (track->xOfTime (map.timeOfBar (kept))) == kept,
                   "#227d: a drawn bar's opening line still can (bar " + juce::String (kept + 1) + ")");
            // A click on a note of a bar drawn picks it.
            if (! track->hits().notes.empty())
            {
                const auto& h = track->hits().notes[track->hits().notes.size() / 2];
                music225::click (*track, h.box.getCentre());
                CHECK (app.musicSelectedNote == h.noteId, "#227d: a click on a note of the shortened track picks it");
            }
            music227d::writePng (track->createComponentSnapshot (track->getLocalBounds()), "track-window");
            // Zoomed back in: every bar again.
            track->setTimeRange (0.0, 2.0);
            track->layoutHits();
            std::set<int> all;
            for (const auto& h : track->hits().bars) all.insert (h.bar);
            CHECK (all.size() >= 4 && *all.begin() == 0 && (int) all.size() == *all.rbegin() + 1,
                   "#227d: zoomed in, every bar is back");
        }

        win->setPanelVisible ("musicsheet", false);
        win.reset();
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#227d: no JUCE assertion");
    mono.deleteFile();
    store.deleteFile();
}
