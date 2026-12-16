// PR #287 (issue #283), Max's answers: playback skips a collapsed section (from
// its start straight to its end, inside the same audio block), and the Video
// window's tracks panel skips it too, like the waveform and the spectrogram.
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, makeTempFile,
// writeWav, appRegSetEnv) and play251::NoAudioDevice (playback_251.inc).

namespace sections287
{
inline bool near287 (double a, double b, double tol = 1e-9) { return std::abs (a - b) <= tol; }

/** A mono document whose sample n is n / 8000 (its own time in seconds), so
    the output says which file time played. */
inline bool rampEngine287 (AudioEngine& eng, std::vector<std::vector<float>>& data)
{
    data.assign (1, std::vector<float> (8000));
    for (int n = 0; n < 8000; ++n)
        data[0][(size_t) n] = (float) n / 8000.0f;
    if (! eng.initNew (1, 8000.0, &data)) return false;
    eng.prepareToPlay (256, 8000.0);
    return true;
}
}

static void testSectionsPlayback287()
{
    progress ("regression PR #287: playback skips collapsed sections");
    using sections287::near287;
    const int assertsBefore = scAssertCounter().count.load();

    AudioEngine eng;
    std::vector<std::vector<float>> data;
    CHECK (sections287::rampEngine287 (eng, data), "#287 engine: 1 s ramp at 8 kHz");
    juce::AudioBuffer<float> out (2, 256);
    juce::AudioSourceChannelInfo info (&out, 0, 256);

    // The list is cleaned: sorted, empty or broken ranges dropped.
    eng.setPlaybackSkips ({ { 0.5, 0.6 }, { 0.3, 0.3 }, { 0.1, 0.3 }, { std::nan (""), 1.0 } });
    const auto skips = eng.playbackSkips();
    CHECK (skips.size() == 2 && near287 (skips[0].first, 0.1) && near287 (skips[1].first, 0.5),
           "#287 engine: the skips are sorted, the empty and broken ones dropped");
    eng.setPlaybackSkips ({ { 0.1, 0.3 } });

    // From 0: the fourth block (samples 768-1023) plays 768-799, then 2400 on.
    eng.setPosition (0.0);
    eng.play();
    for (int b = 0; b < 3; ++b) { out.clear(); eng.getNextAudioBlock (info); }
    out.clear();
    eng.getNextAudioBlock (info);
    CHECK (near287 (out.getSample (0, 31), 799.0 / 8000.0, 1e-6) && near287 (out.getSample (0, 32), 2400.0 / 8000.0, 1e-6)
               && near287 (out.getSample (0, 255), 2623.0 / 8000.0, 1e-6),
           "#287 engine: the block jumps from 0.1 s to 0.3 s in the middle, got "
               + juce::String (out.getSample (0, 31) * 8000.0f) + " / " + juce::String (out.getSample (0, 32) * 8000.0f));
    CHECK (near287 (out.getSample (1, 32), out.getSample (0, 32)), "#287 engine: on both outputs");
    CHECK (eng.isPlaying() && near287 (eng.position(), 2624.0 / 8000.0, 1e-9),
           "#287 engine: the playhead goes on after the section: " + juce::String (eng.position(), 6));

    // Started inside the section: it plays from its end.
    eng.setPosition (0.2);
    out.clear();
    eng.getNextAudioBlock (info);
    CHECK (near287 (out.getSample (0, 0), 2400.0 / 8000.0, 1e-6) && near287 (eng.position(), 2656.0 / 8000.0, 1e-9),
           "#287 engine: a playhead inside the section starts after it");

    // No hidden sample is ever played over a whole pass.
    eng.setPosition (0.0);
    eng.play();
    bool hiddenHeard = false;
    int blocks = 0;
    while (eng.isPlaying() && blocks < 100)
    {
        out.clear();
        eng.getNextAudioBlock (info);
        for (int i = 0; i < 256; ++i)
        {
            const double t = out.getSample (0, i);
            if (t > 0.1 + 0.5 / 8000.0 && t < 0.3 - 0.5 / 8000.0) hiddenHeard = true;
        }
        ++blocks;
    }
    CHECK (! hiddenHeard && ! eng.isPlaying() && near287 (eng.position(), 1.0),
           "#287 engine: a whole pass never plays the hidden time and ends at the file's end");
    CHECK (blocks == (8000 - 1600 + 255) / 256, "#287 engine: the pass is shorter by the hidden time, blocks " + juce::String (blocks));

    // A play end (the end of the selection) inside the section: it stops at
    // the section's start, its playhead on the stop point.
    eng.setPosition (0.0);
    eng.setPlayEnd (0.2);
    eng.play();
    blocks = 0;
    float lastOut = 0.0f;
    bool silentAfter = true;
    while (eng.isPlaying() && blocks < 10)
    {
        for (int i = 0; i < 256; ++i) out.setSample (0, i, 9.0f);
        eng.getNextAudioBlock (info);
        ++blocks;
    }
    lastOut = out.getSample (0, 31);
    for (int i = 32; i < 256; ++i) silentAfter = silentAfter && out.getSample (0, i) == 0.0f;
    CHECK (blocks == 4 && ! eng.isPlaying() && near287 (eng.position(), 0.2) && near287 (lastOut, 799.0 / 8000.0, 1e-6)
               && silentAfter,
           "#287 engine: an end inside the section stops at its start, the playhead on the end");
    eng.setPlayEnd (-1.0);

    // The rest of the file hidden: playback ends at the section.
    eng.setPlaybackSkips ({ { 0.9, 1.0 } });
    eng.setPosition (0.85);
    eng.play();
    blocks = 0;
    while (eng.isPlaying() && blocks < 10) { out.clear(); eng.getNextAudioBlock (info); ++blocks; }
    CHECK (! eng.isPlaying() && near287 (eng.position(), 1.0), "#287 engine: a section to the file's end ends the playback");

    // A loop around the section skips it; a loop wholly inside one plays.
    eng.setPlaybackSkips ({ { 0.1, 0.3 } });
    eng.setLoopRange ({ 0.0, 0.5 });
    eng.setLooping (true);
    eng.setPosition (0.0);
    eng.play();
    hiddenHeard = false;
    for (int b = 0; b < 40; ++b)
    {
        out.clear();
        eng.getNextAudioBlock (info);
        for (int i = 0; i < 256; ++i)
        {
            const double t = out.getSample (0, i);
            if (t > 0.1 + 0.5 / 8000.0 && t < 0.3 - 0.5 / 8000.0) hiddenHeard = true;
        }
    }
    CHECK (! hiddenHeard && eng.isPlaying(), "#287 engine: a loop around the section skips it");
    eng.setLoopRange ({ 0.15, 0.25 });
    eng.setPosition (0.15);
    out.clear();
    eng.getNextAudioBlock (info);
    CHECK (near287 (out.getSample (0, 0), 0.15, 1e-6) && near287 (out.getSample (0, 100), 0.15 + 100.0 / 8000.0, 1e-6),
           "#287 engine: a loop inside the section plays it");
    eng.setLooping (false);
    eng.stop();

    // Without skips: the plain path.
    eng.setPlaybackSkips ({});
    CHECK (eng.playbackSkips().empty(), "#287 engine: no skip");
    eng.setPosition (0.0);
    eng.play();
    for (int b = 0; b < 4; ++b) { out.clear(); eng.getNextAudioBlock (info); }
    CHECK (near287 (out.getSample (0, 32), 800.0 / 8000.0, 1e-6), "#287 engine: without a section nothing is skipped");
    eng.stop();

    // Application: Play and the section actions give the engine the
    // collapsed sections of the active document.
    {
        play251::NoAudioDevice noDevice;
        const juce::File store = makeTempFile ("sections287.recent");
        store.deleteFile();
        const juce::File wav = makeTempFile ("sections287.wav");
        writeWav (wav, 1, 8000.0, 8000 * 4, [] (int, int64_t n, double) { return (float) (0.3 * std::sin ((double) n * 0.05)); });
        {
            Application app (store);
            CHECK (app.openFile (wav) && app.doc() != nullptr, "#287 app: open");
            app.viewStart = 0.0;
            app.viewEnd = 4.0;
            CHECK (app.addCollapsibleSection ({ 1.0, 2.0 }) == 0 && app.audioEngine().playbackSkips().empty(),
                   "#287 app: an expanded section skips nothing");
            app.setSectionCollapsed (0, true);
            auto s = app.audioEngine().playbackSkips();
            CHECK (s.size() == 1 && near287 (s[0].first, 1.0) && near287 (s[0].second, 2.0),
                   "#287 app: collapsing it gives the engine its range");
            app.setSectionCollapsed (0, false);
            CHECK (app.audioEngine().playbackSkips().empty(), "#287 app: expanding it again: none");
            // Sections changed behind the actions' back (a load, an undo):
            // Play brings the engine up to date.
            app.doc()->sections.items[0].collapsed = true;
            app.setPlayhead (0.0);
            app.play();
            s = app.audioEngine().playbackSkips();
            CHECK (s.size() == 1 && near287 (s[0].second, 2.0), "#287 app: Play syncs the engine");
            app.stop();
        }
        store.deleteFile();
        wav.deleteFile();
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#287: no JUCE assertion (playback)");
}

static void testSectionsVideoTracks287()
{
    progress ("regression PR #287: the Video window's tracks skip collapsed sections");
    using sections287::near287;
    const int assertsBefore = scAssertCounter().count.load();

    VideoTracksPanel p;
    p.setSize (1000, VideoTracksPanel::kRulerH + 2 * VideoTracksPanel::kRowH + VideoTracksPanel::kBarW);
    p.setAudioDuration (10.0);
    VideoTracksPanel::Track a;
    a.file = juce::File ("/tmp/a287.mp4"); a.offsetSecs = 5.0; a.durationSecs = 3.0;
    p.setTracks ({ a });
    p.zoomFit();
    const float x2 = p.xForTime (2.0), x4 = p.xForTime (4.0), x5 = p.xForTime (5.0);
    CHECK (near287 (x4 - x2, 2.0 / 10.0 * 1000.0, 0.5), "#287 tracks: plain time without a section");

    sc::csec::SectionList list;
    list.add (2.0, 4.0);
    list.setCollapsed (0, true);
    p.setTimeFold (list.fold());
    CHECK (near287 (p.getViewRange().getStart(), 0.0) && near287 (p.getViewRange().getLength(), 10.0),
           "#287 tracks: the view keeps its start and shown length");
    CHECK (near287 (p.xForTime (4.0), p.xForTime (2.0), 1e-3) && near287 (p.xForTime (2.0), x2, 1e-3),
           "#287 tracks: the section takes no room: 2 s and 4 s at the same x");
    CHECK (near287 (p.xForTime (5.0), x5 - (x4 - x2), 0.5), "#287 tracks: what follows slides in by its length");
    CHECK (near287 (p.timeAtX (p.xForTime (6.5)), 6.5, 1e-3) && near287 (p.timeAtX (p.xForTime (1.5)), 1.5, 1e-3),
           "#287 tracks: x and time both ways");
    // The band (5-8 s) is picked where it now shows.
    const int y = VideoTracksPanel::kRulerH + VideoTracksPanel::kRowH / 2;
    CHECK (p.trackIndexAt ({ (int) p.xForTime (6.0), y }) == 0 && p.trackIndexAt ({ (int) p.xForTime (4.5), y }) == -1,
           "#287 tracks: the band is picked where it shows");
    // Fit: the shown length of the file (8 s of 10).
    p.zoomFit();
    CHECK (near287 (p.getViewRange().getStart(), 0.0) && near287 (p.getViewRange().getEnd(), 8.0),
           "#287 tracks: Zoom Fit shows the 8 s left");
    // The band (5 s, shown at 3 s) dragged 2 s of shown time to the left,
    // across the section: it lands at 1 s.
    {
        const int from = (int) std::lround (p.xForTime (6.0));
        const int px = 125;   // 1 s at 8 s per 1000 px
        double newOffset = -1.0;
        p.onOffsetChanged = [&newOffset] (int, double off) { newOffset = off; };
        p.mouseDown (mkMouse (p, from, y, {}));
        p.mouseDrag (mkMouse (p, from - 2 * px, y, {}));
        p.mouseUp (mkMouse (p, from - 2 * px, y, {}));
        CHECK (near287 (newOffset, 1.0, 0.01),
               "#287 tracks: a band dragged across the section jumps over its hidden time, offset "
                   + juce::String (newOffset, 3));
        p.onOffsetChanged = nullptr;
    }
    // Expanded again: plain time.
    p.setTimeFold ({});
    p.zoomFit();
    CHECK (near287 (p.xForTime (4.0) - p.xForTime (2.0), 2.0 / 10.0 * 1000.0, 0.5), "#287 tracks: expanded, plain time again");

    // The panel is painted without trouble with a section in view.
    p.setTimeFold (list.fold());
    {
        juce::Image img (juce::Image::ARGB, p.getWidth(), p.getHeight(), true);
        juce::Graphics g (img);
        p.paintEntireComponent (g, false);
        const int xs = (int) std::lround (p.xForTime (2.0));
        const auto c = img.getPixelAt (xs, VideoTracksPanel::kRulerH + 2);
        const auto bg = img.getPixelAt (std::min (p.getWidth() - 1, xs + 40), VideoTracksPanel::kRulerH + 2);
        CHECK (c != bg, "#287 tracks: a line where the section was");
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#287: no JUCE assertion (tracks)");
}
